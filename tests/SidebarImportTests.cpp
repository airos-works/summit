// Arc's sidebar file as spaces and pinned tabs (#1039).
#include "core/Profile.h"
#include "core/SidebarImport.h"
#include "TestPosix.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace summit;
using namespace summit::importing;
static unsigned checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::cerr << "Failed on line " << __LINE__ << ": " #c "\n"; std::exit(1); } } while (0)

static const char* kFile = R"json({"version":1,"sidebar":{"containers":[{"global":{}},{
"topAppsContainerIDs":[{"default":true},"FAV",{"custom":{"_0":{"directoryBasename":"Profile 1","machineID":"m"}}},"FAV1"],
"spaces":["S1",{"id":"S1","title":"Home","profile":{"default":true},"newContainerIDs":[{"unpinned":{"_0":{"shared":{}}}},"U1",{"pinned":{}},"P1"],
 "customInfo":{"iconType":{"emoji_v2":"🏠","emoji":127968},"windowTheme":{"primaryColorPalette":{"midTone":{"red":0.1,"green":0.3,"blue":0.95,"alpha":1}}}}},
"S2",{"id":"S2","title":"Work","profile":{"custom":{"_0":{"directoryBasename":"Profile 1"}}},"newContainerIDs":[{"pinned":{}},"P2",{"unpinned":{}},"U2"],
 "customInfo":{"iconType":{"emoji":128188},"windowTheme":{"primaryColorPalette":{"midTone":{"red":1.02,"green":0.2,"blue":0.1}}}}},
"S3",{"id":"S3","title":"Work","profile":{"default":true},"containerIDs":["pinned","P3","unpinned","U3"],"customInfo":{"iconType":{"icon":"star"}}}],
"items":["FAV",{"id":"FAV","childrenIds":["f1"],"data":{"itemContainer":{}}},
"f1",{"id":"f1","parentID":"FAV","childrenIds":[],"title":null,"data":{"tab":{"savedURL":"https://mail.example/","savedTitle":"Mail"}}},
"FAV1",{"id":"FAV1","childrenIds":["g1","g2"],"data":{"itemContainer":{}}},
"g1",{"id":"g1","parentID":"FAV1","childrenIds":[],"data":{"tab":{"savedURL":"https://mail.example/","savedTitle":"Mail"}}},
"g2",{"id":"g2","parentID":"FAV1","childrenIds":[],"title":"Cal","data":{"tab":{"savedURL":"https://cal.example/","savedTitle":"Calendar"}}},
"P1",{"id":"P1","childrenIds":["p1","folder"],"data":{"itemContainer":{}}},
"p1",{"id":"p1","parentID":"P1","childrenIds":[],"title":"My news","data":{"tab":{"savedURL":"https://news.example/","savedTitle":"News"}}},
"folder",{"id":"folder","parentID":"P1","childrenIds":["inner","note"],"title":"Reading","data":{"list":{}}},
"inner",{"id":"inner","parentID":"folder","childrenIds":["p2","folder"],"title":"Later","data":{"list":{}}},
"p2",{"id":"p2","parentID":"inner","childrenIds":[],"data":{"tab":{"savedURL":"https://read.example/a","savedTitle":"An article"}}},
"note",{"id":"note","parentID":"folder","childrenIds":[],"title":"Note","data":{"note":{}}},
"U1",{"id":"U1","childrenIds":["o1","o2"],"data":{"itemContainer":{}}},
"o1",{"id":"o1","parentID":"U1","childrenIds":[],"data":{"tab":{"savedURL":"https://open.example/1","savedTitle":"Open 1"}}},
"o2",{"id":"o2","parentID":"U1","childrenIds":[],"data":{"tab":{"savedURL":"arc://settings","savedTitle":"Settings"}}},
"P2",{"id":"P2","childrenIds":["w1"],"data":{"itemContainer":{}}},
"w1",{"id":"w1","parentID":"P2","childrenIds":[],"title":"Wiki","data":{"tab":{"savedURL":"https://wiki.example/","savedTitle":"x"}}},
"P3",{"id":"P3","childrenIds":["x1"],"data":{"itemContainer":{}}},
"x1",{"id":"x1","parentID":"P3","childrenIds":[],"data":{"tab":{"savedURL":"javascript:alert(1)","savedTitle":"x"}}}]}]}})json";

static std::string Shape(const Profile& profile, const std::string& space)
{
    std::string text;
    for (const auto& row : PinRows(PlacePins(profile.pins, OrderedSpaces(profile.spaces, {})), space))
        text += std::string(row.depth, '>') + PinLabel(profile.pins.at(row.id)) + (profile.pins.at(row.id).folder ? "/ " : " ");
    return text;
}
static std::string Named(const Profile& profile, const std::string& name, size_t which = 0)
{
    for (const auto& entry : OrderedSpaces(profile.spaces, {})) if (entry.space.name == name && !which--) return entry.id;
    return "none";
}

static void Reading()
{
    const auto read = ParseSidebar(kFile);
    CHECK(read && read->spaces.size() == 3 && read->favorites.size() == 2);
    CHECK(read->spaces[0].icon == "🏠" && read->spaces[0].color == "blue" && read->spaces[1].icon == "💼" && read->spaces[1].color == "red");
    CHECK(read->spaces[2].icon.empty() && read->spaces[2].color.empty() && read->spaces[1].profile == "Profile 1");
    for (const auto* broken : { "", "{", "[]", "3", "{\"sidebar\":3}", "{\"sidebar\":{\"containers\":[{\"items\":5,\"spaces\":[1]}]}}" }) CHECK(!ParseSidebar(broken));
    CHECK(ParseSidebar("{\"sidebar\":{\"containers\":[{\"items\":[1,{}],\"spaces\":[1,{},{\"id\":4}]}]}}")->spaces.size() == 2);
}

static void Storing()
{
    const auto sidebar = *ParseSidebar(kFile);
    Profile profile;
    CHECK(StoreSidebar(profile, sidebar).Summary().empty() && profile.spaces.empty()); // its own pins come first
    profile.pinsKept = true;
    const auto empty = profile;
    const auto done = StoreSidebar(profile, sidebar);
    // Arc's Home is the Home that was there; two spaces have the same name.
    const auto spaces = OrderedSpaces(profile.spaces, {});
    CHECK(spaces.size() == 3 && spaces[0].id == kDefaultSpaceID && spaces[1].space.name == "Work" && spaces[1].space.icon == "💼" && spaces[1].space.color == "red" && spaces[2].space.name == "Work");
    CHECK(Shape(profile, kFavorites) == "Mail Cal " && Shape(profile, kDefaultSpaceID) == "My news Reading/ >Later/ >>An article ");
    CHECK(Shape(profile, Named(profile, "Work")) == "Wiki " && Shape(profile, Named(profile, "Work", 1)).empty());
    CHECK(done.tabs.size() == 1 && done.tabs[0].url == "https://open.example/1" && done.tabs[0].space == kDefaultSpaceID);
    CHECK(done.Summary() == "2 favorites, 2 new spaces, 3 pinned tabs, 2 folders and 1 open tab");
    CHECK(done.notes.size() == 4 && done.notes[0] == "Home was added to your space of this name."
        && done.notes[1] == "3 items aren’t web pages (a note or an easel, for example) and were left out." && done.notes[2] == "1 tab or folder was there already."
        && done.notes[3].find("2 profiles") != std::string::npos);
    // The profile keeps it all.
    std::string error;
    const auto kept = Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    CHECK(error.empty() && kept.pins == profile.pins && kept.spaces == profile.spaces);

    // Again: nothing comes twice, and what the user changed stays.
    const auto list = OrderedSpaces(profile.spaces, {});
    const auto news = std::find_if(profile.pins.begin(), profile.pins.end(), [](const auto& pin) { return pin.second.title == "My news"; })->first;
    CHECK(MovePin(profile.pins, list, news, Named(profile, "Work"), "") && RenameSpace(profile.spaces, Named(profile, "Work", 1), "Play"));
    const auto changed = profile;
    const auto again = StoreSidebar(profile, sidebar, { { kDefaultSpaceID, "https://open.example/1" } });
    CHECK(profile.pins == changed.pins && profile.spaces == changed.spaces && again.pins.empty() && again.spaces.empty() && again.tabs.empty() && again.Summary().empty());

    // Undo: all of it, or all but what was changed or used since.
    auto undone = changed;
    CHECK(UndoSidebar(undone, done) && undone.pins.size() == 1 && undone.pins.contains(news) && undone.spaces.size() == 3);
    undone = empty;
    const auto second = StoreSidebar(undone, sidebar);
    CHECK(undone.pins != empty.pins && UndoSidebar(undone, second) && undone.pins == empty.pins && undone.spaces == empty.spaces && !UndoSidebar(undone, second));

    // A space of that name is used; its own pins stay when the import goes.
    Profile own;
    own.pinsKept = true;
    const auto work = AddSpace(own.spaces, "Work", "green", "");
    Pin pin;
    pin.url = "https://own.example/";
    pin.space = work;
    AddPin(own.pins, OrderedSpaces(own.spaces, {}), pin);
    pin.url = "https://cal.example/";
    pin.space = kFavorites;
    AddPin(own.pins, OrderedSpaces(own.spaces, {}), pin);
    const auto before = own;
    const auto third = StoreSidebar(own, sidebar);
    CHECK(own.spaces.size() == 3 && own.spaces.at(work).color == "green" && Shape(own, work) == "https://own.example/ Wiki ");
    CHECK(third.spaces.size() == 1 && Shape(own, kFavorites) == "https://cal.example/ Mail ");
    CHECK(UndoSidebar(own, third) && own.pins == before.pins && own.spaces == before.spaces);
}

static void Choosing()
{
    const auto sidebar = *ParseSidebar(kFile);
    SpaceMap mine;
    const auto all = ListSidebar(sidebar, mine);
    CHECK(all.parts.size() == 2 && all.parts[0].profile == "Default" && all.parts[1].profile == "Profile 1");
    CHECK(all.Favorites() == 3 && all.Spaces() == 3 && all.Pinned() == 3 && all.Folders() == 2 && all.Open() == 1 && all.left == 3);
    CHECK(all.SpacesText() == "3 spaces, 3 pinned tabs and 2 folders");
    CHECK(all.Text() == "Profile “Default”\n1 favorite\n🏠 Home: 2 pinned tabs, 2 folders and 1 open tab. Goes into your space of this name.\n"
        "Work: empty. Becomes a new space.\n\nProfile “Profile 1”\n2 favorites\n💼 Work: 1 pinned tab. Becomes a new space.\n\n"
        "3 items aren’t web pages (a note or an easel, for example) and will be left out.\n");
    // One space of that name takes the first of two.
    const auto work = AddSpace(mine, "Work", "", "");
    const auto known = ListSidebar(sidebar, mine);
    CHECK(known.parts[1].spaces[0].there && !known.parts[0].spaces[1].there && known.parts[0].spaces[0].there);

    const auto second = ChooseSidebar(sidebar, { { "Profile 1" } });
    CHECK(second.favorites.size() == 1 && second.spaces.size() == 1 && ListSidebar(second, {}).parts.size() == 1);
    CHECK(ListSidebar(second, {}).Text().starts_with("2 favorites\n💼 Work"));
    CHECK(ChooseSidebar(sidebar, { {} }).spaces.empty() && ListSidebar(ChooseSidebar(sidebar, { {} }), {}).Text().empty());
    const auto pins = ChooseSidebar(sidebar, { { "Default", "Profile 1" }, false, true, false });
    CHECK(pins.favorites.empty() && ListSidebar(pins, {}).Open() == 0 && ListSidebar(pins, {}).Pinned() == 3);

    // Open tabs alone go into the space on show, and make none.
    Profile profile;
    profile.pinsKept = true;
    const auto open = ChooseSidebar(sidebar, { { "Default" }, false, false, true });
    CHECK(open.spaces.empty() && open.loose.size() == 2);
    auto done = StoreSidebar(profile, open);
    CHECK(profile.spaces.empty() && profile.pins.empty() && done.tabs.size() == 1 && done.tabs[0].space.empty() && done.Summary() == "1 open tab");
    const auto play = AddSpace(profile.spaces, "Play", "", "");
    done = StoreSidebar(profile, open, {}, play);
    CHECK(done.tabs.size() == 1 && done.tabs[0].space == play);
    // It is open already, in a window whose first space has no id yet.
    WindowSession window;
    window.tabs.push_back({ "https://open.example/1", "Open 1" });
    profile.windows.push_back(window);
    CHECK(StoreSidebar(profile, open, TabsOpenIn(profile), play).tabs.size() == 1);
    const auto home = StoreSidebar(profile, open, TabsOpenIn(profile));
    CHECK(home.tabs.empty() && home.Summary().empty() && home.notes.size() == 2 && home.notes[1] == "1 tab or folder was there already.");
}

// A file is whatever somebody gave the user.
static std::string File(const std::string& items, const std::string& pinned = "[{\"pinned\":{}},\"P\"]")
{
    return R"({"sidebar":{"containers":[{"spaces":[{"id":"S","title":"S","newContainerIDs":)" + pinned + R"(}],"items":[)" + items + "]}]}}";
}
static std::string Item(const std::string& id, const std::string& parent, const std::string& url, const std::string& title = "t")
{
    return R"({"id":")" + id + R"(","parentID":")" + parent + R"(","title":")" + title + R"(","data":)"
        + (url.empty() ? R"({"list":{}}})" : R"({"tab":{"savedURL":")" + url + R"("}}})");
}
static void Odd()
{
    CHECK(!ParseSidebar(std::string(200000, '[')) && !ParseSidebar(std::string("\xff\xfe{\"sidebar\"")));
    const std::string whole = kFile;
    for (size_t end = 0; end < whole.size(); end += 97) CHECK(!ParseSidebar(whole.substr(0, end)));

    // Folders inside each other, and in themselves.
    std::string items;
    for (int i = 0; i < 5000; ++i)
        items += (i ? "," : "") + Item("f" + std::to_string(i), i ? "f" + std::to_string(i - 1) : "P", "") + "," + Item("t" + std::to_string(i), "f" + std::to_string(i), "https://t" + std::to_string(i) + ".example/");
    auto read = ParseSidebar(File(items));
    CHECK(read && read->deep > 0);
    auto listed = ListSidebar(*read, {});
    CHECK(listed.Folders() == 8 && listed.Pinned() >= 60 && listed.Pinned() < 70 && listed.left == 1);
    Profile profile;
    profile.pinsKept = true;
    auto done = StoreSidebar(profile, *read);
    CHECK(done.pins.size() == listed.Folders() + listed.Pinned() && done.notes.back().find("in too many others") != std::string::npos);
    read = ParseSidebar(File(R"({"id":"a","parentID":"b","data":{"list":{}},"childrenIds":["b","a"]},{"id":"b","parentID":"a","data":{"list":{}},"childrenIds":["a"]})", "[{\"pinned\":{}},\"a\"]"));
    CHECK(read && ListSidebar(*read, {}).Folders() == 2);

    // Too many entries, pins and open tabs.
    items.clear();
    for (int i = 0; i < 21000; ++i) items += (i ? "," : "") + Item("t" + std::to_string(i), "P", "https://t" + std::to_string(i) + ".example/");
    const auto start = std::chrono::steady_clock::now();
    read = ParseSidebar(File(items, R"([{"pinned":{}},"P",{"unpinned":{}},"U"])"));
    CHECK(read && read->over == 1000 && ListSidebar(*read, {}).Pinned() == 20000);
    profile = {};
    profile.pinsKept = true;
    done = StoreSidebar(profile, *read);
    std::cout << "21000 entries in " << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() << " ms\n";
    CHECK(profile.pins.size() == kMaxPins && done.pins.size() == kMaxPins && done.notes.size() == 2);
    CHECK(done.notes[0].starts_with("18000 tabs or folders were left out") && done.notes[1].starts_with("1000 entries at the end"));
    CHECK(UndoSidebar(profile, done) && profile.pins.empty() && profile.spaces.empty());
    read = ParseSidebar(File(items, R"([{"unpinned":{}},"P"])"));
    profile = {};
    profile.pinsKept = true;
    done = StoreSidebar(profile, *read);
    CHECK(done.tabs.size() == kMaxSidebarTabs && done.notes[0] == "19500 open tabs were left out: one import opens 500.");
    CHECK(ListSidebar(*read, profile.spaces).Text().ends_with("Of the open tabs only the first 500 come over in one import.\n"));
    // Those that came are there already, and a window holds only so many.
    done = StoreSidebar(profile, *read, {}, {}, 12);
    CHECK(done.tabs.size() == 12 && done.notes[1] == "19988 open tabs were left out: the window has room for 12 more.");

    // Names are plain text in one line; addresses only of web pages, and without a password.
    const std::string longName(300000, 'x');
    read = ParseSidebar(File(Item("1", "P", "https://me:secret@a.example/", "a\\n\\u202eb\\u0000c") + "," + Item("2", "P", "file:///etc/passwd") + "," + Item("3", "P", "data:text/html,x") + ","
        + Item("4", "P", "https://b.example/" + longName) + "," + Item("5", "P", "https://c.example/", longName) + "," + Item("6", "P", "summit:settings") + "," + Item("7", "P", "https://d.example")));
    CHECK(read);
    listed = ListSidebar(*read, {});
    CHECK(listed.Pinned() == 3 && listed.left == 4);
    profile = {};
    profile.pinsKept = true;
    done = StoreSidebar(profile, *read);
    CHECK(done.pins.size() == 3);
    for (const auto& [id, pin] : done.pins)
        CHECK(pin.url.starts_with("https://") && pin.url.find("secret") == std::string::npos && pin.title.size() <= 128 && pin.title.find('\n') == std::string::npos
            && pin.title.find("\u202e") == std::string::npos && pin.title.find('\0') == std::string::npos);
}

static void Many()
{
    Sidebar sidebar;
    for (int s = 0; s < 40; ++s) {
        SidebarSpace space;
        space.id = "s" + std::to_string(s);
        space.name = "Space " + std::to_string(s);
        space.profile = "Default";
        for (int i = 0; i < 25; ++i) {
            SidebarNode node;
            node.id = space.id + "." + std::to_string(i);
            node.url = "https://" + node.id + ".example/";
            space.pinned.push_back(node);
        }
        sidebar.spaces.push_back(space);
    }
    Profile profile;
    profile.pinsKept = true;
    const auto start = std::chrono::steady_clock::now();
    const auto done = StoreSidebar(profile, sidebar);
    std::cout << profile.pins.size() << " pins stored in "
              << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() << " ms\n";
    CHECK(profile.spaces.size() == kMaxSpaces && profile.pins.size() == (kMaxSpaces - 1) * 25);
    CHECK(done.notes.size() == 1 && done.notes[0] == "9 spaces were left out: Summit has room for 32.");
}

// The list of links that Arc exports (#1364).
static void List()
{
    const std::string file = "# Home\n\n## Favorites\n- https://mail.example/\n- https://news.example/\n\n## Reading\n- https://read.example/a\n\n### Later\n- https://read.example/b\n- arc://settings\n\n"
                             "## Favorites\n- https://fav.example/\n\n# Work\n\n## Favorites\n- https://wiki.example/\n- https://wiki.example/\n\n# Work\n\n## Wikis\n- https://wiki.example/\n";
    std::string error;
    const auto read = ParseSidebarList(file, &error);
    CHECK(read && read->list && read->spaces.size() == 3 && read->favorites.empty() && error.empty());
    CHECK(ListSidebar(*read, {}).Pinned() == 7 && ListSidebar(*read, {}).Folders() == 4 && ListSidebar(*read, {}).left == 1);
    Profile profile;
    profile.pinsKept = true;
    auto done = StoreSidebar(profile, *read);
    CHECK(Shape(profile, kDefaultSpaceID) == "https://mail.example/ https://news.example/ Reading/ >https://read.example/a >Later/ >>https://read.example/b Favorites/ >https://fav.example/ ");
    CHECK(Shape(profile, kFavorites).empty() && Shape(profile, Named(profile, "Work")) == "https://wiki.example/ " && Shape(profile, Named(profile, "Work", 1)) == "Wikis/ >https://wiki.example/ ");
    // Again, also with Windows' line ends and a mark at the start.
    std::string windows = "\xef\xbb\xbf";
    for (const char c : file) windows += c == '\n' ? "\r\n" : std::string(1, c);
    const auto before = profile;
    done = StoreSidebar(profile, *ParseSidebarList(windows));
    CHECK(profile.pins == before.pins && profile.spaces == before.spaces && done.pins.empty());

    // As open tabs, when the person says so.
    SidebarChoice choice { { "Default" } };
    choice.asOpen = true;
    profile = {};
    profile.pinsKept = true;
    done = StoreSidebar(profile, ChooseSidebar(*read, choice));
    CHECK(done.pins.empty() && done.tabs.size() == 7 && done.tabs[3].url == "https://read.example/b" && profile.spaces.size() == 3);

    // After Arc's own file nothing comes twice.
    profile = {};
    profile.pinsKept = true;
    StoreSidebar(profile, *ParseSidebar(kFile));
    done = StoreSidebar(profile, *ParseSidebarList("# Home\n- https://news.example/\n- https://new.example/\n"));
    CHECK(done.pins.size() == 1 && done.pins.begin()->second.url == "https://new.example/");

    // No such file, with a reason.
    for (const auto& [text, why] : std::vector<std::pair<std::string, std::string>> { { "", "empty" }, { "\n\n", "empty" }, { "Hello\n", "no list" }, { "## Favorites\n- https://a.example/\n", "no list" },
             { "# My notes\n\nSome text\n", "Line 3" }, { "# Home\n- https://a.example/\n<html>", "Line 3" }, { "# Home\n", "no links" }, { "\xff\xfe#\0", "no list" }, { "{\"sidebar\":1}", "no list" } }) {
        error.clear();
        CHECK(!ParseSidebarList(text, &error) && error.find(why) != std::string::npos);
    }
    // Headings in each other without end, and a long list.
    std::string odd = "# Home\n";
    for (int i = 2; i < 300; ++i) odd += std::string(i, '#') + " f\n- https://t" + std::to_string(i) + ".example/\n";
    const auto deep = ParseSidebarList(odd);
    CHECK(deep && deep->deep > 0 && ListSidebar(*deep, {}).Folders() == 8 && ListSidebar(*deep, {}).Pinned() == 298);
    odd = "# Home\n";
    for (int i = 0; i < 21000; ++i) odd += "- https://t" + std::to_string(i) + ".example/\n";
    CHECK(ParseSidebarList(odd)->over == 1001);

    // From a file, either kind.
    const auto path = std::filesystem::temp_directory_path() / ("summit-arc-" + std::to_string(getpid()));
    const auto write = [&](const std::string& text) { std::ofstream(path, std::ios::binary) << text; };
    write(file);
    CHECK(ReadSidebarFile(path)->list);
    write(kFile);
    CHECK(!ReadSidebarFile(path)->list);
    write("{\"a\":1}");
    CHECK(!ReadSidebarFile(path, &error) && error.find("damaged") != std::string::npos);
    std::filesystem::remove(path);
    CHECK(!ReadSidebarFile(path, &error) && error.find("could not be read") != std::string::npos);
}

static void Themes()
{
    const auto file = [](const std::string& background, const std::string& items = "") {
        return R"({"sidebar":{"containers":[{"spaces":[{"id":"S","title":"Work","profile":{"custom":{"_0":{"directoryBasename":"Profile 1"}}},"newContainerIDs":[{"pinned":{}},"P"],"customInfo":{"windowTheme":{"background":)"
            + background + R"(}}},{"id":"T","title":"Play","profile":{"default":true}}],"items":[)" + items + "]}]}}";
    };
    const std::string look = R"({"_0":{"style":{"color":{"_0":{"blendedGradient":{"_0":{"baseColors":[{"red":1,"green":0,"blue":0},{"red":0,"green":0.5,"blue":1.2},"x",{"red":0,"green":1,"blue":0},{"red":0,"green":0,"blue":0}],"modifiers":{"intensityFactor":0.8,"noiseFactor":0.25}}}}}}}})";
    auto read = ParseSidebar(file("{\"single\":" + look + "}"));
    CHECK(read && read->spaces[0].theme && !read->spaces[1].theme);
    const auto theme = *read->spaces[0].theme;
    CHECK((theme.colors == std::vector<uint32_t> { 0xff0000, 0x0080ff, 0x00ff00 }) && theme.strength == 80 && theme.grain == 25 && theme.color == "red" && ValidTheme(theme));
    read = ParseSidebar(file(R"({"single":{"_0":{"style":{"color":{"_0":{"blendedSingleColor":{"_0":{"color":{"red":0,"green":0,"blue":1}}}}}}}}})"));
    CHECK(read->spaces[0].theme->colors.size() == 1);
    for (const auto* odd : { "3", "{}", "{\"single\":{\"_0\":[]}}", R"({"single":{"_0":{"style":{"color":{"_0":{"blendedGradient":{"_0":{"baseColors":[{"red":"x"}]}}}}}}}})" }) CHECK(!ParseSidebar(file(odd))->spaces[0].theme);

    // Two pages side by side come as tabs beside each other.
    const std::string split = R"({"id":"P","childrenIds":["a","v","b"],"data":{"itemContainer":{}}},)" + Item("a", "P", "https://a.example/") + "," + Item("b", "P", "https://b.example/")
        + R"(,{"id":"v","parentID":"P","childrenIds":["l","r"],"data":{"splitView":{"layoutOrientation":"horizontal"}}},)" + Item("r", "v", "https://r.example/", "right") + "," + Item("l", "v", "https://l.example/", "left");
    read = ParseSidebar(file("{\"single\":" + look + "}", split));
    Profile profile;
    profile.pinsKept = true;
    CHECK((ProfilesForContainers(*read, profile.spaces) == std::vector<std::string> { "Profile 1" }));
    const auto done = StoreSidebar(profile, *read, {}, {}, kMaxSidebarTabs, { { "Profile 1", 7 } });
    const auto work = Named(profile, "Work");
    CHECK(Shape(profile, work) == "t left right t " && profile.spaces.at(work).theme == theme && profile.spaces.at(work).color == "red");
    CHECK(profile.spaceContainers == (std::map<std::string, uint32_t> { { work, 7 } }) && ProfilesForContainers(*read, profile.spaces).empty());
    std::string error;
    CHECK(Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error).spaces == profile.spaces);
    CHECK(UndoSidebar(profile, done) && profile.spaceContainers.empty() && profile.pins.empty());
    // A space of the user's own keeps its colours and its sign-ins.
    AddSpace(profile.spaces, "Work", "green", "");
    CHECK(ProfilesForContainers(*read, profile.spaces).empty());
    StoreSidebar(profile, *read, {}, {}, kMaxSidebarTabs, { { "Profile 1", 7 } });
    CHECK(profile.spaceContainers.empty() && profile.spaces.at(Named(profile, "Work")).color == "green" && !profile.spaces.at(Named(profile, "Work")).theme);
}

int main()
{
    List();
    Themes();
    Reading();
    Storing();
    Choosing();
    Odd();
    Many();
    std::cout << checks << " sidebar import checks passed\n";
    return 0;
}
