// Check the handoffs between shared browser features across a restart.
#include "core/Address.h"
#include "core/DownloadHistory.h"
#include "core/MemorySaver.h"
#include "core/Profile.h"
#include "core/SiteDefaults.h"
#include "core/Zoom.h"
#include "TestPosix.h"
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>

namespace {
using namespace summit;
int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::cerr << __func__ << ':' << __LINE__ << ": " #x "\n"; } } while (0)

Profile Restart(const Profile& profile)
{
    std::string error;
    auto restored = Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    CHECK(error.empty());
    return restored;
}

void AddressAndSearch()
{
    const auto typed = ResolveAddress("store.example.com/cart?item=3#total");
    Profile profile;
    CHECK(typed.guessed && !typed.search);
    auto open = [&] { return AddressToLoad(typed, !profile.OpenedOverHttps(typed.url)); };
    const auto initial = open();
    CHECK(initial == "http://store.example.com/cart?item=3#total");
    CHECK(AddressToTryAgain(initial, "https://store.example.com/cart?item=3") == initial);
    CHECK(profile.Visit({ "https://store.example.com/", "Shop" }, 100));
    profile = Restart(profile);
    CHECK(open() == typed.url);
    CHECK(!profile.OpenedOverHttps("https://other.example.com/"));
    CHECK(profile.ForgetSiteHistory("example.com") == 1);
    CHECK(open() == initial);

    // An extension can disappear between painting the menu and using it.
    SetExtensionSearchEngines({ { "extension:shop", "Shop", "https://store.example.com/?q={searchTerms}", "shop" } });
    SetPrivateSearchEngine("bing");
    CHECK(SearchOnce("extension:shop", "A & B", false) == "https://store.example.com/?q=A%20%26%20B");
    CHECK(SearchOnce("extension:shop", "A & B", true).empty());
    CHECK(SearchURL("A & B", true) == "https://www.bing.com/search?q=A%20%26%20B");
    SetExtensionSearchEngines({});
    CHECK(SearchOnce("extension:shop", "A & B", false).empty());
    SetPrivateSearchEngine("");
}

void ForgetAndRecover()
{
    // A damaged main file after Forget This Site must not bring the site
    // back through a backup. Things deliberately saved by the user stay.
    const std::filesystem::path dir = MakeTestFolder("summit-forget-recover");
    CHECK(!dir.empty());
    if (dir.empty()) return;
    const auto file = dir / "profile.json";
    Profile profile;
    const PageRecord page { "https://news.example.com/story", "Story" };
    const PageRecord other { "https://news.example.org/story", "Another story" };
    profile.AddBookmark(page, true);
    const auto id = AddToReadingList(profile.readingList, page.url, page.title, 100);
    CHECK(!id.empty());
    profile.readerLook = { "sepia", "sans", 125, "wide" };
    for (const auto& visit : { page, other }) {
        CHECK(profile.Visit(visit, 100));
        profile.siteZoom[ZoomKey(visit.url)] = NextZoomLevel(1, 1);
        CHECK(SetSiteMuted(profile.mutedSites, visit.url, true));
        profile.RecordClosedSession({ visit }, false, 0);
    }
    CHECK(profile.SetSitePermission("camera", "https://call.example.com", true));
    CHECK(profile.SetSitePermission("camera", "https://call.example.org", false));
    std::string error;
    CHECK(profile.Save(file, error));
    auto forget = [](Profile& p) {
        p.ForgetSiteHistory("example.com");
        p.ForgetSite("example.com");
    };
    forget(profile);
    CHECK(profile.Save(file, error));
    Profile::ScrubBackups(file, forget);
    CHECK(!Profile::Backups(file).empty());
    std::ofstream(file, std::ios::trunc) << "{";
    const auto load = Profile::LoadOrRestore(file);
    CHECK(load.writable && !load.restoredFrom.empty() && !load.damagedCopy.empty());
    const auto& copy = load.profile;
    CHECK(copy.history.size() == 1 && copy.history.front().url == other.url);
    CHECK(copy.closedSessions.size() == 1 && copy.closedSessions.front().tabs.size() == 1
        && copy.closedSessions.front().tabs.front().url == other.url);
    CHECK(!SiteMuted(copy.mutedSites, page.url) && SiteMuted(copy.mutedSites, other.url));
    CHECK(copy.siteZoom == profile.siteZoom && copy.siteZoom.size() == 1 && copy.siteZoom.contains(ZoomKey(other.url)));
    CHECK(copy.sitePermissions == profile.sitePermissions && copy.sitePermissions.contains("camera")
        && copy.sitePermissions.at("camera").size() == 1 && copy.sitePermissions.at("camera").contains("https://call.example.org"));
    CHECK(copy.bookmarks.OnBar(page.url));
    const auto* item = FindReadingListURL(copy.readingList, page.url + "#part2");
    CHECK(item && item->id == id && item->title == page.title);
    CHECK(copy.readerLook == profile.readerLook && ReaderSizeStep(copy.readerLook.size, true) == 150);
    std::filesystem::remove_all(dir);
}

void PermissionLifetime()
{
    Profile profile;
    const int64_t until = int64_t(std::time(nullptr)) + 86400;
    const std::string site = "https://film.example.com";
    CHECK(profile.SetSitePermission("autoplay", site, true, until));
    CHECK(profile.SetSitePermission("notifications", site, false, until));
    profile = Restart(profile);
    auto autoplay = [&](SavedAnswers mode) {
        return AutoplayFor(profile.sitePermissions, site + "/watch", "block-audio", mode);
    };
    CHECK(autoplay(SavedAnswers::All) == "allow");
    CHECK(autoplay(SavedAnswers::Refusals) == "block-audio");
    CHECK(profile.DropExpiredSitePermissions(until - 1).empty());
    // Changing a timed refusal to a permanent one cancels its expiry.
    CHECK(profile.SetSitePermission("notifications", site, false));
    profile = Restart(profile);
    auto expired = profile.DropExpiredSitePermissions(until);
    CHECK(expired.size() == 1 && expired.front() == std::make_tuple("autoplay", site, true));
    CHECK(autoplay(SavedAnswers::All) == "block-audio");
    CHECK(AnswerNotificationRequest(profile.sitePermissions, site, false) == NotificationAnswer::Deny);
    CHECK(profile.DropExpiredSitePermissions(until + 1).empty());
}

void ReopenAndClear()
{
    Profile profile;
    const sync::SentTab sent { "first", "desktop", "phone", "Phone", "https://news.example.com/a", "Story", 100 };
    CHECK(profile.ReceiveSentTab(sent));
    profile = Restart(profile);
    CHECK(profile.sentTabs.size() == 1 && profile.sentTabs.front() == sent);
    CHECK(profile.SentTabOpened(sent.id));
    PageRecord pin { "https://mail.example.com/inbox", "Inbox" };
    ClosedPlace place;
    place.pinned = true;
    place.pinTarget = "https://mail.example.com/";
    place.pinTitle = "Mail";
    pin.closedPlace = std::make_shared<ClosedPlace>(place);
    PageRecord story { sent.url, sent.title };
    story.sessionState = "back and forward";
    place = {};
    place.groups = { { "Work", "blue" }, { "Reading", "green" } };
    place.container = 7;
    place.selected = true;
    story.closedPlace = std::make_shared<ClosedPlace>(place);
    PageRecord next { "https://news.example.com/b", "Next" };
    place.selected = false;
    next.closedPlace = std::make_shared<ClosedPlace>(place);
    profile.RecordClosedSession({ pin, story, next }, true, 0);
    profile = Restart(profile);
    CHECK(!profile.ReceiveSentTab(sent));
    CHECK(profile.closedSessions.size() == 1);
    if (profile.closedSessions.size() != 1) return;
    const auto window = ReopenedWindow(profile.closedSessions.front().tabs);
    CHECK(window.tabs.size() == 3 && window.tabs[1].sessionState == story.sessionState);
    CHECK(window.selected == 1 && window.pinned == 1 && window.PinTitle(0) == "Mail");
    CHECK(window.PinTarget(0) == "https://mail.example.com/");
    CHECK(window.groups.size() == 2 && window.groups[1].parent == 1);
    CHECK(window.tabGroups == std::vector<uint32_t>({ 0, 2, 2 }));
    CHECK(window.containers == std::vector<uint32_t>({ 0, 7, 7 }));
    profile.windows = { window };
    auto pending = sent;
    pending.id = "second";
    CHECK(profile.ReceiveSentTab(pending));
    profile.ClearHistory();
    profile = Restart(profile);
    CHECK(profile.closedSessions.empty() && profile.sentTabs.empty());
    CHECK(!profile.ReceiveSentTab(sent) && !profile.ReceiveSentTab(pending));
    CHECK(profile.windows.size() == 1 && profile.windows[0].tabs.size() == 3
        && profile.windows[0].tabs[1].sessionState.empty() && profile.windows[0].tabs[1].url == sent.url);
}

void InterruptedDownload()
{
    DownloadRecord active;
    active.requestURL = "https://store.example.com/get";
    active.url = "https://cdn.example.net/temporary";
    active.filename = active.path = "book.pdf";
    active.partialFile = "book.pdf.download";
    active.received = uint64_t(5) << 30;
    active.expected = int64_t(10) << 30;
    active.validator = DownloadValidator({ 206, "", "", "\"v1\"", "" });
    active.acceptsRanges = !active.validator.empty();
    active.httpsOnly = true;
    active.container = 7;
    // The second save happens while still paused after crash recovery.
    const auto records = DecodeDownloads(EncodeDownloads(DecodeDownloads(EncodeDownloads({ active }))));
    CHECK(records.size() == 1);
    if (records.empty()) return;
    const auto& paused = records.front();
    CHECK(paused.interrupted && paused.state == DownloadStatus::State::Paused && paused.CanResume());
    CHECK(paused.received == active.received && DownloadFraction(paused.received, paused.expected) == 0.5);
    CHECK(paused.requestURL == active.requestURL && paused.url == active.url);
    CHECK(paused.partialFile == active.partialFile && paused.validator == "\"v1\"");
    CHECK(paused.container == 7 && paused.httpsOnly);
}

void TabsUnderPressure()
{
    using namespace summit::memory;
    for (const auto budget : { BudgetFor(Mode::Maximum, 4 * kGiB), PhoneBudgetFor(Mode::Maximum, 4 * kGiB, 6) }) {
        std::vector<Tab> tabs(9);
        for (size_t i = 0; i < tabs.size(); ++i) {
            tabs[i].tab.id = i + 1;
            tabs[i].tab.url = "https://news.example.com/";
            tabs[i].tab.lastUsed = 1;
            tabs[i].memory = kGiB;
        }
        tabs[0].tab.shown = true;
        tabs[1].tab.capturing = true;
        tabs[2].tab.editedForm = true;
        tabs[3].tab.downloading = true;
        tabs[4].tab.postPage = true;
        tabs[5].tab.offTheRecord = true;
        tabs[6].tab.url = "https://chat.work.example.com/";
        tabs[7].tab.discardable = false;
        tabs[8].memory = 32 * kMiB;
        const auto pressure = PressureOf(budget.hard, budget, Pressure::None);
        CHECK(pressure == Pressure::Hard);
        const auto chosen = TabsToUnload(tabs, 3600000, budget.hard, budget, pressure, { "work.example.com" });
        CHECK(chosen == std::vector<uint64_t> { 9 });
    }
}
}

int main()
{
    AddressAndSearch();
    ForgetAndRecover();
    PermissionLifetime();
    ReopenAndClear();
    InterruptedDownload();
    TabsUnderPressure();
    return failures ? 1 : 0;
}
