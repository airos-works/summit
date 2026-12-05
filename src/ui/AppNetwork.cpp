#include "AppNetwork.h"
#include <curl/curl.h>
#include <fstream>
#include <mutex>
#include <sstream>

namespace summit {
namespace {
std::mutex gMutex;
network::NetworkChoices gChoices;
network::ResolvedDNS gDNS;

void Apply(void* handle, const char* url)
{
    auto* curl = static_cast<CURL*>(handle);
    network::ProxySettings proxy;
    network::ResolvedDNS dns;
    {
        std::lock_guard lock(gMutex);
        proxy = gChoices.proxy;
        dns = gDNS;
    }
    // Summit's own requests (#417, #418): one user agent for all of them,
    // the same in every copy (no build, system or purpose in it), and TLS
    // 1.2 at least.
    curl_easy_setopt(curl, CURLOPT_USERAGENT, network::kBackgroundUserAgent);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    const auto chosen = network::ProxyFor(proxy, url ? url : "");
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

void SetAppNetwork(const network::NetworkChoices& choices, const std::vector<std::string>& systemNameServers)
{
    {
        std::lock_guard lock(gMutex);
        gChoices = choices;
        gDNS = network::ResolveSecureDNS(choices.dns, systemNameServers);
    }
    network::SetCurlHook(Apply);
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
}
