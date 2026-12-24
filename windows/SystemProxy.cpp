#include "SystemProxy.h"

#include <windows.h>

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
    DWORD on = 0, size = sizeof(on);
    if (RegGetValueW(HKEY_CURRENT_USER, settings, L"ProxyEnable", RRF_RT_REG_DWORD, nullptr, &on, &size)) on = 0;
    if (on)
        if (auto proxy = network::ProxyFromWindows(InternetSetting(L"ProxyServer"), InternetSetting(L"ProxyOverride")); proxy.Manual()) return forBoth(std::move(proxy));
    if (auto script = InternetSetting(L"AutoConfigURL"); !script.empty() && script != chosen.withoutScript) {
        chosen.mode = "pac";
        chosen.pacURL = std::move(script);
    }
    return chosen;
}
