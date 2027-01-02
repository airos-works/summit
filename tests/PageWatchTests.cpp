// Watched pages (#1376): src/core/PageWatch.h. With "script KIND [WORDS]" it
// prints the script for tests/page-watch.mjs.
#include "core/OwnConnections.h"
#include "core/PageWatch.h"
#include "core/Profile.h"
#include "core/SpaceLock.h"
#include "TestPosix.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <nlohmann/json.hpp>

using namespace summit;
using namespace summit::pagewatch;
namespace fs = std::filesystem;
using json = nlohmann::json;

static unsigned checks = 0;
static void Check(bool value, const std::string& label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

static const SinceLastVisitPreferences kOn;
constexpr int64_t kNow = 1800000000, kHour = 3600;

static std::string Value(const std::string& url, std::vector<uint64_t> hashes, json more = json::object())
{
    json value { { "url", url }, { "title", "Secret title" }, { "hashes", hashes }, { "password", false } };
    if (more.is_object()) value.update(more);
    return value.dump();
}

static std::string Files(const fs::path& directory)
{
    std::string all;
    for (const auto& entry : fs::recursive_directory_iterator(directory)) {
        if (!entry.is_regular_file()) continue;
        std::ifstream file(entry.path(), std::ios::binary);
        all.append(std::istreambuf_iterator<char>(file), {});
    }
    return all;
}

struct Place {
    fs::path root = fs::temp_directory_path() / ("summit-watch-test-" + std::to_string(getpid()) + "-" + std::to_string(++number));
    sincelastvisit::Store pages { root / "since-last-visit" };
    Watches watches { pages };
    Around around { kOn };
    ~Place() { fs::remove_all(root); }

    // A page whose next check is at now gives this.
    std::optional<News> Visit(int64_t now, const std::string& value, int status = 200, bool loaded = true)
    {
        const auto watch = watches.Take(now, around);
        Check(watch.has_value(), "a page is due at " + std::to_string(now));
        return watches.Finish(*watch, { loaded, status, value }, now);
    }
    static inline int number = 0;
};
static const std::string kPage = "https://shop.test/item";

static void Pages()
{
    Check(CanWatch(kOn, kPage + "#part", false) && CanWatch(kOn, "http://8.8.8.8/", false) && CanWatch(kOn, "https://[2606:4700::1]/", false), "ordinary pages");
    Check(!CanWatch(kOn, kPage, true), "no private or Tor tab");
    SinceLastVisitPreferences off;
    off.enabled = false;
    Check(!CanWatch(off, kPage, false), "not with Since Last Visit off");
    for (const char* url : { "http://localhost/", "http://localhost:8080/", "http://router/", "http://printer.local/", "http://nas.lan./", "http://a.home.arpa/", "http://x.internal/", "http://127.0.0.1/",
             "http://10.1.2.3/", "http://172.16.0.1/", "http://192.168.1.1/", "http://169.254.1.1/", "http://100.64.0.1/", "http://0.0.0.0/", "http://[::1]/", "http://[fe80::1]/", "http://[fd00::1]/",
             "http://[::ffff:192.168.1.1]/", "http://2130706433/", "http://127.1/", "file:///etc/passwd", "summit:history", "about:blank", "https://me:word@shop.test/", "https://app.test/#/route", "https://app.test/#!/route", "" })
        Check(!CanWatch(kOn, url, false), std::string("not watched: ") + url);

    Place place;
    Check(place.watches.Start(kOn, "http://192.168.1.1/", 0, "", 1, {}, Value("http://192.168.1.1/", { 1 }), kNow, false) == Started::No
        && place.watches.Start(kOn, kPage, 0, "", 1, {}, Value(kPage, { 1 }), kNow, true) == Started::No && !fs::exists(place.root), "refused, and nothing written");
    Check(place.watches.Start(kOn, kPage, 0, "", 5, {}, Value(kPage, { 1 }), kNow, false) == Started::No, "an odd time");
    Check(place.watches.Start(kOn, kPage, 0, "", 1, {}, Value("https://other.test/", { 1 }), kNow, false) == Started::No && place.watches.Start(kOn, kPage, 0, "", 1, {}, "junk", kNow, false) == Started::No, "another page's value");
    Check(!place.watches.NextDue() && !place.watches.Take(kNow, place.around) && place.watches.List().empty() && !fs::exists(place.root), "nothing watched, nothing done");
}

static void Changes()
{
    Place place;
    Check(place.watches.Start(kOn, kPage + "?utm_source=x#top", 0, "", 6, {}, Value(kPage, { 1, 2, 3 }), kNow, false) == Started::Yes, "watched");
    Check(place.pages.Tracked(kPage) && place.watches.Find(kPage, 0) && !place.watches.Find(kPage, 3), "and tracked");
    Check(place.watches.NextDue() == kNow + 6 * kHour && !place.watches.Take(kNow + 6 * kHour - 1, place.around), "not before its time");
    int64_t now = kNow + 6 * kHour;
    Check(!place.Visit(now, Value(kPage, { 1, 2, 3 })), "the same");
    Check(ResultText(place.watches.List()[0]) == "No change" && place.watches.List()[0].checked == now && !place.watches.Take(now + 5 * kHour, place.around), "kept, and the next time");
    now += 6 * kHour;
    auto news = place.Visit(now, Value(kPage, { 1, 2, 3, 4 }));
    Check(news && news->what == News::What::Changed && news->title == "Secret title" && Notice({}, *news).title == "shop.test has changed", "changed");
    Check(!place.Visit(now += 6 * kHour, Value(kPage, { 1, 2, 3, 4 })), "told once");
    Check(!place.Visit(now += 6 * kHour, Value(kPage, { 1, 2, 3 })) && !place.Visit(now += 6 * kHour, Value(kPage, { 4, 1, 2, 3 })), "also when it went and came back");
    Check(place.Visit(now += 6 * kHour, Value(kPage, { 1, 2, 3, 4, 5 })).has_value(), "another one");
    // A visit by the person who keeps tracking: that is the new base.
    Check(place.pages.MarkSeen(kPage, { 1, 2, 3, 4, 5 }, now * 1000) && !place.Visit(now += 6 * kHour, Value(kPage, { 1, 2, 3, 4, 5 })), "seen");

    // No text in any file, nor the title; the words that were typed are.
    const auto files = Files(place.root);
    Check(files.find("Secret") == files.npos && files.find(kPage) != files.npos, "no text is kept");

    // Changes from before it was watched aren't told.
    Place old;
    Check(old.pages.Track(kPage, { 1 }, 5), "tracked already");
    Check(old.watches.Start(kOn, kPage, 0, "", 1, {}, Value(kPage, { 1, 2 }), kNow, false) == Started::Yes && !old.Visit(kNow + kHour, Value(kPage, { 1, 2 })) && old.Visit(kNow + 2 * kHour, Value(kPage, { 1, 2, 3 })),
        "what it had when it was chosen");
}

static void Conditions()
{
    Place place;
    const auto start = [&](Condition condition, json more) { return place.watches.Start(kOn, kPage, 0, "", 1, condition, Value(kPage, { 1 }, more), kNow, false); };
    Check(start({ Kind::Appears, "  " }, {}) == Started::No && start({ Kind::Below, "", 0 }, { { "price", 5 } }) == Started::No && start({ Kind::Below, "", 9 }, {}) == Started::NoPrice, "odd conditions");
    Check(start({ Kind::Appears, "in stock" }, { { "has", false } }) == Started::Yes, "a text");
    Check(Files(place.root).find("in stock") != std::string::npos, "the words are kept");
    int64_t now = kNow;
    Check(!place.Visit(now += kHour, Value(kPage, { 1, 2 }, { { "has", false } })), "another change isn't told");
    const auto news = place.Visit(now += kHour, Value(kPage, { 1, 2 }, { { "has", true } }));
    Check(news && news->what == News::What::Met && Notice({}, *news).title == "“in stock” is on shop.test", "it appeared");
    Check(!place.Visit(now += kHour, Value(kPage, { 1 }, { { "has", true } })), "told once");
    Check(!place.Visit(now += kHour, Value(kPage, { 1 }, { { "has", false } })) && place.Visit(now += kHour, Value(kPage, { 1 }, { { "has", true } })), "and when it is so again");

    Check(start({ Kind::Disappears, "sold out" }, { { "has", false } }) == Started::AlreadySo && start({ Kind::Disappears, "sold out" }, { { "has", true } }) == Started::Yes, "a text that disappears");
    Check(!place.Visit(kNow + kHour, Value(kPage, { 1 }, { { "has", true } })) && place.Visit(kNow + 2 * kHour, Value(kPage, { 1 }, { { "has", false } })), "it is gone");

    Check(start({ Kind::Below, "", 900 }, { { "price", "€ 1.299,00" } }) == Started::Yes, "a price");
    Check(!place.Visit(kNow + kHour, Value(kPage, { 1 }, { { "price", 900 } })), "not below");
    const auto below = place.Visit(kNow + 2 * kHour, Value(kPage, { 1 }, { { "price", "899,99 €" } }));
    Check(below && Notice({}, *below).title == "The price on shop.test is below 900", "below");
    Check(!place.Visit(kNow + 3 * kHour, Value(kPage, { 1 })) && ResultText(place.watches.List()[0]) == "No price found", "no price is a failure");

    for (const auto& [text, amount] : std::vector<std::pair<const char*, double>> { { "1.299,95 €", 1299.95 }, { "$1,299.95", 1299.95 }, { "1299", 1299 }, { "€ 1.299", 1299 }, { "1,299", 1299 }, { "12,5", 12.5 }, { "0.125", 0.125 },
             { "CHF 1’299.00", 1299 }, { "1 299,00 kr", 1299 }, { "1\xc2\xa0""299 zł", 1299 }, { "1\xe2\x80\xaf""299,50 €", 1299.5 }, { "1.299.000 ₫", 1299000 }, { "12,34,567.50", 1234567.5 }, { "$5.", 5 }, { "19.99 - 29.99", 19.99 } }) {
        const auto read = ParseAmount(text);
        Check(read && std::abs(*read - amount) < 0.001, std::string(text) + " " + (read ? std::to_string(*read) : "none"));
    }
    Check(!ParseAmount("") && !ParseAmount("free") && !ParseAmount(std::string(50, '9')), "no amount");
}

static void Failures()
{
    Place place;
    Check(place.watches.Start(kOn, kPage, 0, "", 1, {}, Value(kPage, { 1 }), kNow, false) == Started::Yes, "watched");
    const std::vector<std::pair<std::string, int>> bad { { "", 0 }, { Value(kPage, { 9 }), 500 }, { Value("https://other.test/", { 9 }), 200 }, { Value(kPage, { 9 }, { { "password", true } }), 200 },
        { Value("https://shop.test/login?next=item", { 9 }), 200 }, { Value(kPage, {}), 200 }, { Value("http://192.168.1.1/", { 9 }), 200 }, { Value(kPage, { 9 }), 404 } };
    const std::vector<std::string> says { "The page didn’t load", "The page didn’t load", "The address leads to another site", "The site asks to sign in", "The site asks to sign in", "The page didn’t load", "The address leads to another site", "The page didn’t load" };
    int told = 0;
    int64_t last = kNow;
    for (size_t i = 0; i < bad.size(); ++i) {
        const auto due = place.watches.NextDue();
        Check(due - last >= (i ? std::min<int64_t>(kHour << i, 7 * 24 * kHour) : kHour), "longer and longer");
        const auto news = place.Visit(due, bad[i].first, bad[i].second);
        Check(ResultText(place.watches.List()[0]) == says[i], says[i]);
        if (news) {
            ++told;
            Check(news->what == News::What::Failing && i == 5 && Notice({}, *news).body == "The page didn’t load, 6 times in a row.", "after six");
        }
        last = due;
    }
    Check(told == 1, "told once");
    const auto due = place.watches.NextDue();
    Check(!place.Visit(due, Value("https://www.shop.test/item2", { 1 })) && place.watches.NextDue() == due + kHour && !place.watches.List()[0].failures, "and back to its time");

    // A page that had a field for a password when it was chosen.
    Place login;
    Check(login.watches.Start(kOn, kPage, 0, "", 1, {}, Value(kPage, { 1 }, { { "password", true } }), kNow, false) == Started::Yes && login.Visit(kNow + kHour, Value(kPage, { 2 }, { { "password", true } })), "is no page to sign in");
}

static void Starters()
{
    Place place;
    for (const char* url : { "https://a.test/", "https://b.test/" })
        Check(place.watches.Start(kOn, url, 0, "", 1, {}, Value(url, { 1 }), kNow, false) == Started::Yes, "watched");
    // Another process.
    sincelastvisit::Store pages { place.root / "since-last-visit" };
    Watches job { pages };
    int64_t now = kNow + kHour;
    const auto first = place.watches.Take(now, place.around);
    Check(first && !job.Take(now, place.around) && !place.watches.Take(now, place.around), "one page at a time, and one starter for it");
    auto forged = *first;
    forged.claim = "x";
    Check(!job.Finish(forged, { true, 200, Value(first->Address(), { 2 }) }, now) && !job.Take(now, place.around), "only who has it finishes it");
    // Broken off.
    place.watches.Interrupted(*first);
    Check(place.watches.Find(first->Address(), 0)->failures == 0 && place.watches.Find(first->Address(), 0)->checked == kNow, "neither a change nor a failure");
    Check(!place.watches.Finish(*first, { true, 200, Value(first->Address(), { 2 }) }, now), "and too late now");
    const auto second = job.Take(now, place.around);
    Check(second && second->key != first->key, "the other page");
    Check(job.Finish(*second, { true, 200, Value(second->Address(), { 2 }) }, now).has_value() && !place.watches.Take(now, place.around), "an hour between two tries");
    now += kHour;
    const auto again = job.Take(now, place.around);
    Check(again && again->key == first->key, "then again");
    // That one crashed: after some minutes the others go on.
    Check(!place.watches.Take(now + 60, place.around) && place.watches.Take(now + 600, place.around)->key == second->key, "a claim ends");
    Check(!job.Finish(*again, { true, 200, "" }, now + 700) || true, "late");

    // What is around.
    Place quiet;
    Check(quiet.watches.Start(kOn, kPage, 3, "", 1, {}, Value(kPage, { 1 }), kNow, false) == Started::Yes, "in a container");
    now = kNow + kHour;
    SinceLastVisitPreferences off;
    off.enabled = false;
    Check(!quiet.watches.Take(now, { off }) && !quiet.watches.Take(now, { kOn, true }) && !quiet.watches.Take(now, { kOn, false, true }), "off, metered, saving energy");
    SetOwnConnectionChoices({ .enabled = false });
    Check(!quiet.watches.Take(now, { kOn }), "the main switch");
    SetOwnConnectionChoices({ .off = { kConnection } });
    Check(!quiet.watches.Take(now, { kOn }), "its own switch");
    SetOwnConnectionChoices({});
    SetOnlyTorWindows(true);
    Check(!quiet.watches.Take(now, { kOn }), "only Tor windows");
    SetOnlyTorWindows(false);
    Check(PendingOwnConnections({ .acceptedSchema = 1 }).empty(), "nobody is asked about it");
    Check(quiet.watches.Take(now, { kOn, false, false, [](uint32_t id) { return id == 3; } })->container == 3, "its container is there");
    Check(!quiet.watches.Take(now + 2 * kHour, { kOn, false, false, [](uint32_t) { return false; } }) && quiet.watches.List().empty(), "a deleted container ends it");
}

static void Ends()
{
    const auto watched = [](Place& place, uint32_t container = 0) {
        Check(place.watches.Start(kOn, kPage, container, "", 1, {}, Value(kPage, { 1 }), kNow, false) == Started::Yes, "watched");
        Check(place.watches.List().size() == 1, "listed");
    };
    const auto gone = [](Place& place, const std::string& what) {
        // At once, not when the list is read next.
        Check(Files(place.root).find("shop.test") == std::string::npos, what + ", on the disk");
        Check(place.watches.List().empty() && !place.watches.NextDue() && Files(place.root).find("shop.test") == std::string::npos, what);
    };
    { Place place; watched(place); place.pages.ForgetAll(); gone(place, "the history cleared"); }
    { Place place; watched(place); place.pages.ForgetSite("shop.test"); gone(place, "the site forgotten"); }
    { Place place; watched(place); place.pages.ForgetSiteData({}, 0); gone(place, "its data cleared"); }
    { Place place; watched(place); place.pages.ForgetVisitedBetween((kNow - 60) * 1000, (kNow + 60) * 1000); gone(place, "that hour cleared"); }
    { Place place; watched(place); place.pages.Untrack(kPage); gone(place, "not tracked any more"); }
    { Place place; watched(place, 3); Check(!place.pages.ForgetContainer(30) && !place.pages.ForgetContainer(0) && place.pages.ForgetContainer(3) == 1, "one container"); gone(place, "the container deleted"); }
    {
        Place place;
        watched(place);
        // While it is checked.
        const auto watch = place.watches.Take(kNow + kHour, place.around);
        place.pages.ForgetAll();
        Check(!place.watches.Finish(*watch, { true, 200, Value(kPage, { 2 }) }, kNow + kHour), "nothing told of a page that was forgotten meanwhile");
        gone(place, "and it doesn't come back");
    }
    {
        Place place;
        watched(place);
        Check(!place.pages.Prune((kNow + 1000 * 24 * kHour) * 1000, 30) && place.watches.Stop(kPage) && !place.watches.Stop(kPage) && place.pages.Tracked(kPage), "kept while watched; stopped, still tracked");
        Check(place.pages.Prune((kNow + 1000 * 24 * kHour) * 1000, 30) == 1, "then as others");
    }
    {
        Place place;
        watched(place);
        std::ofstream(place.root / "since-last-visit" / "watch" / "0123456789abcdef.json") << "{\"version\":1,\"key\":\"http://10.0.0.1/\"}";
        std::ofstream(place.root / "since-last-visit" / "watch" / "x.json") << "junk";
        Check(place.watches.List().size() == 1, "odd files are no watches");
    }
}

static void Locked()
{
    Profile profile;
    std::string home;
    const auto work = AddSpace(profile.spaces, "Work", "", "", &home);
    Check(spacelock::AddLock(profile, work), "a lock");
    for (const auto what : { News::What::Changed, News::What::Met, News::What::Failing })
        for (const auto kind : { Kind::Change, Kind::Appears, Kind::Disappears, Kind::Below }) {
            News news { what, {}, "Secret title" };
            news.watch.key = kPage;
            news.watch.space = work;
            news.watch.condition = { kind, "in stock", 900 };
            news.watch.result = "sign-in";
            auto notice = Notice(profile, news);
            for (const char* word : { "shop", "Secret", "stock", "900", "item", "Work" })
                Check((notice.title + notice.body).find(word) == std::string::npos, std::string("a locked space: ") + word);
            Check(notice.locked && !MayShow(profile, news.watch), "locked");
            spacelock::Unlock(profile, work, 1);
            notice = Notice(profile, news);
            Check(!notice.locked && notice.title.find("shop.test") != std::string::npos && MayShow(profile, news.watch), "unlocked");
            spacelock::LockAll(profile);
            news.watch.space = home;
            Check(!Notice(profile, news).locked, "another space");
            news.watch.space = "";
            Check(Notice(profile, news).locked, "an unknown one");
        }
    Check(ConditionLabel({ Kind::Below, "", 12.5 }) == "When the price is below 12.50" && HoursLabel(6) == "Every 6 hours" && HoursLabel(168) == "Every week", "labels");
}

int main(int count, char** arguments)
{
    if (count > 2 && std::string(arguments[1]) == "script") {
        std::string words = count > 3 ? arguments[3] : "";
        if (words == "--stdin") words.assign(std::istreambuf_iterator<char>(std::cin), {});
        std::cout << WatchScript({ Kind(std::atoi(arguments[2])), words, 1 });
        return 0;
    }
    Pages();
    Changes();
    Conditions();
    Failures();
    Starters();
    Ends();
    Locked();
    std::cout << checks << " page watch checks passed\n";
    return 0;
}
