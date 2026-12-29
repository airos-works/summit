// The order of a window's tabs, pinned tabs and tab groups (TabStrip.h).
#include "core/TabStrip.h"
#include <cmath>
#include <iostream>

using namespace summit;

namespace {
int failures = 0;
// "p1 2 a3 a4 5": pinned 1, loose 2, 3 and 4 in the first group, loose 5.
std::string Text(const TabStrip& strip)
{
    std::string text;
    for (const auto& tab : strip.tabs) {
        if (!text.empty()) text += ' ';
        if (tab.pinned) text += 'p';
        for (size_t i = 0; i < strip.groups.size(); ++i)
            if (tab.group == strip.groups[i].id) text += static_cast<char>('a' + i);
        text += std::to_string(tab.id);
    }
    return text;
}
void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
void Same(const TabStrip& strip, const std::string& expected, const std::string& what)
{
    Expect(Text(strip) == expected, what + ": \"" + Text(strip) + "\", expected \"" + expected + "\"");
}
TabStrip Six()
{
    TabStrip strip;
    for (int64_t id = 1; id <= 6; ++id) strip.Insert(id, 100);
    return strip;
}
}

int main()
{
    auto strip = Six();
    Same(strip, "1 2 3 4 5 6", "inserted");
    Expect(strip.SetPinned(4, true) && strip.SetPinned(2, true), "pinned");
    Same(strip, "p4 p2 1 3 5 6", "pins first, in the order pinned");
    Expect(!strip.Move(1, 0), "an ordinary tab stays after the pins");
    Expect(strip.Move(4, 5), "a pin moves among the pins");
    Same(strip, "p2 p4 1 3 5 6", "pins reordered");
    strip.Insert(7, 0);
    Same(strip, "p2 p4 7 1 3 5 6", "a new tab goes after the pins");
    Expect(strip.SetPinned(2, false), "unpinned");
    Same(strip, "p4 2 7 1 3 5 6", "an unpinned tab leads the others");

    strip = Six();
    const auto first = strip.AddToGroup({ 5, 2 }, 0, "Trip");
    Same(strip, "1 3 4 a5 a2 6", "a new group sits where its first tab was");
    Expect(strip.FindGroup(first)->color == "grey" && strip.FindGroup(first)->title == "Trip", "colour and title");
    const auto second = strip.AddToGroup({ 1 }, 0, {}, "red");
    Expect(second != first && strip.FindGroup(second)->color == "red", "a second group");
    strip.AddToGroup({ 3 }, first);
    Same(strip, "b1 4 a5 a2 a3 6", "joined after its last tab");
    Expect(!strip.AddToGroup({ 3 }, 99999), "no such group");
    strip.Ungroup({ 5 });
    Same(strip, "b1 4 a2 a3 5 6", "left to the place after its group");
    Expect(strip.Move(6, 3), "moved");
    Same(strip, "b1 4 a2 a6 a3 5", "a tab put inside a group joins it");
    strip.Move(6, 5);
    Same(strip, "b1 4 a2 a3 5 6", "moved out, it leaves");
    strip.Dissolve(second);
    Expect(strip.groups.size() == 1, "an empty group is gone");

    // Dropping at a group's ends.
    Expect(strip.Drop(6, 2, first), "dropped before the group's first tab");
    Same(strip, "1 4 a6 a2 a3 5", "in the group");
    Expect(strip.Drop(6, 2, 0), "dropped beside it");
    Same(strip, "1 4 6 a2 a3 5", "not in the group");
    Expect(strip.Drop(6, 4, 0), "between two members");
    Same(strip, "1 4 a2 a6 a3 5", "always in the group");
    Expect(!strip.Drop(6, 3, first), "where it was");

    strip = Six();
    const auto left = strip.AddToGroup({ 1, 2 }), right = strip.AddToGroup({ 4, 5 });
    Expect(strip.MoveGroup(left, 4), "moved into the other group's place");
    Same(strip, "3 b4 b5 a1 a2 6", "after it, not into it");
    Expect(strip.MoveGroup(right, 6) && !strip.MoveGroup(right, 6), "to the end, once");
    Same(strip, "3 a1 a2 6 b4 b5", "at the end");
    Expect(strip.AddToGroup({ 6 }, 0) != 0, "a group between");
    strip.SetPinned(1, true);
    Same(strip, "p1 3 a2 c6 b4 b5", "a pinned tab is in no group");
    Expect(!strip.SetOrder({ 1, 2 }) && strip.SetOrder({ 1, 2, 3, 6, 5, 4 }), "an order has every tab");
    Same(strip, "p1 a2 3 c6 b5 b4", "sorted");

    // Undo keeps what was opened since and brings back what was closed.
    const auto before = strip;
    strip.Remove(4);
    strip.Remove(5);
    strip.Insert(8, 2);
    Same(strip, "p1 a2 8 3 b6", "closed two, opened one");
    const auto undone = strip.Merged(before);
    Same(undone, "p1 a2 8 3 c6 b5 b4", "undone");
    Same(undone.Merged(strip, { 4, 5 }), "p1 a2 8 3 b6", "redone");
    // Not between the tabs of a group that comes back.
    TabStrip all;
    for (int64_t id : { 1, 2, 3 }) all.Insert(id, size_t(id));
    Expect(all.AddToGroup({ 1, 2, 3 }, 0) != 0, "a group of all tabs");
    all.Insert(9, 3); // opened by closing all of them, and used since
    auto others = all;
    for (int64_t id : { 1, 2, 3 }) others.Remove(id);
    others.Insert(8, 1);
    Same(others, "9 8", "closed all three, opened one");
    Same(others.Merged(all), "a1 a2 a3 8 9", "the new one is outside of the group");

    // The session.
    WindowSession session;
    session.pinned = 9;
    before.Save(session);
    Expect(session.pinned == 1 && session.groups.size() == 3 && session.tabGroups.size() == 6, "saved");
    TabStrip loaded;
    loaded.Load(session, { 1, 2, 3, 6, 5, 4 });
    Same(loaded, "p1 a2 3 c6 b5 b4", "restored");
    session.tabGroups = { 7, 1 };
    session.pinned = 0;
    loaded.Load(session, { 1, 2, 3 });
    Same(loaded, "1 a2 3", "a group that is not there");
    Expect(loaded.groups.size() == 1, "groups without tabs are gone");

    // Groups in groups (#736): the letter is the innermost one.
    strip = Six();
    const auto outer = strip.AddToGroup({ 2, 3, 4 }, 0, "Work");
    const auto inner = strip.AddToGroup({ 3 }, 0, "Reviews", {}, outer);
    Same(strip, "1 a2 b3 a4 5 6", "a group inside, where its tab was");
    Expect(strip.Members(outer) == std::vector<int64_t> { 2, 3, 4 } && strip.Members(inner) == std::vector<int64_t> { 3 }, "the outer group has the inner one's tabs");
    Expect(strip.FullTitle(inner) == "Work / Reviews", "the full title");
    strip.AddToGroup({ 6 }, inner);
    Same(strip, "1 a2 b3 b6 a4 5", "from outside into the inner group, the outer one's tabs stay (ad829627)");
    strip.AddToGroup({ 5 }, outer);
    Same(strip, "1 a2 b3 b6 a4 a5", "after the outer group's last tab");
    Expect(strip.Move(1, 2), "moved between the two groups' tabs");
    Same(strip, "a2 b3 b1 b6 a4 a5", "inside the inner one it joins that");
    Expect(strip.Move(1, 0), "to the front");
    Same(strip, "a1 a2 b3 b6 a4 a5", "it leaves the inner one only, beside the outer one's tabs");
    strip.Drop(1, 0, 0);
    Same(strip, "1 a2 b3 b6 a4 a5", "dropped beside the groups");
    Expect(strip.Drop(6, 5, outer), "dropped between tabs of the outer group");
    Same(strip, "1 a2 b3 a4 a6 a5", "in the outer group");
    strip.Ungroup({ 3 });
    Same(strip, "1 a2 a3 a4 a6 a5", "out of the inner group into the outer one");
    Expect(strip.groups.size() == 1, "the inner group is gone");

    strip = Six();
    const auto top = strip.AddToGroup({ 1, 2 }), other = strip.AddToGroup({ 4, 5 });
    Expect(!strip.PutGroup(top, top) && strip.PutGroup(top, other), "a group into another");
    Same(strip, "3 b4 b5 a1 a2 6", "after its last tab");
    Expect(strip.FindGroup(top)->parent == other && !strip.PutGroup(other, top), "not in a circle");
    Expect(strip.MoveGroup(top, 2, other), "moved in it");
    Same(strip, "3 b4 a1 a2 b5 6", "between its tabs");
    Expect(strip.SetCollapsed(other, true) && strip.Hidden(1) && strip.Hidden(4) && !strip.Hidden(3), "collapsing hides the inner tabs");
    const auto rows = strip.Rows(1);
    Expect(rows.size() == 4 && rows[1] == groups::Row { true, other, 0, 4 } && rows[2] == groups::Row { false, 1, 2, 0 }, "the header and the selected tab");
    strip.SetCollapsed(other, false);
    WindowSession nested;
    strip.Save(nested);
    TabStrip back;
    back.Load(nested, { 3, 4, 1, 2, 5, 6 });
    Same(back, "3 b4 a1 a2 b5 6", "restored");
    Expect(back.groups[0].parent == back.groups[1].id && !back.groups[1].parent, "with the parents");
    const auto whole = strip;
    strip.Dissolve(other);
    Same(strip, "3 4 a1 a2 5 6", "ungrouping the outer group leaves the inner one");
    Expect(!strip.FindGroup(top)->parent, "at the top");
    Same(strip.Merged(whole), "3 b4 a1 a2 b5 6", "undone");
    strip = whole;
    Expect(strip.PutGroup(top, 0), "out of the other");
    Same(strip, "3 b4 b5 a1 a2 6", "after it");
    strip = whole;
    strip.AddToGroup({ 6 }, other);
    strip.Insert(7, 0);
    strip.SetOrder({ 1, 2, 3, 7, 4, 5, 6 });
    Same(strip, "a1 a2 3 7 b4 b5 b6", "torn apart, the inner group goes as one");
    Expect(!strip.FindGroup(top)->parent, "out of the outer one");
    strip = whole;
    strip.SetPinned(4, true);
    strip.SetPinned(5, true);
    Same(strip, "p4 p5 3 a1 a2 6", "a group with only an inner group stays");
    Expect(strip.FindGroup(other) && strip.Members(other).size() == 2, "it has the inner tabs");
    Expect(strip.Move(6, 4) && strip.Move(1, 2), "a tab in between, and one moved off");
    Same(strip, "p4 p5 1 3 a6 a2", "it left both groups");
    const auto third = strip.AddToGroup({ 6 }, 0, {}, {}, top);
    Expect(strip.Path(third).size() == 3, "three deep");
    const auto fourth = strip.AddToGroup({ 6 }, 0, {}, {}, third);
    Expect(!strip.FindGroup(fourth)->parent, "not four");

    // Sorting in one group.
    strip = Six();
    const auto sorted = strip.AddToGroup({ 1, 2, 3, 4 });
    strip.AddToGroup({ 2 }, 0, {}, {}, sorted);
    std::vector<HygieneTab> pages;
    for (int64_t id = 1; id <= 6; ++id) {
        pages.push_back({});
        pages.back().id = id;
        pages.back().title = std::string(1, static_cast<char>('z' - id));
        pages.back().url = "https://a.test/" + std::to_string(id);
        pages.back().grouped = id <= 4;
    }
    Expect(strip.SortGroup(sorted, pages, TabSort::Title), "sorted");
    Same(strip, "a4 b2 a3 a1 5 6", "the group's own tabs only");
    Expect(!strip.SortGroup(sorted, pages, TabSort::Title), "once");

    // Folders of pinned tabs.
    strip = Six();
    for (int64_t id = 1; id <= 4; ++id) strip.SetPinned(id, true);
    Expect(!strip.PutInFolder(5), "only pinned tabs");
    const auto folder = strip.PutInFolder(1, 0, "Mail");
    Expect(folder && strip.PutInFolder(4, folder) == folder && strip.PutInFolder(3, folder) == folder, "three in a folder");
    Same(strip, "p1 p4 p3 p2 5 6", "side by side, in the order added");
    Expect(strip.Pins(folder) == std::vector<int64_t> { 1, 4, 3 }, "its pins");
    const auto withFolder = strip;
    Expect(strip.MoveFolder(folder, 4) && !strip.MoveFolder(folder, 6), "moved as one, among the pins");
    Same(strip, "p2 p1 p4 p3 5 6", "to the end of the pins");
    WindowSession pinned;
    withFolder.Save(pinned);
    Expect(pinned.pinFolders.size() == 1 && pinned.pinFolderOf == std::vector<uint32_t> { 1, 1, 1, 0 }, "saved");
    back.Load(pinned, { 1, 4, 3, 2, 5, 6 });
    Expect(back.folders.size() == 1 && back.folders[0].title == "Mail" && back.Pins(back.folders[0].id).size() == 3, "restored");
    Expect(strip.TakeFromFolder(1), "taken out");
    Same(strip, "p2 p4 p3 p1 5 6", "after the folder");
    // Undo of an older change keeps a folder that came from another window (5104dae6).
    const auto older = Six();
    auto merged = older;
    merged.Insert(7, 0);
    merged.SetPinned(7, true);
    merged.PutInFolder(7, 0, "From there");
    const auto undoneMerge = merged.Merged(older);
    Same(undoneMerge, "p7 1 2 3 4 5 6", "the pin stays pinned");
    Expect(undoneMerge.folders.size() == 1 && undoneMerge.Find(7)->folder == undoneMerge.folders[0].id, "in its folder");
    strip.SetPinned(4, false);
    strip.SetPinned(3, false);
    Expect(strip.folders.empty(), "a folder goes with its last pin");
    // Reopen Closed Tab (#818): back into the pins, folders and groups.
    {
        auto now = Six();
        now.SetPinned(1, true);
        now.SetPinned(2, true);
        now.SetPinned(3, true);
        const auto mail = now.PutInFolder(1, 0, "Mail");
        now.PutInFolder(2, mail);
        const auto outer = now.AddToGroup({ 4, 5, 6 }, 0, "Work", "blue");
        const auto inner = now.AddToGroup({ 5 }, 0, "Bugs", "red", outer);
        const auto full = now;
        auto reopen = [&](int64_t id) {
            const auto place = now.PlaceOf(id);
            const auto index = now.Index(id);
            now.Remove(id);
            now.Insert(id, now.tabs.size());
            now.PutBack(id, place, index);
        };
        const auto bugs = now.PlaceOf(5);
        Expect(!bugs.pinned && bugs.groups == std::vector<ClosedPlace::Group> { { "Work", "blue" }, { "Bugs", "red" } }, "the groups, outermost first");
        const auto pin = now.PlaceOf(1);
        Expect(pin.pinned && pin.pinFolder && pin.pinFolder->title == "Mail" && pin.groups.empty(), "a pin's folder");
        for (int64_t id : { 1, 2, 3, 4, 6 }) {
            reopen(id);
            Expect(now == full, "back where it was");
        }
        reopen(5);
        Expect(now.tabs[4].id == 5 && now.Path(now.Find(5)->group).size() == 2 && now.FindGroup(now.Find(5)->group)->title == "Bugs" && now.groups.size() == 2, "its group went with it and is made again, in the other");
        (void)inner;
        // All of a group closed, one after another, and back in reverse.
        now = full;
        std::vector<std::pair<int64_t, std::pair<ClosedPlace, size_t>>> closed;
        for (int64_t id : { 6, 5, 4, 2, 1 }) {
            closed.push_back({ id, { now.PlaceOf(id), now.Index(id) } });
            now.Remove(id);
        }
        Expect(now.groups.empty() && now.folders.empty(), "groups and folder are gone");
        for (auto each = closed.rbegin(); each != closed.rend(); ++each) {
            now.Insert(each->first, now.tabs.size());
            now.PutBack(each->first, each->second.first, each->second.second);
        }
        
        Expect(now.groups.size() == 2 && now.folders.size() == 1 && now.Pins(now.folders[0].id) == std::vector<int64_t> { 1, 2 }
            && now.PlaceOf(5) == bugs && now.PlaceOf(6).groups.size() == 1 && now.PlaceOf(4).groups.size() == 1, "one group, its inner one and one folder");
        // Not into a group the front end leaves out (another space's): a new one of that name.
        now = full;
        const auto work = now.PlaceOf(4);
        now.Remove(4);
        now.Insert(4, now.tabs.size());
        now.PutBack(4, work, 3, [&](int64_t group) { return group != outer; });
        Expect(now.groups.size() == 3 && now.Find(4)->group != outer && now.Members(outer) == std::vector<int64_t> { 5, 6 }
            && now.FindGroup(now.Find(4)->group)->title == "Work", "a group of the same name beside the one left out");
        // A tab of no group stays out of one that is around its place now.
        auto loose = Six();
        const auto place = loose.PlaceOf(3);
        loose.Remove(3);
        loose.AddToGroup({ 1, 2, 4, 5 }, 0, "New", "green");
        loose.Insert(3, 5);
        loose.PutBack(3, place, 2);
        Expect(!loose.Find(3)->group && loose.groups.size() == 1 && loose.Members(loose.groups[0].id).size() == 4, "not into another group");
    }
    {
        // Tabs closed one after the other (#930): 1000 wide, 10 tabs.
        HeldTabWidth held;
        held.Counted(10);
        auto check = [&](double got, double expected, const char* what) {
            if (std::abs(got - expected) < 0.001) return;
            std::cerr << "FAIL: " << what << ": " << got << '\n';
            ++failures;
        };
        check(held.Width(100, 0, 10), 100, "nothing held");
        held.Closing(100);
        held.Counted(9);
        check(held.Width(111.1, 0, 9), 100, "a tab in the middle closed");
        check(held.Width(50, 0, 9), 50, "a narrower window");
        // The last one, which ended at 900.
        held.Closing(100, 900);
        held.Counted(8);
        check(held.Width(125, 0, 8), 112.5, "the last tab closed");
        check(held.Width(125, 100, 8), 100, "with a label");
        held.Counted(9);
        check(held.Width(111.1, 0, 9), 111.1, "a new tab");
        held.Closing(100);
        if (!held.Release() || held.Release()) check(1, 0, "released once");
        check(held.Width(125, 0, 8), 125, "the pointer left");
    }
    if (!failures) std::cout << "TabStrip tests passed\n";
    return failures != 0;
}
