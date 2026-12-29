#pragma once
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include "core/SyncTransport.h"

#include <wpe/webkit.h>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace summit::desktop {

struct DesktopProxy;

// The proxy of a session, from Preferences' setting or an extension's: what
// the engine is given for the pages and what Summit's own requests follow, in
// one place so that the two do not differ.
struct ProxyChoice {
    enum class Mode { System, None, Custom } mode = Mode::System;
    std::string fallback; // for what the schemes below do not have, or empty
    std::vector<std::string> ignore;
    std::vector<std::pair<std::string, std::string>> schemes; // "https", its proxy's address

    // isPrivate: for private windows, which choose for themselves when the
    // desktop's proxy script cannot be loaded.
    static ProxyChoice Of(const summit::network::ProxySettings&, bool isPrivate = false);
    static ProxyChoice Of(const DesktopProxy&);
    // The private windows' own (#952): every address has a proxy, but for the
    // person's exceptions. Without a usable one nothing goes out.
    static ProxyChoice OnlyThrough(const summit::network::ProxySettings&);
    // The network lock's pause (#419): a proxy that nobody listens on.
    static ProxyChoice Paused();
    bool operator==(const ProxyChoice&) const = default;
};
// Gives it to the engine. The same one again changes nothing: a new one ends
// the session's running requests.
void GiveProxy(WebKitNetworkSession*, const ProxyChoice&);

// The names and passwords for proxies, by "host:port".
struct ProxySignIn {
    std::string user, password;
};
using ProxySignIns = std::map<std::string, ProxySignIn>;
std::string ProxySignInKey(const std::string& host, unsigned port);
// The host and port of a proxy's address. False for none.
bool ProxyPlace(const std::string& proxy, std::string& host, unsigned& port);
// Which proxies the keyring was asked for already. Any thread.
class AskedProxies {
public:
    bool first(const std::string& key)
    {
        std::lock_guard lock(fLock);
        return fAsked.insert(key).second;
    }

private:
    std::mutex fLock;
    std::set<std::string> fAsked;
};
// Those typed in the sign-in dialogs of a session's pages, for as long as the
// session is there: its other requests go through the same proxy.
void KeepProxySignIn(WebKitNetworkSession*, const std::string& host, unsigned port, ProxySignIn);
const ProxySignIns& ProxySignInsOf(WebKitNetworkSession*);
void ForgetProxySignIns(WebKitNetworkSession*);

// How one of Summit's own requests leaves: the proxy and the secure DNS of
// the pages of a session. Made on the main thread, used on any.
class RequestRoute {
public:
    RequestRoute() = default;
    RequestRoute(const ProxyChoice&, summit::network::ResolvedDNS, ProxySignIns = { });

    // The proxy for the address as libcurl takes it, "" for none; nothing
    // when there is no way to send it.
    std::optional<std::string> proxy(const std::string& url) const;
    void keep(const std::string& proxy, ProxySignIn signIn) { fSignIns[proxy] = std::move(signIn); }
    // Its name and password, if there are any.
    const ProxySignIn* signIn(const std::string& proxy) const;
    // For an OwnRequest: gives it the proxy and the name lookup.
    summit::network::RequestWay way() const;
    // Whether the address's proxies can be reached: None when it (also) goes
    // without one, or that is not known. Connects to all of them at once,
    // sends nothing, and answers after 2 seconds at the latest. GIO cannot
    // say it: it reports a proxy that is down and a site that a working SOCKS
    // proxy could not reach with the same errors. Main thread; letting go of
    // the result stops it.
    enum class ProxyReach { None, Down, Answers };
    std::shared_ptr<void> askProxy(const std::string& url, std::function<void(ProxyReach)> done) const;
    // For the sync helper and a storage's hosts, which are all https.
    summit::sync::HelperNetwork helperNetwork(const std::vector<std::string>& hosts) const;

private:
    bool apply(CURL*, const std::string& url, bool& proxied, std::shared_ptr<curl_slist>& addresses) const;

    std::shared_ptr<GProxyResolver> fResolver;
    summit::network::ResolvedDNS fDNS;
    ProxySignIns fSignIns;
    std::vector<std::string> fIgnore; // the choice's own exceptions
};

} // namespace summit::desktop
