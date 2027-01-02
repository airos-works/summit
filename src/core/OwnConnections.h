#pragma once
// The requests Summit makes by itself, not for a page the user opened (#417):
// what each one is, where it goes, how often, and what turns it off. Shown in
// Preferences › Privacy ("Summit's own connections"); keep it in step with
// the code that makes them (UpdateChecker, ExtensionUpdater,
// SafeBrowsingService, ContentBlockerService, LinkPrivacyService,
// PageTranslation, Location, AppNetwork, FeedService, PageWatch) and with the website's
// privacy page. Summit uses network::kBackgroundUserAgent for its HTTP
// requests. Tor and secure DNS have their own transports.
//
// Consent (#625): every connection has an id, the profile's switch for it
// (OwnConnectionChoices::off), and the services schema version that added it
// (since). One master switch (enabled) turns them all off. A connection a
// later release adds (since above the profile's acceptedSchema) stays off
// until the user has answered "Summit can now connect to X for Y" (Allow or
// Keep off). Senders ask OwnConnectionAllowed(id) before each request.
// tools/test_own_connections.py fails when the code names a host that is
// neither in a hosts list here nor in tools/own-connections-named.txt.
#include "Wording.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

struct OwnConnection {
    // Its switch's key in profile.json ("services" › "off").
    const char* id;
    const char* name;
    const char* destination;
    const char* when;
    // Other settings that also stop it ("" for none).
    const char* control;
    // What stops working when it is switched off.
    const char* whenOff;
    // The host names the code contacts for it, separated by spaces (the
    // endpoint scan's list); "" when the user chooses the destination.
    const char* hosts;
    // The services schema version that added it.
    int since = 1;
    // False for connections the user sets up and whose own setting is the
    // switch (secure DNS, a proxy's time zone, Sync, Tor): the master switch
    // leaves them alone.
    bool switchable = true;
};

inline constexpr std::array kOwnConnections {
    OwnConnection { .id = "updates", .name = "Summit updates", .destination = "api.github.com, then github.com for the download",
        .when = "2 to 60 minutes after starting, then once a day",
        .control = "General › \"Check for a new build of Summit once a day\"",
        .whenOff = "Summit does not look for new builds, not even with Check for Updates",
        .hosts = "api.github.com github.com" },
    OwnConnection { .id = "extension-updates", .name = "Extension updates",
        .destination = "clients2.google.com (Chrome Web Store extensions), addons.mozilla.org (Firefox add-ons): "
                       "one request per extension with its ID. Summit compares versions locally",
        .when = "2 to 60 minutes after starting if due, then once a day",
        .control = "Extensions › \"Update automatically\" for each extension",
        .whenOff = "Extensions keep the version they have; Check for Updates in Extensions says updates are off",
        .hosts = "clients2.google.com addons.mozilla.org" },
    OwnConnection { .id = "extension-blocklist", .name = "Malicious extension list",
        .destination = "github.com (signed lists), raw.githubusercontent.com as a fallback",
        .when = "once a day while extensions are installed", .control = "removing every extension",
        .whenOff = "An installed extension found to be malicious later is not turned off",
        .hosts = "github.com raw.githubusercontent.com" },
    OwnConnection { .id = "revocations", .name = "Certificate revocations",
        .destination = "github.com (signed lists), without any site addresses",
        .when = "every six hours, with retries after 30 minutes", .control = "",
        .whenOff = "Certificates revoked after the last list Summit has are still accepted", .hosts = "github.com" },
    OwnConnection { .id = "site-warnings", .name = "Site warning lists",
        .destination = "github.com (signed hashes), phishing.army, malware-filter.gitlab.io or curbengh.github.io",
        .when = "every hour", .control = "Security › \"Warn about fraudulent and malicious websites\"",
        .whenOff = "The warnings use the lists Summit has: new phishing and malware sites are not recognized",
        .hosts = "github.com phishing.army malware-filter.gitlab.io curbengh.github.io" },
    OwnConnection { .id = "filter-lists", .name = "Filter lists",
        .destination = "github.com (signed lists), publishers for lists without a copy, custom lists and fallback downloads",
        .when = "as each list asks: every 4 hours to 14 days",
        .control = "Privacy › Trackers and ads (the blocker and its Filter Lists)",
        .whenOff = "The blocker keeps the lists it has; new lists and lists you add are not downloaded",
        .hosts = "github.com raw.githubusercontent.com easylist.to easylist-downloads.adblockplus.org filters.adtidy.org "
                 "secure.fanboy.co.nz pgl.yoyo.org cdn.jsdelivr.net ublockorigin.github.io ublockorigin.pages.dev "
                 "malware-filter.gitlab.io curbengh.github.io ubo-et.lepik.io stanev.org www.void.gr" },
    OwnConnection { .id = "link-privacy", .name = "Link privacy lists",
        .destination = "github.com (signed lists), raw.githubusercontent.com as a fallback",
        .when = "a few minutes after starting, then once a week", .control = "",
        .whenOff = "Tracking parameters and redirects are recognized with the rules Summit came with",
        .hosts = "github.com raw.githubusercontent.com" },
    OwnConnection { .id = "translation-models", .name = "Translation models",
        .destination = "firefox-settings-attachments.cdn.mozilla.net",
        .when = "once per language pair, the first time a page is translated (pages are translated on this computer)",
        .control = "nothing is downloaded until you translate a page",
        .whenOff = "Only languages whose models are already on this computer can be translated",
        .hosts = "firefox-settings-attachments.cdn.mozilla.net" },
    OwnConnection { .id = "location", .name = "Location", .destination = "api.beacondb.net: nearby Wi-Fi networks",
        .when = "only when a site you allowed asks where you are", .control = "Site Permissions › Location",
        .whenOff = "Sites you allowed to know where you are get no location", .hosts = "api.beacondb.net beacondb.net" },
    OwnConnection { .id = "captive-portal", .name = "Captive portal check", .destination = "captive.apple.com",
        .when = "only after a page failed to load, at most every 20 seconds", .control = "SUMMIT_CAPTIVE_PORTAL=0",
        .whenOff = "A Wi-Fi sign-in page (hotels, airports) does not open by itself when pages fail to load",
        .hosts = "captive.apple.com" },
    OwnConnection { .id = "feeds", .name = "Feeds", .destination = "the site of each feed you follow",
        .when = "as each feed is set to (hourly by default)", .control = "Unfollow the feed (Bookmarks › Show Feeds)",
        .whenOff = "The feeds you follow are not refreshed", .hosts = "" },
    OwnConnection { .id = "live-folders", .name = "Live folders", .destination = "GitHub, or the GitLab server of each folder you add, with your sign-in there",
        .when = "every 5 minutes while a window that shows the folder is visible", .control = "Remove the folder in the vertical tabs",
        .whenOff = "Live folders are not refreshed", .hosts = "github.com gitlab.com" },
    OwnConnection { .id = "page-watch", .name = "Watched pages", .destination = "the address of each page you chose to hear about, with your sign-in there",
        .when = "every hour, 6 hours, day or week, as you chose for the page; never without such a page", .control = "Stop watching the page (Notify Me When This Page Changes)",
        .whenOff = "Watched pages are not checked", .hosts = "" },
    OwnConnection { .id = "password-check", .name = "Password breach check",
        .destination = "api.pwnedpasswords.com: the first 5 characters of each password's SHA-1 hash, never the password",
        .when = "only when you choose Check Passwords", .control = "",
        .whenOff = "Summit cannot say whether a saved password appeared in a data breach", .hosts = "api.pwnedpasswords.com" },
    OwnConnection { .id = "search-suggestions", .name = "Search suggestions",
        .destination = "the search engine you chose: what you type in the address field, without cookies",
        .when = "while you type, once you have turned it on; never in private or Tor windows",
        .control = "General › \"Show suggestions from the search engine\"", .whenOff = "",
        .hosts = "duckduckgo.com www.google.com www.bing.com", .switchable = false },
    OwnConnection { .id = "secure-dns", .name = "Secure DNS", .destination = "the provider chosen in Network",
        .when = "for the names Summit looks up", .control = "Network › Secure DNS", .whenOff = "",
        .hosts = "cloudflare-dns.com security.cloudflare-dns.com dns.quad9.net dns.google dns.mullvad.net dns.nextdns.io",
        .switchable = false },
    OwnConnection { .id = "proxy-time-zone", .name = "Proxy time zone", .destination = "vpn-api.proton.me through the selected proxy",
        .when = "only when you choose Check with Proton", .control = "Network › Proxy", .whenOff = "",
        .hosts = "vpn-api.proton.me", .switchable = false },
    OwnConnection { .id = "sync", .name = "Sync", .destination = "the storage provider you connect to your vault",
        .when = "while sync is connected", .control = "Disconnect in Sync", .whenOff = "", .hosts = "", .switchable = false },
    OwnConnection { .id = "tor", .name = "Tor", .destination = "the Tor network",
        .when = "while a Tor window is open or Tor is enabled for updates", .control = "Privacy › Tor", .whenOff = "",
        .hosts = "1098762253.rsc.cdn77.org 1603026938.rsc.cdn77.org", .switchable = false },
};

// The schema version of a table: the newest connection's since.
constexpr int OwnConnectionsSchema(std::span<const OwnConnection> table)
{
    int schema = 0;
    for (const auto& connection : table) schema = std::max(schema, connection.since);
    return schema;
}
inline constexpr int kOwnConnectionsSchema = OwnConnectionsSchema(kOwnConnections);

// The profile's answers ("services" in profile.json). A new profile has seen
// every connection there is (the first-run setup, #647, asks about them);
// a profile written before #625 accepted schema 1.
struct OwnConnectionChoices {
    // The master switch.
    bool enabled = true;
    int acceptedSchema = kOwnConnectionsSchema;
    // The switchable connections turned off, by id.
    std::set<std::string> off;
    bool operator==(const OwnConnectionChoices&) const = default;
};

inline const OwnConnection* FindOwnConnection(std::string_view id, std::span<const OwnConnection> table = kOwnConnections)
{
    for (const auto& connection : table)
        if (id == connection.id) return &connection;
    return nullptr;
}

// Waits for the user's answer: added after the schema the profile accepted.
inline bool OwnConnectionPending(const OwnConnectionChoices& choices, const OwnConnection& connection)
{
    return connection.switchable && connection.since > choices.acceptedSchema;
}

// Whether Summit may make the connection: the master switch on, its own
// switch on and not waiting for an answer. Ids not in the table are refused.
inline bool OwnConnectionAllowed(const OwnConnectionChoices& choices, std::string_view id,
    std::span<const OwnConnection> table = kOwnConnections)
{
    const auto* connection = FindOwnConnection(id, table);
    if (!connection) return false;
    if (!connection->switchable) return true;
    return choices.enabled && !OwnConnectionPending(choices, *connection) && !choices.off.contains(connection->id);
}

// The connections the consent notice asks about, oldest first.
inline std::vector<const OwnConnection*> PendingOwnConnections(const OwnConnectionChoices& choices,
    std::span<const OwnConnection> table = kOwnConnections)
{
    std::vector<const OwnConnection*> pending;
    for (const auto& connection : table)
        if (OwnConnectionPending(choices, connection)) pending.push_back(&connection);
    return pending;
}

// The notice's Allow (allow) or Keep off: the pending connections are turned
// on or off and the table's schema is accepted. False when nothing waited.
inline bool AnswerPendingOwnConnections(OwnConnectionChoices& choices, bool allow,
    std::span<const OwnConnection> table = kOwnConnections)
{
    const auto pending = PendingOwnConnections(choices, table);
    for (const auto* connection : pending) {
        if (allow) choices.off.erase(connection->id);
        else choices.off.insert(connection->id);
    }
    const int schema = OwnConnectionsSchema(table);
    const bool changed = !pending.empty() || choices.acceptedSchema < schema;
    choices.acceptedSchema = std::max(choices.acceptedSchema, schema);
    return changed;
}

// The notice's text for the pending connections.
inline std::string OwnConnectionsNotice(const std::vector<const OwnConnection*>& pending)
{
    std::string text = "Summit can now connect to ";
    for (size_t i = 0; i < pending.size(); ++i) {
        text += i == 0 ? "" : i + 1 == pending.size() ? " and " : "; ";
        text += std::string(pending[i]->destination) + " for " + pending[i]->name;
    }
    return text + ". Until you allow it, it stays off.";
}

// Switches one connection (Preferences); false when nothing changed or the
// connection has no switch.
inline bool SetOwnConnectionOn(OwnConnectionChoices& choices, std::string_view id, bool on)
{
    const auto* connection = FindOwnConnection(id);
    if (!connection || !connection->switchable) return false;
    return on ? choices.off.erase(connection->id) > 0 : choices.off.insert(connection->id).second;
}

// The process's choices: the front end gives the profile's at start and on
// every change, before any sender runs; senders on any thread ask.
namespace detail {
inline std::mutex& OwnConnectionMutex()
{
    static std::mutex mutex;
    return mutex;
}
inline OwnConnectionChoices& CurrentOwnConnectionChoices()
{
    static OwnConnectionChoices choices;
    return choices;
}
} // namespace detail

inline void SetOwnConnectionChoices(const OwnConnectionChoices& choices)
{
    std::lock_guard lock(detail::OwnConnectionMutex());
    detail::CurrentOwnConnectionChoices() = choices;
}

inline OwnConnectionChoices CurrentOwnConnectionChoices()
{
    std::lock_guard lock(detail::OwnConnectionMutex());
    return detail::CurrentOwnConnectionChoices();
}

// The first-run setup (#647) holds every switchable connection until it
// completes: a new profile makes none before the user has chosen.
namespace detail {
inline bool& OwnConnectionsHeld()
{
    static bool held = false;
    return held;
}
} // namespace detail

inline void HoldOwnConnections(bool held)
{
    std::lock_guard lock(detail::OwnConnectionMutex());
    detail::OwnConnectionsHeld() = held;
}

inline bool OwnConnectionsHeld()
{
    std::lock_guard lock(detail::OwnConnectionMutex());
    return detail::OwnConnectionsHeld();
}

// Somebody with only Tor windows open does not expect requests from this
// computer's own address (#831): what Summit asks by a schedule waits for
// another window. What the user asks for goes out. Senders look again after
// kScheduledConnectionWait seconds.
namespace detail {
inline std::atomic<bool>& OnlyTorWindows()
{
    static std::atomic<bool> only { false };
    return only;
}
} // namespace detail

inline constexpr int64_t kScheduledConnectionWait = 300;
inline void SetOnlyTorWindows(bool only) { detail::OnlyTorWindows() = only; }
inline bool ScheduledConnectionsWait() { return detail::OnlyTorWindows(); }

inline bool OwnConnectionAllowed(std::string_view id)
{
    std::lock_guard lock(detail::OwnConnectionMutex());
    if (detail::OwnConnectionsHeld())
        if (const auto* connection = FindOwnConnection(id); !connection || connection->switchable) return false;
    return OwnConnectionAllowed(detail::CurrentOwnConnectionChoices(), id);
}

// Where the switches are.
#if defined(__ANDROID__)
#define SUMMIT_OWN_CONNECTIONS_PLACE "Settings › Summit's own connections"
#else
#define SUMMIT_OWN_CONNECTIONS_PLACE SUMMIT_SETTINGS " › Privacy › Summit's own connections"
#endif

// What a refused sender says where the user notices it.
inline std::string OwnConnectionOffText(std::string_view id)
{
    const auto* connection = FindOwnConnection(id);
    const std::string name = connection ? connection->name : std::string(id);
    const auto choices = CurrentOwnConnectionChoices();
    if (OwnConnectionsHeld()) return name + " waits until Summit's first-run setup is finished.";
    if (!choices.enabled)
        return "Summit's own connections are off (" SUMMIT_OWN_CONNECTIONS_PLACE ").";
    if (connection && OwnConnectionPending(choices, *connection))
        return name + " waits for your answer (" SUMMIT_OWN_CONNECTIONS_PLACE ").";
    return name + " is off in " SUMMIT_OWN_CONNECTIONS_PLACE ".";
}

} // namespace summit
