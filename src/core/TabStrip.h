#pragma once
// The order of a window's tabs with its pinned tabs and tab groups: which
// tab goes where when tabs are pinned, grouped, moved, dragged or sorted.
// Pinned tabs come first and are in no group; a group's tabs stay together;
// a tab put between two tabs of a group joins it. A group can be in another
// and pinned tabs in a folder (#736, TabGroups.h): the tabs of the groups
// inside a group are its tabs too. Pure rules, host-tested in
// tests/TabStripTests.cpp; the front end owns the tabs and follows `tabs`.
#include "Profile.h"
#include "TabGroups.h"
#include "TabHygiene.h"

#include <cstddef>
#include <cstdint>
#include <functional>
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
        int64_t group = 0; // 0: none; the innermost one it is in
        int64_t folder = 0; // of pinned tabs
        bool operator==(const Tab&) const = default;
    };
    struct Group {
        int64_t id = 0; // unique in the process
        std::string title;
        std::string color = "grey";
        bool collapsed = false;
        int64_t parent = 0; // the group it is in
        bool operator==(const Group&) const = default;
    };
    struct Folder {
        int64_t id = 0; // from the groups' numbers: no group has it
        std::string title;
        bool operator==(const Folder&) const = default;
    };
    std::vector<Tab> tabs;
    std::vector<Group> groups;
    std::vector<Folder> folders;

    const Tab* Find(int64_t id) const;
    const Group* FindGroup(int64_t group) const;
    size_t Index(int64_t id) const; // tabs.size() when missing
    size_t PinnedCount() const;
    // Its tabs, those of the groups inside it too.
    std::vector<int64_t> Members(int64_t group) const;
    // The groups around one, outermost first, itself last.
    std::vector<int64_t> Path(int64_t group) const;
    // "Outer / Inner"; empty titles are left out.
    std::string FullTitle(int64_t group) const;
    // Whether a tab is hidden by a collapsed group around it.
    bool Hidden(int64_t id) const;
    // The groups' headers and the tabs to show after the pinned ones.
    std::vector<summit::groups::Row> Rows(int64_t keep) const;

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
    // where the first of the tabs is, inside `parent`), after its last tab, in
    // the order given; pinned tabs are unpinned. The group's id, 0 for no
    // such group.
    int64_t AddToGroup(const std::vector<int64_t>& ids, int64_t group = 0, const std::string& title = {}, const std::string& color = {}, int64_t parent = 0);
    // Takes tabs out of their groups, each to the place after its group and
    // into the group around that.
    bool Ungroup(const std::vector<int64_t>& ids);
    // What is in it goes to the group around it.
    void Dissolve(int64_t group);
    // A group's tabs so that they start before the tab now at `index`
    // (tabs.size(): the end), into the group `into` (0: into none).
    bool MoveGroup(int64_t group, size_t index, int64_t into = 0);
    // Into another group, after its last tab, or out of all (0), after the
    // outermost it was in.
    bool CanPutGroup(int64_t group, int64_t into) const;
    bool PutGroup(int64_t group, int64_t into);
    // A group's own tabs; those of other groups keep their places.
    bool SortGroup(int64_t group, const std::vector<HygieneTab>& tabs, TabSort by);

    // Folders of pinned tabs. A folder goes with its last pin.
    const Folder* FindFolder(int64_t folder) const;
    std::vector<int64_t> Pins(int64_t folder) const;
    // A pinned tab into a folder (0: a new one), after its last pin. The
    // folder's id, 0 when it cannot.
    int64_t PutInFolder(int64_t id, int64_t folder = 0, const std::string& title = {});
    bool TakeFromFolder(int64_t id);
    bool SetFolderTitle(int64_t folder, const std::string& title);
    void RemoveFolder(int64_t folder); // the pins stay
    // Its pins so that they start before the tab now at `index`.
    bool MoveFolder(int64_t folder, size_t index);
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

    // What a tab is in, for Reopen Closed Tab (#818; the front end adds a
    // pin's address and name), and a new tab back there at `index`: into the
    // group or folder of that name where there is one, else into a new one.
    // here: which groups count as there, all without it (a front end with
    // spaces takes those of the tab's space).
    ClosedPlace PlaceOf(int64_t id) const;
    void PutBack(int64_t id, const ClosedPlace&, size_t index, const std::function<bool(int64_t group)>& here = {});

    static int64_t NewGroupID();
    bool operator==(const TabStrip&) const = default;

private:
    std::string NextColor() const;
    std::vector<summit::groups::Group> CoreGroups() const;
    std::vector<summit::groups::Tab> CoreTabs() const;
    bool Inside(int64_t at, int64_t group) const;
    int64_t Common(int64_t a, int64_t b) const;
    void Leave(Tab&, size_t index);
};

// Tabs side by side keep their width while the pointer closes one after the
// other, so that the next tab's cross comes under it (#930). After the last
// one of the row the others grow to where it ended, which puts the cross of
// the new last one there. Released when the pointer leaves the row, and by a
// new tab.
class HeldTabWidth {
public:
    // A click closes a tab of this width; end: of the last tab, where it ends
    // from the start of the row (0 for the others).
    void Closing(double width, double end = 0) { fWidth = width; fEnd = end; }
    bool Held() const { return fWidth > 0; }
    // The window's tabs were counted anew.
    void Counted(size_t tabs);
    // Whether the width changes with it.
    bool Release();
    // For the row's tabs, which share it with labels of the length `labels`;
    // natural: their width without this.
    double Width(double natural, double labels, size_t tabs) const;

private:
    double fWidth = 0, fEnd = 0;
    size_t fTabs = 0;
};

} // namespace summit
