// Synthetic profiles in Zen's current sidebar and older window formats.
#include "core/BrowserImport.h"
#include "TestPosix.h"
#include <algorithm>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace summit::importing;
namespace {
int failures;
void Check(bool ok, const char* what)
{
    if (ok) return;
    std::cerr << "Failed " << what << '\n';
    ++failures;
}

void Write(const fs::path& file, std::string_view data)
{
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out.write(data.data(), data.size());
    Check(out.good(), "write synthetic profile");
}

std::string Compressed(std::string_view json)
{
    std::string file("mozLz40\0", 8);
    for (int i = 0; i < 4; ++i) file += char((json.size() >> (8 * i)) & 255);
    file += char(std::min<size_t>(json.size(), 15) << 4);
    if (json.size() >= 15) {
        size_t rest = json.size() - 15;
        while (rest >= 255) { file += char(255); rest -= 255; }
        file += char(rest);
    }
    file += json;
    return file;
}

constexpr auto kSidebar = R"({
  "spaces":[{"uuid":"work","name":"Work"},{"uuid":"home","name":"Home"},{"uuid":"locked","locked":true}],
  "folders":[{"id":"live","isLiveFolder":true,"workspaceId":"home"},
             {"id":"inner","parentId":"outer","name":"Development"},
             {"id":"outer","name":"Team","workspaceId":"work"}],
  "tabs":[
    {"zenWorkspace":"home","entries":[{"url":"https://home.example/","title":"Home"}]},
    {"zenWorkspace":"work","zenSyncId":"one","entries":[{"url":"https://old.example/"}]},
    {"zenWorkspace":"work","zenSyncId":"one","_zenIsActiveTab":true,"index":2,"entries":[
      {"url":"https://prior.example/"},{"url":"https://work.example/","title":"Current"},{"url":"https://next.example/"}]},
    {"zenWorkspace":"work","zenIsEmpty":true,"entries":[{"url":"https://placeholder.example/"}]},
    {"zenWorkspace":"work","zenIsGlance":true,"entries":[{"url":"https://glance.example/"}]},
    {"zenWorkspace":"home","zenLiveFolderItemId":"t1","entries":[{"url":"https://transient.example/"}]},
    {"zenWorkspace":"home","groupId":"live","pinned":true,"entries":[{"url":"https://live.example/"}]},
    {"zenWorkspace":"work","pinned":true,"zenStaticLabel":"Tracker","groupId":"inner",
     "_zenPinnedInitialState":{"entry":{"url":"https://tracker.example/","title":"Issues"}},
     "entries":[{"url":"https://tracker.example/12","title":"Current issue"}]},
    {"zenEssential":"true","zenSyncId":"pin","_zenPinnedInitialState":{"entry":{"url":"https://mail.example/","title":"Mail"}}},
    {"zenWorkspace":"locked","pinned":true,"entries":[{"url":"https://locked.example/"}]},
    {"isPrivate":true,"entries":[{"url":"https://private.example/"}]},
    {"entries":[{"url":"about:newtab"}]},
    {"zenWorkspace":"work","entries":[{"url":"https://later.example/","title":"Last index"}]}
  ]})";
constexpr auto kWrapped = R"({"windows":[
  {"isPrivate":true,"tabs":[{"entries":[{"url":"https://private.example/"}]}]},
  {"isPopup":true,"tabs":[{"entries":[{"url":"https://popup.example/"}]}]},
  {"isTaskbarTab":true,"tabs":[{"entries":[{"url":"https://taskbar.example/"}]}]},
  {"selected":3,"tabs":[
    {"pinned":true,"zenPinnedId":"s1","entries":[{"url":"https://first.example/"}]},
    {"entries":[{"url":"file:///offline"}]},
    {"entries":[{"url":"https://earlier.example/"},{"url":"https://last.example/"}]}]},
  {"tabs":[{"pinned":true,"zenPinnedId":"s1","entries":[{"url":"https://first.example/"}]},
           {"entries":[{"url":"https://other.example/"}]}]}
]})";

void CheckTabs(const Source& source)
{
    const auto got = Read(source, OpenTabs, {});
    Check(got.windows.size() == 2, "a window for each nonempty, unlocked space");
    if (got.windows.size() != 2) return;
    const auto& work = got.windows[0];
    Check(work.tabs.size() == 4 && work.selected == 2, "selection follows filtered and reordered tabs");
    if (work.tabs.size() == 4) {
        Check(work.tabs[0].pinned && work.tabs[0].url == "https://mail.example/", "one shared essential");
        Check(work.tabs[1].pinned && work.tabs[1].url == "https://tracker.example/12" && work.tabs[1].title == "Tracker",
            "a pin uses its current page and custom title");
        Check(!work.tabs[2].pinned && work.tabs[2].url == "https://work.example/" && work.tabs[2].title == "Current",
            "prefer the active synced copy and use the one-based index");
        Check(work.tabs[3].url == "https://later.example/", "keep the tab order");
    }
    Check(got.windows[1].tabs.size() == 1 && got.windows[1].tabs.front().url == "https://home.example/", "spaces in saved order");
}

void CheckBookmarks(Source source)
{
    Check(source.kinds & BookmarksAndHistory, "offer Zen bookmarks even without Places");
    summit::ImportedBookmarks imported;
    std::string error;
    std::vector<std::string> notes;
    const auto read = [&] {
        notes.clear();
        return ReadBookmarks(source, {}, imported, error, notes) && error.empty();
    };
    Check(read() && imported.source == source.browser && imported.history.empty(), "read Zen pins independently");
    const auto& roots = imported.bookmarks.children;
    Check(roots.size() == 2, "Essentials and the workspace with pins");
    if (roots.size() == 2) {
        Check(roots[0].folder && roots[0].title == "Essentials" && roots[0].children.size() == 1
            && roots[0].children[0].url == "https://mail.example/", "shared essentials become a single bookmark folder");
        auto* at = &roots[1];
        for (const auto* name : { "Work", "Team", "Development" }) {
            Check(at->title == name && at->folder && at->children.size() == 1, "nested pin folder");
            if (at->children.size() != 1) break;
            at = &at->children[0];
        }
        Check(at->url == "https://tracker.example/" && at->title == "Tracker", "use the original pin with its custom label");
    }
    Check(Read(source, BookmarksAndHistory, {}).windows.empty(), "bookmarks never open windows");
    source.bookmarks = source.folder / "bookmarks.html";
    Write(source.bookmarks, R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
<TITLE>Bookmarks</TITLE>
<DL><p>
<DT><A HREF="https://saved.example/">Existing</A>
</DL><p>)");
    Check(read() && roots.size() == 3 && roots.front().url == "https://saved.example/", "keep existing bookmarks first");
    const auto file = source.folder / "zen-sessions.jsonlz4";
    Write(file, "damaged");
    Check(read() && !notes.empty() && roots.size() == 1 && roots.front().url == "https://saved.example/",
        "broken sidebar does not hide the original bookmarks");
    Write(file, Compressed(R"({"spaces":[{"uuid":"one","name":"One"}],
        "folders":[{"id":"cycle","parentId":"cycle"},{"id":"pair","splitViewGroup":true}],
        "tabs":[
          {"pinned":true,"groupId":"cycle","entries":[{"url":"https://cycle.example/"}]},
          {"pinned":true,"groupId":"pair","entries":[{"url":"https://left.example/"}]},
          {"pinned":true,"groupId":"pair","entries":[{"url":"https://right.example/"}]},
          {"pinned":true,"entries":[{"url":"file:///internal"}]},
          {"entries":[{"url":"https://ordinary.example/"}]}]})"));
    Check(read() && roots.size() == 2 && roots[1].children.size() == 2
        && roots[1].children.front().url == "https://left.example/" && roots[1].children.back().url == "https://right.example/",
        "flatten split pins in order and skip cyclic folders and unrelated pages");
    fs::remove(source.bookmarks);
    Check(read() && !notes.empty() && roots.size() == 1 && roots.front().children.size() == 2,
        "keep the pins when the original bookmarks disappear");
    source.bookmarks.clear();
    Write(file, "damaged");
    Check(!read() && !error.empty() && roots.empty(), "report a failed import if the only source is damaged");
    Write(file, Compressed(kSidebar));
}

void Test(const fs::path& home)
{
    Folders folders;
    folders.home = home;
    const auto root = home / ".zen";
    const auto profile = root / "Profiles" / "work";
    const auto current = profile / "zen-sessions.jsonlz4";
    const auto backup = profile / "zen-sessions-backup";
    const auto clean = backup / "clean.jsonlz4";
    const auto ini = "[Profile0]\nName=Work\nIsRelative=1\nPath=Profiles/work\nDefault=1\n";
    Write(root / "profiles.ini", ini);
    Write(current, Compressed(kSidebar));
    auto sources = FindSources(folders);
    Check(sources.size() == 1 && sources[0].browser == "Zen" && (sources[0].kinds & OpenTabs), "discover a Zen-only session");
    if (sources.empty()) return;
    const auto source = sources.front();
    CheckTabs(source);
    CheckBookmarks(source);
    Check(Read(source, 0, {}).windows.empty(), "do not open unselected data");
    Helpers cancel;
    cancel.cancelled = [] { return true; };
    Check(Read(source, OpenTabs, cancel).windows.empty(), "honor cancellation");
    const auto wrapped = Compressed(kWrapped);
    Write(profile / "sessionstore.jsonlz4", wrapped);
    CheckTabs(source);
    Write(current, "damaged");
    Write(clean, Compressed(kSidebar));
    CheckTabs(source);
    const auto restored = Read(source, OpenTabs, {});
    Check(std::any_of(restored.notes.begin(), restored.notes.end(), [](const auto& note) {
        return note.find("backup") != std::string::npos;
    }), "say when the session came from a backup");
    Write(clean, Compressed("{}"));
    Write(backup / "zen-sessions-2026-09-01.jsonlz4", wrapped);
    Write(backup / "zen-sessions-2026-09-02-04.jsonlz4", Compressed(kSidebar));
    Write(backup / "zen-sessions-latest.jsonlz4", wrapped);
    CheckTabs(source);
    Write(current, Compressed(R"({"spaces":[{"uuid":"work"}],"tabs":[]})"));
    Check(Read(source, OpenTabs, {}).windows.empty(), "an empty current session stays empty");
    Write(current, Compressed(R"({"spaces":[{"uuid":"private","locked":true}],
        "folders":[{"id":"child","parentId":"parent"},{"id":"parent","workspaceId":"private"}],
        "tabs":[{"groupId":"child","entries":[{"url":"https://never.example/"}]}]})"));
    const auto hidden = Read(source, OpenTabs, {});
    Check(hidden.windows.empty() && !hidden.notes.empty(), "locked spaces stay hidden including inherited folder membership");
    Write(current, Compressed(R"({"tabs":[
        {"entries":[{"url":"https://same.example/"}]},
        {"entries":[{"url":"https://same.example/"}],"_zenIsActiveTab":true}]})"));
    const auto same = Read(source, OpenTabs, {});
    Check(same.windows.size() == 1 && same.windows.front().tabs.size() == 2 && same.windows.front().selected == 1,
        "distinct tabs can share an address and a later selection wins");
    std::string large = R"({"tabs":[)";
    for (int i = 0; i < 2020; ++i) large += R"({"entries":[{"url":"https://page.example/"}]},)";
    large += R"({"pinned":true,"entries":[{"url":"https://lastpin.example/"}]}]})";
    Write(current, Compressed(large));
    const auto capped = Read(source, OpenTabs, {});
    Check(capped.windows.size() == 1 && capped.windows.front().tabs.size() == 2000, "respect Summit's tab limit");
    summit::ImportedBookmarks saved;
    std::string error;
    std::vector<std::string> notes;
    Check(ReadBookmarks(source, {}, saved, error, notes) && saved.bookmarks.children.size() == 1
        && saved.bookmarks.children.front().children.size() == 1, "bookmarks have a separate limit from open tabs");
    fs::remove(current);
    fs::remove_all(backup);
    const auto normal = Read(source, OpenTabs, {});
    Check(normal.windows.size() == 2 && normal.windows.front().tabs.size() == 2 && normal.windows.front().selected == 1
        && normal.windows.front().tabs.back().url == "https://last.example/" && normal.windows.back().tabs.size() == 1,
        "legacy windows skip private and temporary windows and repeated sync ids");
    fs::remove(profile / "sessionstore.jsonlz4");
    Write(clean, Compressed(kSidebar));
    Check(FindSources(folders).size() == 1, "profile with only a clean backup");
    Write(home / ".mozilla/firefox/profiles.ini", ini);
    Write(home / ".mozilla/firefox/Profiles/work/zen-sessions.jsonlz4", Compressed(kSidebar));
    const auto flatpak = home / ".var/app/app.zen_browser.zen/.zen";
    Write(flatpak / "profiles.ini", ini);
    Write(flatpak / "Profiles/work/zen-sessions.jsonlz4", Compressed(kSidebar));
    sources = FindSources(folders);
    Check(sources.size() == 2, "Firefox ignores Zen-specific files");
    const auto other = std::find_if(sources.begin(), sources.end(), [](const auto& item) { return item.browser == "Zen (Flatpak)"; });
    Check(other != sources.end(), "discover Zen Flatpak");
    if (other != sources.end()) CheckTabs(*other);
}
}

int main()
{
    const auto home = summit::MakeTestFolder("summit-zen-import");
    if (home.empty()) return 1;
    Test(home);
    fs::remove_all(home);
    return failures ? 1 : 0;
}
