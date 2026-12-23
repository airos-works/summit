#include "AppNetwork.h"

#include "core/Address.h"

#include <curl/curl.h>

namespace summit::desktop {

ProxyChoice ProxyChoice::Of(const summit::network::ProxySettings& proxy)
{
    ProxyChoice choice;
    if (proxy.mode != "none" && !(proxy.mode == "manual" && proxy.Manual()))
        return choice;
    if (proxy.mode == "none") {
        choice.mode = Mode::None;
        return choice;
    }
    choice.mode = Mode::Custom;
    const std::string& list = proxy.bypass;
    for (size_t start = 0; start <= list.size();) {
        const size_t end = list.find(',', start);
        auto entry = summit::Trim(list.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (!entry.empty())
            choice.ignore.push_back(std::move(entry));
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    // A SOCKS proxy carries what the HTTP proxies do not (GIO's socks5://
    // sends host names to it, as Chrome's SOCKS5 does).
    if (!proxy.socks.empty())
        choice.fallback = "socks5://" + proxy.socks;
    const std::string scheme = proxy.tls ? "https://" : "http://";
    if (!proxy.http.empty())
        choice.schemes.emplace_back("http", scheme + proxy.http);
    if (!proxy.https.empty())
        choice.schemes.emplace_back("https", scheme + proxy.https);
    return choice;
}

ProxyChoice ProxyChoice::Paused()
{
    ProxyChoice choice;
    choice.mode = Mode::Custom;
    choice.fallback = "http://127.0.0.1:9";
    return choice;
}

void GiveProxy(WebKitNetworkSession* session, const ProxyChoice& choice)
{
    static constexpr const char* kGiven = "summit-proxy";
    if (auto* given = static_cast<ProxyChoice*>(g_object_get_data(G_OBJECT(session), kGiven)); given && *given == choice)
        return;
    g_object_set_data_full(G_OBJECT(session), kGiven, new ProxyChoice(choice), [](gpointer data) { delete static_cast<ProxyChoice*>(data); });
    if (choice.mode != ProxyChoice::Mode::Custom) {
        webkit_network_session_set_proxy_settings(session,
            choice.mode == ProxyChoice::Mode::None ? WEBKIT_NETWORK_PROXY_MODE_NO_PROXY : WEBKIT_NETWORK_PROXY_MODE_DEFAULT, nullptr);
        return;
    }
    std::vector<const char*> ignore;
    for (const auto& entry : choice.ignore)
        ignore.push_back(entry.c_str());
    ignore.push_back(nullptr);
    auto* settings = webkit_network_proxy_settings_new(choice.fallback.empty() ? nullptr : choice.fallback.c_str(), ignore.data());
    for (const auto& [scheme, address] : choice.schemes)
        webkit_network_proxy_settings_add_proxy_for_scheme(settings, scheme.c_str(), address.c_str());
    webkit_network_session_set_proxy_settings(session, WEBKIT_NETWORK_PROXY_MODE_CUSTOM, settings);
    webkit_network_proxy_settings_free(settings);
}

RequestRoute::RequestRoute(const ProxyChoice& choice, summit::network::ResolvedDNS dns)
    : fDNS(std::move(dns))
{
    // As WebKit's SoupNetworkSession::setProxySettings makes them.
    if (choice.mode == ProxyChoice::Mode::System) {
        fResolver.reset(G_PROXY_RESOLVER(g_object_ref(g_proxy_resolver_get_default())), g_object_unref);
        return;
    }
    std::vector<char*> ignore;
    for (const auto& entry : choice.ignore)
        ignore.push_back(const_cast<char*>(entry.c_str()));
    ignore.push_back(nullptr);
    fResolver.reset(g_simple_proxy_resolver_new(choice.fallback.empty() ? nullptr : choice.fallback.c_str(), ignore.data()), g_object_unref);
    for (const auto& [scheme, address] : choice.schemes)
        g_simple_proxy_resolver_set_uri_proxy(G_SIMPLE_PROXY_RESOLVER(fResolver.get()), scheme.c_str(), address.c_str());
}

bool RequestRoute::apply(void* curl, const std::string& url)
{
    fThroughProxy = false;
    if (!fResolver)
        return false;
    // The first answer only: "direct://" further down a list is for a proxy
    // that fails, and these requests fail with it.
    g_autoptr(GError) error = nullptr;
    g_auto(GStrv) proxies = g_proxy_resolver_lookup(fResolver.get(), url.c_str(), nullptr, &error);
    const auto proxy = summit::network::CurlProxy(proxies && proxies[0] ? proxies[0] : "");
    if (!proxy)
        return false;
    // Set in every case, so that libcurl takes none from the environment.
    if (curl_easy_setopt(curl, CURLOPT_PROXY, proxy->c_str()) != CURLE_OK || curl_easy_setopt(curl, CURLOPT_NOPROXY, "") != CURLE_OK)
        return false;
    fThroughProxy = !proxy->empty();
    curl_easy_setopt(curl, CURLOPT_DOH_URL, nullptr);
    curl_easy_setopt(curl, CURLOPT_RESOLVE, nullptr);
    fAddresses.reset();
    if (fThroughProxy || fDNS.mode == "system" || fDNS.url.empty())
        return true;
    // Secure DNS as the pages have it, but without automatic mode's fallback
    // to the system's resolver.
    if (curl_easy_setopt(curl, CURLOPT_DOH_URL, fDNS.url.c_str()) != CURLE_OK)
        return false;
    if (const auto entry = summit::network::CurlResolveEntry(fDNS); !entry.empty()) {
        // The provider's own name from its known addresses.
        fAddresses.reset(curl_slist_append(nullptr, entry.c_str()), curl_slist_free_all);
        curl_easy_setopt(curl, CURLOPT_RESOLVE, fAddresses.get());
    }
    return true;
}

} // namespace summit::desktop
