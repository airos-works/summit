# Tab tiling (#336) and Split View

A Summit window can show up to 16 of its tabs at once (a grid of up to four
rows of four), side by side, stacked, in a grid, or in a layout made by
dropping tabs onto tiles' edges. One toolbar serves them all: it follows the
focused tile. Split View (as Orbit's) is the tab strip's side of it: a tab
dropped onto another tab shows the two together, and a tiling's tabs are one
entry in the strip until they are separated.

## What the user sees

### Making a tiling

- **Tab menu › Tile with ▸**: lists the window's other tabs; the chosen one
  goes to the right of the tab whose menu it is (or into its tiling).
- **Tab menu › Tile Group**: a tab group's tabs (the first four), side by
  side for two and in a grid for three or four.
- **Window › Tiling › Tile with Previous Tab**: the selected tab with the
  one before it in the strip (Vivaldi's Page Tiling button).
- **Split View** typed in the address field does the same, and separates the
  tabs again; **Next Pane** and **Previous Pane** are there while tabs are
  tiled.
- **Dragging a tab onto another tab in the strip** (Split View), in the
  horizontal strip or the vertical one: while the pointer is over the middle
  half of another tab, that tab is marked (a wash and an outline of the
  accent colour); dropping there shows the two side by side, focused on the
  dragged tab. Dropped onto a tab of a tiling, the tab joins it after that
  tile: a tiling stays side by side (or stacked) up to three tiles and
  becomes a grid from four (two by two, then three and two, up to four by
  four). A layout made by dropping tabs on tiles' edges keeps its shape: the
  tab goes beside the tile, on the right, below, on the left or above,
  wherever that row or column has room, else the tiling becomes a grid.
  Dropped onto another tile of its own tiling, the two change places. Only
  past the far quarter of a tab does the dragged one take its place, as it
  always did; pinned tabs are not dropped onto.
- **Dragging a tab from the strip onto the page**: while the pointer is
  over the page area, a "Drop to tile" panel covers the half of the tile
  under the pointer where the tab would go: the side of that tile nearest
  the pointer. Dropping puts the tab there, splitting that tile: dropped
  below the left one of two side-by-side tiles, the tab goes under it and
  the right one keeps the whole height. A tile dragged onto another edge of
  its own tiling moves there.
- **Link menu › Open Link in Tiled Tab** (Linux: **Open Link in ▸**) opens the link in a new tab to the
  right of the page; **Open Link in Tiled Follower Tab** does too and turns
  on follower mode.

A tiling has at most 16 tabs, in at most four rows (or columns) of at most
four (see Measurements). Pinned tabs, tabs of containers and private windows
tile like any others. A tab can be in one
tiling only; tiling it elsewhere takes it out of the first.

### Layouts

**Window › Tiling** (and **Tab menu › Tiling Layout**): **Side by Side**,
**Stacked** and **Grid** (two above one for three tiles, two by two for
four, rows of ceil(√n) up to four by four for 16). Side by Side and Stacked
are for up to four tiles. Layouts made by dropping are kept as they are
until one of these is chosen.

The gaps between tiles are splitters: the pointer becomes a resize arrow
over them and dragging moves them. No tile becomes smaller than 160 pixels,
or than a quarter of the two tiles beside the splitter when they have less
than 320 together (the rows of a four by four grid in a small window), so
that every splitter can be moved. Tiles keep their proportions when the
window is resized.

### Focus and the toolbar

The selected tab is the **focused tile**. It has a ring of the accent colour
around it, and everything in the window follows it: the address field,
Back and Forward, Reload, zoom, the shield, Reader and Translate buttons,
the feed button, extension buttons, find in page, printing, the status
line, page menus. Clicking in a tile focuses it before the page gets the
click. **Window › Tiling › Next Tile** (Command-Option-]) and **Previous
Tile** (Command-Option-[) move the focus from the keyboard.

A double click on the line between two tiles makes them equal (#1369). The commands **Pane on the Left**, **on the Right**, **Above** and
**Below** move the focus that way (#1354).

Selecting a tiled tab in the strip shows its whole tiling, focused on that
tab. Selecting a tab that is not in the tiling shows that tab alone (or its
own tiling); the tiling comes back when one of its tabs is selected again.

### In the tab strip

A tiling's tabs are next to each other in the strip, in the tiling's order
(left to right, then top to bottom), and the strip shows them as one entry:

- **The horizontal strip**: one tab made of the tiling's tabs, with a line
  between them. While the tiling is on screen the entry is the front tab,
  and the bar along its top is in the accent colour over the focused tile,
  dimmer over the others.
- **The vertical strip**: a small map of the tiling. Two tiles side by side
  share a row, as in Orbit; a grid is rows of cells, a stacked tiling cells
  one above the other, and the cells' widths follow the splitters. The
  entry is outlined in the accent colour while its tiling is on screen, and
  the focused tile's cell is lit. Cells too narrow for it show their close
  box only when selected. A collapsed strip stacks the cells.

Each cell or part is its tab: clicking it selects (focuses) it, its menu
is the tab's menu. A tab of another tab group, or a pinned one when the
first tile is not, stays where it is in the strip, with the old bar along
its top. Sessions from before Split View put their tiles together when they
are restored.

### Untiling

**Tab menu › Untile Tab** takes one tab out; **Window › Tiling › Untile**
ends the selected tab's tiling. Dragging a tile along the strip away from
its entry (past the far quarter of a tab outside it) separates it: it
leaves the tiling and stays where it was dropped. Another tab dragged along
the strip moves past a tiling's entry as a whole, never into it. A tiling of one tab ends by itself.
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

- `kMaxTiles` is 16 and `kMaxTileLine` 4: `AddTile` refuses a fifth tile in
  a line and a fifth line, `SetTileArrangement` makes a grid of more than
  four tiles asked to go side by side or stacked (`TileArrangementFits`).
- `AddTile(tab, anchor, side)` puts the tab into the anchor's line when the
  side runs along it, turns a single line into lines of one tile the other
  way when it does not (that is how "below the left tile" splits only the
  left one), or adds a line of its own beside the anchor's.
- Lines of one tile each are turned back into a single line, so that
  removing tiles undoes splits.
- `TileFrames` gives every tile whole-pixel frames, 6 pixels apart and 3 from
  the page area's edges. `TileSplitters` gives the gaps; `MoveTileSplitter`
  trades space between the two parts beside a gap.
- `EqualizeTiles` makes the two sides of a gap, and all others in its line,
  equal (a double click on it). `TileTowards` finds the tile on one side of
  another: the one that shares most of that edge (#1369).
- `TileDropSide` picks the side of a tile nearest the pointer, measured as a
  share of the tile's size, so that wide tiles do not favour top and bottom.
  The drop target on the page appears only where `AddTile` has room.
- `JoinTiles(tab, anchor)` is a tab dropped onto another in the strip (the
  rules under "Making a tiling").
- `StripCells` is the vertical strip's map: for each tile its cell across
  (fractions, following the shares) and down (whole rows). Rows of tiles
  are its rows; in columns of tiles the longest column has a row a tile and
  shorter ones share the rows out.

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
- **The strip** (`TabStrip`, src/ui/Chrome.cpp) gets each tiled tab's
  tiling, and its cell from `StripCells`. `EntryOf` finds an entry (a
  tiling's neighbours in the same group); `ComputeLayout` places the cells
  of a vertical entry; the Haiku and Safari looks draw an entry as one tab
  (the control look counts it as one). While a tab is dragged, `DragTo`
  marks the tab under the pointer's middle half (`fDropOn`) and moves the
  tab only past the far quarter, to the near or far end of an entry;
  `MouseUp` sends `kTileCommand` "join". The window's `JoinTab` shapes a
  copy with `JoinTiles` (or `SwapTiles` within one tiling), `CommitTiling`
  makes it the anchor's, and `KeepTilesTogether` puts the tiling's tabs
  together in the strip. After a strip move (`kMoveTab`), `TabMovedInStrip`
  untiles a tile that left its entry and moves another tab out of one.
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
mode and frame). `tab_control` takes `tile` (`with`, `side`), `join`
(`with`: as a tab dropped onto that tab in the strip), `untile`, `arrange`,
`follower` and `splitter` (index, position). For testing with the real
mouse handling, `strip_drag` drags the tab along the strip to `share` (0 to
1) of the way along tab `with` and drops it (`hold` keeps the button down
until `strip_release`, to see the mark), and `splitter_drag` drags a
splitter in the page area to a position. Both post the mouse messages
app_server would; the pointer does not move.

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

## Windows

`windows/Split.cpp` has the same model and gestures; [windows.md](windows.md) ("Split view and link preview") says
what a user sees. Tiles are child windows of the browser window, placed by `TileFrames`.

## Tests

`tests/TabTilingTests.cpp` (host, 90 checks): arrangements, frames that
fill the area with their gaps, splitters (minimum size, proportions kept on
resize), drops on each side including the split of one tile, lines of one
merged back, follower mode through removals, drop sides and halves, and the
session form (round trip, missing tabs dropped). Split View: four by four
(16 frames, at most four a line, side by side of five made a grid),
splitters of small rows (a quarter each), `JoinTiles` (two side by side,
three in a row, a grid from four up to 16, stacked kept, a custom layout
taking the tab beside the anchor) and `StripCells` (shares, a four by four
map, columns sharing rows out).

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

### Split View on the X399 (16 Dec 2026)

CI's air/OS packages of 16 Dec (0316) with this app, beside the installed
Summit; drags in the strip through `strip_drag` (the strip's own mouse
handling).

| Check | Result |
|---|---|
| Drop mark | Jupiter held over the middle of the Orbit tab: Orbit washed and outlined in the accent colour. |
| Drop | Released there: Orbit and Jupiter side by side (frames 555 and 554 px), Jupiter focused; one joined tab in the strip. |
| Up to 4 × 4 | Each next tab dropped onto the last tile: 3 in a row, then 2 × 2, ... 16 as four rows of four (274 × 129 px tiles). A 17th is refused. |
| Small splitters | In the 4 × 4 grid (rows of 128 px), a row splitter moved to 193/64 px, a column one to 389/160 px. |
| Pointer drag | `splitter_drag` of a pair's splitter: 471/471 px became 327/615 px; the sidebar's cells followed. |
| Vertical strip | A pair in one row ("Orbit │ Jupiter", as in Orbit), a 2 × 2 entry outlined in the accent colour with its focused cell lit, the 16-tile grid as a 4 × 4 map. The drop mark on a cell while held. |
| Separate | Jupiter dragged out of a three-tile row past Saturn: untiled, after Saturn; the other two stayed together. |
| Swap | A tile dropped on another of its own 2 × 2 tiling: they changed places, and in the strip. |
| Session | Restart: both tilings, the 4 × 4 one and the strip order came back. |
| Looks | Haiku look (horizontal and vertical) and Safari look: the entry drawn as one tab. |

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
Four tiles cost nothing measurable on the X399. Sixteen (16 Dec, the
Wikipedia article in the first tile of a 4 × 4 grid of Wikipedia, NASA,
xkcd and Hacker News pages, tiles 274 × 125): median gap 16.7 ms, p95
16.9–17.2 ms over three bursts, against 16.7 ms and 17.1–18.9 ms for the
page alone; each burst again ends with one 270–300 ms gap (the narrow
page, above). The limit of 16, four a line, keeps tiles of a 1080p screen
at about 480 × 270, still readable, and the vertical strip's map at most
four cells wide.

Not measured yet: an arm64 board (the laptop and the ROCK 5, Dragon and
Cubie MCPs did not answer on 3 Dec; the Pi 4 needs an arm64 build of this
app, which CI makes once it is on main).
