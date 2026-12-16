#pragma once
// The requests Summit makes by itself, not for a page the user opened (#417):
// what each one is, where it goes, how often, and what turns it off. Shown in
// Preferences › Privacy ("Summit's own connections"); keep it in step with
// the code that makes them (UpdateChecker, ExtensionUpdater,
// SafeBrowsingService, ContentBlockerService, LinkPrivacyService,
// PageTranslation, Location, AppNetwork, FeedService) and with the website's
// privacy page. Summit uses network::kBackgroundUserAgent for its HTTP
// requests. Tor and secure DNS have their own transports.
#include <array>

namespace summit {

struct OwnConnection {
    const char* name;
    const char* destination;
    const char* when;
    const char* control;
};

inline constexpr std::array kOwnConnections {
    OwnConnection { "Summit updates", "api.github.com, then github.com for the download",
        "2 to 60 minutes after starting, then once a day",
        "General › \"Check for a new build of Summit once a day\"" },
    OwnConnection { "Extension updates",
        "clients2.google.com (Chrome Web Store extensions), addons.mozilla.org (Firefox add-ons): "
        "one request per extension with its ID. Summit compares versions locally",
        "2 to 60 minutes after starting if due, then once a day",
        "Extensions › \"Update automatically\" for each extension" },
    OwnConnection { "Malicious extension list", "github.com (signed lists), raw.githubusercontent.com as a fallback",
        "once a day while extensions are installed", "none: removing every extension stops it" },
    OwnConnection { "Certificate revocations", "github.com (signed lists), without any site addresses",
        "every six hours, with retries after 30 minutes", "none" },
    OwnConnection { "Site warning lists", "github.com (signed hashes), phishing.army, malware-filter.gitlab.io or curbengh.github.io",
        "every hour",
        "Security › \"Warn about fraudulent and malicious websites\"" },
    OwnConnection { "Filter lists", "github.com (signed lists), publishers for lists without a copy, custom lists and fallback downloads",
        "as each list asks: every 4 hours to 14 days",
        "Privacy › Trackers and ads (the blocker and its Filter Lists)" },
    OwnConnection { "Link privacy lists", "github.com (signed lists), raw.githubusercontent.com as a fallback",
        "a few minutes after starting, then once a week", "none" },
    OwnConnection { "Translation models", "firefox-settings-attachments.cdn.mozilla.net",
        "once per language pair, the first time a page is translated (pages are translated on this computer)",
        "none needed: nothing is downloaded until you translate a page" },
    OwnConnection { "Location", "api.beacondb.net: nearby Wi-Fi networks",
        "only when a site you allowed asks where you are", "Site Permissions › Location" },
    OwnConnection { "Captive portal check", "captive.apple.com",
        "only after a page failed to load, at most every 20 seconds", "none (SUMMIT_CAPTIVE_PORTAL=0)" },
    OwnConnection { "Feeds", "the site of each feed you follow",
        "as each feed is set to (hourly by default)", "Unfollow the feed (Bookmarks › Show Feeds)" },
    OwnConnection { "Secure DNS", "the provider chosen in Network",
        "for the names Summit looks up", "Network › Secure DNS" },
    OwnConnection { "Proxy time zone", "vpn-api.proton.me through the selected proxy",
        "only when you choose Check with Proton", "Network › Proxy" },
    OwnConnection { "Sync", "the storage provider you connect to your vault",
        "while sync is connected", "Disconnect in Sync" },
    OwnConnection { "Tor", "the Tor network",
        "while a Tor window is open or Tor is enabled for updates", "Privacy › Tor" },
};

} // namespace summit
