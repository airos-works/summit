#pragma once
#include <map>
#include <optional>
#include <set>
#include <string>

namespace summit {
// HTTPS-Only (#343): which http addresses go over https instead, and the
// hosts whose http pages the person let through with the page's Continue.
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
    // Continue: the http pages of url's host. Not of the whole site: its other
    // hosts may well have https, and one without it is asked about by itself.
    void Allow(const std::string& url, Window);
    bool Allowed(const std::string& url, Window) const;
    // Takes back the Continues in ordinary windows for a site, whichever of its
    // hosts they were for; an address or a host.
    void Forget(const std::string& site);
    void TorWindowsClosed() { fTor.clear(); }

private:
    std::set<std::string>& Hosts(Window window) { return window == Window::Tor ? fTor : fOrdinary; }
    const std::set<std::string>& Hosts(Window window) const { return window == Window::Tor ? fTor : fOrdinary; }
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

// The failure page of a name typed without a scheme whose host has had https
// (Profile::OpenedOverHttps): why it is not tried over http by itself. The page
// offers the http address with "Continue to the http Page".
std::string KnownSecureText(const std::string& host);

// One file to download, by the same rule as pages: over https first. When that
// fails, or an https address leads to an http one, a Tor window and HTTPS-Only
// ask (strict); otherwise the http address is loaded without a word, as
// HTTPS-First does. It keeps the rule of the window it was asked for in, also
// when it is held, or tried again after that window has closed.
class SecureFile {
public:
    using Window = HttpsOnly::Window;
    enum class Next { Nothing, LoadHttp, Ask };

    SecureFile() = default;
    SecureFile(const std::string& url, Window window, bool chosen)
        : fURL(url), fWindow(window), fStrict(window == Window::Tor || chosen) { }

    const std::string& URL() const { return fURL; }
    Window From() const { return fWindow; }
    bool Strict() const { return fStrict; }
    // The address to ask for now.
    std::string Start(const HttpsOnly&);
    // Whether that was https in place of http, and has not been answered yet.
    bool Upgraded() const { return fUpgraded; }
    // It ended without a file. answered: the server had answered it.
    Next Failed(bool answered);
    // It is sent on to url: whether it may go there. false: end it, and ask.
    bool Redirect(const HttpsOnly&, const std::string& url);
    // The question, and the person's yes: this file may come over http from
    // the host asked about. Start again then.
    std::string AskedHost() const { return fAsked; }
    std::string Title() const;
    std::string Text() const;
    void Allow();

private:
    std::string fURL, fAsked;
    std::set<std::string> fHttpHosts;
    Window fWindow = Window::Ordinary;
    bool fStrict = false, fUpgraded = false;
};

// Hosts that have no certificate a browser trusts, and are left alone in
// ordinary windows: this computer, the local network (single-label names,
// .local and the other home suffixes, addresses) and onion sites. In a Tor
// window only onion sites are: anything else is reached over the network.
bool LocalNetworkHost(const std::string& host);
}
