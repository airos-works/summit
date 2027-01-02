#include "core/SiteForgetting.h"
#include "core/PageRecord.h"
#include "core/PrivacyStats.h"
#include "core/Profile.h"
#include "TestPosix.h"
#include "nlohmann/json.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace summit::forgetting;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main()
{
    ClosedSites closed;
    auto forget = [](const std::string& site) { return site != "kept.example"; };
    closed.Update({ "a.example", "b.example", "kept.example" }, 100, forget);
    closed.Update({ "b.example" }, 110, forget);
    Expect(closed.Waiting("a.example") && !closed.Waiting("kept.example"), "closed site waits, kept site does not");
    Expect(closed.NextDue() == 140, "due after the grace period");
    Expect(closed.Due(120).empty(), "not due within the grace period");
    // Opened again in the grace period (a reload, a moved tab): not forgotten.
    closed.Update({ "a.example", "b.example" }, 125, forget);
    Expect(!closed.Waiting("a.example") && closed.Due(200).empty(), "reopened site is not forgotten");
    closed.Update({}, 300, forget);
    Expect(closed.Due(329).empty(), "not yet");
    const auto due = closed.Due(330);
    Expect(due.size() == 2 && closed.NextDue() == 0, "both due once their tabs are gone");

    // The load after Forget This Site is nobody's visit; the person's next one is.
    {
        LoadedByForgetting load;
        Expect(!load.Quiet(), "loaded by forgetting: not a usual tab");
        load.Used();
        load.Begin();
        load.Starts(false);
        load.Starts(false, true);
        Expect(load.Quiet(), "loaded by forgetting: the load and its redirect");
        load.Starts(false);
        Expect(load.Quiet(), "loaded by forgetting: where the page goes on by itself");
        load.Used();
        Expect(load.Quiet(), "loaded by forgetting: the page that shows stays unrecorded");
        load.Starts(true, true);
        Expect(load.Quiet(), "loaded by forgetting: a redirect of a load that runs is still that load");
        load.Starts(false);
        Expect(!load.Quiet(), "loaded by forgetting: after a click the next page is a visit");
        load.Begin();
        Expect(load.Quiet(), "loaded by forgetting: again");
        load.Starts(true);
        Expect(!load.Quiet(), "loaded by forgetting: the person's own reload or address");
    }
    // Also at the next start: the open tabs keep the mark, closed ones do not.
    {
        using namespace summit;
        std::string error;
        const auto read = [&](const std::string& text) { return Profile::FromJSON(nlohmann::json::parse(text), error); };
        Profile profile;
        WindowSession window;
        window.tabs = { { "https://mail.example.com/", "Mail" }, { "https://other.test/", "Other" } };
        window.tabs[1].tabName = "Mine";
        profile.windows = { window };
        profile.ForgetSiteHistory("example.com");
        Expect(profile.windows[0].tabs[0].byForgetting && !profile.windows[0].tabs[1].byForgetting, "tabs of the forgotten site are marked");
        const auto saved = profile.Serialize();
        Expect(saved.find("byForgetting") == saved.rfind("byForgetting"), "only a marked tab has it in the file");
        const auto back = read(saved);
        Expect(back.windows[0].tabs[0].byForgetting && !back.windows[0].tabs[1].byForgetting
            && back.windows[0].tabs[0].url == "https://mail.example.com/" && back.windows[0].tabs[1].tabName == "Mine", "the mark comes back with the session");
        auto odd = saved;
        odd.replace(odd.find("true", odd.find("byForgetting")), 4, "\"x\"");
        Expect(!read(odd).windows[0].tabs[0].byForgetting && read(odd).windows[0].tabs.size() == 2, "an odd mark is none");
        profile.RecordClosedSession({ profile.windows[0].tabs[0] }, false, 0);
        Expect(profile.closedSessions.size() == 1 && !profile.closedSessions[0].tabs[0].byForgetting, "a closed tab is opened by the person");
    }

    Bounces bounces;
    Expect(bounces.Record("tracker.example", 1000), "bounce recorded");
    Expect(!bounces.Record("tracker.example", 1100), "recorded once");
    bounces.Interacted("signin.example", 900);
    Expect(!bounces.Record("signin.example", 1000), "a site the user acted on is no bounce tracker");
    Expect(bounces.Due(1000 + 3599).empty() && bounces.Due(1000 + 3600) == std::vector<std::string>({ "tracker.example" }), "grace");
    bounces.Record("later.example", 2000);
    bounces.Interacted("later.example", 2500);
    Expect(bounces.Due(10000) == std::vector<std::string>({ "tracker.example" }), "interaction during the grace period exempts");
    const auto copy = Bounces::FromJSON(nlohmann::json::parse(bounces.ToJSON().dump()));
    Expect(copy.WaitingCount() == 1 && copy.InteractedWith("signin.example"), "round trip");
    bounces.Forgotten("tracker.example");
    Expect(bounces.WaitingCount() == 0, "forgotten");
    bounces.Expire(900 + Bounces::kInteractionSeconds + 1);
    Expect(!bounces.InteractedWith("signin.example"), "interactions expire");

    // A site is one with all its hosts (#952): none of its data goes while a
    // host of it is in use.
    const int64_t ripe = 1000 + Bounces::kGraceSeconds;
    {
        Bounces used; // acted on, before and after the bounce
        used.Interacted("mail.example.com", 900);
        Expect(!used.Record("example.com", 1000) && !used.Record("login.example.com", 1000), "a used host's site is no bounce tracker");
        used.Record("example.org", 1000);
        used.Interacted("mail.example.org", 1100);
        Expect(used.DueUnused(ripe, {}).empty() && used.WaitingCount() == 0, "using a host ends the wait for its site");
        Expect(used.InteractedWith("example.com") && used.InteractedWith("www.example.com") && !used.InteractedWith("example.net"),
            "an interaction is the site's");
        used.Interacted("www.example.com", 100);
        Expect(used.ToJSON()["interacted"]["example.com"] == 900, "an older visit read from the history takes nothing back");
        used.Record("tracker.example", 1000);
        Bounces cleared;
        cleared.Record("early.example", 1000);
        cleared.Record("late.example", 5000);
        cleared.Interacted("used.example", 6000);
        cleared.ClearSince(5000);
        Expect(cleared.WaitingCount() == 1 && !cleared.InteractedWith("used.example"), "cleared from a time on");
        cleared.ClearSince(0);
        Expect(!cleared.WaitingCount(), "cleared as a whole");
        used.Remove("mail.example.com");
        Expect(!used.InteractedWith("example.com") && used.WaitingCount() == 1, "a removed site leaves no record");
    }
    // Open in a tab, kept signed in, allowed cross-site cookies: the caller's hosts.
    for (const char* why : { "open in a tab", "kept signed in", "allowed cross-site cookies" }) {
        Bounces partly;
        partly.Interacted("signedin.test", 6000);
        partly.Interacted("gone.test", 6000);
        partly.Interacted("before.test", 100);
        partly.ClearSince(5000, { "www.signedin.test", "before.test", "never.test" }, 4999);
        const auto left = partly.ToJSON();
        Expect(partly.InteractedWith("signedin.test") && partly.InteractedWith("before.test"), "cleared: a site with data stays used");
        Expect(!partly.InteractedWith("gone.test") && !partly.InteractedWith("never.test"), "cleared: a site without data goes, none is added");
        Expect(left.dump().find("6000") == std::string::npos && left.dump().find("4999") != std::string::npos
            && left.dump().find("100") != std::string::npos, "cleared: no time of the range stays");
        Bounces bounced;
        bounced.Record("example.com", 1000);
        bounced.Record("tracker.example", 1000);
        Expect(bounced.DueUnused(ripe - 1, { "mail.example.com" }).empty(), std::string("not before the time: ") + why);
        Expect(bounced.DueUnused(ripe, { "mail.example.com" }) == std::vector<std::string>({ "tracker.example" }),
            std::string("a site with a host ") + why + " stays, others go");
        bounced.Forgotten("tracker.example");
        Expect(bounced.WaitingCount() == 0 && bounced.InteractedWith("example.com") && bounced.DueUnused(ripe + 1, {}).empty(),
            std::string("and counts as used from then on: ") + why);
    }
    // Other people's sites below a hosting suffix are not the same site.
    {
        Bounces hosted;
        hosted.Interacted("me.github.io", 900);
        Expect(hosted.Record("you.github.io", 1000), "another site of the same host");
    }
    // Records of older versions, by host.
    {
        const auto old = nlohmann::json { { "waiting", { { "login.example.com", 1000 }, { "example.org", 1000 }, { "t.tracker.example", 1000 }, { "plain.example", 1000 } } },
            { "interacted", { { "example.com", 500 }, { "mail.example.org", 700 }, { "www.example.org", 600 } } } };
        auto read = Bounces::FromJSON(old);
        Expect(read.Due(ripe) == std::vector<std::string>({ "plain.example", "t.tracker.example" }), "a used site is not waited for");
        Expect(read.InteractedWith("example.com") && read.InteractedWith("example.org"), "used hosts are used sites");
        Expect(read.ToJSON()["interacted"] == nlohmann::json({ { "example.com", 500 }, { "example.org", 700 } }), "the latest use of any host counts");
        auto visited = read;
        visited.HostsToSites({ "tracker.example", "plain.example" });
        Expect(visited.Due(ripe) == std::vector<std::string>({ "plain.example" }), "a host of a site in the history says too little about it");
        read.HostsToSites({});
        Expect(read.Due(ripe) == std::vector<std::string>({ "plain.example", "tracker.example" }), "a host becomes its site");
        Expect(Bounces::FromJSON(read.ToJSON()).ToJSON() == read.ToJSON(), "converted once");
    }

    Expect(QuitDataTypes({}) == 0 && QuitDataTypes({ "cache" }) == 2 && QuitDataTypes({ "cookies" }) == (1 | 4 | 8 | 16 | 32)
            && QuitDataTypes({ "history" }) == 32,
        "quit data types");
    Expect(SitesToClear({ "a.example", "mail.kept.example", "kept.example", "b.co.uk" }, { "kept.example" })
            == std::vector<std::string>({ "a.example", "b.co.uk" }), "kept sites stay");

    // Forget This Site (#426): every field of profile.json is either a
    // per-site record Profile::ForgetSite() (or the history, or the caller for
    // certificate exceptions) removes, or not about sites. A new field fails
    // here until it is put in one list or the other.
    const std::set<std::string> perSite = { "history", "typedRedirects", "siteZoom", "trustedCertificates", "sitePermissions", "crossSiteCookieSites",
        "contentBlockingOff", "siteShields", "fingerprintingOff", "protocolHandlers", "declinedProtocolHandlers", "passwordNever",
        "translation", "sinceLastVisit", "externalApplications", "closedSessions", "containerRules", "recentlyCleaned", "archivedTabs", "archivedContainers", "neverSuggest", "tabPreferences", "energySaver", "pageTweaks", "pageTweakLooks", "localPageScripts",
        "mutedSites", "autoPictureInPicture", "darkPages", "darkPageSites", "startPages", "linkRouting", "liveFolders", "feedFolders", "liveFolderDrafts", "sentTabs" };
    const std::set<std::string> notPerSite = { "version", "windows", "tabs", "selected", "bookmarks", "bookmarkTree", "readingList", "homeURL",
        "showBookmarksBar", "verticalTabs", "verticalTabsCollapsed", "verticalTabsWidth", "extensionSidebarWidth", "addressInSidebar", "pins", "pinsJoined", "spaces", "spaceThemes", "spaceThemesLost", "spaceHours", "readerLook", "lostSettings", "spaceContainers", "spaceLocks", "sidebarSide", "compactMode", "showVpnButton", "spellingLanguage", "zoomTextOnly", "caretBrowsing", "reduceMotion", "increaseContrast",
        "minimumFontSize", "overrideColors", "useWebsiteColors", "unloadWhenMemoryIsLow", "freezeHiddenTabs", "restoreSession", "recentTabOrder", "backgroundNotifications", "interfaceStyle",
        "startUnloaded", "closeWarnings", "blockNotificationRequests", "mouse", "memorySaver",
        "customEngines", "openTabFirst", "searchSuggestions", "searchEngine", "searchEngineFallback", "privateSearchEngine", "bangs", "bangsAI", "commandPicks", "shortcuts", "setupDone", "h264NoticeOff", "videoHelp", "userAgent", "unpinnedExtensions", "extensionActionAreas", "preventCrossSiteTracking", "httpsFirst", "contentBlocking",
        "contentBlockingNoticeShown", "fingerprintingProtection", "showPrivacyStats", "removeTrackingParameters",
        "skipTrackingRedirects", "skipAMP", "forgetBounceTrackers", "forgetSitesOnClose", "clearOnQuit", "clearFormsOnQuit", "network",
        "spaceContainerSources", "containerProxies", "privateProxy", "mcp", "savePasswords", "suggestPasswords", "autoFill", "autoFillAddresses", "formHistory", "spellChecking", "autoplay",
        "webApps", "updates", "lockPrivateWindows", "lastClosedSessionID", "closePrivateWindows", "lockPrivateWindowsOnScreenSaver",
        "deviceAccess", "extensions", "fingerprintingBlendIn", "hardenedEverywhere", "hardenUnfamiliar", "httpsOnly", "preloadPages",
        "recordDownloadOrigin", "downloadFolder", "askDownloadPlace", "askAfterCrash", "shiftContextMenu", "selectionSearchButton", "hideToolbarWhileScrolling", "pageMinimap", "pullToReload", "popUps", "smallWindowsAbove", "smallWindowHours", "newTabsFirst", "newTabsInGroup", "addedCommands", "vpnNetworkLock", "trustLocalAuthorities", "vpnTimeZoneLookup", "webrtcIPPolicy", "services", "webFonts",
        "newTabContainer", "temporaryContainers", "saves" };
    const auto directory = std::filesystem::temp_directory_path() / ("summit-forget-test-" + std::to_string(getpid()));
    std::filesystem::create_directories(directory);
    const auto path = directory / "profile.json";
    {
        summit::Profile empty;
        std::string error;
        Expect(empty.Save(path, error, 1700000000), "profile saved: " + error);
        std::ifstream file(path);
        const auto saved = nlohmann::json::parse(file);
        for (const auto& [key, value] : saved.items())
            Expect(perSite.count(key) || notPerSite.count(key), "profile.json field \"" + key + "\" is classified for Forget This Site");
    }
    {
        summit::Profile profile;
        profile.siteZoom = { { "www.example.com", 1.5 }, { "other.org", 2 } };
        profile.sitePermissions["camera"] = { { "https://a.example.com", true }, { "https://other.org", false } };
        profile.siteShields["example.com"] = {};
        profile.crossSiteCookieSites = { "example.com" };
        profile.contentBlockingOff = { "example.com" };
        profile.fingerprintingOff = { "example.com", "other.org" };
        profile.passwordNever = { "https://login.example.com" };
        profile.translation.neverSites = { "example.com" };
        profile.tabPreferences.unreadBadgesOff = { "mail.example.com", "other.org" };
        profile.keepAwakeSites = { "mail.example.com", "other.org" };
        profile.protocolHandlers["web+x"] = { "web", "https://example.com/?u=%s", "https://example.com" };
        profile.protocolHandlers["mailto"] = { "app", "/bin/mail", "" };
        profile.declinedProtocolHandlers["web+y"] = { "https://www.example.com/?%s" };
        profile.containerRules = { { "mail.example.com", 2 }, { "other.org", 1 } };
        Expect(profile.AllowExternalApplication("zoommtg", "https://us02web.example.com", true)
                && profile.AllowExternalApplication("zoommtg", "https://other.org", true)
                && !profile.AllowExternalApplication("http", "https://other.org", true)
                && !profile.AllowExternalApplication("magnet", "https://other.org/path", true), "external applications per site (#437)");
        Expect(profile.ExternalApplicationAllowed("zoommtg", "https://other.org")
                && !profile.ExternalApplicationAllowed("zoommtg", "https://third.net"), "allowed per site only");
        Expect(profile.ForgetSite("example.com"), "forgetting changed the profile");
        Expect(profile.siteZoom.size() == 1 && profile.siteZoom.count("other.org"), "zoom forgotten");
        Expect(profile.sitePermissions["camera"].size() == 1, "permissions forgotten");
        Expect(profile.siteShields.empty() && profile.crossSiteCookieSites.empty() && profile.contentBlockingOff.empty()
                && profile.fingerprintingOff.size() == 1, "protection choices forgotten");
        Expect(profile.passwordNever.empty() && profile.translation.neverSites.empty(), "never-save and never-translate forgotten");
        Expect(profile.tabPreferences.unreadBadgesOff == std::set<std::string>({ "other.org" }), "unread count choice forgotten");
        Expect(profile.keepAwakeSites == std::vector<std::string>({ "other.org" }), "the keep-awake site forgotten (#626)");
        Expect(profile.protocolHandlers.size() == 1 && profile.declinedProtocolHandlers.empty(), "the site's handlers forgotten");
        Expect(profile.externalApplications["zoommtg"] == std::set<std::string>({ "https://other.org" }), "external application forgotten");
        Expect(profile.containerRules.size() == 1 && profile.containerRules[0].host == "other.org", "the site's container rule forgotten (#635)");
        Expect(!profile.ForgetSite("example.com"), "nothing left to forget");
    }
    // Tabs other devices sent here that no window has opened yet (#725) go
    // with the history, wherever it is cleared, and do not come back.
    {
        summit::Profile sent;
        const auto tab = [](const char* id, const char* url, int64_t time) {
            return summit::sync::SentTab { id, "here", "there", "Desk", url, "Sent", time };
        };
        Expect(sent.ReceiveSentTab(tab("a", "https://www.example.com/a", 100)) && sent.ReceiveSentTab(tab("b", "https://other.org/b", 200))
                && sent.ReceiveSentTab(tab("c", "https://third.net/c", 300)) && sent.ReceiveSentTab(tab("d", "https://third.net/d", 400)), "sent tabs wait");
        sent.ForgetSiteHistory("example.com");
        Expect(sent.sentTabs.size() == 3 && sent.sentTabs[0].id == "b", "a sent tab of the site forgotten");
        Expect(!sent.ReceiveSentTab(tab("a", "https://www.example.com/a", 100)), "a forgotten sent tab stays away");
        std::vector<std::string> removed;
        Expect(sent.ForgetVisitsBetween(150 * 1000000LL, 250 * 1000000LL, removed) && sent.sentTabs.size() == 2, "sent tabs of a time range forgotten");
        sent.ForgetVisitsSince(400);
        Expect(sent.sentTabs.size() == 1 && sent.sentTabs[0].id == "c", "sent tabs since a time forgotten");
        sent.ClearHistory();
        Expect(sent.sentTabs.empty() && !sent.SentTabOpened("c"), "clearing history forgets the sent tabs");
    }
    // Backup copies (#425): a clearing reaches them too.
    {
        summit::Profile profile;
        summit::PageRecord page;
        page.url = "https://secret.example/";
        page.title = "Secret";
        Expect(profile.Visit(page, 1700000000), "visit");
        std::string error;
        Expect(profile.Save(path, error, 1700000000), "save with history");
        Expect(profile.Save(path, error, 1700000100), "second save keeps a copy");
        const auto damaged = directory / "profile.damaged-2023-11-14-221320.json";
        std::ofstream(damaged) << "{ \"history\": [\"https://secret.example/\"";
        Expect(summit::Profile::Backups(path).size() >= 2, "copies kept");
        profile.history.clear();
        Expect(profile.Save(path, error, 1700000200), "cleared save");
        summit::Profile::ScrubBackups(path, [](summit::Profile& copy) { copy.history.clear(); });
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            std::ifstream file(entry.path());
            const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            Expect(text.find("secret.example") == std::string::npos, "cleared history gone from " + entry.path().filename().string());
        }
        Expect(!std::filesystem::exists(damaged), "damaged copy removed");
    }
    std::filesystem::remove_all(directory);
    {
        summit::PrivacyStats stats;
        stats.RecordBlocked(1700000000, "https://tracker.net/x.js", "https://www.example.com/", true, "script");
        stats.RecordBlocked(1700000000, "https://tracker.net/y.js", "https://other.org/", true, "script");
        Expect(stats.ForgetSite("example.com") && !stats.ForgetSite("example.com"), "privacy statistics forget a site");
        const auto report = stats.MakeReport(1700000000, 10);
        Expect(report.trackers.size() == 1 && report.trackers[0].sites == 1, "tracker seen on the other site only");
    }

    // Clearing a time range goes by site (#1007).
    {
        const int64_t since = 1700000000, before = since - 100, within = since + 100;
        auto page = [](const std::string& url, std::vector<int64_t> times) {
            summit::PageRecord record { url, "" };
            record.visits = int(times.size());
            if (!times.empty()) record.visited = times.front();
            for (auto time : times) record.visitTimes.push_back(time * 1000000);
            return record;
        };
        std::vector<summit::PageRecord> history {
            page("https://new.example.com/a", { within + 5, within }), page("https://old.example.net/", { within, before }),
            page("https://split.example.org/now", { within }), page("https://www.example.org/then", { before }),
            page("https://untouched.test/", { before }), page("https://keep.test/", { within }), page("https://untimed.test/", {}),
            page("https://edge.test/", { since }), page("file:///tmp/a.html", { within }),
        };
        auto uses = UsesOf(history);
        using Sites = std::vector<std::string>;
        const std::set<std::string> kept { "www.keep.test" };
        Expect(SitesToClearSince(uses, since, false, kept) == Sites { "edge.test", "example.com" }, "range: only sites first used within it");
        Expect(SitesToClearSince(uses, since, true, kept) == Sites { "edge.test", "example.com", "example.net", "example.org" },
            "range with the sites used before: those used within it, not the kept, untouched and untimed ones");
        const auto recent = SitesToClearSince(uses, since, false, kept);
        const auto includingOlder = SitesToClearSince(uses, since, true, kept);
        Expect(!ClearsPermission(recent, "https://old.example.net"), "range keeps older grants");
        Expect(ClearsPermission(includingOlder, "https://old.example.net"), "opt-in removes older grants");
        Expect(ClearsPermission(includingOlder, "https://kept.test https://www.example.org"), "embedded origin selected");
        Expect(ClearsPermission(recent, "https://new.example.com https://other.test"), "top-level origin selected");
        Expect(!ClearsPermission(includingOlder, "https://keep.test"), "kept grants survive opt-in");
        // A visit in a different container still counts when clearing every store.
        auto combined = uses;
        AddUsesOf(combined, { page("https://work.example.com/", { before }), page("https://edge.test/", {}),
            page("https://only-work.test/", { within }) });
        Expect(SitesToClearSince(combined, since, false, kept) == Sites { "only-work.test" },
            "range: earlier and untimed visits in a separate history protect shared sites");
        Expect(combined.at("example.com").last == within + 5, "range: adding an older history keeps the latest visit");
        // A cookie set before the range shows an earlier use after the history
        // was cleared; one of an unknown date may be as old.
        uses["example.com"].At(before);
        uses["edge.test"].At(0);
        Expect(SitesToClearSince(uses, since, false, kept).empty(), "range: an older cookie, or one without a date, keeps the site");
        // Another site's content: cookies, but no visit. And data only.
        uses["frame.test"].At(within);
        uses["data.test"];
        Expect(SitesToClearSince(uses, since, false, kept) == Sites { "frame.test" }, "range: a site known by its cookies; of data alone nothing is known");
        Expect(SitesToClearSince(uses, since, true, { })
                == Sites { "data.test", "edge.test", "example.com", "example.net", "example.org", "frame.test", "keep.test" },
            "range with the sites used before: data of which nothing is known goes too");
        // More visits than times are kept for: the first one's is not known.
        std::vector<int64_t> many;
        for (int64_t i = 0; i < 128; ++i) many.push_back(within + 200 - i);
        history = { page("https://often.test/", many) };
        Expect(SitesToClearSince(UsesOf(history), since, false, { }) == Sites { "often.test" }, "range: all visits known");
        history[0].visits = 300;
        Expect(SitesToClearSince(UsesOf(history), since, false, { }).empty(), "range: visits whose times are gone");
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "site forgetting: all passed\n";
    return 0;
}
