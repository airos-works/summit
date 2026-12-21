#pragma once
// Hide the toolbar while scrolling down (#732, docs/scrolling.md): the
// toolbar slides away when the page is scrolled down and returns when it is
// scrolled up, at the top, or when it is needed. Off by default
// (Profile::hideToolbarWhileScrolling, synced). For the desktop front ends;
// Android has its own (docs/android.md).
//
// How a front end uses it, only while the setting is on:
//  1. In every view's user content: the handler kHandlerName and the user
//     script kScript, both in the isolated world kWorldName, at document
//     start, in the top frame. Remove both when the setting is turned off and
//     evaluate kStopScript in that world of the open pages.
//  2. One Toolbar for each window, made with the toolbar's height in points.
//     Each message of the selected tab: ParseMessage(), then
//     Scrolled(position, monotonic milliseconds). When it answers true,
//     slide the toolbar to Hidden() (about 200 ms; at once with Reduce
//     Motion).
//  3. Call Show() when another tab is selected, a navigation starts, a page
//     fails or asks for a permission, the find bar opens, or the window
//     leaves full screen; true means that the toolbar has to come back.
//  4. SetNeeded(true) while the address field or anything else in the
//     toolbar has the focus, a menu or popover of it is open, a download or
//     tab is dragged, or the pointer rests at the window's top edge (its
//     topmost 2 points, and then the whole toolbar); SetNeeded(false) after.
//     Focus Address and every shortcut that uses the toolbar work while it
//     is hidden: they bring it back first.
//  5. No jump in the page: the toolbar and the page's view move together, so
//     that the text goes on in the direction it was scrolled. Change the
//     view's height once, not in every step of the slide: before the slide
//     when the toolbar goes (the view's lower end is still outside the
//     window), after it when it comes back. The rule expects the page to be
//     laid out again then, and does not take that for scrolling.
//  6. The toolbar stays for a window without a page, in Tor and private
//     windows it works the same (nothing is stored).
#include <cstdint>
#include <optional>
#include <string_view>

namespace summit::scrollchrome {

inline constexpr const char* kWorldName = "summit-scroll-chrome";
inline constexpr const char* kHandlerName = "summitScrollChrome";
extern const char* const kScript;
extern const char* const kStopScript;

struct Position {
    double top = 0;         // CSS pixels scrolled from the start
    double maximum = 0;     // the most that can be scrolled
    double view = 0;        // height of what is seen
    bool snaps = false;     // the page snaps to places of its own (scroll-snap)
    int scroller = 0;       // 0: the page; others: an element that fills it
};
std::optional<Position> ParseMessage(std::string_view json);

class Toolbar {
public:
    static constexpr double kHideAfter = 56, kShowAfter = 32;
    static constexpr int64_t kSettle = 400;     // ms after a change

    explicit Toolbar(double height) : fHeight(height) { }
    void SetHeight(double height) { fHeight = height; }

    // Each answers whether Hidden() changed.
    bool Scrolled(const Position&, int64_t now);
    bool SetNeeded(bool);
    bool Show();
    bool Hidden() const { return fHidden; }

private:
    bool Set(bool hidden);

    double fHeight;
    bool fHidden = false, fNeeded = false, fKnown = false;
    Position fLast;
    double fTurn = 0;       // where the scrolling last turned
    int64_t fChanged = 0;
    bool fSettling = false;
};

} // namespace summit::scrollchrome
