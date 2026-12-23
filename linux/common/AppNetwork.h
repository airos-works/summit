#pragma once
#include "core/NetworkSettings.h"

#include <wpe/webkit.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

struct curl_slist;

namespace summit::desktop {

// The proxy of a session, from Preferences' setting or an extension's: what
// the engine is given for the pages and what Summit's own requests follow, in
// one place so that the two do not differ.
struct ProxyChoice {
    enum class Mode { System, None, Custom } mode = Mode::System;
    std::string fallback; // for what the schemes below do not have, or empty
    std::vector<std::string> ignore;
    std::vector<std::pair<std::string, std::string>> schemes; // "https", its proxy's address

    static ProxyChoice Of(const summit::network::ProxySettings&);
    // The network lock's pause (#419): a proxy that nobody listens on.
    static ProxyChoice Paused();
    bool operator==(const ProxyChoice&) const = default;
};
// Gives it to the engine. The same one again changes nothing: a new one ends
// the session's running requests.
void GiveProxy(WebKitNetworkSession*, const ProxyChoice&);

// How one of Summit's own requests leaves: the proxy and the secure DNS of
// the pages of a session. Made on the main thread, used on any.
class RequestRoute {
public:
    RequestRoute() = default;
    RequestRoute(const ProxyChoice&, summit::network::ResolvedDNS);

    // Gives the proxy and the name lookup for url to a libcurl handle, which
    // must not follow redirects by itself: each address has its own proxy.
    // False when there is no way to send it; the request must not be made
    // then. Keep the route until the request is done.
    bool apply(void* curl, const std::string& url);
    // Whether the last apply() chose a proxy (which looks the name up).
    bool throughProxy() const { return fThroughProxy; }

private:
    std::shared_ptr<GProxyResolver> fResolver;
    summit::network::ResolvedDNS fDNS;
    std::shared_ptr<curl_slist> fAddresses;
    bool fThroughProxy = false;
};

} // namespace summit::desktop
