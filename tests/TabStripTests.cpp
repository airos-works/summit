// The order of a window's tabs, pinned tabs and tab groups (TabStrip.h).
#include "core/TabStrip.h"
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
    if (!failures) std::cout << "TabStrip tests passed\n";
    return failures != 0;
}
