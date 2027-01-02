// Pinned tabs, unread counts, clean-up, duplicates, sorting and the link
// preview click (#632, #633, #645): src/core/TabHygiene.
#include "core/Profile.h"
#include "core/TabHygiene.h"
#include <nlohmann/json.hpp>
#include <iostream>

using namespace summit;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

void Unread(std::string_view title, int count, std::string_view shown)
{
    const auto parsed = ParseUnreadTitle(title);
    Expect(parsed.count == count && parsed.title == shown, "ParseUnreadTitle(\"" + std::string(title) + "\") = "
        + std::to_string(parsed.count) + " \"" + parsed.title + "\", expected " + std::to_string(count) + " \"" + std::string(shown) + "\"");
}

HygieneTab Tab(int64_t id, std::string url, int64_t lastUsed = 1000, std::string title = {})
{
    HygieneTab tab;
    tab.record = TabRecord::Allowed;
    tab.id = id;
    tab.url = std::move(url);
    tab.title = std::move(title);
    tab.lastUsed = lastUsed;
    return tab;
}
}

int main()
{
    // Unread counts (#632).
    Unread("(3) Inbox", 3, "Inbox");
    Unread("[12] Chat", 12, "Chat");
    Unread("(99+) Feed", 99, "Feed");
    Unread("(0) Inbox", 0, "Inbox");
    Unread("Inbox (3) - someone@example.com - Mail", 3, "Inbox - someone@example.com - Mail");
    Unread("Mail | 4 unread", 4, "Mail");
    Unread("4 unread messages - Mail", 4, "Mail");
    Unread("Chat \xE2\x80\x93 2 new messages", 2, "Chat");
    Unread("\xE2\x80\xA2 Discord", kUnreadDot, "Discord");
    Unread("1234567 (ticket)", 0, "1234567 (ticket)");
    // Years, dates, times and versions are not counts.
    Unread("(2024) Best films", 0, "(2024) Best films");
    Unread("[1999] Archive", 0, "[1999] Archive");
    Unread("Song title (2025) - Videos", 0, "Song title (2025) - Videos");
    Unread("(12/25) Holiday plan", 0, "(12/25) Holiday plan");
    Unread("[2024-12-25] Notes", 0, "[2024-12-25] Notes");
    Unread("(10:30) Meeting", 0, "(10:30) Meeting");
    Unread("Version (1.2) notes", 0, "Version (1.2) notes");
    Unread("12 new features in 2025 - Blog", 0, "12 new features in 2025 - Blog");
    Unread("(3)Inbox", 0, "(3)Inbox");
    Unread("Plain title", 0, "Plain title");
    Unread("", 0, "");
    Expect(UnreadBadgeText(3) == "3" && UnreadBadgeText(99) == "99" && UnreadBadgeText(100) == "99+"
        && UnreadBadgeText(0).empty() && UnreadBadgeText(kUnreadDot).empty(), "UnreadBadgeText");

    // Closing pinned tabs (#632).
    Expect(DecideTabClose(false, PinnedClose::Reset, false, false) == CloseAction::Close, "unpinned tab closes");
    Expect(DecideTabClose(true, PinnedClose::Reset, false, false) == CloseAction::Reset, "pinned tab resets");
    Expect(DecideTabClose(true, PinnedClose::Reset, false, true) == CloseAction::Reset, "loaded pinned tab at its page unloads");
    Expect(DecideTabClose(true, PinnedClose::Reset, true, false) == CloseAction::Reset, "unloaded pinned tab elsewhere resets");
    Expect(DecideTabClose(true, PinnedClose::Reset, true, true) == CloseAction::Close, "second close removes the pin");
    Expect(DecideTabClose(true, PinnedClose::Unload, false, false) == CloseAction::Unload, "unload only");
    Expect(DecideTabClose(true, PinnedClose::Unload, true, false) == CloseAction::Close, "unload only, then close");
    Expect(DecideTabClose(true, PinnedClose::Close, false, true) == CloseAction::Close, "close policy");
    Expect(ParsePinnedClose("unload") == PinnedClose::Unload && ParsePinnedClose("close") == PinnedClose::Close
        && ParsePinnedClose("") == PinnedClose::Reset && ParsePinnedClose("bogus") == PinnedClose::Reset
        && std::string(PinnedCloseName(PinnedClose::Reset)) == "reset", "pinned close names");
    Expect(LeavesPinnedSite("https://mail.example.com/inbox", "https://news.other.org/"), "another site");
    Expect(!LeavesPinnedSite("https://mail.example.com/inbox", "https://calendar.example.com/"), "same site, another host");
    Expect(!LeavesPinnedSite("https://news.bbc.co.uk/", "https://www.bbc.co.uk/sport"), "same registrable domain");
    Expect(LeavesPinnedSite("https://a.github.io/", "https://b.github.io/"), "hosting suffix");
    Expect(!LeavesPinnedSite("https://mail.example.com/", "mailto:someone@example.com"), "not a web link");
    Expect(!LeavesPinnedSite("summit:home", "https://example.com/"), "not a web page");
    Expect(LeavesPinnedSite("http://192.168.1.2:8080/", "http://192.168.1.3/"), "addresses compare whole");

    // Duplicate keys (#633).
    Expect(DuplicateKey("https://Example.com/a/#section") == "https://example.com/a", "fragment and trailing slash");
    Expect(DuplicateKey("https://example.com/") == "https://example.com", "root slash");
    Expect(DuplicateKey("https://example.com/a/?q=1") == "https://example.com/a?q=1", "slash before query");
    Expect(DuplicateKey("https://app.example.com/#/inbox") == "https://app.example.com/#/inbox", "#/ route kept");
    Expect(DuplicateKey("https://app.example.com/#!/inbox") == "https://app.example.com/#!/inbox", "#!/ route kept");
    Expect(DuplicateKey("https://example.com/A") != DuplicateKey("https://example.com/a"), "path keeps case");
    Expect(DuplicateKey("").empty() && DuplicateKey("about:blank").empty(), "no address");

    {
        std::vector<HygieneTab> tabs { Tab(1, "https://example.com/a"), Tab(2, "https://example.com/a/", 3000),
            Tab(3, "https://example.com/a#top", 2000), Tab(4, "https://other.org/"), Tab(5, "https://app.example.com/#/one"),
            Tab(6, "https://app.example.com/#/two"), Tab(7, "https://other.org"), Tab(8, "") , Tab(9, "") };
        tabs[6].pinned = true;
        auto closing = DuplicateTabs(tabs);
        // Of 1, 2, 3 the most recent (2) stays; of 4 and 7 the pinned one.
        Expect(closing == std::vector<int64_t>({ 1, 3, 4 }), "DuplicateTabs keeps the most recent and the pinned");
        tabs[0].shown = true;
        closing = DuplicateTabs(tabs);
        Expect(closing == std::vector<int64_t>({ 2, 3, 4 }), "DuplicateTabs keeps the shown tab");
        tabs[1].audible = true;
        closing = DuplicateTabs(tabs);
        Expect(closing == std::vector<int64_t>({ 3, 4 }), "DuplicateTabs never closes audible or shown tabs");
        // The same page in two containers, or off the record, can have another sign-in.
        std::vector<HygieneTab> apart { Tab(1, "https://a.test/"), Tab(2, "https://a.test/", 3000), Tab(3, "https://a.test/"), Tab(4, "https://a.test/", 2000), Tab(5, "https://a.test/") };
        apart[2].container = apart[3].container = 2;
        apart[4].record = TabRecord::Never;
        Expect(DuplicateTabs(apart) == std::vector<int64_t>({ 1, 3 }), "only in the same container, and not one off the record");
    }

    // Clean-up candidates and the timer (#633).
    {
        const int64_t day = 24 * 3600, now = 100 * day;
        std::vector<HygieneTab> tabs { Tab(1, "https://a.example/", now - 8 * day), Tab(2, "https://b.example/", now - 2 * day),
            Tab(3, "https://c.example/", now - 9 * day), Tab(4, "https://d.example/", now - 10 * day),
            Tab(5, "https://e.example/", now - 10 * day), Tab(6, "https://f.example/", now - 10 * day),
            Tab(7, "https://g.example/", now - 10 * day), Tab(8, "https://h.example/", now - 10 * day),
            Tab(9, "https://i.example/", 0), Tab(10, "https://j.example/", now - 10 * day) };
        tabs[3].pinned = true;
        tabs[4].grouped = true;
        tabs[5].tiled = true;
        tabs[6].audible = true;
        tabs[7].capturing = true;
        tabs[9].shown = true;
        Expect(TabsToCleanUp(tabs, now, 7 * day) == std::vector<int64_t>({ 3, 1 }), "TabsToCleanUp: oldest first, exclusions");
        Expect(TabsToCleanUp(tabs, now, 0).empty(), "Never closes nothing");
        Expect(NextCleanUpTime(tabs, 7 * day) == now - 2 * day, "NextCleanUpTime: the oldest candidate's");
        Expect(NextCleanUpTime(tabs, 0) == 0, "NextCleanUpTime: never");
        Expect(TabsToCleanUp(tabs, now, 30 * day).empty() && NextCleanUpTime(tabs, 30 * day) == now + 21 * day, "30 days");
        Expect(CleanUpDelay(0, now) == -1 && CleanUpDelay(now - 5, now) == 1 && CleanUpDelay(now + 30, now) == 30
            && CleanUpDelay(now + 5 * day, now) == 3600, "CleanUpDelay");
        // #626 can use the same bookkeeping with its own rule.
        auto anyUnpinned = [](const HygieneTab& tab) { return !tab.pinned && !tab.shown; };
        Expect(DueTabs(tabs, now, 9 * day, anyUnpinned).size() == 5, "DueTabs with another rule");
        Expect(CloseUnusedHours(168) == 168 && CloseUnusedHours(5) == 0 && CloseUnusedHours(720) == 720, "CloseUnusedHours");
    }

    // Sorting (#633).
    {
        std::vector<HygieneTab> tabs { Tab(1, "https://pinned.example/"), Tab(2, "https://www.zeta.example/", 1, "Zeta"),
            Tab(3, "https://alpha.example/b", 1, "beta"), Tab(4, "https://news.alpha.example/", 1, "Alpha news"),
            Tab(5, "https://tiled.example/", 1, "Tiled"), Tab(6, "https://mid.example/", 1, "middle"),
            Tab(7, "https://zz.example/", 1, "Group z"), Tab(8, "https://aa.example/", 1, "Group a") };
        tabs[0].pinned = true;
        tabs[4].tiled = true;
        tabs[6].grouped = tabs[7].grouped = true;
        tabs[6].group = tabs[7].group = 42;
        Expect(SortedTabs(tabs, TabSort::Site) == std::vector<int64_t>({ 1, 3, 4, 6, 5, 2, 8, 7 }), "SortedTabs by site");
        Expect(SortedTabs(tabs, TabSort::Title) == std::vector<int64_t>({ 1, 4, 3, 6, 5, 2, 8, 7 }), "SortedTabs by title");
    }

    Expect(AddressLines({ "https://a.example/", "", "https://b.example/" }) == "https://a.example/\nhttps://b.example/", "AddressLines");
    Expect(ParsePreviewClick("alt") == PreviewClick::Alt && ParsePreviewClick("off") == PreviewClick::Off
        && ParsePreviewClick("shift") == PreviewClick::Shift && ParsePreviewClick("x") == PreviewClick::Shift
        && std::string(PreviewClickName(PreviewClick::Off)) == "off", "preview click names");

    // Back to the opener (#633).
    {
        OpenerReturn opener;
        opener.Opened(5, 2);
        Expect(opener.AfterClose(5, true) == 2 && opener.AfterClose(5, false) == 0 && opener.AfterClose(3, true) == 0, "opener after close");
        opener.Selected(2);
        opener.Selected(5);
        Expect(opener.AfterClose(5, true) == 2, "moving between the two keeps it");
        opener.Selected(7);
        Expect(opener.AfterClose(5, true) == 0, "selecting another tab forgets it");
        opener.Opened(5, 2);
        opener.Forget(2);
        Expect(opener.AfterClose(5, true) == 0, "a closed opener is forgotten");
    }

    // The profile keeps the preferences, pins' names, last use and Recently Cleaned.
    {
        Profile profile;
        WindowSession window;
        window.tabs = { { "https://mail.example/", "Mail" }, { "https://news.example/", "News" } };
        window.pinned = 1;
        window.pinTargets = { "https://mail.example/" };
        window.pinTitles = { "Work mail" };
        window.lastUsed = { 1700000000, 1700000500 };
        profile.windows.push_back(window);
        profile.tabPreferences.pinnedClose = "unload";
        profile.tabPreferences.unreadBadgesOff = { "chat.example" };
        profile.tabPreferences.closeUnusedHours = 168;
        profile.tabPreferences.shareAcrossWindows = true;
        profile.tabPreferences.newTabsNextToCurrent = true;
        profile.tabPreferences.returnToOpener = true;
        profile.tabPreferences.linkPreviewClick = "alt";
        std::vector<CleanedTab> cleaned;
        for (int i = 0; i < 2005; ++i) cleaned.push_back({ "https://old.example/" + std::to_string(i), "Old", "", 0, TabRecord::Allowed });
        profile.RecordCleanedTabs(cleaned, 1700001000);
        Expect(profile.recentlyCleaned.size() == Profile::kMaxRecentlyCleaned
            && profile.recentlyCleaned.front().url == "https://old.example/5" && profile.recentlyCleaned.back().visited == 1700001000,
            "Recently Cleaned keeps the newest 2000");
        std::string error;
        auto read = Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
        Expect(error.empty() && read.tabPreferences == profile.tabPreferences, "tab preferences survive a restart");
        Expect(read.windows.size() == 1 && read.windows[0].PinTitle(0) == "Work mail" && read.windows[0].PinTitle(1).empty()
            && read.windows[0].lastUsed == window.lastUsed, "pin names and last use survive a restart");
        Expect(read.recentlyCleaned == profile.recentlyCleaned, "Recently Cleaned survives a restart");
        auto unanswered = profile;
        unanswered.windows[0].lastUsed = { 0, 0 };
        Expect(Profile::FromJSON(nlohmann::json::parse(unanswered.Serialize()), error).windows[0].lastUsed == std::vector<int64_t> { 0, 0 },
            "nor is it forgotten when no tab's site has answered");
        read.ForgetClosedPages([](const PageRecord& page, int64_t) { return page.url.ends_with("/7"); });
        Expect(read.recentlyCleaned.size() == Profile::kMaxRecentlyCleaned - 1, "forgetting pages reaches Recently Cleaned");
        read.RecordCleanedTabs({ { "https://new.example/", "New", "", 0, TabRecord::Allowed } }, 1700002000);
        read.ForgetVisitsSince(1700001500);
        Expect(read.recentlyCleaned.size() == Profile::kMaxRecentlyCleaned - 1 && read.recentlyCleaned.back().visited == 1700001000,
            "clearing recent history reaches Recently Cleaned");
        Expect(Profile().tabPreferences.pinnedClose == "reset" && Profile().tabPreferences.closeUnusedHours == 0
            && !Profile().tabPreferences.shareAcrossWindows
            && !Profile().tabPreferences.newTabsNextToCurrent && !Profile().tabPreferences.returnToOpener
            && Profile().tabPreferences.linkPreviewClick == "shift" && Profile().tabPreferences.unreadBadges, "defaults");
    }

    // A time of its own for a space (#1361).
    {
        SpaceMap spaces;
        std::string home;
        const auto work = AddSpace(spaces, "Work", "", "", &home), play = AddSpace(spaces, "Play", "", "");
        Expect(SetSpaceHours(spaces, work, 8) && !SetSpaceHours(spaces, work, 8) && SetSpaceHours(spaces, play, 0) && !SetSpaceHours(spaces, "none", 8), "hours of a space");
        std::vector<HygieneTab> tabs { Tab(1, "https://a.test/", 1000), Tab(2, "https://b.test/", 1000), Tab(3, "https://c.test/", 1000), Tab(4, "https://d.test/", 1000) };
        tabs[1].space = work;
        tabs[2].space = play;
        tabs[3].space = "gone";
        const int64_t eight = 1000 + 8 * 3600, day = 1000 + 24 * 3600;
        Expect(NextCleanUpTime(tabs, 24, spaces) == eight && TabsToCleanUp(tabs, eight, 24, spaces) == std::vector<int64_t> { 2 }, "the space's first");
        auto due = TabsToCleanUp(tabs, day, 24, spaces);
        std::sort(due.begin(), due.end());
        Expect(due == std::vector<int64_t> { 1, 2, 4 }, "the others as in Settings, never where the space says so");
        Expect(TabsToCleanUp(tabs, day * 100, 0, spaces) == std::vector<int64_t> { 2 } && NextCleanUpTime(tabs, 0, spaces) == eight, "never in Settings, but in the space");
        Expect(TabsToCleanUp(tabs, day, 24, {}).size() == 4 && !NextCleanUpTime(tabs, 0, {}), "no spaces");
        Profile profile;
        profile.spaces = spaces;
        std::string error;
        Expect(Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error).spaces == spaces, "kept");
        RenameSpace(spaces, work, "Office");
        Expect(spaces.at(work).hours == 8, "renaming keeps it");
    }

    // Close Unpinned Tabs of This Space (#1356), small windows (#1371).
    {
        // Whether a tab may be written down (#1355).
        auto asked = Tab(1, "https://asks.test/", 1000), secret = Tab(2, "https://secret.test/", 1000), plain = Tab(3, "https://a.test/", 1000);
        asked.record = HygieneTab().record;
        secret.record = TabRecord::Never;
        const std::vector<HygieneTab> tabs { asked, secret, plain };
        constexpr int64_t later = 1000 + 9 * 3600;
        Expect(RecordOf(true, true, false, false, "https://a.test/") == TabRecord::Never && RecordOf(false, true, true, false, "https://a.test/") == TabRecord::Undecided
            && RecordOf(false, false, false, false, "https://a.test/") == TabRecord::Undecided && RecordOf(false, false, true, false, "https://a.test/") == TabRecord::Allowed
            && RecordOf(false, false, false, false, "http://a.test/") == TabRecord::Allowed, "private, asking, unanswered, answered");
        Expect(RecordOf(false, false, true, true, "https://a.test/") == TabRecord::OwnHistory && RecordOf(true, false, true, true, "https://a.test/") == TabRecord::Never
            && RecordOf(false, true, true, true, "https://a.test/") == TabRecord::Undecided, "a container with a history of its own");
        Expect(HygieneTab().record == TabRecord::Undecided, "who says nothing closes nothing");
        Expect(TabsToCleanUp(tabs, later, int64_t(8 * 3600)) == std::vector<int64_t> { 2, 3 } && TabsToCleanUp(tabs, later, 8, SpaceMap()) == std::vector<int64_t> { 2, 3 }, "an undecided tab is not due");
        Expect(!NextCleanUpTime({ asked }, int64_t(3600)) && !NextCleanUpTime({ asked }, 8, SpaceMap()), "nor waited for");
        Expect(TabsToClear(tabs, "") == std::vector<int64_t> { 2, 3 } && SmallWindowsToClose(tabs, later, 6) == std::vector<int64_t> { 2, 3 } && !NextSmallWindowClose({ asked }, 6), "cleared space, small windows");
        // In a container with a history of its own: only a person closes it, and nothing notes it.
        auto own = Tab(4, "https://own.test/", 1000);
        own.record = TabRecord::OwnHistory;
        Expect(TabsToCleanUp({ own, plain }, later, 8, SpaceMap()) == std::vector<int64_t> { 3 } && !NextCleanUpTime({ own }, 8, SpaceMap())
            && SmallWindowsToClose({ own, plain }, later, 6) == std::vector<int64_t> { 3 } && !NextSmallWindowClose({ own }, 6), "one with a history of its own is not due");
        Expect(TabsToClear({ own, plain }, "") == std::vector<int64_t> { 4, 3 }, "a cleared space takes it along");
        Profile profile;
        profile.RecordCleanedTabs({ { own.url, "Own", "", 3, own.record }, { plain.url, "A", "", 4, plain.record } }, later);
        Expect(profile.recentlyCleaned.size() == 1 && ContainerOf(profile.recentlyCleaned[0]) == 4 && profile.Serialize().find("own.test") == std::string::npos,
            "and nothing notes it; another names its container");
    }
    {
        std::vector<HygieneTab> tabs;
        for (int64_t id = 1; id <= 8; ++id) tabs.push_back(Tab(id, "https://a.test/" + std::to_string(id)));
        for (auto& tab : tabs) tab.space = "work";
        tabs[0].pinned = tabs[1].audible = tabs[2].capturing = tabs[3].shown = true;
        tabs[4].grouped = tabs[5].tiled = true;
        tabs[6].space = "home";
        Expect(TabsToClear(tabs, "work") == std::vector<int64_t> { 5, 6, 8 } && TabsToClear(tabs, "home") == std::vector<int64_t> { 7 }, "the space's tabs that can go");
        Expect(SmallWindowHours(12) == 12 && SmallWindowHours(7) == 0 && CloseUnusedHours(8) == 8, "hours");
        std::vector<HygieneTab> windows { Tab(1, "https://a.test/", 1000), Tab(2, "https://b.test/", 1000), Tab(3, "https://c.test/", 1000), Tab(4, "https://d.test/", 5000) };
        windows[1].shown = windows[2].audible = true;
        Expect(SmallWindowsToClose(windows, 1000 + 6 * 3600, 6) == std::vector<int64_t> { 1 } && SmallWindowsToClose(windows, 1000000, 0).empty(), "small windows that are due");
        Expect(NextSmallWindowClose(windows, 6) == 1000 + 6 * 3600 && !NextSmallWindowClose(windows, 0), "when the next one is");
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "tab hygiene tests passed\n";
    return 0;
}
