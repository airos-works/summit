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
    return failures ? 1 : 0;
}
