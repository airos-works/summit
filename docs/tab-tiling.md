# Tab tiling (#336)

A Summit window can show up to four of its tabs at once, side by side,
stacked, in a grid, or in a layout made by dropping tabs onto tiles' edges.
One toolbar serves them all: it follows the focused tile.

## What the user sees

### Making a tiling

- **Tab menu › Tile with ▸**: lists the window's other tabs; the chosen one
  goes to the right of the tab whose menu it is (or into its tiling).
- **Tab menu › Tile Group**: a tab group's tabs (the first four), side by
  side for two and in a grid for three or four.
- **Window › Tiling › Tile with Previous Tab**: the selected tab with the
  one before it in the strip (Vivaldi's Page Tiling button).
- **Dragging a tab from the strip onto the page**: while the pointer is
  over the page area, a "Drop to tile" panel covers the half of the tile
  under the pointer where the tab would go: the side of that tile nearest
  the pointer. Dropping puts the tab there, splitting that tile: dropped
  below the left one of two side-by-side tiles, the tab goes under it and
  the right one keeps the whole height. A tile dragged onto another edge of
  its own tiling moves there.
- **Link menu › Open Link in Tiled Tab** opens the link in a new tab to the
  right of the page; **Open Link in Tiled Follower Tab** does too and turns
  on follower mode.

A tiling has at most four tabs (see Measurements). Pinned tabs, tabs of
containers and private windows tile like any others. A tab can be in one
tiling only; tiling it elsewhere takes it out of the first.

### Layouts

**Window › Tiling** (and **Tab menu › Tiling Layout**): **Side by Side**,
**Stacked** and **Grid** (two above one for three tiles, two by two for
four). Layouts made by dropping are kept as they are until one of these is
chosen.

The gaps between tiles are splitters: the pointer becomes a resize arrow
over them and dragging moves them (no tile becomes smaller than 160
pixels). Tiles keep their proportions when the window is resized.

### Focus and the toolbar

The selected tab is the **focused tile**. It has a ring of the accent colour
around it, and everything in the window follows it: the address field,
Back and Forward, Reload, zoom, the shield, Reader and Translate buttons,
the feed button, extension buttons, find in page, printing, the status
line, page menus. Clicking in a tile focuses it before the page gets the
click. **Window › Tiling › Next Tile** (Command-Option-]) and **Previous
Tile** (Command-Option-[) move the focus from the keyboard.

Selecting a tiled tab in the strip shows its whole tiling, focused on that
tab. Selecting a tab that is not in the tiling shows that tab alone (or its
own tiling); the tiling comes back when one of its tabs is selected again.

### In the tab strip

Tiled tabs keep their own entries in the strip. Tiling moves a tab next to
its neighbour in the strip (unless that would take it out of a tab group or
the pinned tabs). A bar along the top of tiled tabs joins a tiling's tabs:
in the accent colour for the tiling on screen, dimmer for others.

### Untiling

**Tab menu › Untile Tab** takes one tab out; **Window › Tiling › Untile**
ends the selected tab's tiling. A tiling of one tab ends by itself.
Closing a tile focuses the tile beside it. Dragging a tile out of the
window takes it out of its tiling (into another window or a new one).

### Follower mode

With follower mode on, links clicked in the leading tile load in the
follower tile: a list of articles or search results on one side, the
pages on the other. **Window › Tiling › Follower Mode** makes the selected
tile lead and the next tile follow; **Open Link in Tiled Follower Tab**
makes the new tab the follower. Only plain clicks on http(s) links are
taken (not ones with a modifier key, downloads, or links to a place in the
same page), and only when the page did not handle the click itself (a
site that shows its links in place keeps doing so). Removing either tile
ends follower mode.

### The session

Tilings are saved with the session (each tiling's lines of tiles, the
splitters' positions and follower mode) and come back when the window is
restored. A tiling whose tab did not come back keeps its other tiles with
equal shares.

### Not in tilings

- **Full screen**: a page that goes full screen fills the screen alone; the
  tiling returns when it leaves full screen.
- **The mobile view** shows one page; the tiling returns in the desktop
  view.
- **Responsive Design Mode** lays the page out at the device's size, at
  most its tile's, centred in the tile.

## How it works

### The shape (`src/core/TabTiling.{h,cpp}`)

A tiling is a list of **lines**, rows (each tile from the left) or columns
(each tile from the top), with a share of the area for each line and for
each tile within its line. This covers side by side (one row), stacked (one
column), the grid (rows of ceil(sqrt(n)) tiles) and every layout two drops
can make with four tiles but one (a tile split inside an already split
line).

- `AddTile(tab, anchor, side)` puts the tab into the anchor's line when the
  side runs along it, turns a single line into lines of one tile the other
  way when it does not (that is how "below the left tile" splits only the
  left one), or adds a line of its own beside the anchor's.
- Lines of one tile each are turned back into a single line, so that
  removing tiles undoes splits.
- `TileFrames` gives every tile whole-pixel frames, 6 pixels apart and 3 from
  the page area's edges. `TileSplitters` gives the gaps; `MoveTileSplitter`
  trades space between the two parts beside a gap.
- `TileDropSide` picks the side of a tile nearest the pointer, measured as a
  share of the tile's size, so that wide tiles do not favour top and bottom.

### The window (`src/ui/BrowserWindowTiling.cpp`)

- **Cards.** Each tab has cards in the page area's `BCardLayout` (its page,
  and its error, crash or safety page). `ShowCard` now records which card a
  tab shows; `ApplyTiling` shows the cards of the tiling on screen (or the
  selected tab's alone) and hides the others, sizing a card before it is
  shown, as the single card was. `PageCards::DoLayout` lays out each tile's
  card in its frame.
- **The page area** (`TilePages`, `src/ui/TilePages.h`) draws the focus ring
  in the gaps and handles the splitters. Pages are presented straight into
  the screen over their views' frames, so nothing can be drawn over a tile;
  the gaps are the window's own.
- **The drop target** is a small borderless window floating over the
  window, for the same reason: only another window can cover a page.
- **Focus by click** is in `BrowserWindow::DispatchMessage`: a mouse-down
  whose target view is inside a tile that is not focused selects that tab
  first.
- **The engine** needs nothing new: the direct-present code already keeps
  one target per page view, each clipped to its view's frame, and a page's
  visibility follows its view's (hidden or not). Tiles on screen are
  visible pages: they keep their timers, video and animation, and they are
  never unloaded (`TabOnScreen` replaces "is selected" in the unloading,
  memory-pressure and least-recently-used checks). A tile restored with the
  session loads when its tiling first shows.
- **Follower mode** adds a script to the leading tile's page view (main
  frame, every document). It listens for clicks on the window last and sends
  the link to the `summitFollow` message handler, which is only registered
  while follower mode is on.

### Extensions

`tabs.query({active: true})` reports the focused tile, which is the
selected tab. The other tiles are not active, as in Chrome's split view.
Chrome 140's `Tab.splitViewId` is not exposed: extensions that know of it
are rare, and it would need the engine's tab objects to carry the tiling.
Revisit if extensions start using it.

### MCP

`tabs` reports each tiled tab's tiling (its lines, arrangement, follower
mode and frame). `tab_control` takes `tile` (`with`, `side`), `untile`,
`arrange`, `follower` and `splitter` (index, position).

## Linux

The Linux shells tile too. docs/linux.md ("Tab tiling") covers what is there
and what is not. The model lives in linux/common's `Window`. GNOME's
`SummitTileArea` and KDE's `TileArea` lay out the tiles' page widgets with
`TileFrames` and drag splitters with `MoveTileSplitter`.

Checked on .93's Tesla P4 in the test container (12 Dec 2026), on GNOME and
on KDE:

- Two, three and four tiles.
- Grid, and a splitter moved through MCP. Each page's viewport matched its
  frame, for example 297×311 and 971×311.
- Next Tile from the keyboard.
- Untile, and closing a tile.
- Restoring a session with a custom tiling.
- Follower mode: a link clicked in the leader loaded in the follower while
  the leader kept its page. With the mode off, the link opened in place.

Not checked: pointer presses and splitter drags, because cage's virtual
pointer delivered no events in the container.

## Tests

`tests/TabTilingTests.cpp` (host, 53 checks): arrangements, frames that
fill the area with their gaps, splitters (minimum size, proportions kept on
resize), drops on each side including the split of one tile, lines of one
merged back, follower mode through removals, drop sides and halves, and the
session form (round trip, missing tabs dropped).

### On the X399 (3 Dec 2026, CI-tree engine)

| Check | Result |
|---|---|
| Two tiles | Wikipedia and xkcd side by side, frames 555 and 554 px wide, 6 px apart; the focus ring in the gap. |
| Click to focus | A click in the left tile made it focused (window title and address followed). |
| Four tiles | 2×2 grid; splitters moved to 400 px (row) and 180 px (column) through MCP. |
| Drop target | "Drop to tile" over the bottom half of the Hacker News tile; dropping a tab there put it under Hacker News, xkcd keeping the whole height. |
| Follower mode | Open Link in Tiled Follower Tab, then a click on a Hacker News story loaded it in the follower; the leader kept its page and the focus. Follower mode survived rearranging. |
| Session | Quit and restart: the tiling (custom lines, follower) came back; selecting one of its tabs showed all three tiles. |
| Close | Closing the focused tile focused its neighbour; the remaining two became one row again. |
| Menus | Window › Tiling › Tile with Previous Tab, Next Tile, Untile. |
| Drag out | A tile dragged out of the window went to a new window, untiled; the old window showed its other tab alone. |

### Measurements

X399 (Threadripper 1950X, RTX 3060 on NVK, 1920×1080), Summit window
1121×681. Scrolling: 60-notch wheel bursts at 60 per second in a long
Wikipedia article, three bursts each. Video: a 1080p60 H.264 clip looping
(muted) in every tile, 10 s.

| Tiles | Scrolling: median and p95 gap while scrolling | Video per tile: delivered fps, p95 gap, dropped |
|---|---|---|
| 1 | 16.7 ms, 16.9–17.0 ms | 60.0, 17.4 ms, 0 |
| 2 | 16.7 ms, 16.7–17.0 ms | 59.8, 16.9–18.3 ms, 0 |
| 4 | 16.7 ms, 16.8–16.9 ms | 59.6, 17.3–21.4 ms, 0 |

Every tiled burst has one gap of 270–300 ms: the last frame comes that long
after the others. It is the narrower page, not tiling: a single untiled
page in a window narrowed to the tile's width (566 px) shows the same gap
(267–284 ms, 64 frames per burst), and both reach the same scroll position.
Four tiles cost nothing measurable on the X399. The limit of four keeps
each tile usable on a 1080p screen (four tiles of about 960×540).

Not measured yet: an arm64 board (the laptop and the ROCK 5, Dragon and
Cubie MCPs did not answer on 3 Dec; the Pi 4 needs an arm64 build of this
app, which CI makes once it is on main).
