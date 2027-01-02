// Since Last Visit (docs/since-last-visit.md): page keys, tracking, the base
// compared with, forgetting, and the messages every front end answers with
// Handle().
#include "core/SinceLastVisit.h"
#include "TestPosix.h"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

int main()
{
    CHECK(summit::sincelastvisit::KeepLabel(0) == "Never" && summit::sincelastvisit::KeepLabel(90) == "3 months"
        && summit::sincelastvisit::KeepLabel(30) == "1 month" && summit::sincelastvisit::KeepLabel(365) == "1 year");
    using namespace summit::sincelastvisit;
    using json = nlohmann::json;
    constexpr int64_t minute = 60 * 1000, day = 24 * 60 * minute;

    // Page keys.
    CHECK(PageKey("https://Example.com/Path?q=1#frag") == "https://example.com/Path?q=1");
    CHECK(PageKey("https://example.com") == "https://example.com/");
    CHECK(PageKey("https://example.com?x=1") == "https://example.com/?x=1");
    CHECK(PageKey("http://example.com:80/a") == "http://example.com/a");
    CHECK(PageKey("https://example.com:443/a") == "https://example.com/a");
    CHECK(PageKey("https://example.com:8443/a") == "https://example.com:8443/a");
    CHECK(PageKey("https://example.com/a?utm_source=x&id=2&fbclid=y") == "https://example.com/a?id=2");
    CHECK(PageKey("https://example.com/a?utm_source=x") == "https://example.com/a");
    CHECK(PageKey("https://user:pass@example.com/").empty());
    CHECK(PageKey("file:///home/a.html").empty() && PageKey("summit:history").empty() && PageKey("about:blank").empty());
    CHECK(PageKey("https://" + std::string(5000, 'a') + ".com/").empty());
    CHECK(KeyHost("https://news.example.com:8443/x") == "news.example.com" && KeyHost("http://[::1]:8080/") == "[::1]");

    const auto directory = std::filesystem::temp_directory_path() / ("summit-slv-test-" + std::to_string(getpid()));
    std::filesystem::remove_all(directory);
    const std::string key = "https://example.com/news";
    const int64_t t0 = 1'800'000'000'000;

    // Files of the first version (every page visited, SLV1) are removed when
    // the folder is first read: those pages were never tracked.
    {
        std::filesystem::create_directories(directory / "ab");
        std::ofstream(directory / "ab" / "abababababababab.slv", std::ios::binary) << "SLV1 old page data that is long enough to have a header";
    }
    Store store(directory);
    CHECK(store.Count() == 0 && !std::filesystem::exists(directory / "ab" / "abababababababab.slv"));

    // Nothing is kept for a page that is not tracked.
    auto visit = store.Record(key, { 1, 2, 3 }, true, t0);
    CHECK(!visit.tracked && visit.fresh.empty() && store.Count() == 0 && !store.Tracked(key));
    CHECK(!store.MarkSeen(key, { 1 }, t0) && store.Count() == 0);
    // Track Changes: what the page shows then is what visits compare with.
    CHECK(store.Track(key, { 1, 2, 3 }, t0) && store.Tracked(key) && store.Count() == 1);
    visit = store.Record(key, { 1, 2, 3 }, true, t0 + minute);
    CHECK(visit.tracked && visit.since == t0 && visit.known == 3 && visit.fresh.empty());
    // Back a day later: 5 and 6 are new.
    visit = store.Record(key, { 5, 1, 2, 6, 3 }, true, t0 + day);
    CHECK(visit.since == t0 && visit.fresh == std::vector<uint32_t>({ 0, 3 }));
    // Every load compares with the same base until the person keeps tracking:
    // a reload, a later report and another day keep the marks.
    visit = store.Record(key, { 5, 1, 2, 6, 3 }, true, t0 + day + 5 * minute);
    CHECK(visit.since == t0 && visit.fresh == std::vector<uint32_t>({ 0, 3 }));
    visit = store.Record(key, { 5, 1, 2, 6, 3, 7 }, false, t0 + day + 6 * minute);
    CHECK(visit.fresh == std::vector<uint32_t>({ 0, 3, 5 }));
    visit = store.Record(key, { 8, 1 }, true, t0 + 2 * day);
    CHECK(visit.since == t0 && visit.fresh == std::vector<uint32_t>({ 0 }));
    // Keep Tracking: what is there now is the base.
    CHECK(store.MarkSeen(key, { 8, 1, 9 }, t0 + 2 * day + minute));
    visit = store.Record(key, { 8, 1, 9 }, true, t0 + 2 * day + 2 * minute);
    CHECK(visit.since == t0 + 2 * day + minute && visit.fresh.empty());
    // Pages: the last visited first.
    CHECK(store.Track("https://other.example/", { 1 }, t0 + 3 * day));
    auto pages = store.Pages();
    CHECK(pages.size() == 2 && pages[0].key == "https://other.example/" && pages[1].key == key
        && pages[1].since == t0 + 2 * day + minute && pages[1].lastVisit == t0 + 2 * day + 2 * minute);
    // Stop Tracking.
    CHECK(store.Untrack(key) && !store.Tracked(key) && store.Count() == 1);
    CHECK(!store.Record(key, { 1 }, true, t0 + 4 * day).tracked && store.Count() == 1);
    // A page tracked with no text yet: its next visit's blocks are the base.
    CHECK(store.Track("https://empty.example/", {}, t0));
    visit = store.Record("https://empty.example/", { 4, 5 }, true, t0 + day);
    CHECK(visit.tracked && visit.since == 0 && visit.fresh.empty());
    visit = store.Record("https://empty.example/", { 4, 5, 6 }, true, t0 + 2 * day);
    CHECK(visit.since == t0 + day && visit.fresh == std::vector<uint32_t>({ 2 }));
    // The tracked pages are read again by another store of the same folder.
    CHECK(Store(directory).Tracked("https://empty.example/") && Store(directory).Count() == 2);
    store.ForgetAll();
    // Hash lists are capped.
    {
        std::vector<uint64_t> many;
        for (uint64_t i = 0; i < Store::kMaxHashes + 500; ++i) many.push_back(i + 100);
        store.Track("https://big.example/", many, t0);
        visit = store.Record("https://big.example/", many, true, t0 + day);
        CHECK(visit.known == Store::kMaxHashes && visit.fresh.size() == 500);
        store.Untrack("https://big.example/");
    }

    // Forgetting.
    store.Track(key, { 1 }, t0 + 2 * day);
    store.Track("https://www.other.org/a", { 1 }, t0 + 3 * day);
    store.Track("https://other.org/b", { 1 }, t0 + 3 * day);
    store.Track("https://notother.org/c", { 1 }, t0 + 3 * day);
    CHECK(store.Count() == 4);
    CHECK(store.ForgetSite("other.org") == 2 && store.Count() == 2 && !store.Tracked("https://other.org/b"));
    CHECK(store.ForgetVisitedBetween(t0 + 3 * day, t0 + 3 * day) == 1 && store.Count() == 1);
    // Not visited for keepDays: forgotten; 0 keeps them; then the oldest
    // beyond the cap.
    store.Track("https://recent.example/", { 1 }, t0 + 100 * day);
    CHECK(store.Prune(t0 + 100 * day, 0) == 0 && store.Count() == 2);
    CHECK(store.Prune(t0 + 100 * day, 30) == 1 && store.Count() == 1);
    store.Track("https://recent.example/2", { 1 }, t0 + 101 * day);
    CHECK(store.Prune(t0 + 101 * day, 30, 1) == 1 && store.Count() == 1 && store.Tracked("https://recent.example/2"));
    CHECK(store.ForgetMatching([](const std::string& key, int64_t) { return key.find("recent.example") != std::string::npos; }) == 1);
    CHECK(store.Count() == 0);
    store.Track("https://a.example/", { 1 }, t0);
    store.Track("https://b.example/", { 1 }, t0 + day);
    CHECK(store.ForgetMatching([&](const std::string&, int64_t last) { return last >= t0 + day; }) == 1 && store.Count() == 1);
    store.ForgetAll();
    CHECK(store.Count() == 0 && !store.Tracked("https://a.example/"));
    // Site data: the chosen sites; a time range; all but the kept sites. The
    // pages of a container (a partition) go with the profile's.
    CHECK(StoreKey("", "https://x.example/") == "https://x.example/");
    CHECK(StoreKey("container-3", "https://x.example/") == "container-3 https://x.example/");
    CHECK(KeyPage("container-3 https://x.example/") == "https://x.example/" && KeyPage("https://x.example/") == "https://x.example/");
    CHECK(KeyHost("container-3 https://www.x.example:8080/a b") == "www.x.example");
    CHECK(ContainerPartition(0).empty() && ContainerPartition(7) == "container-7");
    store.Track("https://www.one.example/", { 1 }, t0);
    store.Track("container-2 https://one.example/", { 1 }, t0);
    store.Track("https://two.example/", { 1 }, t0 + day);
    store.Track("https://kept.example/", { 1 }, t0 + day);
    CHECK(store.ForgetSiteData({ "one.example" }, 0) == 2 && store.Count() == 2);
    store.Track("https://one.example/", { 1 }, t0);
    CHECK(store.ForgetSiteData({}, t0 + day, { "kept.example" }) == 1 && store.Count() == 2);
    CHECK(store.ForgetSiteData({}, 0, { "kept.example" }) == 1 && store.Count() == 1);
    CHECK(store.ForgetSiteData({}, 0) == 1 && store.Count() == 0);
    store.Track("container-2 https://recent.example/", { 1 }, t0);
    CHECK(store.ForgetMatching([](const std::string& key, int64_t) { return key == "https://recent.example/"; }) == 1);
    // Damaged files are no page's and are cleared.
    store.Track(key, { 1 }, t0);
    store.Track("https://damaged.example/", { 1 }, t0);
    for (auto& entry : std::filesystem::recursive_directory_iterator(directory))
        if (entry.is_regular_file() && entry.path().extension() == ".slv") std::filesystem::resize_file(entry.path(), 10);
    CHECK(!store.Record(key, { 1, 2 }, true, t0 + day).tracked);
    CHECK(store.Prune(t0, 30) == 2 && store.Count() == 0);

    // Messages.
    summit::SinceLastVisitPreferences preferences;
    auto message = [](const std::string& type, const std::string& url, std::vector<uint64_t> hashes, bool first = true) {
        return json { { "type", type }, { "url", url }, { "hashes", hashes }, { "first", first } }.dump();
    };
    auto handle = [&](const std::string& tab, const std::string& text, int64_t now, bool unrecorded = false, std::string_view partition = {}) {
        return json::parse(Handle(store, preferences, tab, text, now, unrecorded, partition).reply);
    };
    auto trackResult = [](const std::string& url, std::vector<uint64_t> hashes) { return json { { "url", url }, { "hashes", hashes } }.dump(); };
    const std::string page = "https://site.example/article";
    // Untracked: hello says so, a visit keeps nothing, Keep Tracking does nothing.
    auto reply = handle(page, R"({"type":"hello"})", t0);
    CHECK(reply["on"] == true && reply["tracked"] == false && reply["style"] == "tint");
    reply = handle(page, message("visit", page, { 11, 12 }), t0);
    CHECK(reply["on"] == true && reply["tracked"] == false && store.Count() == 0);
    CHECK(handle(page, message("seen", page, { 11 }), t0)["tracked"] == false && store.Count() == 0);
    // The page cannot track itself: only the browser's menus do.
    CHECK(handle(page, message("track", page, { 11 }), t0)["on"] == false && store.Count() == 0);
    // Track Changes, with the track script's result (as text, or as a JSON
    // string the way some engines hand it over).
    CHECK(CanTrack(preferences, page, false) && !CanTrack(preferences, page, true) && !CanTrack(preferences, "summit:history", false));
    CHECK(!IsTracked(store, page));
    CHECK(TrackPage(store, preferences, page, trackResult(page + "#comments", { 11, 12 }), t0, false));
    CHECK(IsTracked(store, page + "?utm_source=feed") && store.Count() == 1);
    reply = handle(page, R"({"type":"hello"})", t0);
    CHECK(reply["tracked"] == true);
    reply = handle(page, message("visit", page, { 13, 11, 12 }), t0 + day);
    CHECK(reply["tracked"] == true && reply["since"] == t0 && reply["fresh"] == json::array({ 0 }) && reply["known"] == 2);
    const std::string other = "https://site.example/other";
    CHECK(TrackPage(store, preferences, page, json(trackResult(other, { 1 })).dump(), t0, false) && IsTracked(store, other));
    CHECK(UntrackPage(store, other) && !IsTracked(store, other) && store.Count() == 1);
    // Not for private tabs, other origins, pages that are not web pages, junk.
    CHECK(!TrackPage(store, preferences, page, trackResult(page, { 1 }), t0, true));
    CHECK(!TrackPage(store, preferences, "summit:history", trackResult("summit:history", { 1 }), t0, false));
    CHECK(TrackPage(store, preferences, page, trackResult("https://evil.example/", { 1 }), t0, false)
        && !IsTracked(store, "https://evil.example/") && store.Count() == 1);
    CHECK(!TrackPage(store, preferences, page, "not json", t0, false) && store.Count() == 1);
    // A container's tab has its own tracked pages: the profile's is not the
    // container's, nor the other way round.
    CHECK(handle(page, R"({"type":"hello"})", t0, false, "container-4")["tracked"] == false);
    CHECK(!IsTracked(store, page, "container-4"));
    CHECK(TrackPage(store, preferences, page, trackResult(page, { 13 }), t0 + day, false, "container-4") && store.Count() == 2);
    reply = handle(page, message("visit", page, { 14, 13 }), t0 + 2 * day, false, "container-4");
    CHECK(reply["since"] == t0 + day && reply["fresh"] == json::array({ 0 }));
    // Clearing the last day's site data takes the container's (visited
    // then), not the profile's.
    CHECK(store.ForgetSiteData({}, t0 + 2 * day) == 1 && store.Count() == 1);
    // Private, Tor and off-the-record tabs: nothing answered, nothing kept.
    CHECK(handle(page, R"({"type":"hello"})", t0, true)["on"] == false);
    // Another origin's address in a message is not taken; the page's own move
    // within its origin is.
    CHECK(handle(page, message("hello", "https://evil.example/", {}), t0)["tracked"] == true);
    CHECK(handle(page, message("hello", other, {}), t0)["tracked"] == false);
    // Pages that are not web pages, junk, a big message.
    CHECK(handle("summit:history", message("visit", "summit:history", { 1 }), t0)["on"] == false);
    CHECK(handle(page, "not json", t0)["on"] == false);
    CHECK(handle(page, std::string(600 * 1024, ' '), t0)["on"] == false);
    // Hashes that are not 53-bit whole numbers do not break anything (1.5
    // counts as 1, which the base has: the other origin's result above
    // tracked the tab's own page again, with { 1 }).
    reply = handle(page, R"({"type":"visit","first":true,"url":"https://site.example/article","hashes":[-1,"x",1.5,9007199254740991,11]})", t0 + 3 * day);
    CHECK(reply["on"] == true && reply["fresh"] == json::array({ 0, 1, 3, 4 }));
    // Keep Tracking.
    reply = handle(page, message("seen", page, { 40, 41 }), t0 + 4 * day);
    CHECK(reply["on"] == true && reply["tracked"] == true);
    reply = handle(page, message("visit", page, { 40, 41 }), t0 + 4 * day + minute);
    CHECK(reply["since"] == t0 + 4 * day && reply["fresh"].empty());
    // Stop Tracking.
    reply = handle(page, R"({"type":"untrack"})", t0 + 5 * day);
    CHECK(reply["on"] == true && reply["tracked"] == false && store.Count() == 0);
    CHECK(handle(page, message("visit", page, { 40 }), t0 + 5 * day)["tracked"] == false && store.Count() == 0);
    // Off everywhere: no menu item, no answers.
    preferences.enabled = false;
    CHECK(!CanTrack(preferences, page, false) && !TrackPage(store, preferences, page, trackResult(page, { 1 }), t0, false));
    CHECK(handle(page, R"({"type":"hello"})", t0)["on"] == false);
    // The style choice comes through.
    preferences.enabled = true;
    preferences.style = "count";
    CHECK(TrackPage(store, preferences, page, trackResult(page, { 1 }), t0, false));
    reply = handle(page, message("visit", page, { 2 }), t0 + 6 * minute);
    CHECK(reply["style"] == "count" && reply["since"] == t0 && reply["fresh"] == json::array({ 0 }));

    // Preferences in profile.json: nearest choices, unknown styles ignored,
    // the first version's choices dropped.
    summit::Profile profile;
    profile.sinceLastVisit.enabled = false;
    profile.sinceLastVisit.style = "marks";
    profile.sinceLastVisit.keepDays = 365;
    auto saved = json::parse(profile.Serialize());
    CHECK(saved["sinceLastVisit"]["style"] == "marks" && saved["sinceLastVisit"]["keepDays"] == 365
        && !saved["sinceLastVisit"].contains("offSites") && !saved["sinceLastVisit"].contains("gapMinutes"));
    saved["sinceLastVisit"]["keepDays"] = 1000;
    saved["sinceLastVisit"]["style"] = "loud";
    saved["sinceLastVisit"]["gapMinutes"] = 100;
    saved["sinceLastVisit"]["offSites"] = json::array({ "https://www.example.org/page", 5 });
    std::string error;
    auto loaded = summit::Profile::FromJSON(saved, error);
    CHECK(error.empty());
    CHECK(!loaded.sinceLastVisit.enabled && loaded.sinceLastVisit.keepDays == 365 && loaded.sinceLastVisit.style == "tint");
    saved["sinceLastVisit"]["keepDays"] = 7;
    CHECK(summit::Profile::FromJSON(saved, error).sinceLastVisit.keepDays == 30);
    saved["sinceLastVisit"]["keepDays"] = 0;
    CHECK(summit::Profile::FromJSON(saved, error).sinceLastVisit.keepDays == 0);
    saved.erase("sinceLastVisit");
    CHECK(summit::Profile::FromJSON(saved, error).sinceLastVisit == summit::SinceLastVisitPreferences() && error.empty());
    CHECK(summit::SinceLastVisitPreferences().keepDays == 0);

    // Containers: one that is deleted, and those an older version deleted.
    {
        const auto folder = directory / "containers-test";
        const auto file = folder / "containers.json";
        std::filesystem::create_directories(folder);
        const auto write = [&](const std::string& text) { std::ofstream(file) << text; };
        const auto keys = [](const Store& pages) {
            std::set<std::string> result;
            for (const auto& page : pages.Pages()) result.insert(page.key);
            return result;
        };
        Store pages(folder / "pages");
        const std::string url = "https://a.example/";
        const std::set<std::string> all { url, "container-1 " + url, "container-3 " + url, "container-30 " + url, "container-31 " + url };
        for (const auto& each : all) CHECK(pages.Track(each, { 1 }, t0));
        CHECK(!ReadContainerList(file) && !ReadContainerList(folder));
        const std::string whole = R"({"version":1,"next":31,"identities":[{"id":1,"name":"Personal"}],"removed":[]})";
        for (const auto& bad : { std::string(), whole.substr(0, 50), std::string("[]"), std::string(R"({"version":2,"next":31,"identities":[{"id":1}]})"),
                 std::string(R"({"next":31,"identities":[]})"), std::string(R"({"version":1,"identities":[]})"), std::string(R"({"version":1,"next":31})"),
                 std::string(R"({"version":1,"next":31,"identities":[{"id":1},{"id":"3"}]})") }) {
            write(bad);
            CHECK(!ReadContainerList(file));
        }
        write(whole);
        for (const auto* aside : { ".bad", ".unreadable" }) {
            const auto lost = file.string() + aside;
            std::ofstream(lost) << "x";
            CHECK(!ReadContainerList(file));
            std::filesystem::remove(lost);
        }
        const auto list = ReadContainerList(file);
        CHECK(list && list->next == 31 && list->containers == std::set<uint64_t> { 1 });
        // 31 was made after the list was read.
        CHECK(list && pages.ForgetGoneContainers(*list) == 2 && keys(pages) == std::set<std::string>({ url, "container-1 " + url, "container-31 " + url }));
        CHECK(pages.ForgetContainer(1) == 1 && !pages.ForgetContainer(0) && keys(pages) == std::set<std::string>({ url, "container-31 " + url }));
    }

    std::filesystem::remove_all(directory);
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::puts("since last visit tests passed");
    return failures ? 1 : 0;
}
