// Summit for GNOME: the page area while a tab tiling is on screen (#336,
// docs/tab-tiling.md). It covers the tab view and lays out the tiles' page
// widgets (moved here from their tab pages) in the frames core TabTiling
// gives, draws the focused tile's ring in the gaps, and lets the gaps be
// dragged as splitters. A press in a tile that is not focused focuses it
// before the page gets it.
#pragma once

#include "core/TabTiling.h"

#include <cstdint>
#include <functional>
#include <gtk/gtk.h>
#include <vector>

G_BEGIN_DECLS
#define SUMMIT_TYPE_TILE_AREA (summit_tile_area_get_type())
G_DECLARE_FINAL_TYPE(SummitTileArea, summit_tile_area, SUMMIT, TILE_AREA, GtkWidget)
G_END_DECLS

namespace summit::gnome {
struct TileAreaCallbacks {
    // A press in tile (the tab's id) that is not focused.
    std::function<void(int64_t tab)> focus;
    // A splitter (its index in TileSplitters) dragged to position, in area.
    std::function<void(size_t index, float position, const summit::TileRect& area)> splitter;
    // A double click on a splitter.
    std::function<void(size_t index, const summit::TileRect& area)> equalize;
};
GtkWidget* NewTileArea(TileAreaCallbacks);
// Where tiles go in an area of that size: inside the margin for the ring.
summit::TileRect TileAreaRect(int width, int height);
// The tiling to show and the page widget of each of its tabs (in the order
// of Tabs(); null for a tab without a page yet). Widgets no longer among
// them are given back with release (to go back to their tab pages).
void SetTiles(SummitTileArea*, const summit::TabTiling&, const std::vector<GtkWidget*>& widgets, int64_t focused,
    const std::function<void(int64_t tab, GtkWidget*)>& release);
// Takes every page widget out (the tiling left the screen).
void ClearTiles(SummitTileArea*, const std::function<void(int64_t tab, GtkWidget*)>& release);
// Takes one page widget out now (its page is going), if it is here.
bool RemoveTile(SummitTileArea*, GtkWidget*);
// Each tile's frame in the area as last laid out (for MCP), by tab.
std::vector<std::pair<int64_t, summit::TileRect>> TileFrames(SummitTileArea*);
}
