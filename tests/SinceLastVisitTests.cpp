// Since Last Visit (docs/since-last-visit.md): page keys, the visit compared
// with, forgetting, and the messages every front end answers with Handle().
#include "core/SinceLastVisit.h"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unistd.h>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

int main()
{
    CHECK(summit::sincelastvisit::GapLabel(5) == "5 minutes" && summit::sincelastvisit::GapLabel(120) == "2 hours"
        && summit::sincelastvisit::GapLabel(1440) == "1 day" && summit::sincelastvisit::GapLabel(720) == "12 hours");
    CHECK(summit::sincelastvisit::KeepLabel(7) == "1 week" && summit::sincelastvisit::KeepLabel(90) == "3 months"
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
    Store store(directory);
    const std::string key = "https://example.com/news";
    const int64_t t0 = 1'800'000'000'000;
    const int64_t gap = 30 * minute;

    // First visit: nothing to compare with.
    auto visit = store.Record(key, { 1, 2, 3 }, true, t0, gap);
    CHECK(visit.since == 0 && visit.fresh.empty() && store.Count() == 1);
    // A reload soon after: still nothing (no earlier visit yet), but what it
    // shows is remembered with the first load's.
    visit = store.Record(key, { 1, 2, 3, 4 }, true, t0 + minute, gap);
    CHECK(visit.since == 0 && visit.fresh.empty());
    // Back a day later: 5 and 6 are new; 4 came with the reload, so is known.
    visit = store.Record(key, { 5, 1, 2, 6, 3, 4 }, true, t0 + day, gap);
    CHECK(visit.since == t0 + minute && visit.known == 4);
    CHECK(visit.fresh == std::vector<uint32_t>({ 0, 3 }));
    // A reload keeps the same earlier visit, so the marks stay.
    visit = store.Record(key, { 5, 1, 2, 6, 3, 4 }, true, t0 + day + 5 * minute, gap);
    CHECK(visit.since == t0 + minute && visit.fresh == std::vector<uint32_t>({ 0, 3 }));
    // More of the page later in the same visit (first: false).
    visit = store.Record(key, { 5, 1, 2, 6, 3, 4, 7 }, false, t0 + day + 6 * minute, gap);
    CHECK(visit.since == t0 + minute && visit.fresh == std::vector<uint32_t>({ 0, 3, 6 }));
    // The next visit compares with that one, 7 included.
    visit = store.Record(key, { 8, 7, 5 }, true, t0 + 2 * day, gap);
    CHECK(visit.since == t0 + day + 6 * minute && visit.fresh == std::vector<uint32_t>({ 0 }));
    // Mark as Seen: what is there now is the earlier visit.
    CHECK(store.MarkSeen(key, { 8, 7, 5, 9 }, t0 + 2 * day + minute));
    visit = store.Record(key, { 8, 7, 5, 9 }, true, t0 + 2 * day + 2 * minute, gap);
    CHECK(visit.since == t0 + 2 * day + minute && visit.fresh.empty());
    // A clock set back counts as a new visit, never a negative gap.
    visit = store.Record(key, { 10 }, true, t0, gap);
    CHECK(visit.fresh == std::vector<uint32_t>({ 0 }));
    // Hash lists are capped.
    {
        std::vector<uint64_t> many;
        for (uint64_t i = 0; i < Store::kMaxHashes + 500; ++i) many.push_back(i + 100);
        store.Record("https://big.example/", many, true, t0, gap);
        visit = store.Record("https://big.example/", many, true, t0 + day, gap);
        CHECK(visit.known == Store::kMaxHashes && visit.fresh.size() == 500);
    }

    // Forgetting.
    store.Record("https://www.other.org/a", { 1 }, true, t0 + 3 * day, gap);
    store.Record("https://other.org/b", { 1 }, true, t0 + 3 * day, gap);
    store.Record("https://notother.org/c", { 1 }, true, t0 + 3 * day, gap);
    CHECK(store.Count() == 5);
    CHECK(store.ForgetSite("other.org") == 2 && store.Count() == 3);
    CHECK(store.ForgetVisitedBetween(t0 + 3 * day, t0 + 3 * day) == 1 && store.Count() == 2);
    // Not visited for keepDays: forgotten; then the oldest beyond the cap.
    store.Record("https://recent.example/", { 1 }, true, t0 + 100 * day, gap);
    CHECK(store.Prune(t0 + 100 * day, 30) == 2 && store.Count() == 1);
    store.Record("https://recent.example/2", { 1 }, true, t0 + 101 * day, gap);
    CHECK(store.Prune(t0 + 101 * day, 30, 1) == 1 && store.Count() == 1);
    CHECK(store.ForgetMatching([](const std::string& key, int64_t) { return key.find("recent.example") != std::string::npos; }) == 1);
    CHECK(store.Count() == 0);
    store.Record("https://a.example/", { 1 }, true, t0, gap);
    store.Record("https://b.example/", { 1 }, true, t0 + day, gap);
    CHECK(store.ForgetMatching([&](const std::string&, int64_t last) { return last >= t0 + day; }) == 1 && store.Count() == 1);
    store.ForgetAll();
    CHECK(store.Count() == 0);
    // Site data: the chosen sites; a time range; all but the kept sites. The
    // pages of a container (a partition) go with the profile's.
    CHECK(StoreKey("", "https://x.example/") == "https://x.example/");
    CHECK(StoreKey("container-3", "https://x.example/") == "container-3 https://x.example/");
    CHECK(KeyPage("container-3 https://x.example/") == "https://x.example/" && KeyPage("https://x.example/") == "https://x.example/");
    CHECK(KeyHost("container-3 https://www.x.example:8080/a b") == "www.x.example");
    CHECK(ContainerPartition(0).empty() && ContainerPartition(7) == "container-7");
    store.Record("https://www.one.example/", { 1 }, true, t0, gap);
    store.Record("container-2 https://one.example/", { 1 }, true, t0, gap);
    store.Record("https://two.example/", { 1 }, true, t0 + day, gap);
    store.Record("https://kept.example/", { 1 }, true, t0 + day, gap);
    CHECK(store.ForgetSiteData({ "one.example" }, 0) == 2 && store.Count() == 2);
    store.Record("https://one.example/", { 1 }, true, t0, gap);
    CHECK(store.ForgetSiteData({}, t0 + day, { "kept.example" }) == 1 && store.Count() == 2);
    CHECK(store.ForgetSiteData({}, 0, { "kept.example" }) == 1 && store.Count() == 1);
    CHECK(store.ForgetSiteData({}, 0) == 1 && store.Count() == 0);
    store.Record("container-2 https://recent.example/", { 1 }, true, t0, gap);
    CHECK(store.ForgetMatching([](const std::string& key, int64_t) { return key == "https://recent.example/"; }) == 1);
    // Damaged files are no page's and are cleared.
    store.Record(key, { 1 }, true, t0, gap);
    for (auto& entry : std::filesystem::recursive_directory_iterator(directory))
        if (entry.is_regular_file()) std::filesystem::resize_file(entry.path(), 10);
    visit = store.Record(key, { 1, 2 }, true, t0 + day, gap);
    CHECK(visit.since == 0);
    store.Record("https://damaged.example/", { 1 }, true, t0, gap);
    for (auto& entry : std::filesystem::recursive_directory_iterator(directory))
        if (entry.is_regular_file() && entry.path().extension() == ".slv") std::filesystem::resize_file(entry.path(), 3);
    CHECK(store.Prune(t0, 30) == 2 && store.Count() == 0);

    // Messages.
    summit::SinceLastVisitPreferences preferences;
    auto message = [](const std::string& type, const std::string& url, std::vector<uint64_t> hashes, bool first = true) {
        return json { { "type", type }, { "url", url }, { "hashes", hashes }, { "first", first } }.dump();
    };
    const std::string page = "https://site.example/article";
    auto reply = json::parse(Handle(store, preferences, page, message("visit", page, { 11, 12 }), t0, false).reply);
    CHECK(reply["on"] == true && reply["since"] == 0 && reply["style"] == "tint");
    reply = json::parse(Handle(store, preferences, page, message("visit", page, { 13, 11, 12 }), t0 + day, false).reply);
    CHECK(reply["since"] == t0 && reply["fresh"] == json::array({ 0 }) && reply["known"] == 2);
    // Hello: whether to read the page at all; records nothing.
    reply = json::parse(Handle(store, preferences, "https://hello.example/", R"({"type":"hello"})", t0, false).reply);
    CHECK(reply["on"] == true && reply["style"] == "tint" && store.Count() == 1);
    CHECK(json::parse(Handle(store, preferences, "https://hello.example/", R"({"type":"hello"})", t0, true).reply)["on"] == false);
    // A container's tab has its own memory of the page: the profile's visit
    // (fresh {0} above) is not the container's, nor the other way round.
    reply = json::parse(Handle(store, preferences, page, message("visit", page, { 13, 11, 12 }), t0 + day, false, "container-4").reply);
    CHECK(reply["since"] == 0 && store.Count() == 2);
    reply = json::parse(Handle(store, preferences, page, message("visit", page, { 14, 13 }), t0 + 2 * day, false, "container-4").reply);
    CHECK(reply["since"] == t0 + day && reply["fresh"] == json::array({ 0 }));
    // Clearing the last day's site data takes the container's (seen then),
    // not the profile's.
    CHECK(store.ForgetSiteData({}, t0 + 2 * day) == 1 && store.Count() == 1);
    // Private, Tor and off-the-record tabs: nothing answered, nothing kept.
    reply = json::parse(Handle(store, preferences, "https://private.example/", message("visit", "https://private.example/", { 1 }), t0, true).reply);
    CHECK(reply["on"] == false && store.Count() == 1);
    // Another origin's address in the message is not taken.
    Handle(store, preferences, page, message("visit", "https://evil.example/", { 1 }), t0 + 2 * day, false);
    CHECK(store.Count() == 1);
    // The page's own move within its origin is.
    Handle(store, preferences, page, message("visit", "https://site.example/other", { 1 }), t0 + 2 * day, false);
    CHECK(store.Count() == 2);
    // Pages that are not web pages, junk, a big message.
    CHECK(json::parse(Handle(store, preferences, "summit:history", message("visit", "summit:history", { 1 }), t0, false).reply)["on"] == false);
    CHECK(json::parse(Handle(store, preferences, page, "not json", t0, false).reply)["on"] == false);
    CHECK(json::parse(Handle(store, preferences, page, std::string(600 * 1024, ' '), t0, false).reply)["on"] == false);
    // Hashes that are not 53-bit whole numbers do not break anything (1.5
    // counts as 1, which the visit above had).
    reply = json::parse(Handle(store, preferences, page,
        R"({"type":"visit","first":true,"url":"https://site.example/article","hashes":[-1,"x",1.5,9007199254740991,null]})", t0 + 3 * day, false).reply);
    CHECK(reply["on"] == true && reply["fresh"] == json::array({ 0, 1, 3, 4 }));
    // Mark as Seen.
    reply = json::parse(Handle(store, preferences, page, message("seen", page, { 40, 41 }), t0 + 4 * day, false).reply);
    CHECK(reply["on"] == true);
    reply = json::parse(Handle(store, preferences, page, message("visit", page, { 40, 41 }), t0 + 4 * day + minute, false).reply);
    CHECK(reply["since"] == t0 + 4 * day && reply["fresh"].empty());
    // Turn Off for This Site: the site to save, and its pages go.
    auto outcome = Handle(store, preferences, "https://www.site.example/x", R"({"type":"off"})", t0, false);
    CHECK(outcome.turnOff == "site.example" && json::parse(outcome.reply)["on"] == false && store.Count() == 0);
    preferences.offSites.insert(outcome.turnOff);
    CHECK(!summit::SinceLastVisitOn(preferences, "news.site.example") && summit::SinceLastVisitOn(preferences, "othersite.example"));
    reply = json::parse(Handle(store, preferences, page, message("visit", page, { 1 }), t0, false).reply);
    CHECK(reply["on"] == false && store.Count() == 0);
    // Off everywhere.
    preferences.offSites.clear();
    preferences.enabled = false;
    CHECK(json::parse(Handle(store, preferences, page, message("visit", page, { 1 }), t0, false).reply)["on"] == false);
    // The gap and style choices come through.
    preferences.enabled = true;
    preferences.style = "count";
    preferences.gapMinutes = 5;
    Handle(store, preferences, page, message("visit", page, { 1 }), t0, false);
    reply = json::parse(Handle(store, preferences, page, message("visit", page, { 2 }), t0 + 6 * minute, false).reply);
    CHECK(reply["style"] == "count" && reply["since"] == t0 && reply["fresh"] == json::array({ 0 }));

    // Preferences in profile.json: nearest choices, unknown styles ignored.
    summit::Profile profile;
    profile.sinceLastVisit.enabled = false;
    profile.sinceLastVisit.style = "marks";
    profile.sinceLastVisit.gapMinutes = 120;
    profile.sinceLastVisit.keepDays = 365;
    profile.sinceLastVisit.offSites = { "example.com" };
    auto saved = json::parse(profile.Serialize());
    CHECK(saved["sinceLastVisit"]["style"] == "marks" && saved["sinceLastVisit"]["offSites"] == json::array({ "example.com" }));
    saved["sinceLastVisit"]["gapMinutes"] = 100;
    saved["sinceLastVisit"]["keepDays"] = 1000;
    saved["sinceLastVisit"]["style"] = "loud";
    saved["sinceLastVisit"]["offSites"] = json::array({ "https://www.example.org/page", 5 });
    std::string error;
    auto loaded = summit::Profile::FromJSON(saved, error);
    CHECK(error.empty());
    CHECK(!loaded.sinceLastVisit.enabled && loaded.sinceLastVisit.gapMinutes == 120 && loaded.sinceLastVisit.keepDays == 365);
    CHECK(loaded.sinceLastVisit.style == "tint" && loaded.sinceLastVisit.offSites == std::set<std::string>({ "example.org" }));
    saved.erase("sinceLastVisit");
    CHECK(summit::Profile::FromJSON(saved, error).sinceLastVisit == summit::SinceLastVisitPreferences() && error.empty());

    std::filesystem::remove_all(directory);
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::puts("since last visit tests passed");
    return failures ? 1 : 0;
}
