// Groups in groups and folders of pinned tabs (#736).
#include "core/Profile.h"
#include "core/TabGroups.h"
#include <iostream>

using namespace summit;
using namespace summit::groups;

namespace {
int failures = 0;
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
using IDs = std::vector<int64_t>;
}

int main()
{
    // 1 holds 2, which holds 3; 4 is at the top.
    std::vector<Group> list = { { 1, 0, "Work", false }, { 2, 1, "Reviews", false }, { 3, 2, "", false }, { 4, 0, "Home", false } };
    Expect(Path(list, 3) == IDs { 1, 2, 3 } && Path(list, 9).empty(), "path");
    Expect(FullTitle(list, 2) == "Work / Reviews" && FullTitle(list, 3) == "Work / Reviews", "full title");
    Expect(!CanMove(list, 1, 3) && !CanMove(list, 1, 1) && CanMove(list, 3, 0) && CanMove(list, 3, 4) && !CanMove(list, 9, 0), "into itself");
    Expect(CanMove(list, 2, 4) && !CanMove(list, 4, 3) && !CanMove(list, 1, 4), "depth");

    auto broken = std::vector<Group> { { 1, 2, "", false }, { 2, 1, "", false }, { 3, 9, "", false }, { 4, 4, "", false }, { 5, 3, "", false } };
    Expect(Repair(broken) && !broken[2].parent && !broken[3].parent && broken[4].parent == 3, "missing parents and circles");
    Expect(Path(broken, 1).size() <= 2 && !Repair(broken), "one repair is enough");

    std::vector<Tab> tabs = { { 10, 0 }, { 11, 2 }, { 12, 4 }, { 13, 1 }, { 14, 3 }, { 15, 2 }, { 16, 0 }, { 17, 4 } };
    Expect(TabsIn(list, tabs, 1) == IDs { 11, 13, 14, 15 } && TabsIn(list, tabs, 3) == IDs { 14 }, "tabs inside");
    const auto order = Arranged(list, tabs);
    Expect(order == IDs { 10, 11, 14, 15, 13, 12, 17, 16 }, "arranged");
    std::vector<Tab> arranged;
    for (auto id : order) for (const auto& tab : tabs) if (tab.id == id) arranged.push_back(tab);
    Expect(Arranged(list, arranged) == order, "arranging again changes nothing");

    const std::vector<Row> all = { { false, 10, 0, 0 }, { true, 1, 0, 4 }, { true, 2, 1, 3 }, { false, 11, 2, 0 }, { true, 3, 2, 1 }, { false, 14, 3, 0 }, { false, 15, 2, 0 }, { false, 13, 1, 0 },
        { true, 4, 0, 2 }, { false, 12, 1, 0 }, { false, 17, 1, 0 }, { false, 16, 0, 0 } };
    Expect(Rows(list, arranged) == all, "rows");
    list[1].collapsed = true;
    Expect(Rows(list, arranged).size() == 8 && Rows(list, arranged, 14).size() == 9, "an inner group collapsed, and the selected tab in it");
    list[0].collapsed = true;
    Expect(Rows(list, arranged).size() == 6, "the outer group collapsed");

    Expect(SortedInside(arranged, 2, { 15, 11, 10 }) == IDs { 10, 15, 14, 11, 13, 12, 17, 16 }, "sorting leaves the others where they are");

    Remove(list, tabs, 2);
    Expect(!Find(list, 2) && Find(list, 3)->parent == 1 && tabs[1].group == 1, "ungroup inside a group");

    Expect(Tiles({ 0, 1, 0, 1, 7, 2 }, 2) == std::vector<Tile> { { 0, { 0 } }, { 1, { 1, 3 } }, { 0, { 2 } }, { 0, { 4 } }, { 2, { 5 } } }, "tiles");

    // The session.
    Profile profile;
    WindowSession window;
    for (int i = 0; i < 4; ++i) window.tabs.push_back({ "https://a.test/" + std::to_string(i), "A" });
    window.pinned = 2;
    window.pinFolders = { { "Mail", "\xF0\x9F\x93\xAC", "blue" } };
    window.pinFolderOf = { 1, 1 };
    window.groups = { { "Work", "blue", false, 0 }, { "Reviews", "red", true, 1 } };
    window.tabGroups = { 0, 0, 1, 2 };
    profile.windows = { window };
    std::string error;
    auto document = nlohmann::json::parse(profile.Serialize());
    auto read = Profile::FromJSON(document, error);
    Expect(error.empty() && read.windows[0].groups == window.groups && read.windows[0].pinFolders == window.pinFolders && read.windows[0].pinFolderOf == window.pinFolderOf, "round trip " + error);
    document["windows"][0]["groups"][0]["parent"] = 2;
    read = Profile::FromJSON(document, error);
    Expect(error.empty() && !(read.windows[0].groups[0].parent && read.windows[0].groups[1].parent), "a circle in a damaged profile");
    if (!failures) std::cout << "Tab groups tests passed\n";
    return failures != 0;
}
