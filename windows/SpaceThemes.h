#pragma once
// A space's theme (#1035) as the tab sidebar shows it, and the dialog that
// edits it. What of a theme shows, so that text stays readable, is
// core/SpaceTheme.h's. docs/spaces.md.
#include "Paint.h"
#include "core/SpaceTheme.h"
#include <memory>
#include <optional>

namespace summit::win {
// A theme in the colors of a window; without `stops` none is shown.
struct SideTheme {
    SideTheme(const SpaceTheme&, const Colors&);
    ~SideTheme();
    SideTheme(const SideTheme&) = delete;
    SideTheme& operator=(const SideTheme&) = delete;
    bool shown() const { return !paint.stops.empty(); }
    // The part of `side` in `area`, at its place in the dc or `shift` from it.
    void draw(HDC, const RECT& side, RECT area, POINT shift = {});
    COLORREF at(const RECT& side, POINT) const;
    // How much of the ink a tab's title keeps, and one that isn't loaded.
    int title() const, sleeping() const;

    const SpaceTheme theme;
    const COLORREF strip, ink;
    const ThemePaint paint;

private:
    HBITMAP picture = nullptr;
    SIZE size {};
};
// The answer has no colors when the theme is to go.
std::optional<SpaceTheme> askSpaceTheme(HWND owner, const std::wstring& name, const std::string& color, const std::optional<SpaceTheme>&, COLORREF accent);
}
