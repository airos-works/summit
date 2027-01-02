#include "core/WindowTabs.h"
#include <cstdio>

int main()
{
    using namespace summit;
    int failures = 0;
    auto check = [&](bool ok, const char* label) {
        if (!ok) { std::fprintf(stderr, "FAIL %s\n", label); ++failures; }
    };
    WindowTabs model;
    auto& strip = model.strip;
    for (int i = 1; i <= 20; ++i) strip.Insert(i, strip.tabs.size());
    auto work = strip.AddToGroup({ 1, 2, 3, 4 }, 0, "Work", "blue");
    auto nested = strip.AddToGroup({ 3, 4 }, 0, "Reviews", "red", work);
    strip.SetCollapsed(nested, true);
    strip.AddToGroup({ 6, 7 }, 0, "Private");
    strip.SetPinned(5, true);
    check(model.Tile({ 1, 2, 3, 4 }, TileArrangement::Grid), "tile four");
    check(model.Join(7, 6), "another layout");
    auto* grid = model.TilingOf(2);
    if (!grid || grid->lines.size() != 2) return 1;
    grid->leader = 2;
    grid->follower = 3;
    const TileRect area { 0, 0, 999, 699 };
    const auto gap = TileSplitters(*grid, area, kTileGap).front();
    check(MoveTileSplitter(*grid, gap, 260, area, kTileGap, kTileMinimum), "resize");
    auto frames = TileFrames(*grid, area, kTileGap);
    WindowSession session;
    session.pinned = 1;
    model.Save(session, { 5, 1, 2, 3, 4 });
    check(session.groups.size() == 2 && session.tilings.size() == 1 && session.pinned == 1, "exclude private metadata");
    WindowTabs restored;
    restored.Load(session, { 15, 11, 12, 13, 14 });
    auto* layout = restored.TilingOf(11);
    if (!layout || !restored.strip.Find(14)) return 1;
    const auto group = restored.strip.Find(14)->group;
    check(restored.strip.FullTitle(group) == "Work / Reviews" && restored.strip.Hidden(14), "nested and collapsed");
    check(TileFrames(*layout, area, kTileGap) == frames && FollowerOf(*layout, 12) == 13, "restore panes, sizes and follower");
    check(restored.Join(11, 14) && layout->Tabs().front() == 14, "swap in same grid");
    model.Save(session, { 5, 1, 2, 4 });
    restored.Load(session, { 15, 11, 12, 14 });
    check(restored.TilingOf(12) && restored.TilingOf(12)->Count() == 3 && !restored.TilingOf(12)->follower,
        "missing page removed, follower cleared");
    session.tabSpaces = { "a", "a", "a", "b" };
    restored.Load(session, { 15, 11, 12, 14 });
    check(!restored.TilingOf(14), "never restore a pane from another space");
    restored.Untile(11);
    check(restored.tilings.empty(), "last tile returns to normal");
    check(model.Join(7, 1, TileSide::Bottom) && !model.TilingOf(6), "move between layouts");
    check(!model.Tile({ 1, 2, 2 }, TileArrangement::Grid), "reject duplicates");
    std::vector<int64_t> ids;
    for (int i = 1; i <= 16; ++i) ids.push_back(i);
    check(model.Tile(ids, TileArrangement::Grid) && model.Join(17, 18), "sixteen and separate pair");
    check(!model.Join(17, 1) && model.TilingOf(18) && model.TilingOf(18)->Contains(17), "failed join preserves both");
    WindowTabs together;
    for (int i = 1; i <= 5; ++i) together.strip.Insert(i, together.strip.tabs.size());
    together.strip.AddToGroup({ 3 }, 0, "Separate");
    check(together.Tile({ 4, 1, 3, 5 }, TileArrangement::Grid) && together.strip.Index(4) == 0
        && together.strip.Index(1) == 1 && together.strip.Index(5) == 2 && together.strip.Find(3)->group,
        "tiles follow visual order without taking another group's tab");
    together.TilingOf(4)->leader = 4;
    together.TilingOf(4)->follower = 1;
    check(together.Tile({ 4, 1, 3, 5 }, TileArrangement::Stacked) && FollowerOf(*together.TilingOf(4), 4) == 1,
        "arranging the same tiles preserves follower mode");
    WindowTabs tidy;
    for (int i = 1; i <= 5; ++i) tidy.strip.Insert(i, tidy.strip.tabs.size());
    tidy.Join(4, 5);
    auto before = tidy;
    check(tidy.Tidy({ { 1, "https://example.org/a", "A" }, { 2, "https://example.org/b", "B" },
        { 3, "https://example.org/c", "C", 0, true }, { 4, "https://example.org/d", "D" } }), "tidy loose tabs");
    check(tidy.strip.Find(1)->group && tidy.strip.Find(1)->group == tidy.strip.Find(2)->group &&
        !tidy.strip.Find(3)->group && !tidy.strip.Find(4)->group, "keep busy and tiled tabs out of tidy");
    tidy.strip.Remove(5);
    tidy.strip.Insert(6, 2);
    tidy.RestoreArrangement(before);
    check(tidy.strip.groups.empty() && tidy.strip.Find(6) && !tidy.strip.Find(5) && tidy.tilings.empty(), "undo keeps newly opened tabs");
    WindowTabs source, target;
    for (int i = 100; i < 109; ++i) source.strip.Insert(i, source.strip.tabs.size());
    for (int i = 200; i < 203; ++i) target.strip.Insert(i, target.strip.tabs.size());
    source.strip.SetPinned(100, true);
    source.strip.SetPinned(101, true);
    source.strip.PutInFolder(100, 0, "Pinned");
    target.strip.SetPinned(200, true);
    auto root = source.strip.AddToGroup({ 102, 103, 104, 105 }, 0, "Main", "pink");
    auto child = source.strip.AddToGroup({ 104, 105 }, 0, "Nested", "green", root);
    source.strip.SetCollapsed(child, true);
    source.strip.AddToGroup({ 106, 107 }, 0, "Not moving");
    source.Tile({ 102, 103, 104 }, TileArrangement::Grid);
    target.Join(202, 201);
    const auto originalSource = source.strip, originalTarget = target.strip;
    check(!source.TransferTo(source, { 102 }, {}, false) && !source.TransferTo(target, { 102, 109 }, {}, true)
        && !source.TransferTo(target, { 102, 102 }, {}, true)
        && source.strip == originalSource && target.strip == originalTarget, "reject invalid transfer atomically");
    check(source.TransferTo(target, { 102 }, {}, false) && !source.strip.Find(102) && target.strip.Find(102)
        && !target.strip.Find(102)->group && !target.TilingOf(102)
        && source.TilingOf(103) && source.TilingOf(103)->Count() == 2, "move one tab out of group and grid");
    check(source.TransferTo(target, { 105, 104, 103, 101, 100 }, { 101 }, true), "merge windows");
    check(target.strip.PinnedCount() == 2 && target.strip.Index(100) == 1 && target.strip.Find(101)
        && !target.strip.Find(101)->pinned && target.strip.folders.size() == 1
        && target.strip.folders.front().title == "Pinned", "keep pin order, folder and unpin duplicate");
    check(target.strip.groups.size() == 2 && target.strip.Find(104)
        && target.strip.FullTitle(target.strip.Find(104)->group) == "Main / Nested"
        && target.strip.Hidden(104) && target.strip.groups.back().color == "green"
        && target.strip.Index(104) < target.strip.Index(105), "merge keeps grouping, color, order and collapse");
    check(source.strip.groups.size() == 1 && source.strip.groups.front().title == "Not moving"
        && source.tilings.empty() && target.TilingOf(201), "keep unrelated groups and destination panes");
    check(source.TransferTo(target, { 106 }, {}, true) && source.TransferTo(target, { 107 }, {}, true)
        && target.strip.Find(106) && target.strip.Find(107)
        && target.strip.Find(106)->group != target.strip.Find(107)->group, "split groups keep independent identities");
    WindowTabs desktop, other;
    for (int id = 1; id <= 8; ++id) desktop.strip.Insert(id, desktop.strip.tabs.size());
    for (int id = 20; id <= 23; ++id) other.strip.Insert(id, other.strip.tabs.size());
    desktop.strip.SetPinned(1, true);
    auto shelf = desktop.strip.AddToGroup({ 2, 3, 4, 5 }, 0, "Shelf");
    auto project = desktop.strip.AddToGroup({ 3, 4, 5 }, 0, "Project", "blue", shelf);
    auto pair = desktop.strip.AddToGroup({ 4, 5 }, 0, "Pair", "red", project);
    desktop.strip.SetCollapsed(pair, true);
    auto beside = desktop.strip.AddToGroup({ 6, 7 }, 0, "Beside");
    check(desktop.Join(4, 5) && desktop.Tile({ 2, 3, 8 }, TileArrangement::Grid), "splits for moving a group");
    auto* split = desktop.TilingOf(4);
    if (!split) return 1;
    split->leader = 4;
    split->follower = 5;
    auto original = desktop.strip;
    check(!desktop.DropGroup(project, { 1 }) && !desktop.DropGroup(project, { 5, true })
        && !desktop.DropGroup(project, { 0, false, pair }) && !desktop.DropGroup(pair, { 99 })
        && desktop.strip == original, "no drop on pin, own tab, descendant or stale target");
    check(desktop.DropGroup(project, { 2 }) && desktop.strip.Index(3) == 1 && desktop.strip.Index(2) == 4
        && desktop.strip.FindGroup(project)->parent == shelf && !desktop.DropGroup(project, { 2 }),
        "reorder inside parent, no duplicate move");
    check(desktop.DropGroup(project, { 6, true }) && desktop.strip.Index(3) == desktop.strip.Index(7) + 1
        && desktop.strip.FullTitle(pair) == "Project / Pair" && desktop.strip.Hidden(5),
        "move after a whole sibling with folded descendants");
    check(desktop.DropGroup(project, { 7 }) && desktop.strip.Index(4) + 1 == desktop.strip.Index(6)
        && desktop.DropGroup(project, { 0, false, beside }) && desktop.strip.FindGroup(project)->parent == beside,
        "edge moves beside a group, middle nests");
    auto inbox = other.strip.AddToGroup({ 20, 21 }, 0, "Inbox");
    auto deep = other.strip.AddToGroup({ 21 }, 0, "Deep", "green", inbox);
    const auto beforeDrag = desktop.strip, beforeReceive = other.strip;
    const auto members = desktop.strip.Members(project);
    check(!desktop.TransferGroupTo(other, project, { 3, 4 }, { 22 })
        && !desktop.TransferGroupTo(other, project, members, { 0, false, deep })
        && !desktop.TransferGroupTo(other, project, members, { 999 }) && desktop.strip == beforeDrag
        && other.strip == beforeReceive && desktop.TilingOf(4) && desktop.TilingOf(3),
        "failed or incomplete group transfer is atomic");
    check(desktop.TransferGroupTo(other, project, members, { 0, false, inbox })
        && other.strip.FullTitle(other.strip.Find(4)->group) == "Inbox / Project / Pair"
        && other.strip.Hidden(5) && other.strip.Index(3) == 2 && other.strip.Index(5) == 3
        && other.strip.Index(4) == 4 && other.strip.Index(22) == 5
        && desktop.strip.FindGroup(beside) && !desktop.strip.FindGroup(project),
        "only the picked subtree moves and takes on its new parent");
    check(other.TilingOf(4) && FollowerOf(*other.TilingOf(4), 4) == 5 && !desktop.TilingOf(4)
        && !other.TilingOf(3) && desktop.TilingOf(2) && desktop.TilingOf(2)->Count() == 2,
        "complete split travels and partial split stays with remaining panes");
    check(desktop.TransferGroupTo(other, beside, desktop.strip.Members(beside), { 23, true })
        && other.strip.Index(6) == other.strip.Index(23) + 1, "transfer to the end even when already appended");
    auto moved = other.strip.Find(6)->group;
    check(other.Join(23, 22) && other.DropGroup(moved, { 23 })
        && other.strip.Index(7) + 1 == other.strip.Index(22) && other.DropGroup(moved, { 22, true })
        && other.strip.Index(6) == other.strip.Index(23) + 1, "drop beside either pane keeps the split entry together");
    return failures ? 1 : 0;
}
