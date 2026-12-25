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
    fs::remove_all(home);
    return failures ? 1 : 0;
}
