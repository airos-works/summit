#pragma once
// Tab tiling (#336): several tabs of a window shown side by side, stacked or
// in a grid, in the page area. The window keeps its tilings; this is their
// shape: which tiles go where, how big, and how the splitters between them
// move. No toolkit types, so that the layout is tested on the host.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
// At most this many tabs in one tiling, in at most kMaxTileLine lines of at
// most kMaxTileLine tiles each: a grid of up to 4 x 4 (docs/tab-tiling.md).
constexpr size_t kMaxTileLine = 4;
constexpr size_t kMaxTiles = kMaxTileLine * kMaxTileLine;
// Pixels between tiles and around them (where the focused tile's mark is
// drawn), and the smallest a splitter makes a tile (less when the two tiles
// beside it have less room than twice that: see MoveTileSplitter).
constexpr float kTileGap = 6, kTileMargin = 3, kTileMinimum = 160;

// Custom: what dragging tabs onto tiles' edges made.
enum class TileArrangement { SideBySide, Stacked, Grid, Custom };
const char* TileArrangementName(TileArrangement);
std::optional<TileArrangement> ParseTileArrangement(std::string_view);

// A rectangle in pixels, inclusive at both ends as Haiku's BRect: a tile
// 100 pixels wide has right == left + 99.
struct TileRect {
    float left = 0, top = 0, right = -1, bottom = -1;
    float Width() const { return right - left + 1; }
    float Height() const { return bottom - top + 1; }
    bool Contains(float x, float y) const { return x >= left && x <= right && y >= top && y <= bottom; }
    bool operator==(const TileRect&) const = default;
};

struct TabTiling {
    int64_t id = 0;
    // Lines of tiles: rows from the top, each tile from the left, or (with
    // columns) columns from the left, each tile from the top.
    std::vector<std::vector<int64_t>> lines;
    bool columns = false;
    TileArrangement arrangement = TileArrangement::SideBySide;
    // Each line's share of the area across the lines and each tile's share
    // of its line (summing to 1). Shares that do not fit the shape are reset
    // to equal ones (NormalizeTiling).
    std::vector<double> lineShares;
    std::vector<std::vector<double>> tileShares;
    // Follower mode: links clicked in leader load in follower (both tiles).
    int64_t leader = 0, follower = 0;
    // The tiles, line by line.
    std::vector<int64_t> Tabs() const;
    size_t Count() const;
    bool Contains(int64_t tab) const;
};

// Arranges the tiles (in their order) side by side (one row), stacked (one
// column) or in a grid (rows of ceil(sqrt(n)) tiles: three make two above
// one, sixteen four rows of four); the shares are reset. Custom keeps the
// lines. More than kMaxTileLine tiles do not fit in one line: side by side
// and stacked make a grid of them.
void SetTileArrangement(TabTiling&, TileArrangement);
// Whether count tiles can be arranged so (side by side and stacked take at
// most kMaxTileLine).
bool TileArrangementFits(TileArrangement, size_t count);
// Makes the shares fit the shape and sum to 1 (equal where they did not),
// drops empty lines, and keeps follower mode only between two tiles.
void NormalizeTiling(TabTiling&);
// Each tile's frame in area, in the order of Tabs(), with gap pixels between
// tiles. Frames are whole pixels and together with the gaps fill the area.
std::vector<TileRect> TileFrames(const TabTiling&, const TileRect& area, float gap);

// A gap between two tiles that can be dragged: between lines line and
// line+1 (index < 0), or between tiles index and index+1 of line.
// Horizontal ones are dragged up and down.
struct TileSplitter {
    int line = 0;
    int index = -1;
    TileRect rect;
    bool horizontal = false;
    bool Horizontal() const { return horizontal; }
    bool operator==(const TileSplitter&) const = default;
};
std::vector<TileSplitter> TileSplitters(const TabTiling&, const TileRect& area, float gap);
// The splitter whose gap contains a point, if any.
std::optional<TileSplitter> TileSplitterAt(const TabTiling&, const TileRect& area, float gap, float x, float y);
// Moves a splitter so that its gap starts at position (x for a vertical
// one, y for a horizontal one): the two parts beside it trade space and
// neither becomes smaller than minimum, or than a quarter of the two when
// they have less than twice minimum (small tiles of a 4 x 4 grid still
// resize). False when nothing changed.
bool MoveTileSplitter(TabTiling&, const TileSplitter&, float position, const TileRect& area, float gap, float minimum);

// A double click on a splitter: the tiles of its line, or the lines, get equal
// parts. False when they had them.
bool EqualizeTiles(TabTiling&, const TileSplitter&);

// Where a tab dropped on a tile goes: the side of the tile nearest the point.
enum class TileSide { Left, Right, Top, Bottom };
TileSide TileDropSide(const TileRect& tile, float x, float y);
// The part of a tile a tab dropped on side would take (half of it).
TileRect TileDropRect(const TileRect& tile, TileSide side);

// Puts tab beside anchor (a tile of tiling, or its only tab when tiling has
// none yet) on side, splitting the anchor's place: dropped below the left
// one of two tiles side by side, the tab goes under it and the right one
// keeps the whole height. Shares are reset. False when the tab is tiled
// already, is anchor, the tiling is full, or that line (or the lines) would
// get more than kMaxTileLine tiles.
bool AddTile(TabTiling&, int64_t tab, int64_t anchor, TileSide side);
// A tab dropped onto another tab in the tab strip (Split View): with an
// untiled anchor the two go side by side; into a tiling the tab goes after
// the anchor, the tiling staying side by side or stacked up to three tiles
// and becoming a grid from four (up to 4 x 4). A layout made by dropping
// tabs on tiles' edges takes it beside the anchor where there is room, else
// becomes a grid. False when the tab is tiled already, is anchor, or the
// tiling is full.
bool JoinTiles(TabTiling&, int64_t tab, int64_t anchor);
// Takes tab out; the shares are reset. False when it was not a tile.
bool RemoveTile(TabTiling&, int64_t tab);
// Swaps two tiles' places.
bool SwapTiles(TabTiling&, int64_t a, int64_t b);
// The next tile after tab (wrapping), or tab when alone; direction -1 for
// the previous one.
int64_t NextTile(const TabTiling&, int64_t tab, int direction = 1);
// The tile on that side of tab: of several, the one that shares most of its
// edge with it, then the first. 0 when there is none (it does not wrap).
int64_t TileTowards(const TabTiling&, int64_t tab, TileSide side);
// The tab links clicked in tab load in: its follower in follower mode, else 0.
int64_t FollowerOf(const TabTiling&, int64_t tab);

// A tiling's entry in a vertical tab strip is a small map of it: each tile
// has a cell, across the entry from left to right (fractions of its width,
// following the shares) and down it in whole rows (top to bottom, bottom
// excluded) of rows. Rows of tiles are its rows; columns of tiles share the
// rows out, the longest column one row a tile.
struct TileCell {
    int64_t tab = 0;
    double left = 0, right = 1;
    int top = 0, bottom = 1;
    bool operator==(const TileCell&) const = default;
};
struct TileCells {
    int rows = 1;
    std::vector<TileCell> cells;
};
TileCells StripCells(const TabTiling&);
}
