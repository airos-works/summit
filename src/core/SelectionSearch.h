#pragma once
// Search button for selected text (#720, docs/browser-ui.md): selecting text
// in a page shows a small Search button beside the selection, which searches
// for the text in a new tab. Off by default (Profile::selectionSearchButton,
// synced). The button is the browser's own (a popover, a layered window),
// so no page can see or press it.
//
// How a front end uses it, only while the setting is on:
//  1. In every view's user content: the handler kHandlerName and the user
//     script kScript, both in the isolated world kWorldName, at document
//     start, in all frames. (air/OS: AddUserScript(..., allFrames true,
//     browserWorld true) and AddScriptMessageHandler(..., browserWorld true);
//     WPE: the *_for_world calls; Windows: WKSummitAddDetailsScript, top
//     frame only.) Take both away again when the setting is turned off, and
//     evaluate kStopScript in that world of the pages that are open.
//  2. Each message is text for ParseMessage(). A value: show the button at
//     Place(...). nullopt: hide it. Messages come after the selection has
//     been still for a moment, never while the button is held or the page
//     scrolls.
//  3. Hide it as well when another tab is selected, the page navigates or its
//     process ends, the page's zoom changes, the window is no longer active,
//     Escape is pressed, or a menu or the find bar opens. Only the selected
//     tab's messages count.
//  4. The button must not take the focus: the page would lose its selection.
//     Accessible name "Search for “…”" with Shortened(text); its tool tip
//     may name the search engine.
//  5. Pressing it opens the window's own search engine for Selection::text in
//     a new selected tab next to this one (in the same container or Tor
//     circuit, a private window's in the private window), and hides it.
#include <optional>
#include <string>
#include <string_view>

namespace summit::selectionsearch {

inline constexpr const char* kWorldName = "summit-selection-search";
inline constexpr const char* kHandlerName = "summitSelectionSearch";
// Characters: one alone is rarely worth a search, and a very long selection
// is copied or read, not searched for.
inline constexpr size_t kMinimumCharacters = 2;
inline constexpr size_t kMaximumCharacters = 300;

extern const char* const kScript;
extern const char* const kStopScript;

struct Rect {
    double x = 0, y = 0, width = 0, height = 0;
    bool operator==(const Rect&) const = default;
};

struct Selection {
    std::string text;           // one line, trimmed
    // In the page's own points, from the top left of the visible page.
    Rect line;                  // the line on which the selection ends
    Rect box;                   // all of it
    bool backward = false;      // it was made towards the start of the text
    double viewWidth = 0, viewHeight = 0;   // the visible page
};

// nullopt: hide the button (nothing selected, or nothing to search for).
std::optional<Selection> ParseMessage(std::string_view json);

// The button's top left corner in the web view's own points, whose size is
// viewWidth x viewHeight (the page's zoom and the display's scale are taken
// care of): under the end of the selection, above it when the selection was
// made upwards, on the other side where there is no room, and always
// wholly within the view. nullopt: the end of the selection is out of
// sight, so no button.
struct Point {
    double x = 0, y = 0;
};
std::optional<Point> Place(const Selection&, double viewWidth, double viewHeight, double buttonWidth, double buttonHeight);

// For labels: at most `characters`, with "…" when cut.
std::string Shortened(std::string_view text, size_t characters = 40);

} // namespace summit::selectionsearch
