#pragma once
// A space's theme (#1035) as the tab sidebar shows it, and the window that
// edits it. What of a theme shows, so that text stays readable, is
// core/SpaceTheme.h's. docs/spaces.md.
#include "core/SpaceTheme.h"
#include <Gradient.h>
#include <Rect.h>
#include <optional>
#include <string>
class BView;
class BWindow;
namespace summit {
// The titles in a sidebar of these colours, faded as far as each can be read.
struct SidebarColors {
    rgb_color background, text, selectedText, accent;
    // The selected tab's own background, an extension's; else on the accent.
    rgb_color selectedRow { 0, 0, 0, 0 };
    bool operator==(const SidebarColors&) const = default;
};
struct SidebarPaint {
    SpaceTheme theme;
    ThemePaint paint;
    // Over a theme the text is white in dark colours and black in light ones,
    // whatever grey the system's is: a stronger theme can be read with it.
    rgb_color text { 0, 0, 0, 255 };
    // The titles' opacity: of an open tab, one that is not loaded, the
    // selected one while it is not loaded, a bookmark, a space's mark.
    double open = 1, sleeping = 1, selectedSleeping = 1, bookmark = 1, mark = 1;
    bool Shown() const { return !paint.stops.empty(); }
};
// How far these are faded without a theme, and how much of the accent colour
// is over the background of a selected and of a marked tab.
constexpr double kOpenTitle = 0.75, kSleepingFade = 0.6, kBookmarkTitle = 0.8, kSpaceMark = 0.7;
constexpr float kSelectedRow = 0.32f, kMarkedRow = 0.15f;
// Nothing is shown under a high contrast setting.
SidebarPaint PaintSidebar(const SpaceTheme&, const SidebarColors&);
void DrawSidebarPaint(BView*, BRect area, const SidebarPaint&);
// The colour of the gradient behind a point.
rgb_color SidebarPaintAt(BRect area, const SidebarPaint&, BPoint);

// Edits a space's theme. The answer goes to the owner: kSpaceAction with
// "space", "action" "theme", "colors", "angle", "strength" and "grain"; no
// "colors" when the theme is to go.
void ShowSpaceThemeWindow(BWindow* owner, const std::string& space, const std::string& name, const std::string& color,
    const std::optional<SpaceTheme>&);
}
