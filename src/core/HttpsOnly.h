#pragma once
#include <map>
#include <optional>
#include <set>
#include <string>

namespace summit {
// HTTPS-Only (#343): which http addresses go over https instead, and the
// sites whose http pages the person let through with the page's Continue.
// In memory only. Not locked: one thread, or the caller's lock.
//
// In a Tor window it always applies, whatever Preferences and the site's
// shield say. A Continue there counts in Tor windows only, until the last one
// closes; one in another window does not count there.
class HttpsOnly {
public:
    enum class Window { Ordinary, Tor };

    // The https address to load in place of url, or nullopt to load url as it
    // is. chosen: whether Preferences or the site's shield ask for it.
    std::optional<std::string> AddressInstead(const std::string& url, Window, bool chosen) const;
    // Continue: the http pages of url's site (its registrable domain, as a
    // site may send its http pages to another of its hosts).
    void Allow(const std::string& url, Window);
    bool Allowed(const std::string& url, Window) const;
    // Takes a Continue in ordinary windows back; an address or a host.
    void Forget(const std::string& site);
    void TorWindowsClosed() { fTor.clear(); }

private:
    std::set<std::string>& Sites(Window window) { return window == Window::Tor ? fTor : fOrdinary; }
    const std::set<std::string>& Sites(Window window) const { return window == Window::Tor ? fTor : fOrdinary; }
    std::set<std::string> fOrdinary, fTor;
};

// One per tab. A site whose https address redirects back to http would go
// round for ever: each https address is a load of its own, so the engine's
// limit of redirects does not count them. Nor can they be told by being
// redirects: the engine ends such a circle itself and then loads the http
// address anew, to step back to it.
class HttpsOnlyRounds {
public:
    // Whether to load this https address (AddressInstead) in place of the http
    // one. false: the site keeps sending the page back to http, so the
    // HTTPS-Only page shows. Straight back to the same address ends at once; by
    // way of another one it may come a second time, as a site may have set a
    // cookie there.
    bool Another(const std::string& https);
    // A page arrived (an error page too), or the person started a load: a link,
    // a typed address, Reload. Not the engine's own loads, nor this https one.
    void Reset();

private:
    std::map<std::string, int> fLoads;
    std::string fLast;
};

// Hosts that have no certificate a browser trusts, and are left alone in
// ordinary windows: this computer, the local network (single-label names,
// .local and the other home suffixes, addresses) and onion sites. In a Tor
// window only onion sites are: anything else is reached over the network.
bool LocalNetworkHost(const std::string& host);
}
