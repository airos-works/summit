// Tab tiling's shapes (#336): arrangements, frames, splitters, drops and the
// session form.
#include "core/Profile.h"
#include "core/TabTiling.h"
#include "TestPosix.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>

using namespace summit;

static unsigned checks = 0;
static void Check(bool value, const char* label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

using Lines = std::vector<std::vector<int64_t>>;

int main()
{
    // Arrangements.
    TabTiling four;
    four.lines = { { 1, 2, 3, 4 } };
    SetTileArrangement(four, TileArrangement::Grid);
    Check(four.lines == Lines({ { 1, 2 }, { 3, 4 } }) && !four.columns, "grid of four: two by two");
    SetTileArrangement(four, TileArrangement::Stacked);
    Check(four.lines == Lines({ { 1, 2, 3, 4 } }) && four.columns, "stacked: one column");
    four.lines = { { 1, 2, 3 } };
    SetTileArrangement(four, TileArrangement::Grid);
    Check(four.lines == Lines({ { 1, 2 }, { 3 } }) && four.arrangement == TileArrangement::Grid, "grid of three: two above one");
    four.lines = { { 1, 2 } };
    SetTileArrangement(four, TileArrangement::Grid);
    Check(four.lines == Lines({ { 1, 2 } }) && four.arrangement == TileArrangement::SideBySide, "grid of two: side by side");
    Check(ParseTileArrangement("grid") == TileArrangement::Grid && !ParseTileArrangement("diagonal"), "arrangement names");
    Check(std::string(TileArrangementName(TileArrangement::Stacked)) == "stacked", "arrangement name");

    // Two tiles side by side in 1001 x 600 with a 6 px gap: 497 + 6 + 498.
    const TileRect area { 0, 30, 1000, 629 };
    TabTiling tiling;
    Check(AddTile(tiling, 2, 1, TileSide::Right), "tile with");
    Check(tiling.Tabs() == std::vector<int64_t>({1, 2}) && tiling.arrangement == TileArrangement::SideBySide, "on the right");
    auto frames = TileFrames(tiling, area, 6);
    Check(frames.size() == 2, "two frames");
    Check(frames[0].left == 0 && frames[0].top == 30 && frames[0].bottom == 629, "first frame's edges");
    Check(frames[0].right + 7 == frames[1].left && frames[1].right == 1000, "the gap and the far edge");
    Check(frames[0].Width() + frames[1].Width() + 6 == area.Width(), "frames and gaps fill the area");
    auto splitters = TileSplitters(tiling, area, 6);
    Check(splitters.size() == 1 && !splitters[0].Horizontal() && splitters[0].rect.Width() == 6
        && splitters[0].rect.left == frames[0].right + 1 && splitters[0].rect.Height() == 600, "one vertical splitter in the gap");
    Check(TileSplitterAt(tiling, area, 6, splitters[0].rect.left + 2, 100).has_value(), "splitter under the pointer");
    Check(!TileSplitterAt(tiling, area, 6, 100, 100), "no splitter inside a tile");

    // Dragging the splitter to 300: the first tile is 300 px; proportions
    // stay when the area grows.
    Check(MoveTileSplitter(tiling, splitters[0], 300, area, 6, 120), "splitter moved");
    frames = TileFrames(tiling, area, 6);
    Check(frames[0].Width() == 300 && frames[1].left == 306, "first tile 300 px");
    frames = TileFrames(tiling, TileRect { 0, 0, 1994, 599 }, 6);
    Check(std::abs(frames[0].Width() - 600) <= 1, "proportion kept on resize");
    MoveTileSplitter(tiling, TileSplitters(tiling, area, 6)[0], 10, area, 6, 120);
    Check(TileFrames(tiling, area, 6)[0].Width() == 120, "minimum width");
    MoveTileSplitter(tiling, TileSplitters(tiling, area, 6)[0], 990, area, 6, 120);
    Check(TileFrames(tiling, area, 6)[1].Width() == 120, "minimum for the other side");

    // A tab dropped below the left tile goes under it; the right one keeps
    // the whole height (columns: [1 over 3] beside [2]).
    Check(AddTile(tiling, 3, 1, TileSide::Bottom), "third tile");
    Check(tiling.columns && tiling.lines == Lines({ { 1, 3 }, { 2 } }) && tiling.arrangement == TileArrangement::Custom, "split the left tile");
    frames = TileFrames(tiling, area, 6);
    Check(frames.size() == 3 && frames[0].left == 0 && frames[1].left == 0 && frames[1].top == frames[0].bottom + 7
        && frames[1].bottom == 629, "the third under the first");
    Check(frames[2].top == 30 && frames[2].bottom == 629 && frames[2].right == 1000, "the second keeps the whole height");
    splitters = TileSplitters(tiling, area, 6);
    Check(splitters.size() == 2 && splitters[0].Horizontal() && splitters[0].rect.right == frames[0].right
        && !splitters[1].Horizontal() && splitters[1].rect.Height() == 600, "a splitter in the column and one beside it");
    Check(MoveTileSplitter(tiling, splitters[0], 200, area, 6, 100) && TileFrames(tiling, area, 6)[0].Height() == 170, "column splitter");
    // Dropped right of the second (a line of its own): a third column.
    Check(AddTile(tiling, 4, 2, TileSide::Right) && tiling.lines == Lines({ { 1, 3 }, { 2 }, { 4 } }), "a line of its own");
    Check(AddTile(tiling, 5, 1, TileSide::Right) && tiling.lines.size() == 4, "a fourth column");
    Check(!AddTile(tiling, 6, 1, TileSide::Right), "at most four columns");
    Check(!AddTile(tiling, 3, 1, TileSide::Right), "a tile only once");
    Check(AddTile(tiling, 6, 1, TileSide::Bottom) && AddTile(tiling, 7, 1, TileSide::Bottom)
        && tiling.lines[0] == std::vector<int64_t>({ 1, 7, 6, 3 }), "four in the first column");
    Check(!AddTile(tiling, 8, 1, TileSide::Bottom), "at most four in a column");

    // Rows: a tab on the right of a side-by-side row joins the row; on top
    // of one of them splits it.
    TabTiling row;
    AddTile(row, 2, 1, TileSide::Right);
    AddTile(row, 3, 2, TileSide::Right);
    Check(row.arrangement == TileArrangement::SideBySide && row.lines == Lines({ { 1, 2, 3 } }), "side by side kept");
    Check(AddTile(row, 4, 1, TileSide::Left) && row.Tabs().front() == 4, "a tile on the left goes first");
    TabTiling stacked;
    Check(AddTile(stacked, 2, 1, TileSide::Top) && stacked.lines == Lines({ { 2, 1 } }) && stacked.columns
        && stacked.arrangement == TileArrangement::Stacked, "on top: stacked, first");
    Check(AddTile(stacked, 3, 1, TileSide::Right) && !stacked.columns && stacked.lines == Lines({ { 2 }, { 1, 3 } }), "right of the lower: a row split");
    TabTiling alone;
    Check(!AddTile(alone, 1, 1, TileSide::Left) && alone.lines.empty(), "a tab cannot tile with itself");

    // Removing joins lines of one again; follower mode; next tile.
    TabTiling three;
    AddTile(three, 2, 1, TileSide::Right);
    AddTile(three, 3, 1, TileSide::Bottom);
    three.leader = 1;
    three.follower = 2;
    NormalizeTiling(three);
    Check(FollowerOf(three, 1) == 2 && FollowerOf(three, 2) == 0, "follower of the leader");
    Check(NextTile(three, 2) == 1 && NextTile(three, 1, -1) == 2, "next and previous tiles wrap");
    Check(RemoveTile(three, 3) && three.lines == Lines({ { 1, 2 } }) && !three.columns, "one tile a line: one row again");
    Check(FollowerOf(three, 1) == 2, "follower kept");
    Check(SwapTiles(three, 1, 2) && three.Tabs() == std::vector<int64_t>({ 2, 1 }), "swapped");
    Check(RemoveTile(three, 2) && !three.leader && !three.follower, "the follower's removal ends follower mode");
    Check(!RemoveTile(three, 7), "not a tile");
    TabTiling pair;
    AddTile(pair, 2, 1, TileSide::Right);
    SetTileArrangement(pair, TileArrangement::Stacked);
    frames = TileFrames(pair, area, 6);
    Check(frames[0].right == 1000 && frames[1].top == frames[0].bottom + 7 && frames[1].bottom == 629, "stacked frames");
    pair.lineShares = { 0.2, -1 };
    pair.tileShares = { { 0.2, -1 } };
    NormalizeTiling(pair);
    Check(pair.tileShares[0] == std::vector<double>({ 0.5, 0.5 }), "bad shares reset");

    // Drop sides: the nearest edge as a share of the tile.
    const TileRect page { 0, 0, 1599, 799 };
    Check(TileDropSide(page, 100, 400) == TileSide::Left && TileDropSide(page, 1500, 400) == TileSide::Right, "left and right");
    Check(TileDropSide(page, 800, 50) == TileSide::Top && TileDropSide(page, 800, 780) == TileSide::Bottom, "top and bottom");
    Check(TileDropSide(page, 300, 120) == TileSide::Top, "relative distance: top beats left");
    Check(TileDropRect(page, TileSide::Right) == TileRect({ 800, 0, 1599, 799 }), "right half");
    Check(TileDropRect(page, TileSide::Top) == TileRect({ 0, 0, 1599, 399 }), "top half");

    // Up to 4 x 4 (Split View).
    TabTiling big;
    big.lines = { {} };
    for (int64_t tab = 1; tab <= 16; ++tab) big.lines.front().push_back(tab);
    SetTileArrangement(big, TileArrangement::SideBySide);
    Check(big.arrangement == TileArrangement::Grid && big.lines.size() == 4
        && std::all_of(big.lines.begin(), big.lines.end(), [](const auto& line) { return line.size() == 4; }), "sixteen: four by four");
    Check(!TileArrangementFits(TileArrangement::SideBySide, 5) && TileArrangementFits(TileArrangement::Stacked, 4)
        && TileArrangementFits(TileArrangement::Grid, 16) && !TileArrangementFits(TileArrangement::Grid, 17), "what fits");
    Check(!AddTile(big, 17, 1, TileSide::Right) && !JoinTiles(big, 17, 1), "at most sixteen");
    const TileRect screen { 0, 0, 1199, 559 };
    frames = TileFrames(big, screen, 6);
    Check(frames.size() == 16 && frames[15].right == 1199 && frames[15].bottom == 559 && frames[5].left == frames[1].left, "sixteen frames");
    // Rows of 135 pixels, less than twice the minimum: the splitter still moves.
    splitters = TileSplitters(big, screen, 6);
    const auto between = std::find_if(splitters.begin(), splitters.end(), [](const TileSplitter& each) { return each.index < 0; });
    Check(between != splitters.end() && MoveTileSplitter(big, *between, 60, screen, 6, kTileMinimum), "small rows resize");
    frames = TileFrames(big, screen, 6);
    Check(frames[0].Height() == 67 && frames[4].Height() == 204, "a quarter of the two each at least");
    Check(MoveTileSplitter(big, TileSplitters(big, screen, 6).front(), 900, screen, 6, kTileMinimum)
        && TileFrames(big, screen, 6)[0].Width() > TileFrames(big, screen, 6)[1].Width(), "a column splitter in the grid");
    TabTiling five;
    five.lines = { { 1, 2, 3, 4 } };
    SetTileArrangement(five, TileArrangement::SideBySide);
    Check(!AddTile(five, 5, 4, TileSide::Right) && AddTile(five, 5, 4, TileSide::Bottom)
        && five.columns && five.lines == Lines({ { 1 }, { 2 }, { 3 }, { 4, 5 } }), "a full row: no more beside, below splits");

    // Dropping a tab onto another in the strip.
    TabTiling joined;
    Check(JoinTiles(joined, 2, 1) && joined.lines == Lines({ { 1, 2 } }) && joined.arrangement == TileArrangement::SideBySide,
        "two side by side");
    Check(JoinTiles(joined, 3, 1) && joined.lines == Lines({ { 1, 3, 2 } }) && joined.arrangement == TileArrangement::SideBySide,
        "three side by side, after the anchor");
    Check(JoinTiles(joined, 4, 2) && joined.lines == Lines({ { 1, 3 }, { 2, 4 } }) && joined.arrangement == TileArrangement::Grid,
        "four: a grid");
    for (int64_t tab = 5; tab <= 16; ++tab) Check(JoinTiles(joined, tab, tab - 1), "joined");
    Check(joined.Count() == 16 && joined.lines.size() == 4 && joined.arrangement == TileArrangement::Grid, "four by four");
    Check(!JoinTiles(joined, 17, 1) && !JoinTiles(joined, 5, 1), "full; tiled already");
    TabTiling column;
    AddTile(column, 2, 1, TileSide::Bottom);
    Check(JoinTiles(column, 3, 2) && column.columns && column.lines == Lines({ { 1, 2, 3 } }), "stacked stays stacked");
    TabTiling custom;
    custom.lines = { { 1, 3 }, { 2 } };
    custom.columns = true;
    custom.arrangement = TileArrangement::Custom;
    NormalizeTiling(custom);
    Check(JoinTiles(custom, 4, 2) && custom.lines == Lines({ { 1, 3 }, { 2 }, { 4 } }) && custom.arrangement == TileArrangement::Custom,
        "custom: right of the anchor");
    custom.lineShares = { 0.3, 0.7 };
    Check(JoinTiles(custom, 5, 1) && custom.Count() == 5, "custom: room found");
    Check(!JoinTiles(custom, 6, 6), "not with itself");

    // The strip's map of a tiling.
    TabTiling map;
    map.lines = { { 1, 2 } };
    NormalizeTiling(map);
    auto cells = StripCells(map);
    Check(cells.rows == 1 && cells.cells.size() == 2 && cells.cells[0] == TileCell({ 1, 0, 0.5, 0, 1 })
        && cells.cells[1] == TileCell({ 2, 0.5, 1, 0, 1 }), "two in a row");
    map.tileShares = { { 0.25, 0.75 } };
    cells = StripCells(map);
    Check(cells.cells[0].right == 0.25 && cells.cells[1].left == 0.25, "cells follow the shares");
    SetTileArrangement(big, TileArrangement::Grid);
    cells = StripCells(big);
    Check(cells.rows == 4 && cells.cells.size() == 16 && cells.cells[15].top == 3 && cells.cells[15].left == 0.75, "four by four");
    map.lines = { { 1, 3 }, { 2 } };
    map.columns = true;
    map.lineShares.clear();
    map.tileShares.clear();
    cells = StripCells(map);
    Check(cells.rows == 2 && cells.cells[1] == TileCell({ 3, 0, 0.5, 1, 2 }) && cells.cells[2] == TileCell({ 2, 0.5, 1, 0, 2 }),
        "columns share the rows out");
    map.lines = { { 1, 2, 3 }, { 4, 5 } };
    cells = StripCells(map);
    Check(cells.rows == 3 && cells.cells[3].top == 0 && cells.cells[3].bottom == 2 && cells.cells[4].top == 2 && cells.cells[4].bottom == 3,
        "a shorter column's cells are taller");

    // A double click on a splitter, and the tile beside.
    TabTiling split;
    split.lines = { { 1, 2 }, { 3, 4, 5 } };
    split.lineShares = { 0.3, 0.7 };
    split.tileShares = { { 0.2, 0.8 }, { 0.5, 0.25, 0.25 } };
    Check(EqualizeTiles(split, { 1, 0 }) && split.tileShares[1][0] == split.tileShares[1][2] && split.tileShares[0][0] == 0.2 && split.lineShares[0] == 0.3, "its line alone");
    Check(!EqualizeTiles(split, { 1, 1 }), "equal already");
    Check(EqualizeTiles(split, { 0, -1 }) && split.lineShares[0] == 0.5 && !EqualizeTiles(split, { 7, 0 }), "the lines");
    Check(TileTowards(split, 1, TileSide::Right) == 2 && TileTowards(split, 2, TileSide::Left) == 1 && !TileTowards(split, 1, TileSide::Left) && !TileTowards(split, 2, TileSide::Right)
        && !TileTowards(split, 1, TileSide::Top), "beside, and nothing past the edge");
    Check(TileTowards(split, 1, TileSide::Bottom) == 3 && TileTowards(split, 2, TileSide::Bottom) == 4 && TileTowards(split, 5, TileSide::Top) == 2 && TileTowards(split, 3, TileSide::Top) == 1,
        "the one that shares most of the edge");
    split.columns = true;
    Check(TileTowards(split, 1, TileSide::Bottom) == 2 && TileTowards(split, 2, TileSide::Right) == 4 && !TileTowards(split, 9, TileSide::Right), "columns");

    // The session keeps tilings (indices into the tabs), and drops broken ones.
    const auto directory = std::filesystem::temp_directory_path() / ("summit-tiling-" + std::to_string(getpid()));
    std::filesystem::create_directories(directory);
    Profile profile;
    WindowSession window;
    window.tabs = { {"https://a.example/", "A"}, {"https://b.example/", "B"}, {"https://c.example/", "C"} };
    window.tilings.push_back({ { { 2, 0 }, { 1 } }, true, "custom", { 0.4, 0.6 }, { { 0.3, 0.7 }, { 1.0 } }, 2, 1 });
    profile.windows.push_back(window);
    std::string error;
    Check(profile.Save(directory / "profile.json", error), "session saved");
    auto loaded = Profile::Load(directory / "profile.json", error);
    Check(loaded.windows.size() == 1 && loaded.windows[0].tilings.size() == 1, "tiling loaded");
    Check(loaded.windows[0].tilings[0] == window.tilings[0], "tiling as saved");
    profile.windows[0].tilings = { { { { 0, 9 } }, false, "side-by-side", {}, {}, -1, -1 } };
    Check(profile.Save(directory / "profile.json", error), "saved again");
    loaded = Profile::Load(directory / "profile.json", error);
    Check(loaded.windows[0].tilings.empty(), "a tiling of a missing tab is dropped");
    std::filesystem::remove_all(directory);

    std::cout << checks << " checks passed\n";
    return 0;
}
