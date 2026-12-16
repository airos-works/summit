#pragma once
// Tor windows (#330), onion sites (#331) and bridges (#332): the parts that
// need no Haiku and no network, so that they are tested on the host. The
// application runs tor (ui/TorService.cpp) from the summit_tor package, whose
// lib/summit-tor folder holds tor, lyrebird (every pluggable transport,
// snowflake included, as Tor Browser ships it) and bridges.json (Tor
// Browser's built-in bridges).
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::tor {

// ---- Onion names (#331) ----

// A host under .onion (RFC 7686), with or without a trailing dot, any case.
bool IsOnionHost(std::string_view host);
// An http(s) URL whose host is under .onion.
bool IsOnionURL(std::string_view url);
// A version 3 onion address ("<56 base32 characters>.onion", optionally
// below a subdomain) whose checksum and version byte are right.
bool IsValidOnionV3Host(std::string_view host);
// What a typed address means when it names an onion site: text that is a
// bare onion host ("abc….onion/path") or an http(s) URL of one, made into
// an URL (http:// when no scheme was given: onion services are commonly
// plain http, which is a secure context there). Nothing for other text.
std::optional<std::string> OnionAddress(std::string_view typed);

// The site's onion service to offer (Onion-Location, as Tor Browser and
// Brave honour it): only for an https page that is not itself an onion site,
// and only an http(s) address of a .onion host without credentials. Nothing
// otherwise.
std::optional<std::string> OnionLocationOffer(std::string_view pageURL, std::string_view headerValue);

// ---- Bridges (#332) ----

struct BridgeLine {
    // "obfs4", "snowflake", "meek_lite", "webtunnel", ... or "" for a plain
    // (vanilla) bridge.
    std::string transport;
    std::string address; // host:port
    std::string fingerprint; // 40 hex digits, or empty
    std::string line; // as tor takes it after "Bridge "
};
// One bridge line, as Tor Browser accepts them: an optional "Bridge "
// prefix, an optional transport, an address with a port, an optional
// fingerprint and transport arguments (key=value). Nothing with error set
// when it is not one.
std::optional<BridgeLine> ParseBridgeLine(std::string_view text, std::string* error = nullptr);
// Every non-empty line of text (lines starting with '#' are comments).
// Errors name the line ("line 2: …").
std::vector<BridgeLine> ParseBridgeLines(std::string_view text, std::vector<std::string>* errors = nullptr);
// The transports lyrebird provides (tor's ClientTransportPlugin list).
const std::vector<std::string>& LyrebirdTransports();
// meek_lite as Tor Browser's built-in list names it ("meek").
std::string TransportForBuiltIn(std::string_view builtIn);

// Tor Browser's built-in bridges (bridges.json: {"obfs4": [lines], "snowflake":
// [lines], "meek": [lines]}), by the name the user picks.
struct BuiltInBridges {
    std::map<std::string, std::vector<std::string>> lines;
    std::string source; // where they came from, for About
};
std::optional<BuiltInBridges> ParseBuiltInBridges(std::string_view json, std::string* error = nullptr);

// ---- Settings (Preferences › Privacy › Tor) ----

struct Settings {
    // "none": tor connects to the public relays; "obfs4", "snowflake",
    // "meek": Tor Browser's built-in bridges of that transport; "custom": the
    // lines in customBridges.
    std::string bridges = "none";
    std::string customBridges;
    // A site's Onion-Location opens its onion address in a Tor window
    // without asking (off: the address field offers it).
    bool openOnionAutomatically = false;
    // On air/OS this keeps the installed component running for checks
    // even after the last Tor window closes.
    bool updatesThroughTor = false;
    bool operator==(const Settings&) const = default;
};
nlohmann::json ToJSON(const Settings&);
Settings FromJSON(const nlohmann::json&);
// The choices Preferences offers, in its order, with their labels.
struct BridgeChoice {
    const char* id;
    const char* label;
};
const std::vector<BridgeChoice>& BridgeChoices();
// "the public Tor network", "obfs4 bridges (built-in)", "Snowflake",
// "your bridges (obfs4)": what the connection page says is in use.
std::string DescribeConnection(const Settings&, const BuiltInBridges*);

// ---- tor's configuration ----

struct Paths {
    std::string tor; // the tor program
    std::string lyrebird; // the transport plugin ("" when missing)
    std::string dataDirectory; // in the profile, 0700
    std::string controlPortFile; // written by tor: "PORT=127.0.0.1:N"
    std::string cookieFile;
    std::string logFile; // tor's notices ("" for stdout)
};
// The torrc of Summit's own tor: SOCKS and control ports on 127.0.0.1 at
// ports tor picks (auto), the control port behind cookie authentication,
// isolation by SOCKS credentials, few disk writes, client only, and the
// bridges of settings. owningProcess makes tor quit when Summit goes. An
// empty result with error set when the bridges cannot be used (no usable
// line, or a transport but no lyrebird).
std::string Torrc(const Settings&, const BuiltInBridges*, const Paths&, int owningProcess, std::string* error);

// ---- The control protocol (control-spec.txt) ----

struct Reply {
    int status = 0;
    // Each line's text after "250-", "250 " or "250+" (data lines joined
    // with '\n').
    std::vector<std::string> lines;
    bool ok() const { return status >= 200 && status < 300; }
};
// Takes one complete reply from the front of buffer (consumed), or nothing
// when buffer does not hold a whole one yet. Asynchronous events (6xx) are
// replies too.
std::optional<Reply> TakeReply(std::string& buffer);

struct Bootstrap {
    int progress = 0;
    std::string tag, summary;
    // A WARN status: tor cannot get further (warning, reason, recommendation).
    bool problem = false;
    std::string warning, reason;
};
// "NOTICE BOOTSTRAP PROGRESS=50 TAG=loading_descriptors SUMMARY=\"Loading
// relay descriptors\"", as GETINFO status/bootstrap-phase gives it and
// STATUS_CLIENT events carry it ("STATUS_CLIENT NOTICE BOOTSTRAP ...").
std::optional<Bootstrap> ParseBootstrap(std::string_view line);
// The port of GETINFO net/listeners/socks ("net/listeners/socks=\"127.0.0.1:9150\"")
// or of the control port file ("PORT=127.0.0.1:9151").
std::optional<uint16_t> ParseListenerPort(std::string_view text);
std::string HexEncode(std::string_view bytes);
// A key=value from a reply line (KEY=value or KEY="quoted value").
std::optional<std::string> ReplyValue(std::string_view line, std::string_view key);

// ---- The session's network settings ----

// The engine's JSON for the Tor session (BWebKitContext::SetNetworkSettings):
// only tor's SOCKS port, names resolved by tor, no secure DNS (tor resolves),
// partitioned network state, GPC, and per-site circuit isolation: secret is
// the session's own, generations counts each site's "New Tor Connection for
// This Site".
std::string EngineSettingsJSON(uint16_t socksPort, const std::string& secret, const std::map<std::string, int>& generations);
// A fresh random secret (hex).
std::string NewSecret();

// The window sizes of Tor windows (#330: "rounded window sizes"): the page
// area rounded down to a multiple of 200 x 100 (Tor Browser's new-window
// rounding), at least 600 x 400, within the screen's work area.
struct Size {
    int width = 0, height = 0;
};
Size RoundedContentSize(Size wanted, Size available);

// ---- The page of a Tor window's new tabs (summit:tor) ----

// Tor windows search with DuckDuckGo's onion service, as Brave's do.
constexpr const char* kTorSearchName = "DuckDuckGo";
constexpr const char* kTorSearchPrefix = "https://duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion/?q=";
// The page's buttons are links to summit-tor:ACTION?token=SECRET.
constexpr const char* kTorPageScheme = "summit-tor";
struct TorPage {
    // TorService's phase: "stopped", "starting", "connecting", "ready", "failed".
    std::string phase = "starting";
    int progress = 0;
    std::string summary, warning, error, connection;
    // The Tor component is not installed (failed): the page offers to install it.
    bool missing = false;
    // Installing it: what the installer does now, and its error.
    std::string installing, installError;
    // Linux (#556): how to install the system's tor, said in place of the
    // Install button (Summit does not install it).
    std::string missingHelp;
    std::string token;
    // Android's Tor tabs (#357): the page speaks of tabs and of the app's
    // menu and settings, not of windows, File and Preferences.
    bool mobile = false;
};
std::string RenderTorPage(const TorPage&);
struct TorPageLink {
    // "retry", "settings", "install".
    std::string action, token;
};
std::optional<TorPageLink> ParseTorPageLink(std::string_view url);

} // namespace summit::tor
