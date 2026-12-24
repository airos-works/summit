#include "AppNetwork.h"
#include "core/Address.h"
#include "PasswordStore.h"
#include "core/OwnConnections.h"
#include "core/OwnRequest.h"
#include "core/RequestRoute.h"
#include <curl/curl.h>
#include <NetworkAddress.h>
#include <NetworkDevice.h>
#include <NetworkInterface.h>
#include <NetworkRoster.h>
#include <OS.h>
#include <net/if.h>
#include <net/if_media.h>
#include <algorithm>
#include <map>
#if SUMMIT_MODERN_WEBKIT
#include <WebKit/WebKitContext.h>
#endif
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <thread>
#include <mutex>
#include <set>
#include <sstream>

namespace summit {
namespace {
std::mutex gMutex;
network::NetworkChoices gChoices;
network::ResolvedDNS gDNS;
std::string gPaused;
std::map<const void*, network::ProxySettings> gSessionProxies;
std::condition_variable gUpdateReady;
uint16_t gUpdatePort = 0;
std::chrono::steady_clock::time_point gBootstrapDeadline;

bool ApplyTorToUpdate(void* handle)
{
    // Only download workers wait here. Share one bootstrap deadline
    // between all subscriptions and wake them on failure or shutdown.
    std::unique_lock lock(gMutex);
    while (!gUpdatePort && std::chrono::steady_clock::now() < gBootstrapDeadline) {
        const auto deadline = gBootstrapDeadline;
        gUpdateReady.wait_until(lock, deadline);
    }
    if (!gUpdatePort) return false;
    auto proxy = "socks5h://127.0.0.1:" + std::to_string(gUpdatePort);
    lock.unlock();
    auto* curl = static_cast<CURL*>(handle);
    // IsolateSOCKSAuth gives this traffic its own circuit, separate from
    // any Tor tab. Tor resolves the names, including redirect targets.
    return curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str()) == CURLE_OK
        && curl_easy_setopt(curl, CURLOPT_NOPROXY, "") == CURLE_OK
        && curl_easy_setopt(curl, CURLOPT_PROXYUSERNAME, "summit-updates") == CURLE_OK
        && curl_easy_setopt(curl, CURLOPT_PROXYPASSWORD, "updates") == CURLE_OK;
}

// The names and passwords of proxies, by "host:port": what was typed for a
// page, else the key store's (saved for "proxy://host:port"), which is asked
// once for each. None for one that the proxy refused.
struct ProxyAccount {
    std::string user, password;
};
std::condition_variable gAccountFound;
std::map<std::string, std::optional<ProxyAccount>> gAccounts;
std::set<std::string> gAsked;

// Waits for the key store, though not long: it may ask the person first.
std::optional<ProxyAccount> AccountOf(const std::string& proxy)
{
    const auto server = network::ProxyServer(proxy);
    if (server.empty()) return std::nullopt;
    std::unique_lock lock(gMutex);
    if (!gAccounts.contains(server) && gAsked.insert(server).second) {
        std::thread([server] {
            std::optional<ProxyAccount> found;
            for (const auto& account : PasswordStore::Accounts("proxy://" + server))
                if (!account.locked && !account.password.empty()) found = { account.username, account.password };
            {
                std::lock_guard lock(gMutex);
                // Not in place of what was typed meanwhile.
                gAccounts.try_emplace(server, std::move(found));
            }
            gAccountFound.notify_all();
        }).detach();
    }
    gAccountFound.wait_for(lock, std::chrono::seconds(2), [&] { return gAccounts.contains(server); });
    const auto found = gAccounts.find(server);
    return found == gAccounts.end() ? std::nullopt : found->second;
}

// Whether the environment gives a proxy for it, which libcurl then takes.
bool EnvironmentHasProxy(const std::string& url);

// How Summit's own requests leave (core/OwnRequest.h).
bool Way(CURL* curl, const std::string& url, bool& proxied)
{
    network::ProxySettings proxy;
    network::ResolvedDNS dns;
    {
        std::lock_guard lock(gMutex);
        // The network lock (#419), as for the pages.
        if (!gPaused.empty()) return false;
        proxy = gChoices.proxy;
        dns = gDNS;
    }
    auto chosen = network::ProxyFor(proxy, url);
#if SUMMIT_MODERN_WEBKIT
    // A proxy auto-configuration script (the user's or an extension's) is
    // the engine's to run: its answer for this address, as the pages get it
    // (#473: these requests went around it, straight out). Until the engine
    // has the settings, nothing leaves (the caller tries again later).
    if (proxy.mode == "pac") {
        std::string answer;
        if (!BWebKitContext::ProfileProxyForURL(url.c_str(), answer)) return false;
        chosen = answer;
    }
#endif
    if (chosen == network::kNoRoute) return false;
    // Set in every case: the address before can have had another one. Not
    // through the proxy is not at all: nothing goes around it.
    const bool through = chosen && !chosen->empty();
    if (curl_easy_setopt(curl, CURLOPT_PROXY, chosen ? chosen->c_str() : nullptr) != CURLE_OK
        || curl_easy_setopt(curl, CURLOPT_NOPROXY, through ? "" : nullptr) != CURLE_OK)
        return false;
    proxied = through || (!chosen && EnvironmentHasProxy(url));
    if (through)
        if (const auto account = AccountOf(*chosen)) {
            curl_easy_setopt(curl, CURLOPT_PROXYUSERNAME, account->user.c_str());
            curl_easy_setopt(curl, CURLOPT_PROXYPASSWORD, account->password.c_str());
            curl_easy_setopt(curl, CURLOPT_PROXYAUTH, static_cast<long>(CURLAUTH_ANY));
        }
    // A proxy that resolves names gets them; otherwise secure DNS as the
    // pages have it (automatic mode without its fallback here: a failed
    // update check is tried again later).
    if ((through && !chosen->starts_with("socks5://")) || dns.mode == "system" || dns.url.empty()) return true;
    if (curl_easy_setopt(curl, CURLOPT_DOH_URL, dns.url.c_str()) != CURLE_OK) return false;
    if (const auto entry = network::CurlResolveEntry(dns); !entry.empty()) {
        // The provider's own name from its known addresses. Kept until the
        // thread's next one: a request sets it anew before each address.
        thread_local std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> resolve(nullptr, curl_slist_free_all);
        resolve.reset(curl_slist_append(nullptr, entry.c_str()));
        curl_easy_setopt(curl, CURLOPT_RESOLVE, resolve.get());
    }
    return true;
}
}

void SetProxyAccount(const std::string& server, const std::string& user, const std::string& password)
{
    {
        std::lock_guard lock(gMutex);
        gAccounts[network::ProxyServer("http://" + server)] = ProxyAccount { user, password };
    }
    gAccountFound.notify_all();
}

void ForgetProxyAccount(const std::string& server)
{
    std::lock_guard lock(gMutex);
    gAccounts[network::ProxyServer("http://" + server)].reset();
}

void SetAppUpdateTor(bool enabled, uint16_t port, bool connecting)
{
    {
        std::lock_guard lock(gMutex);
        gUpdatePort = enabled ? port : 0;
        if (!enabled || !connecting) gBootstrapDeadline = {};
        else if (gBootstrapDeadline == std::chrono::steady_clock::time_point())
            gBootstrapDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        network::SetUpdateCurlHook(enabled ? ApplyTorToUpdate : nullptr);
    }
    gUpdateReady.notify_all();
}

namespace {
// The proxy that libcurl takes from the environment for https, which the
// pages follow with "system". The helper knows neither all_proxy nor an
// address without a scheme.
struct EnvironmentProxy {
    network::ProxySettings settings;
    std::string user, password;
};
std::optional<EnvironmentProxy> ProxyOfEnvironment(bool secure = true)
{
    auto variable = [](std::initializer_list<const char*> names) {
        for (const char* name : names)
            if (const char* value = std::getenv(name); value && *value) return std::string(value);
        return std::string();
    };
    const auto address = secure ? variable({ "https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY" })
        : variable({ "http_proxy", "all_proxy", "ALL_PROXY" });
    EnvironmentProxy proxy;
    proxy.settings.bypass = variable({ "no_proxy", "NO_PROXY" });
    if (address.empty() || Trim(proxy.settings.bypass) == "*") return EnvironmentProxy {};
    std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> url(curl_url(), curl_url_cleanup);
    const auto full = address.find("://") == address.npos ? "http://" + address : address;
    if (!url || curl_url_set(url.get(), CURLUPART_URL, full.c_str(), CURLU_NON_SUPPORT_SCHEME) != CURLUE_OK) return std::nullopt;
    auto part = [&](CURLUPart which, unsigned flags) {
        char* text = nullptr;
        std::string result;
        if (curl_url_get(url.get(), which, &text, flags) == CURLUE_OK && text) result = text;
        curl_free(text);
        return result;
    };
    const auto scheme = part(CURLUPART_SCHEME, 0), host = part(CURLUPART_HOST, 0);
    auto port = part(CURLUPART_PORT, 0);
    // libcurl's own default.
    if (port.empty()) port = scheme == "https" ? "443" : "1080";
    if (host.empty()) return std::nullopt;
    proxy.settings.mode = "manual";
    proxy.user = part(CURLUPART_USER, CURLU_URLDECODE);
    proxy.password = part(CURLUPART_PASSWORD, CURLU_URLDECODE);
    const auto server = host + ":" + port;
    if (scheme == "http" || scheme == "https") {
        proxy.settings.https = server;
        proxy.settings.tls = scheme == "https";
    } else if (scheme == "socks5" || scheme == "socks5h") proxy.settings.socks = server;
    else return std::nullopt;
    return proxy;
}

bool EnvironmentHasProxy(const std::string& url)
{
    auto environment = ProxyOfEnvironment(url.starts_with("https:"));
    // Not one that Summit can read is one all the same.
    if (!environment) return true;
    if (environment->settings.http.empty()) environment->settings.http = environment->settings.https;
    const auto proxy = network::ProxyFor(environment->settings, url);
    return proxy && !proxy->empty();
}

// On the sync's thread.
std::optional<sync::HelperNetwork> SyncNetwork(const std::vector<std::string>& hosts)
{
    network::ProxySettings proxy;
    network::ResolvedDNS dns;
    sync::HelperNetwork refused;
    {
        std::lock_guard lock(gMutex);
        proxy = gChoices.proxy;
        dns = gDNS;
        refused.refuse = gPaused;
    }
    if (!refused.refuse.empty()) return refused;
    if (proxy.mode != "system") {
        auto result = network::HelperNetworkFor(proxy, dns, hosts);
        if (const auto account = AccountOf(result.proxy)) {
            result.proxyUser = account->user;
            result.proxyPassword = account->password;
        }
        return result;
    }
    const auto environment = ProxyOfEnvironment();
    if (!environment) {
        refused.refuse = "Sync can’t use the proxy of the system’s environment. Choose a proxy in Preferences › Network to sync.";
        return refused;
    }
    auto result = network::HelperNetworkFor(environment->settings, dns, hosts);
    if (!result.proxy.empty()) {
        result.proxyUser = environment->user;
        result.proxyPassword = environment->password;
    }
    return result;
}
}

void SetAppNetwork(const network::NetworkChoices& choices, const std::vector<std::string>& systemNameServers, const std::string& paused)
{
    {
        std::lock_guard lock(gMutex);
        gChoices = choices;
        gDNS = network::ResolveSecureDNS(choices.dns, systemNameServers);
        gPaused = paused;
    }
    static std::once_flag once;
    std::call_once(once, [] {
        network::SetOwnRequestWay(Way);
        network::SetProxyRefused([] {
            // Not sent again until they are typed: a proxy can lock an account.
            std::fprintf(stderr, "Summit: a proxy refused its name and password for a request of Summit's own\n");
            std::lock_guard lock(gMutex);
            for (auto& [server, account] : gAccounts) account.reset();
        });
        sync::SetHelperNetworkSource(SyncNetwork);
    });
}

bool AppNetworkHasProxy()
{
    std::lock_guard lock(gMutex);
    return gChoices.proxy.mode == "pac" || gChoices.proxy.Manual();
}

void SetSessionProxy(const void* context, const network::ProxySettings& proxy)
{
    std::lock_guard lock(gMutex);
    gSessionProxies[context] = proxy;
}

std::string SessionProxyFor(const void* context, const std::string& url)
{
    network::ProxySettings proxy;
    bool profile = false;
    {
        std::lock_guard lock(gMutex);
        const auto found = gSessionProxies.find(context);
        if (found == gSessionProxies.end()) return {};
        proxy = found->second;
        profile = proxy == gChoices.proxy;
    }
#if SUMMIT_MODERN_WEBKIT
    // The engine runs the profile's script, not one that another session has.
    if (std::string answer; proxy.mode == "pac" && profile && BWebKitContext::ProfileProxyForURL(url.c_str(), answer))
        return answer == network::kNoRoute ? std::string() : answer;
#endif
    return network::ProxyFor(proxy, url).value_or("");
}

std::vector<std::string> SystemNameServers()
{
    for (const char* path : { "/boot/system/settings/network/resolv.conf", "/etc/resolv.conf" }) {
        std::ifstream file(path);
        if (!file) continue;
        std::stringstream text;
        text << file.rdbuf();
        return network::NameServers(text.str());
    }
    return {};
}

namespace {
std::mutex gScriptMutex;
std::map<const void*, SessionProxyScript> gScripts;
}

void SetSessionProxyScript(const void* session, std::optional<SessionProxyScript> script)
{
    std::lock_guard lock(gScriptMutex);
    if (script) gScripts[session] = std::move(*script);
    else gScripts.erase(session);
}

std::optional<SessionProxyScript> ProxyScriptOfSession(const void* session)
{
    std::lock_guard lock(gScriptMutex);
    const auto found = gScripts.find(session);
    return found == gScripts.end() ? std::nullopt : std::optional(found->second);
}

std::string NetworkIdentity()
{
    std::vector<std::string> parts = SystemNameServers();
    BNetworkRoster& roster = BNetworkRoster::Default();
    BNetworkInterface interface;
    uint32 cookie = 0;
    while (roster.GetNextInterface(&cookie, interface) == B_OK) {
        const uint32 flags = interface.Flags();
        if ((flags & IFF_LOOPBACK) || !(flags & IFF_UP) || !(flags & IFF_LINK)) continue;
        for (int32 i = 0; i < interface.CountAddresses(); ++i) {
            BNetworkInterfaceAddress address;
            if (interface.GetAddressAt(i, address) != B_OK) continue;
            // IPv6 addresses for privacy change in the same network.
            const BNetworkAddress& where = address.Address();
            if (where.Family() != AF_INET || where.IsEmpty() || where.IsWildcard() || where.IsLinkLocal()) continue;
            parts.push_back(std::string(interface.Name()) + "=" + where.ToString(false).String());
        }
        // Two wireless networks often give the same addresses.
        if (BNetworkDevice device(interface.Name()); device.IsWireless()) {
            uint32 next = 0;
            wireless_network network;
            if (device.GetNextAssociatedNetwork(next, network) == B_OK) parts.push_back(network.name);
        }
    }
    std::sort(parts.begin(), parts.end());
    std::string identity;
    for (const auto& part : parts) identity += part + "\n";
    return identity;
}

namespace {
std::atomic<bool> gProbing { false };
std::atomic<bigtime_t> gLastProbe { 0 };
// A portal was reported and the probe has not been answered normally since.
std::atomic<bool> gPortalReported { false };
std::atomic<bigtime_t> gReportedAt { 0 };

size_t KeepBody(char* data, size_t size, size_t count, void* body)
{
    auto& text = *static_cast<std::string*>(body);
    if (text.size() < 4096) text.append(data, std::min(size * count, 4096 - text.size()));
    return size * count;
}
}

void CheckForCaptivePortal(BMessenger target, bool force)
{
    if (const char* off = std::getenv("SUMMIT_CAPTIVE_PORTAL"); off && !std::strcmp(off, "0")) return;
    // Summit's own connections (#625).
    if (!OwnConnectionAllowed("captive-portal")) return;
    if (AppNetworkHasProxy()) return;
    const bigtime_t now = system_time();
    if (!force && now - gLastProbe.load() < 20000000) return;
    if (gProbing.exchange(true)) return;
    gLastProbe = now;
    std::thread([target] {
        std::string body;
        // The portal's own name server answers, not secure DNS (which a
        // portal blocks until sign-in); redirects are the answer.
        network::OwnRequest request(kCaptivePortalProbeURL, [](CURL* curl, const std::string& url, bool& proxied) {
            return Way(curl, url, proxied) && curl_easy_setopt(curl, CURLOPT_DOH_URL, nullptr) == CURLE_OK;
        });
        request.Protocols("http,https", "https", 0);
        request.Body(KeepBody, &body);
        request.TimeLimit(std::chrono::seconds(15));
        curl_easy_setopt(request.Handle(), CURLOPT_CONNECTTIMEOUT, 10L);
        const CURLcode result = request.Perform();
        const long status = request.Status();
        // No answer at all says nothing: offline, or the site is down.
        if (result == CURLE_OK) {
            if (status == 200 && body.find("<TITLE>Success</TITLE>") != std::string::npos) gPortalReported = false;
            else if (!gPortalReported.exchange(true) || system_time() - gReportedAt.load() > 300000000) {
                // Again after five minutes, should its tab have been closed.
                gReportedAt = system_time();
                BMessage found(kCaptivePortalFound);
                target.SendMessage(&found);
            }
        }
        gProbing = false;
    }).detach();
}
}
