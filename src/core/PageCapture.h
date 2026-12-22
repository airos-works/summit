#pragma once
// Pictures of a page (#711, docs/browser-ui.md): Capture Visible Page
// ("capture-visible"), Capture Full Page ("capture-page") and Capture Area
// ("capture-area"), to the clipboard or a PNG file. The picture is painted by
// the engine from the page itself, so the browser's own interface and other
// windows are never in it.
//
// The engine's call: a rectangle of the document in points from its top left
// (CSS pixels times the page's zoom), answered with BGRA pixels at the
// display's scale, without scrolling the page:
//   air/OS   BWebKitView::TakeSnapshot (B_WEBKIT_HAS_TAKE_SNAPSHOT)
//   WPE      webkit_summit_web_view_take_snapshot (look it up with dlsym)
//   Windows  WKSummitTakeSnapshot (dllimport)
// Without that call (an older engine):
//   GNOME, KDE, Android  webkit_web_view_get_snapshot / captureSnapshot with
//            the visible region (crop it for an area) or the full document,
//            which is one picture and so needs a lower limit (Limits::pixels);
//   air/OS   the inspector's Page.snapshotRect, coordinateSystem Page
//            (src/ui/McpPageTools.cpp, page_render), a PNG data URL for each
//            tile;
//   Windows  only what is on screen: capture the page's window for the
//            visible page and an area, and leave Capture Full Page out.
//
// All scripts run in the top frame, in the isolated world kWorldName, which
// has to stay the same between calls (as FindReplace.h says).
//
// Capture Visible Page: ParseMetrics(kMetricsScript), then one call for
// VisibleTile().
//
// Capture Full Page:
//  1. kPrepareScript: loads what the page only loads when it is scrolled to,
//     by going down once, and then waits for the pictures. Its value is
//     true while there is more to do: evaluate it again 60 ms after each
//     answer. Show "Capturing page…" with Cancel; it takes ten seconds at
//     most. It ends at the top of the page.
//  2. kHideFixedScript: hides boxes that stay on the screen while the page
//     scrolls (a header at the top stays, once), and puts sticky ones where
//     they belong.
//  3. kMetricsScript, and PlanFullPage(). tooTall: the page does not fit;
//     ask with Message(plan) whether to capture its first part or cancel,
//     never save a cut picture without saying so.
//  4. One picture of Plan::pixelWidth x pixelHeight; for each tile one engine
//     call, whose pixels go to pixelY. A tile that fails ends the capture
//     with an error.
//  5. kRestoreScript, always: also after an error, Cancel and "no". It puts
//     everything back, and the scroll position.
//
// Capture Area:
//  1. kAreaStartScript shows an overlay in the page: drag a rectangle, or use
//     the keyboard (the arrows move it, with Shift they change its size, with
//     Alt by one point; Enter takes it, Escape cancels). Give the page the
//     focus. Say in the status line: kAreaHint.
//  2. Evaluate kAreaScript every 100 ms and ParseArea() its value, until
//     Taken or Cancelled; the overlay is gone by then. Evaluate
//     kAreaStopScript when another tab is selected, the window closes or
//     another tool starts. No value, or a page that went away: cancelled.
//  3. Taken: one engine call for AreaTile().
//
// The name of the file is FileName(); encode as PNG without any text or
// time in it. Private and Tor windows may capture too: the file is the
// person's own doing, as a download.
#include <cstdint>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::pagecapture {

inline constexpr const char* kWorldName = "summit-page-capture";
inline constexpr const char* kAreaHint = "Drag to choose an area, or use the arrow keys and Enter. Escape cancels.";

extern const char* const kMetricsScript;
extern const char* const kPrepareScript;
extern const char* const kHideFixedScript;
extern const char* const kRestoreScript;
extern const char* const kAreaStartScript;
extern const char* const kAreaScript;
extern const char* const kAreaStopScript;

struct Metrics {            // CSS pixels
    double width = 0, height = 0;           // the whole document
    double viewWidth = 0, viewHeight = 0;   // what is seen
    double left = 0, top = 0;               // scrolled to
    // The page itself does not scroll, but something in it does (mail, chat):
    // the full page is then what is seen.
    bool scrollsInside = false;
};
std::optional<Metrics> ParseMetrics(std::string_view json);

// How the page is shown: its zoom (1: none) and the display's scale.
struct Display {
    double zoom = 1, scale = 1;
};
struct Tile {
    int x = 0, y = 0, width = 0, height = 0;    // for the engine's call
    int pixelY = 0;                             // the row it starts at in the picture
    bool operator==(const Tile&) const = default;
};
struct Limits {
    int64_t pixels = 100'000'000;   // 400 MB while it is made; Android: 40'000'000
    int side = 32'000;              // what viewers and toolkits can take
    int tilePixels = 4096;          // rows of one engine call
};
struct Plan {
    std::vector<Tile> tiles;
    int pixelWidth = 0, pixelHeight = 0;
    bool tooTall = false;           // the tiles are only the first part
    int percent = 100;              // of the page
};
Tile VisibleTile(const Metrics&, const Display&);
// No tiles: nothing to capture.
Plan PlanFullPage(const Metrics&, const Display&, const Limits& = {});
std::string Message(const Plan&);

struct Area {
    enum class State { Picking, Taken, Cancelled } state = State::Cancelled;
    double x = 0, y = 0, width = 0, height = 0;     // in the document, CSS pixels
};
Area ParseArea(std::string_view json);
Tile AreaTile(const Area&, const Metrics&, const Display&);

// "Page title 2026-12-22 at 14.03.09.png": usable on every file system, at
// most 150 bytes. The host stands in for a page without a title.
std::string FileName(std::string_view title, std::string_view url, const std::tm& local);

} // namespace summit::pagecapture
