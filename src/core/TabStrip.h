#pragma once
// The order of a window's tabs with its pinned tabs and tab groups: which
// tab goes where when tabs are pinned, grouped, moved, dragged or sorted.
// Pinned tabs come first and are in no group; a group's tabs stay together;
// a tab put between two tabs of a group joins it. Pure rules, host-tested in
// tests/TabStripTests.cpp; the front end owns the tabs and follows `tabs`.
#include "Profile.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

// Tab groups' colours (Chrome's tabGroups.Color) with their labels and RGB.
struct GroupColor {
    const char* name;
    const char* label;
    uint32_t rgb;
};
const std::vector<GroupColor>& GroupColors();
const GroupColor& FindGroupColor(std::string_view name); // grey when unknown

class TabStrip {
public:
    struct Tab {
        int64_t id = 0;
        bool pinned = false;
        int64_t group = 0; // 0: none
        bool operator==(const Tab&) const = default;
    };
    struct Group {
        int64_t id = 0; // unique in the process
        std::string title;
        std::string color = "grey";
        bool collapsed = false;
        bool operator==(const Group&) const = default;
    };
    std::vector<Tab> tabs;
    std::vector<Group> groups;

    const Tab* Find(int64_t id) const;
    const Group* FindGroup(int64_t group) const;
    size_t Index(int64_t id) const; // tabs.size() when missing
    size_t PinnedCount() const;
    std::vector<int64_t> Members(int64_t group) const;

    // A new tab before `index` (clamped after the pinned tabs). Between two
    // tabs of a group it joins the group.
    void Insert(int64_t id, size_t index);
    void Remove(int64_t id);
    // Moves a tab so that it ends up at `index`; a pinned tab stays among
    // the pinned ones, the others after them. False when nothing moved.
    bool Move(int64_t id, size_t index);
    // To the end of the pinned tabs, or to the start of the others.
    bool SetPinned(int64_t id, bool pinned);
    // Puts tabs in a group (0: a new one, in the first colour no group has,
    // where the first of the tabs is), after its last tab, in the order
    // given; pinned tabs are unpinned. The group's id, 0 for no such group.
    int64_t AddToGroup(const std::vector<int64_t>& ids, int64_t group = 0, const std::string& title = {}, const std::string& color = {});
    // Takes tabs out of their groups, each to the place after its group.
    bool Ungroup(const std::vector<int64_t>& ids);
    void Dissolve(int64_t group);
    // A group's tabs so that they start before the tab now at `index`
    // (tabs.size(): the end), never into another group.
    bool MoveGroup(int64_t group, size_t index);
    // The tabs in this order (SortedTabs); ignored unless it has them all.
    bool SetOrder(const std::vector<int64_t>& ids);
    bool SetTitle(int64_t group, const std::string& title);
    bool SetColor(int64_t group, std::string_view color);
    bool SetCollapsed(int64_t group, bool collapsed);

    // A tab dropped before the tab now at `index` in the strip. `group`: the
    // group it was dropped in (0: beside groups), for the places at a
    // group's ends, where both are possible.
    bool Drop(int64_t id, size_t index, int64_t group);

    // Undo and Redo (ChangeStack.h): the strip as `target` had it, plus the
    // tabs opened since, at their places. Tabs of target that this strip
    // lacks are in the result too: the front end reopens them. gone: tabs
    // to leave out (Redo of a close).
    TabStrip Merged(const TabStrip& target, const std::vector<int64_t>& gone = {}) const;

    // The rules above for the present order; true when something changed.
    bool Normalize();

    // The session's form, and back (tabs: the ids of the restored tabs, in
    // the session's order).
    void Save(WindowSession&) const;
    void Load(const WindowSession&, const std::vector<int64_t>& ids);

    static int64_t NewGroupID();
    bool operator==(const TabStrip&) const = default;

private:
    std::string NextColor() const;
};

} // namespace summit
