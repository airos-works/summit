#include "AppNetwork.h"
#include "core/Address.h"
#include "core/OwnConnections.h"
#include "core/RequestRoute.h"
#include <curl/curl.h>
#include <OS.h>
#if SUMMIT_MODERN_WEBKIT
#include <WebKit/WebKitContext.h>
#endif
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <thread>
#include <mutex>
#include <sstream>

namespace summit {
namespace {
std::mutex gMutex;
network::NetworkChoices gChoices;
network::ResolvedDNS gDNS;
std::string gPaused;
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
        && curl_easy_setopt(curl, CURLOPT_PROXYPASSWORD, "updates") == CURLE_OK
        && curl_easy_setopt(curl, CURLOPT_USERAGENT, network::kBackgroundUserAgent) == CURLE_OK
        && curl_easy_setopt(curl, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2)) == CURLE_OK;
}

void Apply(void* handle, const char* url)
{
    auto* curl = static_cast<CURL*>(handle);
    network::ProxySettings proxy;
    network::ResolvedDNS dns;
    bool paused = false;
    {
        std::lock_guard lock(gMutex);
        proxy = gChoices.proxy;
        dns = gDNS;
        paused = !gPaused.empty();
    }
    // Summit's own requests (#417, #418): one user agent for all of them,
    // the same in every copy (no build, system or purpose in it), and TLS
    // 1.2 at least.
    curl_easy_setopt(curl, CURLOPT_USERAGENT, network::kBackgroundUserAgent);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    auto chosen = network::ProxyFor(proxy, url ? url : "");
#if SUMMIT_MODERN_WEBKIT
    // A proxy auto-configuration script (the user's or an extension's) is
    // the engine's to run: its answer for this address, as the pages get it
    // (#473: these requests went around it, straight out). Until the engine
    // has the settings, nothing leaves (the caller tries again later).
    if (proxy.mode == "pac") {
        std::string answer;
        if (BWebKitContext::ProfileProxyForURL(url ? url : "", answer)) chosen = answer;
        else chosen = network::kNoRoute;
    }
#endif
    // The network lock (#419), as for the pages.
    if (paused) chosen = network::kNoRoute;
    if (chosen) {
        curl_easy_setopt(curl, CURLOPT_PROXY, chosen->c_str());
        // Not through the proxy is not at all: nothing goes around it.
        if (!chosen->empty()) curl_easy_setopt(curl, CURLOPT_NOPROXY, "");
        // HTTPS through an HTTP proxy is tunnelled.
        if (!chosen->empty() && chosen->rfind("http://", 0) == 0) curl_easy_setopt(curl, CURLOPT_HTTPPROXYTUNNEL, 1L);
    }
    // A proxy that resolves names gets them; otherwise secure DNS as the
    // pages have it (automatic mode without its fallback here: a failed
    // update check is tried again later).
    const bool proxyResolves = chosen && !chosen->empty() && chosen->rfind("socks5://", 0) != 0;
    if (!proxyResolves && dns.mode != "system" && !dns.url.empty()) {
        curl_easy_setopt(curl, CURLOPT_DOH_URL, dns.url.c_str());
        // The provider's own name from its known addresses.
        std::string host = dns.url.substr(8);
        host = host.substr(0, host.find_first_of("/:"));
        std::string addresses;
        for (const auto& address : dns.bootstrap) {
            if (!addresses.empty()) addresses += ',';
            addresses += address.find(':') != std::string::npos ? "[" + address + "]" : address;
        }
        if (!addresses.empty()) {
            // Owned by the handle's lifetime: kept in a thread-local list
            // freed when the next request of the thread is set up.
            thread_local std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> resolve(nullptr, curl_slist_free_all);
            resolve.reset(curl_slist_append(nullptr, (host + ":443:" + addresses).c_str()));
            curl_easy_setopt(curl, CURLOPT_RESOLVE, resolve.get());
        }
    }
}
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
std::optional<EnvironmentProxy> ProxyOfEnvironment()
{
    auto variable = [](std::initializer_list<const char*> names) {
        for (const char* name : names)
            if (const char* value = std::getenv(name); value && *value) return std::string(value);
        return std::string();
    };
    const auto address = variable({ "https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY" });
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
    if (proxy.mode != "system") return network::HelperNetworkFor(proxy, dns, hosts);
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
    network::SetCurlHook(Apply);
    static std::once_flag once;
    std::call_once(once, [] { sync::SetHelperNetworkSource(SyncNetwork); });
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
    {
        std::lock_guard lock(gMutex);
        if (gChoices.proxy.mode == "pac" || gChoices.proxy.Manual()) return;
    }
    const bigtime_t now = system_time();
    if (!force && now - gLastProbe.load() < 20000000) return;
    if (gProbing.exchange(true)) return;
    gLastProbe = now;
    std::thread([target] {
        std::string body;
        long status = 0;
        CURLcode result = CURLE_FAILED_INIT;
        if (CURL* curl = curl_easy_init()) {
            curl_easy_setopt(curl, CURLOPT_URL, kCaptivePortalProbeURL);
            network::ApplyToCurl(curl, kCaptivePortalProbeURL);
            // The portal's own name server answers, not secure DNS (which a
            // portal blocks until sign-in); redirects are the answer.
            curl_easy_setopt(curl, CURLOPT_DOH_URL, nullptr);
            curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
            curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http");
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
            curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, KeepBody);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
            result = curl_easy_perform(curl);
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
            curl_easy_cleanup(curl);
        }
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
