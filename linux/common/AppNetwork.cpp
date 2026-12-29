#include "AppNetwork.h"

#include "DesktopProxy.h"
#include "DesktopScript.h"
#include "core/Address.h"
#include "core/RequestRoute.h"

#include <initializer_list>

namespace summit::desktop {

static std::vector<std::string> Exceptions(const std::string& list)
{
    std::vector<std::string> entries;
    for (size_t start = 0; start <= list.size();) {
        const size_t end = list.find(',', start);
        auto entry = summit::Trim(list.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (!entry.empty())
            entries.push_back(std::move(entry));
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return entries;
}

ProxyChoice ProxyChoice::Of(const summit::network::ProxySettings& proxy, bool isPrivate)
{
    ProxyChoice choice;
    if (proxy.mode == "pac" && !proxy.pacURL.empty())
        return DesktopScript::shared().ownChoice(proxy.pacURL, isPrivate);
    if (proxy.mode != "none" && !(proxy.mode == "manual" && proxy.Manual()))
        return DesktopScript::shared().choice(isPrivate);
    if (proxy.mode == "none") {
        choice.mode = Mode::None;
        return choice;
    }
    choice.mode = Mode::Custom;
    choice.ignore = Exceptions(proxy.bypass);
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

ProxyChoice ProxyChoice::OnlyThrough(const summit::network::ProxySettings& proxy)
{
    const std::string scheme = proxy.tls ? "https://" : "http://";
    const std::string socks = proxy.socks.empty() ? "" : "socks5://" + proxy.socks;
    const std::string http = proxy.http.empty() ? "" : scheme + proxy.http;
    const std::string https = proxy.https.empty() ? "" : scheme + proxy.https;
    const auto first = [](std::initializer_list<const std::string*> some) {
        for (const auto* one : some)
            if (!one->empty())
                return *one;
        return std::string();
    };
    ProxyChoice choice;
    choice.mode = Mode::Custom;
    choice.fallback = first({ &socks, &https, &http });
    if (choice.fallback.empty())
        return Paused();
    choice.ignore = Exceptions(proxy.bypass);
    choice.schemes = { { "http", first({ &http, &socks, &https }) }, { "https", first({ &https, &socks, &http }) } };
    return choice;
}

ProxyChoice ProxyChoice::Of(const DesktopProxy& proxy)
{
    if (proxy.unusable)
        return Paused();
    ProxyChoice choice;
    choice.mode = Mode::Custom;
    choice.fallback = proxy.socks;
    choice.ignore = proxy.ignore;
    if (!proxy.http.empty())
        choice.schemes.emplace_back("http", proxy.http);
    if (!proxy.https.empty())
        choice.schemes.emplace_back("https", proxy.https);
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

std::string ProxySignInKey(const std::string& host, unsigned port)
{
    g_autofree char* lower = g_ascii_strdown(host.c_str(), -1);
    std::string name = lower;
    if (name.size() > 1 && name.front() == '[' && name.back() == ']')
        name = name.substr(1, name.size() - 2);
    return name + ":" + std::to_string(port);
}

bool ProxyPlace(const std::string& proxy, std::string& host, unsigned& port)
{
    g_autoptr(GUri) uri = proxy.empty() ? nullptr : g_uri_parse(proxy.c_str(), G_URI_FLAGS_NONE, nullptr);
    if (!uri || !g_uri_get_host(uri))
        return false;
    host = g_uri_get_host(uri);
    port = g_uri_get_port(uri) > 0 ? g_uri_get_port(uri) : 0;
    return true;
}

static constexpr const char* kSignIns = "summit-proxy-sign-ins";

void KeepProxySignIn(WebKitNetworkSession* session, const std::string& host, unsigned port, ProxySignIn signIn)
{
    auto* kept = static_cast<ProxySignIns*>(g_object_get_data(G_OBJECT(session), kSignIns));
    if (!kept) {
        kept = new ProxySignIns;
        g_object_set_data_full(G_OBJECT(session), kSignIns, kept, [](gpointer data) { delete static_cast<ProxySignIns*>(data); });
    }
    (*kept)[ProxySignInKey(host, port)] = std::move(signIn);
}

void ForgetProxySignIns(WebKitNetworkSession* session)
{
    if (session)
        g_object_set_data(G_OBJECT(session), kSignIns, nullptr);
}

const ProxySignIns& ProxySignInsOf(WebKitNetworkSession* session)
{
    static const ProxySignIns none;
    auto* kept = session ? static_cast<const ProxySignIns*>(g_object_get_data(G_OBJECT(session), kSignIns)) : nullptr;
    return kept ? *kept : none;
}

RequestRoute::RequestRoute(const ProxyChoice& choice, summit::network::ResolvedDNS dns, ProxySignIns signIns)
    : fDNS(std::move(dns))
    , fSignIns(std::move(signIns))
    , fIgnore(choice.ignore)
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

std::optional<std::string> RequestRoute::proxy(const std::string& url) const
{
    if (!fResolver)
        return std::nullopt;
    // The first answer only: "direct://" further down a list is for a proxy
    // that fails, and these requests fail with it.
    g_autoptr(GError) error = nullptr;
    g_auto(GStrv) proxies = g_proxy_resolver_lookup(fResolver.get(), url.c_str(), nullptr, &error);
    return summit::network::CurlProxy(proxies && proxies[0] ? proxies[0] : "");
}

namespace {
struct ProxyAttempt {
    std::function<void(RequestRoute::ProxyReach)> done;
    std::shared_ptr<GCancellable> stop { g_cancellable_new(), g_object_unref };
    unsigned open = 0;
    guint timer = 0;

    ~ProxyAttempt() { end(); }
    void end()
    {
        if (timer)
            g_source_remove(std::exchange(timer, 0));
        g_cancellable_cancel(stop.get());
    }
    void tell(RequestRoute::ProxyReach reach)
    {
        end();
        if (auto tell = std::exchange(done, nullptr))
            tell(reach);
    }
    void connect(char** proxies, const std::shared_ptr<ProxyAttempt>& self);
};

void ProxyAttempt::connect(char** proxies, const std::shared_ptr<ProxyAttempt>& self)
{
    std::set<std::pair<std::string, unsigned>> places;
    for (char** proxy = proxies; proxy && *proxy; ++proxy) {
        const std::string address = *proxy;
        std::string host;
        unsigned port = 0;
        // "direct://" in the list: the site itself was tried too.
        if (address.starts_with("direct:") || !ProxyPlace(address, host, port))
            return tell(RequestRoute::ProxyReach::None);
        if (!port)
            port = address.starts_with("https:") ? 443 : address.starts_with("http:") ? 80 : 1080;
        places.emplace(host, port);
    }
    if (places.empty())
        return tell(RequestRoute::ProxyReach::None);
    open = places.size();
    g_autoptr(GSocketClient) client = g_socket_client_new();
    g_socket_client_set_enable_proxy(client, FALSE);
    for (const auto& [host, port] : places) {
        g_autoptr(GSocketConnectable) place = g_network_address_new(host.c_str(), port);
        g_socket_client_connect_async(client, place, stop.get(), [](GObject* client, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::weak_ptr<ProxyAttempt>> weak(static_cast<std::weak_ptr<ProxyAttempt>*>(data));
            g_autoptr(GSocketConnection) connection = g_socket_client_connect_finish(G_SOCKET_CLIENT(client), result, nullptr);
            auto attempt = weak->lock();
            if (!attempt || !attempt->done)
                return;
            if (connection)
                attempt->tell(RequestRoute::ProxyReach::Answers);
            else if (!--attempt->open)
                attempt->tell(RequestRoute::ProxyReach::Down);
        }, new std::weak_ptr<ProxyAttempt>(self));
    }
}
}

std::shared_ptr<void> RequestRoute::askProxy(const std::string& url, std::function<void(ProxyReach)> done) const
{
    auto attempt = std::make_shared<ProxyAttempt>();
    attempt->done = std::move(done);
    // Not known which proxy it is by then: nothing to say against it.
    attempt->timer = g_timeout_add(2000, [](gpointer data) -> gboolean {
        auto* attempt = static_cast<ProxyAttempt*>(data);
        attempt->timer = 0;
        attempt->tell(attempt->open ? ProxyReach::Down : ProxyReach::None);
        return G_SOURCE_REMOVE;
    }, attempt.get());
    auto* resolver = fResolver ? fResolver.get() : g_proxy_resolver_get_default();
    g_proxy_resolver_lookup_async(resolver, url.c_str(), attempt->stop.get(), [](GObject* resolver, GAsyncResult* result, gpointer data) {
        std::unique_ptr<std::weak_ptr<ProxyAttempt>> weak(static_cast<std::weak_ptr<ProxyAttempt>*>(data));
        g_auto(GStrv) proxies = g_proxy_resolver_lookup_finish(G_PROXY_RESOLVER(resolver), result, nullptr);
        if (auto attempt = weak->lock(); attempt && attempt->done)
            attempt->connect(proxies, attempt);
    }, new std::weak_ptr<ProxyAttempt>(attempt));
    return attempt;
}

const ProxySignIn* RequestRoute::signIn(const std::string& proxy) const
{
    if (fSignIns.empty() || proxy.empty())
        return nullptr;
    std::string host;
    unsigned port = 0;
    if (!ProxyPlace(proxy, host, port))
        return nullptr;
    const auto found = fSignIns.find(ProxySignInKey(host, port));
    return found == fSignIns.end() ? nullptr : &found->second;
}

summit::network::RequestWay RequestRoute::way() const
{
    return [route = *this, addresses = std::shared_ptr<curl_slist>()](CURL* curl, const std::string& url, bool& proxied) mutable {
        return route.apply(curl, url, proxied, addresses);
    };
}

summit::sync::HelperNetwork RequestRoute::helperNetwork(const std::vector<std::string>& hosts) const
{
    summit::sync::HelperNetwork refused;
    refused.refuse = "Sync can’t follow the proxy setting. Choose another proxy to sync.";
    // Also for a host that no exception names: a storage can answer with more
    // hosts than it is known to have.
    const auto general = proxy("https://www.example.com/");
    if (!general)
        return refused;
    std::string chosen;
    std::vector<std::string> direct = fIgnore;
    for (const auto& host : hosts) {
        const auto used = proxy("https://" + (host.find(':') != std::string::npos ? "[" + host + "]" : host) + "/");
        if (!used || (!used->empty() && !chosen.empty() && *used != chosen))
            return refused;
        if (used->empty())
            direct.push_back(host);
        else
            chosen = *used;
    }
    if (chosen.empty())
        chosen = *general;
    // In the words of Preferences' setting, which the shared rules read.
    summit::network::ProxySettings settings;
    settings.mode = "none";
    settings.bypass.clear();
    std::string userinfo;
    if (!chosen.empty()) {
        settings.mode = "manual";
        const auto slashes = chosen.find("://");
        const std::string scheme = chosen.substr(0, slashes);
        std::string server = chosen.substr(slashes + 3);
        if (const auto at = server.rfind('@'); at != std::string::npos) {
            userinfo = server.substr(0, at);
            server.erase(0, at + 1);
        }
        if (scheme == "http" || scheme == "https") {
            settings.https = server;
            settings.tls = scheme == "https";
        } else {
            settings.socks = server;
            settings.socksResolves = scheme == "socks5h";
        }
        for (const auto& entry : direct)
            settings.bypass += (settings.bypass.empty() ? "" : ",") + entry;
    }
    auto network = summit::network::HelperNetworkFor(settings, fDNS, hosts);
    if (const auto* known = signIn(chosen)) {
        network.proxyUser = known->user;
        network.proxyPassword = known->password;
    } else if (!userinfo.empty()) {
        const auto colon = userinfo.find(':');
        const auto text = [](const std::string& part) {
            g_autofree char* plain = g_uri_unescape_string(part.c_str(), nullptr);
            return std::string(plain ? plain : part.c_str());
        };
        network.proxyUser = text(userinfo.substr(0, colon));
        if (colon != std::string::npos)
            network.proxyPassword = text(userinfo.substr(colon + 1));
    }
    return network;
}

bool RequestRoute::apply(CURL* curl, const std::string& url, bool& proxied, std::shared_ptr<curl_slist>& addresses) const
{
    const auto chosen = proxy(url);
    // Set in every case, so that libcurl takes none from the environment.
    if (!chosen || curl_easy_setopt(curl, CURLOPT_PROXY, chosen->c_str()) != CURLE_OK || curl_easy_setopt(curl, CURLOPT_NOPROXY, "") != CURLE_OK)
        return false;
    proxied = !chosen->empty();
    if (const auto* known = signIn(*chosen)) {
        std::string host;
        unsigned port = 0;
        ProxyPlace(*chosen, host, port);
        summit::network::UseProxySignIn(curl, ProxySignInKey(host, port), known->user, known->password);
    }
    if (proxied || fDNS.mode == "system" || fDNS.url.empty())
        return true;
    // Secure DNS as the pages have it, but without automatic mode's fallback
    // to the system's resolver.
    if (curl_easy_setopt(curl, CURLOPT_DOH_URL, fDNS.url.c_str()) != CURLE_OK)
        return false;
    if (const auto entry = summit::network::CurlResolveEntry(fDNS); !entry.empty()) {
        // The provider's own name from its known addresses.
        addresses.reset(curl_slist_append(nullptr, entry.c_str()), curl_slist_free_all);
        curl_easy_setopt(curl, CURLOPT_RESOLVE, addresses.get());
    }
    return true;
}

} // namespace summit::desktop
