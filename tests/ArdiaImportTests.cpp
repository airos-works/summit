// Synthetic Ardia data. Vary both the on-disk order and the order of the
// tabs, windows and spaces so a reader cannot rely on row iteration order.
#include "core/BrowserImport.h"
#include "core/ImportDatabase.h"
#include "TestPosix.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace summit::importing;
namespace {
using Json = nlohmann::json;
int failures;
void Check(bool ok, const char* what)
{
    if (!ok) {
        std::cerr << "Failed " << what << '\n';
        ++failures;
    }
}

void Write(const fs::path& file, const std::string& bytes)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

const char* const kSession = R"({
  "profiles":{"p":{"id":"p","name":"Personal"},"w":{"id":"w","name":"Work"},"incognito:x":{"id":"incognito:x","name":"Private"}},
  "profileOrder":["w","p","incognito:x"],
  "windowOrder":["main","private","second","main"],
  "windows":[
    {"id":"second","kind":"main","profileId":"w","tabIds":["c"]},
    {"id":"private","kind":"private","profileId":"p","tabIds":["no"]},
    {"id":"main","kind":"main","profileId":"p","tabIds":["pin","a","lost","b","pvt","a","local","else","temp","bad"],
     "activeTabIds":{"p":"b","w":"a"}}
  ],
  "tabs":[
    {"id":"a","profileId":"w","windowId":"main","url":"https://work.example/","title":"Work"},
    {"id":"b","profileId":"p","windowId":"main","url":"https://home.example/","title":"Home"},
    {"id":"c","profileId":"w","windowId":"second","url":"about:blank","pinnedUrl":"https://tile.example/","pin":{"as":"tile"}},
    {"id":"pin","profileId":"p","windowId":"main","url":"https://home.example/","pin":{"as":"row"},"customTitle":"  Saved  ","title":"Old"},
    {"id":"pvt","profileId":"incognito:x","windowId":"main","url":"https://private.example/"},
    {"id":"no","profileId":"p","windowId":"private","url":"https://private-window.example/"},
    {"id":"local","profileId":"p","windowId":"main","url":"file:///tmp/skip"},
    {"id":"else","profileId":"deleted","windowId":"main","url":"https://orphan.example/"},
    {"id":"temp","profileId":"p","windowId":"main","url":"https://preview.example/","peek":true},
    {"id":"bad","profileId":"p","windowId":"wrong","url":"https://wrong-window.example/"},
    {"id":"orphan","profileId":"w","windowId":"main","url":"https://removed.example/"}
  ],
  "closedTabs":[{"url":"https://closed.example/"}]
})";

void CheckTabs(const Source& source)
{
    Helpers helpers;
    helpers.sqliteLibrary = summit::kSqliteLibrary;
    const auto result = Read(source, OpenTabs, helpers);
    Check(result.windows.size() == 3, "only nonempty regular windows, one per space");
    if (result.windows.size() != 3) return;
    const auto& home = result.windows[0];
    Check(home.tabs.size() == 2 && home.selected == 1 && home.tabs[0].pinned && !home.tabs[1].pinned
        && home.tabs[0].title == "Saved" && home.tabs[0].url == "https://home.example/" && home.tabs[1].title == "Home",
        "active space first, membership, pin, custom name, active tab by id and duplicate URLs");
    const auto& work = result.windows[1];
    Check(work.tabs.size() == 1 && work.tabs.front().url == "https://work.example/", "keep work in its own window");
    const auto& last = result.windows[2];
    Check(last.tabs.size() == 1 && last.tabs.front().pinned && last.tabs.front().url == "https://tile.example/",
        "preserve window order and the home of a sleeping pin");
    Check(Read(source, BookmarksAndHistory, helpers).windows.empty(), "only open tabs on request");
    helpers.cancelled = [] { return true; };
    Check(Read(source, OpenTabs, helpers).windows.empty(), "cancel before loading a session");
}

void Database(const Source& source, const Json& session)
{
    const auto path = source.folder / "session.db";
    Write(path, "");
    summit::ImportDatabase db(summit::kSqliteLibrary);
    std::string error;
    if (!db.OpenInPlace(path, error)) {
        Check(false, error.c_str());
        return;
    }
    const auto run = [&](const std::string& sql, std::initializer_list<summit::ImportDatabase::Value> values = {}) {
        if (!db.Run(sql, values, nullptr, error)) Check(false, error.c_str());
    };
    run("PRAGMA journal_mode = WAL");
    run("BEGIN");
    for (const std::string table : { "profiles", "tabs", "windows" }) {
        run("CREATE TABLE " + table + "(key TEXT PRIMARY KEY, position INTEGER, body TEXT) WITHOUT ROWID");
        int64_t pos = 0;
        for (const auto& row : session[table])
            run("INSERT INTO " + table + " VALUES(?, ?, ?)", { row["id"].get<std::string>(), pos++, row.dump() });
    }
    run("CREATE TABLE meta(key TEXT PRIMARY KEY, body TEXT) WITHOUT ROWID");
    for (const auto* key : { "windowOrder", "profileOrder" })
        run("INSERT INTO meta VALUES(?, ?)", { std::string_view(key), session[key].dump() });
    run("COMMIT");
    CheckTabs(source);
    run("DELETE FROM tabs");
    Helpers helpers;
    helpers.sqliteLibrary = summit::kSqliteLibrary;
    const auto empty = Read(source, OpenTabs, helpers);
    Check(empty.windows.empty() && empty.notes.empty(), "a readable empty database never restores an older file");
}

void Bookmarks(const fs::path& home)
{
    Folders folders;
    folders.home = home;
    const auto cache = home / ".local/share/ardia-gpui/bookmarks-cache.json";
    const char* trees = R"({"version":1,"trees":{
       "":[
         {"kind":"url","id":"b","parentId":"bar@default","url":"https://second.example/","title":"Second"},
         {"kind":"folder","id":"bar@default","parentId":null,"children":["a","b","lost","a","bad","else"]},
         {"kind":"folder","id":"a","parentId":"bar@default","children":["first","a","bar@default"],"title":"Reading","addedAt":1780000000001},
         {"kind":"url","id":"first","parentId":"a","url":"https://first.example/","title":"First","addedAt":1795525598667},
         {"kind":"url","id":"bad","parentId":"bar@default","url":"file:///skip"},
         {"kind":"url","id":"else","parentId":"missing","url":"https://elsewhere.example/"},
         {"kind":"url","id":"lost-parent","parentId":"discarded","url":"https://orphan.example/"}
       ],
       "Work":[
         {"kind":"folder","id":"other@Work","children":["b"],"title":"Links"},
         {"kind":"url","id":"b","parentId":"other@Work","url":"https://work.example/"}
       ],
       "incognito:w@Work":[
         {"kind":"folder","id":"bar@incognito:w@Work","children":["private"]},
         {"kind":"url","id":"private","parentId":"bar@incognito:w@Work","url":"https://private.example/"}
       ]}})";
    Write(cache, trees);
    const auto sources = FindSources(folders);
    Check(sources.size() == 1 && sources.front().kinds == BookmarksAndHistory, "discover a standalone bookmark cache");
    if (sources.empty()) return;
    summit::ImportedBookmarks imported;
    std::string error;
    std::vector<std::string> notes;
    const auto read = [&] { return ReadBookmarks(sources.front(), {}, imported, error, notes); };
    Check(read() && error.empty() && imported.source == "Ardia" && imported.history.empty(), "read bookmarks without a session");
    const auto& roots = imported.bookmarks.children;
    Check(roots.size() == 2 && roots[0].children.size() == 1 && roots[1].children.size() == 1, "only ordinary profiles");
    if (roots.size() == 2 && roots[0].children.size() == 1 && roots[1].children.size() == 1) {
        const auto& bar = roots.front().children.front();
        const auto& links = roots.back().children.front();
        Check(bar.folder && bar.title == "Bookmarks Bar" && bar.children.size() == 2, "skip duplicate, missing and unrelated id references");
        if (bar.children.size() == 2) {
            const auto& folder = bar.children[0];
            Check(folder.folder && folder.children.size() == 1 && folder.title == "Reading" && folder.added == 1780000000,
                "retain the folder and date in child order");
            Check(folder.children.size() == 1 && folder.children[0].url == "https://first.example/"
                && folder.children[0].added == 1795525598 && bar.children[1].title == "Second", "dates are in milliseconds");
        }
        Check(roots.back().title == "Work" && links.title == "Links" && links.children.size() == 1
            && links.children[0].url == "https://work.example/", "same id in a different tree refers to another page");
    }
    Write(cache.parent_path() / "session.db", "bad");
    const auto both = FindSources(folders);
    Check(both.size() == 1 && both[0].kinds == (OpenTabs | BookmarksAndHistory)
        && Read(both[0], BookmarksAndHistory, {}).notes.empty() && read(), "bookmarks do not require or open tabs");
    Write(cache, R"({"version":2,"trees":{}})");
    Check(!read() && !error.empty() && roots.empty(), "reject an unfamiliar format and clear the previous import");
    Write(cache, R"({"version":1,"trees":[]})");
    Check(!read() && !error.empty(), "malformed tree map");
    Write(cache, R"({"version":1,"trees":{}})");
    Check(read() && roots.empty() && error.empty(), "an empty cache is valid");
}

void Test(const fs::path& home)
{
    Folders folders;
    folders.home = home;
    const auto folder = home / ".local/share/ardia-gpui";
    const auto file = folder / "session.json";
    Write(file, kSession);
    const auto sources = FindSources(folders);
    Check(sources.size() == 1 && sources[0].browser == "Ardia" && sources[0].kinds == OpenTabs, "discover only the supported data");
    if (sources.empty()) return;
    const auto source = sources.front();
    folders.data = home / "Data";
    Check(FindSources(folders).empty(), "an explicit XDG data path takes precedence");
    Write(folders.data / "ardia-gpui/session.json", kSession);
    Check(FindSources(folders).size() == 1, "discover Ardia under XDG_DATA_HOME");
    CheckTabs(source);
    auto session = Json::parse(kSession);
    auto byKey = session;
    for (const auto* table : { "windows", "tabs" }) {
        byKey[table] = Json::object();
        for (const auto& row : session[table]) byKey[table][row["id"].get<std::string>()] = row;
    }
    Write(file, byKey.dump());
    CheckTabs(source);
    byKey["windowOrder"] = Json::array();
    Write(file, byKey.dump());
    Check(Read(source, OpenTabs, {}).windows.empty(), "removed windows stay closed even if their rows remain");
    byKey["windowOrder"] = {"main"};
    byKey["profiles"]["p"]["locked"] = true;
    Write(file, byKey.dump());
    const auto limited = Read(source, OpenTabs, {});
    Check(limited.windows.size() == 1 && limited.windows.front().tabs.size() == 1
        && limited.windows.front().tabs.front().url == "https://work.example/", "leave out a locked space");
    auto& ids = byKey["windows"]["main"]["tabIds"];
    for (int n = 0; n < 2050; ++n) {
        const std::string id = "t" + std::to_string(n);
        ids.push_back(id);
        byKey["tabs"][id] = {{"id", id}, {"profileId", "w"}, {"windowId", "main"}, {"url", "https://many.example/"}};
    }
    Write(file, byKey.dump());
    const auto capped = Read(source, OpenTabs, {});
    Check(capped.windows.size() == 1 && capped.windows.front().tabs.size() == 2000, "respect Summit's tab limit");
    Write(file, "[]");
    Check(!Read(source, OpenTabs, {}).notes.empty(), "unreadable session is reported");
    Write(file, kSession);
    Database(source, session);
    Write(folder / "session.db", "bad");
    const auto broken = Read(source, OpenTabs, {});
    Check(broken.windows.empty() && !broken.notes.empty(), "do not revive stale tabs on a database error");
    fs::remove(file);
    Check(FindSources(folders).size() == 1, "discover a database without legacy JSON");
    Folders windows;
    windows.local = home / "Local";
    Write(windows.local / "Ardia/session.json", kSession);
    const auto other = FindSources(windows);
    Check(other.size() == 1, "discover a Windows session");
    if (!other.empty()) CheckTabs(other.front());
}
}

int main()
{
    const auto home = summit::MakeTestFolder("summit-ardia-import");
    if (home.empty()) return 1;
    Test(home);
    Bookmarks(fs::path(home) / "bookmarks");
    fs::remove_all(home);
    return failures ? 1 : 0;
}
