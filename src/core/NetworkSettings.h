#pragma once
// Preferences › Network (#329 proxy, #338 secure DNS) and the network side of
// Preferences › Privacy (#325 Global Privacy Control, #327 network state
// partitioning): what is kept in the profile, and the JSON the engine takes
// for a session (BWebKitContext::SetNetworkSettings).
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::network {

struct ExitCoordinates {
    double latitude, longitude;
};

// An approximate zone for a VPN exit. An unrecognized country returns
// empty so the caller can clear an earlier override.
std::string ExitTimeZone(std::string_view country, std::optional<ExitCoordinates> location = std::nullopt);
std::string VpnTimeZone(std::string_view country, std::string_view city);
std::string ProtonServerTimeZone(std::string_view server);
// A manual proxy's optional two-letter country or IANA time zone.
std::string ProxyTimeZone(std::string_view location);

struct ProxySettings {
    // "system": libcurl's default (the environment's proxy variables, else
    // none); "none": never a proxy; "manual": the hosts below; "pac": a proxy
    // auto-configuration script (#352) from pacURL (http://wpad/wpad.dat for
    // WPAD), or pacScript's text (an extension's pacScript.data).
    std::string mode = "system";
    std::string pacURL, pacScript;
    // Mode "system": the desktop's own script (its address) that the person
    // went on without because Summit cannot follow it (#879). Another script
    // is asked about again, and a proxy set there is followed.
    std::string withoutScript;
    // "host:port"; empty for none. A SOCKS proxy alone carries everything; with
    // an HTTP proxy too, it carries only what the others do not.
    std::string http, https, socks;
    // SOCKS5 with the proxy resolving names (socks5h): no DNS query leaves.
    bool socksResolves = true;
    // Hosts and domains (".example.com") that go direct, comma-separated.
    std::string bypass = "localhost, 127.0.0.1, ::1";
    // The HTTP proxies are reached over TLS (Chrome's "https" scheme, as
    // Proton VPN's extension sets its servers, #333).
    bool tls = false;
    std::string exitLocation;
    bool Manual() const { return mode == "manual" && (!http.empty() || !https.empty() || !socks.empty()); }
    bool operator==(const ProxySettings&) const = default;
};

struct SecureDNSSettings {
    // "off": the system's resolver; "automatic": DNS over HTTPS when the
    // system's name server is a known provider that offers it, else the
    // system's, falling back to it when the provider fails; "provider" (one of
    // SecureDNSProviders()) or "custom" (customURL): always, no fallback.
    std::string mode = "automatic";
    std::string provider = "cloudflare";
    std::string nextDNSId; // NextDNS configuration ID
    std::string customURL;
    bool operator==(const SecureDNSSettings&) const = default;
};

struct NetworkChoices {
    ProxySettings proxy;
    SecureDNSSettings dns;
    // Third-party caches, connections, TLS tickets and lookups kept per
    // top-level site (#327).
    bool partition = true;
    // Global Privacy Control (#325): Sec-GPC: 1 and navigator.globalPrivacyControl.
    bool gpc = true;
    bool operator==(const NetworkChoices&) const = default;
};

struct SecureDNSProvider {
    std::string id, name;
    std::string url; // "{id}" stands for NextDNS's configuration ID
    std::vector<std::string> addresses; // its name servers (bootstrap, automatic detection)
};
const std::vector<SecureDNSProvider>& SecureDNSProviders();
const SecureDNSProvider* FindSecureDNSProvider(std::string_view id);

// The name servers of a resolv.conf.
std::vector<std::string> NameServers(std::string_view resolvConf);

// What secure DNS does now: the engine's mode ("system", "automatic",
// "secure"), the DoH address and its bootstrap addresses, and a description
// for Preferences ("Cloudflare, from the system's name server").
struct ResolvedDNS {
    std::string mode = "system";
    std::string url;
    std::vector<std::string> bootstrap;
    std::string description;
};
ResolvedDNS ResolveSecureDNS(const SecureDNSSettings&, const std::vector<std::string>& systemNameServers);

// Whether text is a usable DoH address (https, a host, no spaces).
bool ValidDoHURL(std::string_view);
// Whether text is a usable "host:port" (port optional).
bool ValidHostPort(std::string_view);

// A single server for private browsing. Blank inherits the ordinary route.
// An invalid entry must leave the current route in force.
std::optional<ProxySettings> PrivateProxy(std::string_view server);
std::string PrivateProxyAddress(const ProxySettings&);

// The engine's JSON for a session. A private session always sends GPC. A
// proxy that resolves names (an HTTP proxy, SOCKS5 with socksResolves) turns
// secure DNS off: the names go to the proxy.
// profileSession marks the profile's own session ("processDefault"): the
// engine's requests outside any session (DNS prefetch, push, WebAuthn's
// well-known files) follow it.
std::string EngineSettingsJSON(const NetworkChoices&, const std::vector<std::string>& systemNameServers, bool privateSession,
    bool profileSession = false);

// The proxy for one of Summit's own requests (update checks, filter list and
// Safe Browsing downloads, translation models): a libcurl proxy URL
// ("socks5h://host:port", "http://host:port"), "" for none, nullopt for the
// system default (also under a PAC script, which only the engine runs).
std::optional<std::string> ProxyFor(const ProxySettings&, std::string_view url);

// A manual proxy for http pages alone (#875): pages with https, nearly all, go
// directly then. The proxy to offer for them too, or "" when they have one
// (HTTPS or SOCKS) or the settings are not "manual". Preferences says the text
// beside the fields, with a button that puts the proxy into the HTTPS field;
// nothing changes without it.
std::string ProxyToOfferForHttps(const ProxySettings&);
inline constexpr const char* kHttpsGoesDirectly = "Only the HTTP proxy is filled in: pages with https, nearly all, go directly.";
inline constexpr const char* kUseProxyForHttps = "Use It for https Too";

// GIO's address of a proxy ("direct://", "http://name:password@host:port",
// "socks5://host:port", "socks://...") as libcurl's: "" for none, nullopt for
// one that libcurl cannot use. A SOCKS proxy always looks the names up itself,
// as GIO has it do.
std::optional<std::string> CurlProxy(std::string_view gioAddress);
// The entry for CURLOPT_RESOLVE with a DoH provider's known addresses
// ("dns.quad9.net:443:9.9.9.9,[2620:fe::fe]"), or empty.
std::string CurlResolveEntry(const ResolvedDNS&);

// Only on request, on a worker thread. Return a zone, or empty if we
// can't check through the manual proxy. No direct fallback.
std::string CheckProxyTimeZone(const ProxySettings&);

// An extension's proxy.settings value (#329): Chrome's ({"mode": "direct" |
// "system" | "fixed_servers", "rules": {...}}) or Firefox's ({"proxyType":
// "none" | "system" | "manual" | "autoConfig" | "autoDetect", "http":
// "host:port", ...}); PAC scripts and WPAD become mode "pac". nullopt leaves
// Preferences' proxy in force: for what cannot be followed (nothing usable)
// and for "system", which proxy.settings.get() answers while no extension has
// set a proxy, so extensions put it back when they are done.
std::optional<ProxySettings> ProxyFromExtension(const nlohmann::json&);
// Windows' own proxy setting (Internet Settings' ProxyServer and
// ProxyOverride): "host:port" for everything, or "http=…;https=…;socks=…";
// the exceptions are names with "*" and "<local>", separated by ";". Mode
// "manual", or "none" when nothing in it can be used.
ProxySettings ProxyFromWindows(const std::string& server, const std::string& exceptions);

// Summit's own requests (update checks, list downloads, the extension store,
// translation models, location) take the user's proxy and secure DNS through
// this hook, which the application sets (ui/AppNetwork.cpp); each libcurl
// easy handle is given to ApplyToCurl before it is performed. Without a hook
// it does nothing.
using CurlHook = void (*)(void* curl, const char* url);
// The user agent of those requests (#417): Safari's, as on a Mac, so that
// they say nothing of Summit, its build or the system it runs on.
inline constexpr const char* kBackgroundUserAgent = "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15";
void SetCurlHook(CurlHook);
void ApplyToCurl(void* curl, const std::string& url);

// Lists, store requests and browser updates can require a separate route
// (#417). A failed setup cancels the transfer, including any mirror fallback.
using UpdateCurlHook = bool (*)(void* curl);
void SetUpdateCurlHook(UpdateCurlHook);
bool HasUpdateCurlHook();
bool ApplyToUpdateCurl(void* curl, const std::string& url);
// Whether scheduled lists, store requests and update checks wait for a window
// that is not Tor's (#831, ScheduledConnectionsWait()): not when they go
// through Tor themselves. Feeds and live folders never do.
bool ScheduledUpdatesWait();

// Where Summit's own requests may be sent on to (CURLOPT_REDIR_PROTOCOLS_STR):
// an https address only to https ones.
const char* RedirectProtocols(std::string_view url);
// Whether the address is this computer's or of a local network: 127.0.0.1,
// 192.168.1.1, fe80::1. address: as text, without brackets.
bool IsLocalAddress(std::string_view address);

nlohmann::json ToJSON(const NetworkChoices&);
NetworkChoices FromJSON(const nlohmann::json&);

} // namespace summit::network
