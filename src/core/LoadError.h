#pragma once
#include <string>

namespace summit {
// Why a page could not be loaded, as the error page in its tab says (#89).
enum class LoadFailure {
    // Not a failure to show a page for: a media document or plug-in that
    // took over the load, a download or policy hand-off, an extension's view.
    None,
    HostNotFound,
    Refused,
    Reset,
    TimedOut,
    Offline,
    // The proxy itself could not be reached or found: nothing went out.
    Proxy,
    // The proxy answered, but opened no connection to the site.
    ByProxy,
    Secure,
    // The secure DNS provider chosen in Preferences › Network did not answer
    // (SummitSecureDNS, #338): no fallback to the system's name server.
    SecureDNS,
    // An .onion address outside a Tor window (SummitOnion, #331): never
    // looked up or connected to; the page offers a Tor window.
    Onion,
    // HTTPS-Only (#343, WebKitNetworkError 305): an http page in a window or
    // site that loads only https; the page offers to go on to it.
    HttpsOnly,
    // The network lock (SummitNetworkLock, #419): the VPN went down.
    NetworkLock,
    // The proxy script could not be loaded or used (SummitProxyScript):
    // nothing goes around it. core/ProxyScript.h has the page's words.
    ProxyScript,
    Other,
};
// The kind of the engine's error: its domain and code as the engine reports
// them (CurlErrorDomain with libcurl's codes, WebKitErrorDomain, ...).
LoadFailure ClassifyLoadFailure(const std::string& domain, int code);
// The same for an address that goes through a proxy ("http://host:port",
// "socks5h://host:port"; "" for none): what was refused or not found is the
// proxy then, as the site's name and connection are the proxy's to look up
// and open. A "socks5://" proxy leaves the names to this computer.
LoadFailure LoadFailureThrough(const std::string& proxy, LoadFailure failure);
// A video or audio file opened in a tab: the media document took the load
// over from the page (WebKitErrorDomain 204, "Plug-in handled load"). The
// page loaded; it is not an error (#95).
bool IsMediaTakeover(const std::string& domain, int code);
// What the error page shows: a title ("Can't find example.com") and a
// sentence or two of explanation. url is the address that failed;
// description the engine's own text, shown for failures without a kind.
struct LoadFailureText {
    std::string title, explanation;
};
LoadFailureText DescribeLoadFailure(LoadFailure failure, const std::string& url, const std::string& description);
// The host of an address ("example.com" of "https://example.com:8080/a"),
// or the address itself when it has none.
std::string LoadFailureHost(const std::string& url);
}
