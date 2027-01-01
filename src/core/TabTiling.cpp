// Tab tiling's shapes (#336, TabTiling.h).
#include "TabTiling.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace summit {
const char* TileArrangementName(TileArrangement arrangement)
{
    switch (arrangement) {
    case TileArrangement::Stacked: return "stacked";
    case TileArrangement::Grid: return "grid";
    case TileArrangement::Custom: return "custom";
    default: return "side-by-side";
    }
}

std::optional<TileArrangement> ParseTileArrangement(std::string_view name)
{
    if (name == "side-by-side" || name == "vertical") return TileArrangement::SideBySide;
    if (name == "stacked" || name == "horizontal") return TileArrangement::Stacked;
    if (name == "grid") return TileArrangement::Grid;
    if (name == "custom") return TileArrangement::Custom;
    return std::nullopt;
}

std::vector<int64_t> TabTiling::Tabs() const
{
    std::vector<int64_t> tabs;
    for (const auto& line : lines) tabs.insert(tabs.end(), line.begin(), line.end());
    return tabs;
}

size_t TabTiling::Count() const
{
    size_t count = 0;
    for (const auto& line : lines) count += line.size();
    return count;
}

bool TabTiling::Contains(int64_t tab) const
{
    for (const auto& line : lines)
        if (std::find(line.begin(), line.end(), tab) != line.end()) return true;
    return false;
}

namespace {
// Shares that sum to 1, equal ones when they do not fit count.
void Fix(std::vector<double>& shares, size_t count)
{
    const bool usable = shares.size() == count
        && std::all_of(shares.begin(), shares.end(), [](double share) { return std::isfinite(share) && share > 0; });
    if (!usable) { shares.assign(count, count ? 1.0 / double(count) : 0); return; }
    const double sum = std::accumulate(shares.begin(), shares.end(), 0.0);
    for (auto& share : shares) share /= sum;
}

// Splits [start, start + length) into shares with gap pixels between: each
// part's first and last pixel.
std::vector<std::pair<float, float>> Split(float start, float length, const std::vector<double>& shares, float gap)
{
    std::vector<std::pair<float, float>> parts;
    const float usable = std::max(0.0f, length - gap * float(shares.size() > 0 ? shares.size() - 1 : 0));
    double before = 0;
    for (size_t i = 0; i < shares.size(); ++i) {
        const float from = std::round(float(before) * usable);
        before += shares[i];
        const float to = i + 1 == shares.size() ? usable : std::round(float(before) * usable);
        const float first = start + from + gap * float(i);
        parts.push_back({ first, first + std::max(0.0f, to - from) - 1 });
    }
    return parts;
}

// Grid rows: ceil(sqrt(n)) tiles each.
std::vector<size_t> GridRows(size_t count)
{
    const size_t perRow = size_t(std::ceil(std::sqrt(double(count))));
    std::vector<size_t> rows;
    for (size_t left = count; left; left -= std::min(left, perRow)) rows.push_back(std::min(left, perRow));
    return rows;
}

// The arrangement the lines make.
TileArrangement Classify(const TabTiling& tiling)
{
    if (tiling.lines.size() <= 1) return tiling.columns ? TileArrangement::Stacked : TileArrangement::SideBySide;
    if (!tiling.columns) {
        std::vector<size_t> sizes;
        for (const auto& line : tiling.lines) sizes.push_back(line.size());
        if (sizes == GridRows(tiling.Count())) return TileArrangement::Grid;
    }
    return TileArrangement::Custom;
}

void ResetShares(TabTiling& tiling)
{
    tiling.lineShares.clear();
    tiling.tileShares.clear();
    NormalizeTiling(tiling);
}

// Where a tab is: its line and place, or (-1, -1).
std::pair<int, int> Find(const TabTiling& tiling, int64_t tab)
{
    for (size_t line = 0; line < tiling.lines.size(); ++line)
        for (size_t place = 0; place < tiling.lines[line].size(); ++place)
            if (tiling.lines[line][place] == tab) return { int(line), int(place) };
    return { -1, -1 };
}

// Both parts of the area: across the lines, and along line.
struct Parts {
    std::vector<std::pair<float, float>> lines;
    std::vector<std::vector<std::pair<float, float>>> tiles;
};
Parts Layout(const TabTiling& tiling, const TileRect& area, float gap)
{
    Parts parts;
    // Rows split the height and their tiles the width; columns the other way.
    const float across = tiling.columns ? area.left : area.top, acrossLength = tiling.columns ? area.Width() : area.Height();
    const float along = tiling.columns ? area.top : area.left, alongLength = tiling.columns ? area.Height() : area.Width();
    parts.lines = Split(across, acrossLength, tiling.lineShares, gap);
    for (const auto& shares : tiling.tileShares) parts.tiles.push_back(Split(along, alongLength, shares, gap));
    return parts;
}

TileRect Frame(const TabTiling& tiling, std::pair<float, float> across, std::pair<float, float> along)
{
    if (tiling.columns) return { across.first, along.first, across.second, along.second };
    return { along.first, across.first, along.second, across.second };
}
}

void NormalizeTiling(TabTiling& tiling)
{
    std::erase_if(tiling.lines, [](const std::vector<int64_t>& line) { return line.empty(); });
    // Lines of one tile each are one line the other way.
    if (tiling.lines.size() > 1
        && std::all_of(tiling.lines.begin(), tiling.lines.end(), [](const auto& line) { return line.size() == 1; })) {
        std::vector<int64_t> line;
        for (const auto& single : tiling.lines) line.push_back(single.front());
        tiling.lines = { line };
        tiling.columns = !tiling.columns;
        tiling.lineShares.clear();
        tiling.tileShares.clear();
    }
    Fix(tiling.lineShares, tiling.lines.size());
    if (tiling.tileShares.size() != tiling.lines.size()) tiling.tileShares.assign(tiling.lines.size(), {});
    for (size_t line = 0; line < tiling.lines.size(); ++line) Fix(tiling.tileShares[line], tiling.lines[line].size());
    if (!tiling.leader || !tiling.follower || tiling.leader == tiling.follower
        || !tiling.Contains(tiling.leader) || !tiling.Contains(tiling.follower))
        tiling.leader = tiling.follower = 0;
}

bool TileArrangementFits(TileArrangement arrangement, size_t count)
{
    if (arrangement == TileArrangement::SideBySide || arrangement == TileArrangement::Stacked) return count <= kMaxTileLine;
    return count <= kMaxTiles;
}

void SetTileArrangement(TabTiling& tiling, TileArrangement arrangement)
{
    if (arrangement == TileArrangement::Custom) return;
    const auto tabs = tiling.Tabs();
    if (!TileArrangementFits(arrangement, tabs.size())) arrangement = TileArrangement::Grid;
    tiling.lines.clear();
    tiling.columns = arrangement == TileArrangement::Stacked;
    if (arrangement == TileArrangement::Grid) {
        size_t next = 0;
        for (const size_t count : GridRows(tabs.size())) {
            tiling.lines.emplace_back(tabs.begin() + long(next), tabs.begin() + long(next + count));
            next += count;
        }
    } else if (!tabs.empty()) tiling.lines = { tabs };
    ResetShares(tiling);
    // Grid of two is side by side.
    tiling.arrangement = Classify(tiling);
}

std::vector<TileRect> TileFrames(const TabTiling& given, const TileRect& area, float gap)
{
    TabTiling tiling = given;
    NormalizeTiling(tiling);
    const auto parts = Layout(tiling, area, gap);
    std::vector<TileRect> frames;
    for (size_t line = 0; line < tiling.lines.size(); ++line)
        for (const auto& along : parts.tiles[line]) frames.push_back(Frame(tiling, parts.lines[line], along));
    return frames;
}

std::vector<TileSplitter> TileSplitters(const TabTiling& given, const TileRect& area, float gap)
{
    TabTiling tiling = given;
    NormalizeTiling(tiling);
    const auto parts = Layout(tiling, area, gap);
    std::vector<TileSplitter> splitters;
    const float alongStart = tiling.columns ? area.top : area.left, alongEnd = tiling.columns ? area.bottom : area.right;
    for (size_t line = 0; line < tiling.lines.size(); ++line) {
        const auto& tiles = parts.tiles[line];
        for (size_t index = 0; index + 1 < tiles.size(); ++index)
            splitters.push_back({ int(line), int(index),
                Frame(tiling, parts.lines[line], { tiles[index].second + 1, tiles[index + 1].first - 1 }), tiling.columns });
        if (line + 1 < tiling.lines.size())
            splitters.push_back({ int(line), -1,
                Frame(tiling, { parts.lines[line].second + 1, parts.lines[line + 1].first - 1 }, { alongStart, alongEnd }),
                !tiling.columns });
    }
    return splitters;
}

std::optional<TileSplitter> TileSplitterAt(const TabTiling& tiling, const TileRect& area, float gap, float x, float y)
{
    for (const auto& splitter : TileSplitters(tiling, area, gap))
        if (splitter.rect.Contains(x, y)) return splitter;
    return std::nullopt;
}

bool MoveTileSplitter(TabTiling& tiling, const TileSplitter& splitter, float position, const TileRect& area, float gap, float minimum)
{
    NormalizeTiling(tiling);
    if (splitter.line < 0 || size_t(splitter.line) >= tiling.lines.size()) return false;
    const auto parts = Layout(tiling, area, gap);
    std::vector<double>* shares = nullptr;
    size_t index = 0;
    std::pair<float, float> first, second;
    if (splitter.index < 0) {
        index = size_t(splitter.line);
        if (index + 1 >= tiling.lines.size()) return false;
        shares = &tiling.lineShares;
        first = parts.lines[index];
        second = parts.lines[index + 1];
    } else {
        const auto& tiles = parts.tiles[size_t(splitter.line)];
        index = size_t(splitter.index);
        if (index + 1 >= tiles.size()) return false;
        shares = &tiling.tileShares[size_t(splitter.line)];
        first = tiles[index];
        second = tiles[index + 1];
    }
    // The two parts' pixels, which they share out again.
    const float total = (first.second - first.first + 1) + (second.second - second.first + 1);
    if (total <= 0) return false;
    float size = std::round(position - first.first);
    // Tiles too small for minimum (many lines in a short window) still trade
    // space, keeping a quarter of the two each.
    if (total < 2 * minimum) minimum = std::floor(total / 4);
    size = std::clamp(size, minimum, total - minimum);
    auto& list = *shares;
    const double together = list[index] + list[index + 1];
    const double now = together * double(size) / double(total);
    if (std::abs(now - list[index]) < 1e-9) return false;
    list[index] = now;
    list[index + 1] = together - now;
    // A dragged grid is still a grid; its shares are its own now.
    return true;
}

bool EqualizeTiles(TabTiling& tiling, const TileSplitter& splitter)
{
    NormalizeTiling(tiling);
    if (splitter.line < 0 || size_t(splitter.line) >= tiling.lines.size()) return false;
    auto& shares = splitter.index < 0 ? tiling.lineShares : tiling.tileShares[size_t(splitter.line)];
    std::vector<double> equal;
    Fix(equal, shares.size());
    const bool same = std::equal(shares.begin(), shares.end(), equal.begin(), [](double a, double b) { return std::abs(a - b) < 1e-9; });
    shares = std::move(equal);
    return !same;
}

TileSide TileDropSide(const TileRect& area, float x, float y)
{
    // The nearest edge, measured as a share of the tile so that a wide tile
    // does not favour its top and bottom.
    const float width = std::max(1.0f, area.Width()), height = std::max(1.0f, area.Height());
    const float left = (x - area.left) / width, right = (area.right - x) / width;
    const float top = (y - area.top) / height, bottom = (area.bottom - y) / height;
    const float nearest = std::min({ left, right, top, bottom });
    if (nearest == left) return TileSide::Left;
    if (nearest == right) return TileSide::Right;
    if (nearest == top) return TileSide::Top;
    return TileSide::Bottom;
}

TileRect TileDropRect(const TileRect& area, TileSide side)
{
    TileRect rect = area;
    const float halfWidth = std::floor(area.Width() / 2), halfHeight = std::floor(area.Height() / 2);
    switch (side) {
    case TileSide::Left: rect.right = area.left + halfWidth - 1; break;
    case TileSide::Right: rect.left = area.right - halfWidth + 1; break;
    case TileSide::Top: rect.bottom = area.top + halfHeight - 1; break;
    case TileSide::Bottom: rect.top = area.bottom - halfHeight + 1; break;
    }
    return rect;
}

bool AddTile(TabTiling& tiling, int64_t tab, int64_t anchor, TileSide side)
{
    if (tab == anchor || tiling.Contains(tab) || tiling.Count() >= kMaxTiles) return false;
    if (tiling.lines.empty()) {
        tiling.lines = { { anchor } };
        tiling.columns = false;
    }
    auto [line, place] = Find(tiling, anchor);
    if (line < 0) { line = int(tiling.lines.size()) - 1; place = int(tiling.lines.back().size()) - 1; }
    const bool before = side == TileSide::Left || side == TileSide::Top;
    const bool across = side == TileSide::Left || side == TileSide::Right;
    // Along the line (left or right in a row, above or below in a column):
    // into the line beside the anchor.
    bool along = tiling.columns ? !across : across;
    // At most kMaxTileLine tiles in a line and lines in the tiling (4 x 4);
    // splitting one line the other way makes as many lines as it had tiles.
    if (along && tiling.lines[size_t(line)].size() >= kMaxTileLine) return false;
    if (!along && tiling.lines.size() > 1 && tiling.lines.size() >= kMaxTileLine) return false;
    if (!along && tiling.lines.size() == 1) {
        // One line split the other way: each tile becomes a line of its own,
        // and the anchor's is split along.
        std::vector<std::vector<int64_t>> lines;
        for (const int64_t tile : tiling.lines.front()) lines.push_back({ tile });
        tiling.lines = std::move(lines);
        tiling.columns = !tiling.columns;
        line = place;
        place = 0;
        along = true;
    }
    if (along) {
        auto& tiles = tiling.lines[size_t(line)];
        tiles.insert(tiles.begin() + place + (before ? 0 : 1), tab);
    } else {
        // Several lines: a line of its own before or after the anchor's.
        tiling.lines.insert(tiling.lines.begin() + line + (before ? 0 : 1), std::vector<int64_t>{ tab });
    }
    ResetShares(tiling);
    tiling.arrangement = Classify(tiling);
    return true;
}

bool RemoveTile(TabTiling& tiling, int64_t tab)
{
    const auto [line, place] = Find(tiling, tab);
    if (line < 0) return false;
    auto& tiles = tiling.lines[size_t(line)];
    tiles.erase(tiles.begin() + place);
    ResetShares(tiling);
    tiling.arrangement = Classify(tiling);
    return true;
}

bool SwapTiles(TabTiling& tiling, int64_t a, int64_t b)
{
    const auto first = Find(tiling, a), second = Find(tiling, b);
    if (first.first < 0 || second.first < 0 || a == b) return false;
    std::swap(tiling.lines[size_t(first.first)][size_t(first.second)], tiling.lines[size_t(second.first)][size_t(second.second)]);
    return true;
}

int64_t NextTile(const TabTiling& tiling, int64_t tab, int direction)
{
    const auto tabs = tiling.Tabs();
    const auto at = std::find(tabs.begin(), tabs.end(), tab);
    if (at == tabs.end() || tabs.size() < 2) return tab;
    const auto count = int64_t(tabs.size());
    const auto index = ((at - tabs.begin()) + (direction < 0 ? count - 1 : 1)) % count;
    return tabs[size_t(index)];
}

int64_t TileTowards(const TabTiling& tiling, int64_t tab, TileSide side)
{
    const auto tabs = tiling.Tabs();
    const auto frames = TileFrames(tiling, { 0, 0, 9999, 9999 }, 0);
    const auto at = size_t(std::find(tabs.begin(), tabs.end(), tab) - tabs.begin());
    if (at >= frames.size() || frames.size() != tabs.size()) return 0;
    const auto& from = frames[at];
    int64_t found = 0;
    float most = 0;
    for (size_t i = 0; i < frames.size(); ++i) {
        const auto& to = frames[i];
        const bool touches = side == TileSide::Left ? to.right + 1 == from.left : side == TileSide::Right ? to.left == from.right + 1
            : side == TileSide::Top ? to.bottom + 1 == from.top : to.top == from.bottom + 1;
        if (!touches) continue;
        const float shared = side == TileSide::Left || side == TileSide::Right
            ? std::min(from.bottom, to.bottom) - std::max(from.top, to.top) : std::min(from.right, to.right) - std::max(from.left, to.left);
        if (shared <= most) continue;
        most = shared;
        found = tabs[i];
    }
    return found;
}

bool JoinTiles(TabTiling& tiling, int64_t tab, int64_t anchor)
{
    if (!tab || !anchor || tab == anchor || tiling.Contains(tab) || tiling.Count() >= kMaxTiles) return false;
    if (tiling.lines.empty()) {
        tiling.lines = { { anchor, tab } };
        tiling.columns = false;
        ResetShares(tiling);
        tiling.arrangement = TileArrangement::SideBySide;
        return true;
    }
    if (!tiling.Contains(anchor)) return false;
    if (tiling.arrangement == TileArrangement::Custom) {
        // Beside the anchor where its line has room: right, below, left, above.
        for (const auto side : { TileSide::Right, TileSide::Bottom, TileSide::Left, TileSide::Top }) {
            TabTiling copy = tiling;
            if (AddTile(copy, tab, anchor, side)) {
                tiling = std::move(copy);
                return true;
            }
        }
    }
    auto tabs = tiling.Tabs();
    tabs.insert(std::find(tabs.begin(), tabs.end(), anchor) + 1, tab);
    auto arrangement = tiling.arrangement;
    if (arrangement == TileArrangement::Custom || tabs.size() > 3) arrangement = TileArrangement::Grid;
    tiling.lines = { tabs };
    tiling.columns = false;
    SetTileArrangement(tiling, arrangement);
    return true;
}

TileCells StripCells(const TabTiling& given)
{
    TabTiling tiling = given;
    NormalizeTiling(tiling);
    TileCells result;
    if (tiling.lines.empty()) return result;
    // Shares to fractions: where each part starts and ends.
    auto edges = [](const std::vector<double>& shares) {
        std::vector<double> edges { 0 };
        for (const double share : shares) edges.push_back(edges.back() + share);
        edges.back() = 1;
        return edges;
    };
    if (!tiling.columns) {
        result.rows = int(tiling.lines.size());
        for (size_t line = 0; line < tiling.lines.size(); ++line) {
            const auto across = edges(tiling.tileShares[line]);
            for (size_t place = 0; place < tiling.lines[line].size(); ++place)
                result.cells.push_back({ tiling.lines[line][place], across[place], across[place + 1], int(line), int(line) + 1 });
        }
        return result;
    }
    size_t longest = 1;
    for (const auto& line : tiling.lines) longest = std::max(longest, line.size());
    result.rows = int(longest);
    const auto across = edges(tiling.lineShares);
    for (size_t line = 0; line < tiling.lines.size(); ++line) {
        const size_t count = tiling.lines[line].size();
        for (size_t place = 0; place < count; ++place) {
            const int top = int(std::lround(double(place * longest) / double(count)));
            const int bottom = int(std::lround(double((place + 1) * longest) / double(count)));
            result.cells.push_back({ tiling.lines[line][place], across[line], across[line + 1], top, std::max(top + 1, bottom) });
        }
    }
    return result;
}

int64_t FollowerOf(const TabTiling& tiling, int64_t tab)
{
    if (!tab || tiling.leader != tab || !tiling.Contains(tiling.follower)) return 0;
    return tiling.follower;
}
}
