#pragma once
// Tab groups inside tab groups, and folders of pinned tabs (#736). A group's
// parent is saved with it (WindowSession::TabGroup::parent). The tabs of a
// group stay together in the strip, those of a group inside it among them;
// the vertical tabs indent the inner groups, the tabs across the top show
// each as a group of its own called "Outer / Inner". Pure rules: the front
// ends own the tabs. docs/tabs-and-links.md.
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace summit::groups {

// How deep groups go: a group in a group in a group.
constexpr int kMaxDepth = 3;

struct Group {
    int64_t id = 0;      // the front end's, never 0
    int64_t parent = 0;  // 0: at the top
    std::string title;
    bool collapsed = false;
};
struct Tab {
    int64_t id = 0;
    int64_t group = 0;
};

const Group* Find(const std::vector<Group>&, int64_t id);
// The groups around one, outermost first, itself last.
std::vector<int64_t> Path(const std::vector<Group>&, int64_t id);
// "Work / Reviews"; an empty title is left out.
std::string FullTitle(const std::vector<Group>&, int64_t id);
// Whether a group may go into another (0: to the top): not into itself or a
// group inside it, and not deeper than kMaxDepth with what it holds.
bool CanMove(const std::vector<Group>&, int64_t group, int64_t parent);
// Clears parents that are missing, go round in circles or are too deep
// (a damaged session). Whether anything changed.
bool Repair(std::vector<Group>&);
// Removing a group (Ungroup): what is directly in it goes to its parent.
void Remove(std::vector<Group>&, std::vector<Tab>&, int64_t group);
// Its tabs, those of the groups inside it included.
std::vector<int64_t> TabsIn(const std::vector<Group>&, const std::vector<Tab>&, int64_t group);
// The order that keeps every group's tabs together, each where its first
// tab is; ordered tabs stay as they are. Call after a tab or group moved.
std::vector<int64_t> Arranged(const std::vector<Group>&, const std::vector<Tab>&);

// The vertical tabs' rows for tabs in Arranged order. A collapsed group is
// its header alone, except that keep (the selected tab) stays shown.
struct Row {
    bool header = false;
    int64_t id = 0;      // the group's or the tab's
    int depth = 0;       // indents
    size_t tabs = 0;     // a header: how many tabs it holds, inner ones too
    bool operator==(const Row&) const = default;
};
std::vector<Row> Rows(const std::vector<Group>&, const std::vector<Tab>&, int64_t keep = 0);

// Sorting inside a group: its tabs in the wanted order (from
// TabHygiene.h's sorting of these tabs), the places other tabs and inner
// groups take between them unchanged.
std::vector<int64_t> SortedInside(const std::vector<Tab>& tabs, int64_t group, const std::vector<int64_t>& wanted);

// Folders of pinned tabs: WindowSession::pinFolders and each pin's folder.
// A folder is a tile of its own at its first pin's place; it goes with its
// last pin. The tiles, in order: a pin's index, or a folder with its pins.
struct Tile {
    uint32_t folder = 0;         // 0: one pin, else the folder's index + 1
    std::vector<uint32_t> pins;
    bool operator==(const Tile&) const = default;
};
std::vector<Tile> Tiles(const std::vector<uint32_t>& pinFolder, size_t folders);

} // namespace summit::groups
