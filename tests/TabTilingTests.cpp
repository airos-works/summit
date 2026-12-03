// Tab tiling's shapes (#336): arrangements, frames, splitters, drops and the
// session form.
#include "core/Profile.h"
#include "core/TabTiling.h"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <unistd.h>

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
    Check(!AddTile(tiling, 5, 1, TileSide::Right), "at most four");
    Check(!AddTile(tiling, 3, 1, TileSide::Right), "a tile only once");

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
