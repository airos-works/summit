// Arc's sidebar file as spaces and pinned tabs (#1039).
#include "core/Profile.h"
#include "core/SidebarImport.h"
#include <chrono>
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
    CHECK(done.Summary() == "3 spaces, 5 pinned tabs, 2 folders and 1 open tab");
    CHECK(done.notes.size() == 2 && done.notes[0].starts_with("3 things in Arc’s sidebar are no web page") && done.notes[1].find("2 profiles") != std::string::npos);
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

int main()
{
    Reading();
    Storing();
    Many();
    std::cout << checks << " sidebar import checks passed\n";
    return 0;
}
