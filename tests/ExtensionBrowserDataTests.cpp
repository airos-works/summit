// core/ExtensionBrowserData: chrome.history, chrome.bookmarks and the bookmark
// events, as air/OS and Android answer extensions.
#include "core/ExtensionBrowserData.h"
#include "core/HistoryVisits.h"
#include "TestPosix.h"
#include <fstream>
#include <iostream>
#include <set>

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #x "\n"; } } while (0)

using namespace summit;
using Status = BrowserDataAnswer::Status;

namespace {

class MemoryStore final : public ProfileStore {
public:
    void Read(const std::function<void(const Profile&)>& function) const override { function(profile); }
    void Change(Kind kind, const std::function<bool(Profile&)>& function) override
    {
        if (function(profile))
            ++(kind == Kind::History ? historyChanges : bookmarkChanges);
    }
    void ClearHistory() override { profile.history.clear(); }

    Profile profile;
    int historyChanges = 0, bookmarkChanges = 0;
};

nlohmann::json Data(const BrowserDataAnswer& answer)
{
    return nlohmann::json::parse(answer.data);
}

} // namespace

int main()
{
    {
        Profile profile;
        for (size_t i = 0; i < 26; ++i)
            profile.RecordClosedSession({{"https://example.com/" + std::to_string(i), "Closed tab"}}, false, i);
        CHECK(profile.closedSessions.size() == 25 && profile.closedSessions.front().index == 1);
        const auto path = std::filesystem::temp_directory_path() / ("summit-closed-sessions-" + std::to_string(getpid()) + ".json");
        std::string error;
        CHECK(profile.Save(path, error, 0, false));
        auto reopened = Profile::Load(path, error);
        CHECK(error.empty() && reopened.closedSessions.size() == 25);
        auto latest = reopened.TakeClosedSession("");
        CHECK(latest && latest->id == 26 && latest->tabs.front().url == "https://example.com/25");
        CHECK(!reopened.TakeClosedSession("26"));
        CHECK(reopened.ForgetSiteHistory("example.com") == 0);
        CHECK(reopened.closedSessions.empty());
        reopened.RecordClosedSession({{"https://example.org/", "New tab"}}, false, 0);
        CHECK(reopened.closedSessions.back().id == 27);
        reopened.ForgetVisitsSince(0);
        CHECK(reopened.closedSessions.empty());
        reopened.RecordClosedSession({{"https://example.com/", std::string(65537, 'x')}}, false, 0);
        CHECK(reopened.closedSessions.empty());
        std::vector<PageRecord> window(10, {"https://example.com/", std::string(65536, 'x')});
        reopened.RecordClosedSession(window, true, 0);
        reopened.RecordClosedSession(window, true, 0);
        CHECK(reopened.closedSessions.size() == 1 && reopened.closedSessions.front().tabs.size() == 10);
        Profile nested;
        nested.RecordClosedSession({{"https://one.example/", ""}, {"https://two.example/", ""},
            {"https://three.example/", ""}}, true, 0);
        CHECK(nested.Save(path, error, 0, false));
        // The first format kept the tabs but had no per-tab ID.
        auto legacy = nlohmann::json::parse(std::ifstream(path));
        for (auto& tab : legacy["closedSessions"][0]["tabs"]) tab.erase("closedWindowTabID");
        legacy["lastClosedSessionID"] = legacy["closedSessions"][0]["id"];
        std::ofstream(path) << legacy;
        nested = Profile::Load(path, error);
        CHECK(error.empty());
        auto closed = ClosedSessionJSON(nested.closedSessions.at(0)).at("window");
        const auto windowID = closed.at("sessionId").get<std::string>();
        const auto tabs = closed.at("tabs");
        const auto middleID = tabs.at(1).at("sessionId").get<std::string>();
        const auto lastID = tabs.at(2).at("sessionId").get<std::string>();
        CHECK(middleID != windowID && middleID != lastID);
        CHECK(!nested.TakeClosedSession(windowID + ".999"));
        auto middle = nested.TakeClosedSession(middleID);
        CHECK(middle && !middle->window && middle->tabs.front().url == "https://two.example/" && middle->index == 1);
        CHECK(middle && ClosedSessionJSON(*middle).at("tab").at("sessionId") == middleID);
        CHECK(!nested.TakeClosedSession(middleID));
        nested.ForgetSiteHistory("one.example");
        CHECK(nested.Save(path, error, 0, false));
        nested = Profile::Load(path, error);
        auto remainder = ClosedSessionJSON(nested.closedSessions.at(0)).at("window");
        CHECK(remainder["sessionId"] == windowID && remainder["tabs"].size() == 1);
        CHECK(remainder["tabs"][0]["sessionId"] == lastID);
        auto last = nested.TakeClosedSession(lastID);
        CHECK(last && last->tabs.front().url == "https://three.example/" && nested.closedSessions.empty());
        // Tabs closed in one action are one close of the 25 (#818).
        Profile many;
        for (size_t i = 0; i < 30; ++i) many.RecordClosedSession({{"https://single.example/" + std::to_string(i), ""}}, false, 0);
        uint64_t batch = 0;
        for (size_t i = 0; i < 600; ++i) many.RecordClosedSession({{"https://many.example/" + std::to_string(i), ""}}, false, i, &batch);
        CHECK(many.closedSessions.size() == 623); // 600 tabs are two items of at most 512, beside 23 others.
        many.RecordClosedSession({{"https://single.example/last", ""}}, false, 7);
        CHECK(many.closedSessions.size() == 623);
        many.closedSessions[100].tabs.front().sessionState = "state";
        CHECK(many.Save(path, error, 0, false));
        // Versions before read the same file: 25 sessions, in the order of their numbers.
        const auto stored = nlohmann::json::parse(std::ifstream(path));
        const auto& items = stored.at("closedSessions");
        CHECK(items.size() == 25);
        uint64_t before = 0;
        std::set<uint64_t> ids;
        for (const auto& item : items) {
            const auto id = item.at("id").get<uint64_t>();
            CHECK(id > before && id <= stored.at("lastClosedSessionID").get<uint64_t>() && ids.insert(id).second);
            before = id;
            CHECK(item.at("tabs").size() <= 512 && (item.at("window").get<bool>() || item.at("tabs").size() == 1));
            for (const auto& tab : item.at("tabs"))
                if (item.at("window").get<bool>()) CHECK(ids.insert(tab.at("closedWindowTabID").get<uint64_t>()).second);
        }
        auto again = Profile::Load(path, error);
        CHECK(error.empty() && again.closedSessions.size() == 623);
        for (size_t i = 0; i < again.closedSessions.size() && i < many.closedSessions.size(); ++i) {
            const auto& was = many.closedSessions[i];
            const auto& is = again.closedSessions[i];
            CHECK(is.id == was.id && is.index == was.index && is.batch == was.batch && !is.window && is.tabs.size() == 1
                && is.tabs.front().url == was.tabs.front().url && is.tabs.front().sessionState == was.tabs.front().sessionState
                && !is.tabs.front().closedWindowTabID);
        }
        CHECK(again.TakeClosedSession("")->index == 7);
        for (size_t i = 600; i-- > 0;) {
            const auto one = again.TakeClosedSession("");
            CHECK(one && one->index == i && one->tabs.front().url == "https://many.example/" + std::to_string(i));
        }
        CHECK(again.closedSessions.size() == 22 && again.closedSessions.back().tabs.front().url == "https://single.example/29");
        // Something else closed in between: the numbers stay in order.
        Profile mixed;
        uint64_t first = 0, second = 0;
        for (size_t i = 0; i < 4; ++i) {
            mixed.RecordClosedSession({{"https://a.example/" + std::to_string(i), ""}}, false, i, &first);
            if (i % 2) mixed.RecordClosedSession({{"https://b.example/" + std::to_string(i), ""}}, false, i, &second);
        }
        mixed.TakeClosedSession(std::to_string(mixed.closedSessions.front().id));
        CHECK(mixed.Save(path, error, 0, false));
        again = Profile::Load(path, error);
        CHECK(error.empty() && again.closedSessions.size() == 5);
        // What each tab was in comes back too, also when it was closed alone or with its window.
        Profile placed;
        const auto at = [](const char* url, ClosedPlace place) {
            PageRecord page { url, "" };
            page.closedPlace = std::make_shared<const ClosedPlace>(std::move(place));
            return page;
        };
        ClosedPlace pin { true, "https://pin.example/", "Mail", ClosedPlace::Folder { "Tools", "", "blue" }, {}, 3, "home" };
        ClosedPlace inner { false, "", "", {}, { { "Outer", "red" }, { "", "green" } }, 0, "0a1b2c3d4e5f" };
        inner.selected = true;
        uint64_t together = 0;
        placed.RecordClosedSession({ at("https://p.example/now", pin) }, false, 0, &together);
        placed.RecordClosedSession({ at("https://g.example/", inner) }, false, 5, &together);
        placed.RecordClosedSession({ at("https://plain.example/", {}) }, false, 6, &together);
        placed.RecordClosedSession({ at("https://alone.example/", inner) }, false, 1);
        placed.RecordClosedSession({ at("https://w1.example/", pin), at("https://w2.example/", inner), { "https://w3.example/", "" } }, true, 0);
        // As a window that can be opened.
        {
            ClosedPlace shown;
            shown.selected = true;
            CHECK(ReopenedWindow({ { "https://1.example/", "" }, at("https://2.example/", shown), { "https://3.example/", "" } }).selected == 1);
            CHECK(ReopenedWindow({ { "https://1.example/", "" } }).selected == 0);
            ClosedPlace outer { false, "", "", {}, { { "Outer", "red" } }, 0 }, other { false, "", "", {}, { { "Other", "red" }, { "", "green" } }, 0 };
            const auto window = ReopenedWindow({ at("https://1.example/", pin), at("https://2.example/", { true, "https://2.example/", "", {}, {}, 0 }), at("https://3.example/", pin),
                at("https://4.example/", outer), at("https://5.example/", inner), at("https://6.example/", inner), at("https://7.example/", other), { "https://8.example/", "" },
                at("https://9.example/", outer) });
            CHECK(window.tabs.size() == 9 && window.pinned == 3 && window.PinTarget(0) == "https://pin.example/" && window.PinTitle(2) == "Mail");
            CHECK(window.pinFolders.size() == 1 && window.pinFolderOf == (std::vector<uint32_t> { 1, 0, 1 }));
            CHECK(window.containers == (std::vector<uint32_t> { 3, 0, 3, 0, 0, 0, 0, 0, 0 }));
            CHECK(window.tabSpaces == (std::vector<std::string> { "home", "", "home", "", "0a1b2c3d4e5f", "0a1b2c3d4e5f", "", "", "" }));
            CHECK(ReopenedWindow({ at("https://4.example/", outer), { "https://8.example/", "" } }).tabSpaces.empty());
            CHECK(window.groups.size() == 5 && window.tabGroups == (std::vector<uint32_t> { 0, 0, 0, 1, 2, 2, 4, 0, 5 }));
            CHECK(window.groups[0].parent == 0 && window.groups[1].parent == 1 && window.groups[2].title == "Other" && window.groups[3].parent == 3);
        }
        // Too deep, too long: kept without it.
        placed.RecordClosedSession({ at("https://deep.example/", { false, "", "", {}, { { "1", "" }, { "2", "" }, { "3", "" }, { "4", "" } }, 0 }) }, false, 0);
        placed.RecordClosedSession({ at("https://long.example/", { false, "", "", {}, { { std::string(5000, 'x'), "red" } }, 7 }) }, false, 0);
        CHECK(!placed.closedSessions[2].tabs.front().closedPlace);
        CHECK(placed.Save(path, error, 0, false));
        again = Profile::Load(path, error);
        CHECK(error.empty() && again.closedSessions.size() == 7);
        const auto place = [&](size_t session, size_t tab) { return again.closedSessions[session].tabs[tab].closedPlace; };
        CHECK(place(0, 0) && *place(0, 0) == pin && place(1, 0) && *place(1, 0) == inner && !place(2, 0));
        CHECK(place(3, 0) && *place(3, 0) == inner);
        CHECK(place(4, 0) && *place(4, 0) == pin && place(4, 1) && *place(4, 1) == inner && !place(4, 2));
        CHECK(!place(5, 0) && place(6, 0) && place(6, 0)->groups.empty() && place(6, 0)->container == 7);
        // The space alone is a place; one longer than an id is not kept, and the place without it stays.
        {
            Profile spaced;
            spaced.RecordClosedSession({ at("https://s1.example/", { false, "", "", {}, {}, 0, "home" }) }, false, 0);
            spaced.RecordClosedSession({ at("https://s2.example/", { false, "", "", {}, {}, 0, std::string(kMaxSpaceID + 1, 'a') }) }, false, 0);
            spaced.RecordClosedSession({ at("https://s3.example/", { false, "", "", {}, {}, 7, std::string("a\0b", 3) }) }, false, 0);
            spaced.RecordClosedSession({ at("https://s4.example/", { false, "", "", {}, {}, 0, std::string(kMaxSpaceID, 'a') }) }, false, 0);
            CHECK(spaced.closedSessions.size() == 4 && !spaced.closedSessions[1].tabs.front().closedPlace);
            const auto spacedPath = std::filesystem::path(path.string() + ".spaces");
            CHECK(spaced.Save(spacedPath, error, 0, false));
            const auto spaceOf = [&](size_t session) {
                const auto& kept = spaced.closedSessions[session].tabs.front().closedPlace;
                return kept ? kept->space : std::string("no place");
            };
            spaced = Profile::Load(spacedPath, error);
            CHECK(error.empty() && spaced.closedSessions.size() == 4 && spaceOf(0) == "home" && spaceOf(1) == "no place" && spaceOf(2).empty());
            CHECK(spaced.closedSessions[2].tabs.front().closedPlace->container == 7 && spaceOf(3) == std::string(kMaxSpaceID, 'a'));
            // A file from before spaces were kept, and a damaged one: the tabs stay, their space is not known.
            auto old = nlohmann::json::parse(std::ifstream(spacedPath));
            CHECK(old.at("closedSessions")[0].at("tabs")[0].erase("space") == 1);
            old.at("closedSessions")[2].at("tabs")[0]["space"] = { "home" };
            old.at("closedSessions")[3].at("tabs")[0]["space"] = std::string(5000, 'a');
            std::ofstream(spacedPath) << old;
            spaced = Profile::Load(spacedPath, error);
            CHECK(error.empty() && spaced.closedSessions.size() == 4 && spaceOf(0) == "no place" && spaceOf(3) == "no place");
            CHECK(spaceOf(2).empty() && spaced.closedSessions[2].tabs.front().closedPlace->container == 7);
            std::filesystem::remove(spacedPath);
        }
        // Forgetting a site forgets that a tab was pinned at it.
        again.ForgetClosedPages([](const PageRecord& page, int64_t) { return page.url.starts_with("https://pin.example/"); });
        CHECK(again.closedSessions.size() == 7 && place(0, 0)->pinned && place(0, 0)->pinTarget.empty() && place(0, 0)->pinTitle.empty() && place(0, 0)->space == "home");
        // A damaged place costs only the place.
        auto damaged = nlohmann::json::parse(std::ifstream(path));
        auto& broken = damaged.at("closedSessions")[1].at("tabs")[0];
        broken["pinned"] = "yes"; broken["groups"] = { 1, nullptr }; broken["container"] = -4; broken["pinFolder"] = { 1 }; broken["selected"] = 1; broken["space"] = 12;
        std::ofstream(path) << damaged;
        again = Profile::Load(path, error);
        CHECK(error.empty() && again.closedSessions.size() == 7 && again.closedSessions[3].tabs.front().url == "https://alone.example/" && !place(3, 0));
        // A window with more tabs than one item holds, the first part on top.
        Profile large;
        std::vector<PageRecord> tabs700;
        for (size_t i = 0; i < 700; ++i) tabs700.push_back({"https://window.example/" + std::to_string(i), ""});
        large.RecordClosedSession(tabs700, true, 0);
        CHECK(large.closedSessions.size() == 2);
        auto part = large.TakeClosedSession("");
        CHECK(part && part->window && part->tabs.size() == 512 && part->tabs.front().url == "https://window.example/0");
        part = large.TakeClosedSession("");
        CHECK(part && part->tabs.size() == 188 && part->tabs.back().url == "https://window.example/699");
        std::filesystem::remove(path);
    }
    MemoryStore store;
    BookmarkChangeReporter reporter;
    CHECK(reporter.Changes(store.profile.bookmarks).empty());

    // Bookmarks: the tree, creating, finding, changing, moving and removing.
    auto tree = Data(ExtensionBookmarksCommand(store, "getTree", "{}"));
    CHECK(tree.size() == 1 && tree[0]["id"] == "0" && tree[0]["children"].size() == 2);
    CHECK(tree[0]["children"][0]["folderType"] == "bookmarks-bar");

    auto created = ExtensionBookmarksCommand(store, "create", R"({"title": "Summit", "url": "https://airos.works/summit"})");
    CHECK(created.status == Status::Ok && created.bookmarksChanged && store.bookmarkChanges == 1);
    const std::string id = Data(created)["id"];
    CHECK(Data(created)["parentId"] == "2" && Data(created)["url"] == "https://airos.works/summit");
    auto events = reporter.Changes(store.profile.bookmarks);
    CHECK(events.size() == 1 && std::string(events[0].kind) == "created" && std::to_string(events[0].id) == id);

    auto found = Data(ExtensionBookmarksCommand(store, "search", R"({"query": "summit"})"));
    CHECK(found.size() == 1 && found[0]["id"] == id);
    CHECK(Data(ExtensionBookmarksCommand(store, "search", R"({"query": "nothing"})")).empty());

    auto folder = Data(ExtensionBookmarksCommand(store, "create", R"({"parentId": "1", "title": "Work"})"));
    CHECK(folder["type"] == "folder" && folder["parentId"] == "1");
    reporter.Changes(store.profile.bookmarks);

    auto updated = ExtensionBookmarksCommand(store, "update", nlohmann::json({{"id", id}, {"title", "Summit browser"}}).dump());
    CHECK(updated.status == Status::Ok && Data(updated)["title"] == "Summit browser");
    events = reporter.Changes(store.profile.bookmarks);
    CHECK(events.size() == 1 && std::string(events[0].kind) == "changed" && events[0].info["title"] == "Summit browser");

    auto moved = ExtensionBookmarksCommand(store, "move", nlohmann::json({{"id", id}, {"parentId", folder["id"]}}).dump());
    CHECK(moved.status == Status::Ok && Data(moved)["parentId"] == folder["id"]);
    events = reporter.Changes(store.profile.bookmarks);
    CHECK(events.size() == 1 && std::string(events[0].kind) == "moved" && events[0].info["oldParentId"] == "2");

    // A non-empty folder is removed only with removeTree; it is reported once, with its children.
    auto refused = ExtensionBookmarksCommand(store, "remove", nlohmann::json({{"id", folder["id"]}}).dump());
    CHECK(refused.status == Status::BadValue && !refused.error.empty());
    CHECK(ExtensionBookmarksCommand(store, "removeTree", nlohmann::json({{"id", folder["id"]}}).dump()).status == Status::Ok);
    events = reporter.Changes(store.profile.bookmarks);
    CHECK(events.size() == 1 && std::string(events[0].kind) == "removed" && events[0].info["node"]["children"].size() == 1);

    CHECK(ExtensionBookmarksCommand(store, "update", R"({"id": "1", "title": "x"})").status == Status::BadValue);
    CHECK(ExtensionBookmarksCommand(store, "get", R"({"ids": ["999999"]})").status == Status::BadValue);
    CHECK(ExtensionBookmarksCommand(store, "create", R"({"url": "ftp://example.com/"})").status == Status::BadValue);
    CHECK(ExtensionBookmarksCommand(store, "nonsense", "{}").status == Status::NotSupported);
    CHECK(ExtensionBookmarksCommand(store, "getTree", "[").status == Status::BadValue);

    // History: adding, searching, visits and removing, with their events.
    const double now = HistoryNowMicroseconds() / 1000.0;
    auto added = ExtensionHistoryCommand(store, "addUrl", nlohmann::json({{"url", "https://example.com/"}, {"title", "Example"}, {"visitTime", now}}).dump());
    CHECK(added.status == Status::Ok && added.historyEvents.size() == 1 && added.historyEvents[0].first == "visited");
    CHECK(store.historyChanges == 1);
    auto searched = Data(ExtensionHistoryCommand(store, "search", R"({"text": "EXAMPLE"})"));
    CHECK(searched.size() == 1 && searched[0]["url"] == "https://example.com/" && searched[0]["title"] == "Example");
    CHECK(!Data(ExtensionHistoryCommand(store, "getVisits", R"({"url": "https://example.com/"})")).empty());
    auto deleted = ExtensionHistoryCommand(store, "deleteUrl", R"({"url": "https://example.com/"})");
    CHECK(deleted.historyEvents.size() == 1 && deleted.historyEvents[0].first == "removed");
    CHECK(Data(ExtensionHistoryCommand(store, "search", R"({"text": ""})")).empty());
    ExtensionHistoryCommand(store, "addUrl", R"({"url": "https://example.org/"})");
    // topSites (#394): most visited first, one page per host by default.
    store.profile.history.push_back({"https://example.net/a", "A", 10, false, 5});
    store.profile.history.push_back({"https://example.net/b", "B", 20, false, 3});
    store.profile.history.push_back({"about:blank", "Blank", 30, false, 50});
    auto top = Data(ExtensionHistoryCommand(store, "topSites", "{}"));
    CHECK(top.size() == 2 && top[0]["url"] == "https://example.net/a" && top[1]["url"] == "https://example.org/");
    CHECK(Data(ExtensionHistoryCommand(store, "topSites", R"({"onePerDomain": false, "limit": 2})")).size() == 2);
    CHECK(Data(ExtensionHistoryCommand(store, "topSites", R"({"onePerDomain": false})")).size() == 3);
    auto cleared = ExtensionHistoryCommand(store, "deleteAll", "{}");
    CHECK(store.profile.history.empty() && cleared.historyEvents.size() == 1
        && nlohmann::json::parse(cleared.historyEvents[0].second)["allHistory"] == true);
    CHECK(ExtensionHistoryCommand(store, "addUrl", R"({"url": ""})").status == Status::BadValue);

    // Search: the engines, and where a query goes.
    auto engines = nlohmann::json::parse(ExtensionSearchCommand("get", "{}").answer.data);
    CHECK(engines.is_array() && !engines.empty());
    int defaults = 0;
    for (const auto& engine : engines) defaults += engine.value("isDefault", false);
    CHECK(defaults == 1);
    auto query = ExtensionSearchCommand("query", R"({"text": "  summit browser "})");
    CHECK(query.answer.status == Status::Ok && query.disposition == "CURRENT_TAB"
        && query.url.find("summit") != std::string::npos && query.url.find(' ') == std::string::npos);
    CHECK(ExtensionSearchCommand("search", R"({"text": "x", "disposition": "NEW_TAB"})").disposition == "NEW_TAB");
    CHECK(ExtensionSearchCommand("query", R"({"text": "   "})").answer.status == Status::BadValue);
    CHECK(ExtensionSearchCommand("query", R"({"text": "x", "engine": "no such engine"})").answer.status == Status::BadValue);
    CHECK(ExtensionSearchCommand("other", "{}").answer.status == Status::NotSupported);

    // i18n.detectLanguage.
    auto detected = nlohmann::json::parse(ExtensionDetectLanguageAnswer(
        "The quick brown fox jumps over the lazy dog while the browser loads the page in the background."));
    CHECK(detected.contains("isReliable") && !detected["languages"].empty() && detected["languages"][0]["language"] == "en");

    // readingList (#394): Chrome's entries, errors and events.
    ReadingListChangeReporter readingReporter;
    CHECK(readingReporter.Changes(store.profile.readingList).empty());
    auto reading = [&](const char* method, const nlohmann::json& arguments, int64_t now = 1000) {
        return ExtensionReadingListCommand(store, method, arguments.dump(), now);
    };
    CHECK(reading("addEntry", {{"url", "https://example.com/a"}, {"title", "A"}, {"hasBeenRead", false}}).answer.status == Status::Ok);
    CHECK(reading("addEntry", {{"url", "https://example.com/b"}, {"title", "B"}, {"hasBeenRead", true}}, 2000).answer.status == Status::Ok);
    CHECK(reading("addEntry", {{"url", "https://example.com/a#x"}, {"title", "A"}, {"hasBeenRead", false}}).answer.error == "Duplicate URL.");
    CHECK(reading("addEntry", {{"url", "ftp://example.com/"}, {"title", "F"}, {"hasBeenRead", false}}).answer.error == "URL is not valid.");
    CHECK(reading("addEntry", {{"url", "https://example.com/c"}}).answer.status == Status::BadValue);
    auto readingAdded = readingReporter.Changes(store.profile.readingList);
    CHECK(readingAdded.size() == 2 && readingAdded[0].first == "added");
    auto entries = Data(reading("query", nlohmann::json::object()).answer);
    CHECK(entries.size() == 2);
    auto unread = Data(reading("query", {{"hasBeenRead", false}}).answer);
    CHECK(unread.size() == 1 && unread[0]["url"] == "https://example.com/a" && unread[0]["creationTime"] == 1000000.0);
    CHECK(reading("updateEntry", {{"url", "https://example.com/a"}}).answer.status == Status::BadValue);
    CHECK(reading("updateEntry", {{"url", "https://example.com/a"}, {"hasBeenRead", true}, {"title", "AA"}}, 3000).answer.status == Status::Ok);
    auto updatedEvents = readingReporter.Changes(store.profile.readingList);
    CHECK(updatedEvents.size() == 1 && updatedEvents[0].first == "updated" && updatedEvents[0].second["title"] == "AA"
        && updatedEvents[0].second["hasBeenRead"] == true && updatedEvents[0].second["lastUpdateTime"] == 3000000.0);
    CHECK(reading("updateEntry", {{"url", "https://example.com/none"}, {"title", "N"}}).answer.error == "URL not found.");
    auto removedEntry = reading("removeEntry", {{"url", "https://example.com/b"}});
    CHECK(removedEntry.answer.status == Status::Ok && removedEntry.removed.size() == 1);
    CHECK(reading("removeEntry", {{"url", "https://example.com/b"}}).answer.error == "URL not found.");
    auto removedEvents = readingReporter.Changes(store.profile.readingList);
    CHECK(removedEvents.size() == 1 && removedEvents[0].first == "removed" && removedEvents[0].second["url"] == "https://example.com/b");
    CHECK(reading("nonsense", nlohmann::json::object()).answer.status == Status::NotSupported);

    std::cout << checks - failures << '/' << checks << " checks passed\n";
    return failures ? 1 : 0;
}
