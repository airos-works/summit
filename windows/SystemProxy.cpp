#include "SystemProxy.h"

#include <windows.h>
#include "AutoProxyWin.h"

using namespace summit;

namespace {
constexpr auto settings = L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings";

network::ProxySettings forBoth(network::ProxySettings proxy)
{
    if (auto only = network::ProxyToOfferForHttps(proxy); !only.empty()) proxy.https = std::move(only);
    return proxy;
}
}

std::string InternetSetting(const wchar_t* name)
{
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, settings, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) || size < sizeof(wchar_t) || size > 65536) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, settings, name, RRF_RT_REG_SZ, nullptr, value.data(), &size)) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string text(length > 0 ? length : 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), -1, text.data(), length, nullptr, nullptr);
    text.pop_back();
    return text;
}

void WatchInternetSettings(std::function<void()> changed)
{
    struct Watch {
        std::function<void()> changed;
        HANDLE event = nullptr;
        HKEY key = nullptr;

        bool arm()
        {
            // Twice: the key may have been deleted and made again.
            for (int i = 0; i < 2; ++i) {
                if (!key && RegOpenKeyExW(HKEY_CURRENT_USER, settings, 0, KEY_NOTIFY, &key)) return false;
                if (!RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC, event, TRUE)) return true;
                RegCloseKey(key);
                key = nullptr;
            }
            return false;
        }
    };
    static Watch* watch = nullptr;
    if (watch) return;
    watch = new Watch { std::move(changed), CreateEventW(nullptr, FALSE, FALSE, nullptr) };
    if (!watch->event || !watch->arm()) return;
    HANDLE wait = nullptr;
    // What is written in several steps (the server, then the switch) counts as
    // one change. Armed again before anybody reads, so none is missed.
    RegisterWaitForSingleObject(&wait, watch->event, [](void*, BOOLEAN) {
        Sleep(50);
        watch->arm();
        watch->changed();
    }, nullptr, INFINITE, WT_EXECUTEDEFAULT);
}

network::ProxySettings ProxyInForce(network::ProxySettings chosen)
{
    // "This server" without one yet: still Windows'.
    if (chosen.mode == "manual" && !chosen.Manual()) chosen.mode = "system";
    if (chosen.mode != "system") return forBoth(std::move(chosen));
    auto script = InternetSetting(L"AutoConfigURL");
    if (!script.empty() && script != chosen.withoutScript) {
        chosen.mode = "pac";
        chosen.pacURL = std::move(script);
        return chosen;
    }
    DWORD on = 0, size = sizeof(on);
    if (RegGetValueW(HKEY_CURRENT_USER, settings, L"ProxyEnable", RRF_RT_REG_DWORD, nullptr, &on, &size)) on = 0;
    if (on)
        if (auto proxy = network::ProxyFromWindows(InternetSetting(L"ProxyServer"), InternetSetting(L"ProxyOverride")); proxy.Manual()) return forBoth(std::move(proxy));
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG config { };
    if (script.empty() && chosen.withoutScript != "wpad:" && WinHttpGetIEProxyConfigForCurrentUser(&config)) {
        if (config.fAutoDetect) {
            chosen.mode = "pac";
            chosen.pacURL = "wpad:";
        }
        GlobalFree(config.lpszProxy);
        GlobalFree(config.lpszProxyBypass);
        GlobalFree(config.lpszAutoConfigUrl);
    }
    return chosen;
}

bool WindowsMediaMayConnect(const network::ProxySettings& proxy, bool environmentProxy, unsigned long discoveryError)
{
    if (proxy.mode == "none") return true;
    if (environmentProxy) return false;
    if (proxy.mode == "system") return true;
    // Same no-script result as the network process in AutoProxyWin.h.
    return proxy.mode == "pac" && proxy.pacURL == "wpad:" && discoveryError == ERROR_WINHTTP_AUTODETECTION_FAILED;
}

std::optional<network::RequestRoute> WindowsRequestRoute(const network::ProxySettings& proxy, const std::string& url)
{
    if (proxy.mode != "pac") return network::RouteFor(proxy, {}, url);
    const auto asWide = [](const std::string& text) {
        int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, nullptr, 0);
        std::wstring value(count, 0);
        if (count) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), -1, value.data(), count);
        return value;
    };
    auto resolved = SummitAutoProxy::resolve(asWide(proxy.pacURL).c_str(), asWide(url).c_str());
    if (!resolved) return std::nullopt;
    network::RequestRoute route;
    route.proxy = *resolved;
    return route;
}

sync::HelperNetwork WindowsSyncRoute(const network::ProxySettings& proxy, const network::ResolvedDNS& dns, const std::vector<std::string>& hosts)
{
    if (proxy.mode != "pac" || hosts.empty()) return network::HelperNetworkFor(proxy, dns, hosts);
    network::ProxySettings direct;
    direct.mode = "none";
    auto helper = network::HelperNetworkFor(direct, dns, hosts);
    // The helper takes a single proxy and a list of direct hosts.
    for (const auto& host : hosts) {
        const auto address = host.find(':') == host.npos ? host : "[" + host + "]";
        auto route = WindowsRequestRoute(proxy, "https://" + address + "/");
        if (!route || (!route->proxy.empty() && !helper.proxy.empty() && route->proxy != helper.proxy)) {
            helper.refuse = "Sync couldn’t follow the Windows proxy script.";
            return helper;
        }
        if (route->proxy.empty()) helper.direct.push_back(host);
        else helper.proxy = route->proxy;
    }
    // Direct to all of them: the helper refuses exceptions without a proxy.
    if (helper.proxy.empty()) helper.direct.clear();
    return helper;
}
