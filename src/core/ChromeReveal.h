#pragma once
// Compact Mode and Focus Mode (#630, #686): when a window's chrome (its
// toolbar, bookmarks bar and tabs) hides and comes back. The rules without a
// toolkit: the interface feeds them the pointer and the time, and shows what
// they say. Used by the Linux front ends; air/OS's BrowserWindowCompact.cpp
// follows the same rules and times. docs/browser-ui.md.
#include <algorithm>
#include <cstdint>

namespace summit {
class ChromeReveal {
public:
    // The pointer rests this long in an edge zone this wide before the chrome
    // comes; the chrome goes this long after the pointer left it (a second
    // when the pointer left the window, so overshooting the edge does not
    // hide it). Milliseconds and pixels.
    static constexpr double kEdgeZone = 6;
    static constexpr int64_t kEdgeRest = 120, kLinger = 150, kOutsideLinger = 1000, kTick = 50;

    struct Modes {
        bool compact = false, focus = false;
        // The tabs are in a sidebar at the left, not in a row at the top.
        bool sidebar = false;
        // The address field and its buttons are in that sidebar too, with
        // nothing above the page (#1036): the bars show and hide with it.
        bool barsInSidebar = false;
        // The page is full screen (its own rules), or the window has no
        // chrome to hide.
        bool suspended = false;
        bool operator==(const Modes&) const = default;
    };
    // Each returns whether what shows changed. A changed mode hides what was
    // revealed.
    bool setModes(const Modes& modes)
    {
        if (modes == fModes) return false;
        const Shown before = shown();
        fModes = modes;
        fTop = fSide = false;
        fZone = Zone::None;
        fLeftAt = -1;
        return shown() != before;
    }
    const Modes& modes() const { return fModes; }
    bool hides() const { return (fModes.compact || fModes.focus) && !fModes.suspended; }

    // What shows now.
    struct Shown {
        bool top = true;     // the toolbar, the bookmarks bar and the tab row
        bool side = true;    // the tab sidebar
        bool status = true;  // the link under the pointer
        bool strip = false;  // Focus Mode's thin line: the toolbar is up there
        bool operator==(const Shown&) const = default;
    };
    Shown shown() const
    {
        if (!hides()) return {};
        // Focus Mode shows the toolbar alone.
        return {barsInSide() ? fSide : fTop, fSide && !fModes.focus, !fModes.focus, fModes.focus && !fTop};
    }
    bool tabsShown() const { return fModes.sidebar ? shown().side : shown().top; }

    // Shows a part at once (Ctrl+L, a menu asked for from the keyboard).
    bool reveal(bool top, bool side)
    {
        if (!hides()) return false;
        if (barsInSide()) {
            side |= top;
            top = false;
        }
        side = side && sideReveals();
        if ((!top || fTop) && (!side || fSide)) return false;
        fTop |= top;
        fSide |= side;
        fWasOver = false;
        fLeftAt = -1;
        return true;
    }

    // The pointer, in the window's coordinates (the window is width wide and
    // height high), and gone from the window.
    void pointerMoved(double x, double y, double width, double height, int64_t now)
    {
        fStepX = fInside ? x - fX : 0;
        fStepY = fInside ? y - fY : 0;
        fInside = true;
        fX = x, fY = y;
        const bool within = x >= 0 && y >= 0 && x < width && y < height;
        enter(!within ? Zone::None : topHidden() && y < kEdgeZone ? Zone::Top : sideReveals() && !fSide && x < kEdgeZone ? Zone::Side : Zone::None, now);
    }
    void pointerLeft(int64_t now)
    {
        if (!fInside) return;
        fInside = false;
        // A rest that began in a zone goes on past the window's edge (the
        // desktop's panel is above a maximised window), and a quick move
        // may have jumped over the zone.
        if (fZone != Zone::None) return;
        if (topHidden() && fStepY < 0 && fY + 2 * fStepY < kEdgeZone) enter(Zone::Top, now);
        else if (sideReveals() && !fSide && fStepX < 0 && fX + 2 * fStepX < kEdgeZone) enter(Zone::Side, now);
    }

    // Whether tick() has something to time: call it every kTick milliseconds
    // while so. top and side: how far down and right the revealed chrome
    // reaches. held: something of the chrome is in use (its text field has
    // the focus, a menu or dialog is open, a button pressed in it is down).
    bool ticking() const { return hides() && (fZone != Zone::None || fTop || fSide); }
    bool tick(int64_t now, double top, double side, bool held)
    {
        if (!hides()) return false;
        if (fZone != Zone::None && now - fZoneSince >= kEdgeRest) {
            const Zone zone = fZone;
            fZone = Zone::None;
            const bool changed = reveal(zone == Zone::Top, zone == Zone::Side);
            fWasOver = true;
            return changed;
        }
        if (!fTop && !fSide) return false;
        if (held || over(top, side)) {
            fWasOver |= !held;
            fLeftAt = -1;
            return false;
        }
        if (fLeftAt < 0) fLeftAt = now;
        // Still timing a rest at the other edge: both may show.
        if (fZone != Zone::None) return false;
        if (now - fLeftAt < (!fInside && fWasOver ? kOutsideLinger : kLinger)) return false;
        fLeftAt = -1;
        fTop = fSide = fWasOver = false;
        return true;
    }
    // The pointer is over revealed chrome.
    bool over(double top, double side) const
    {
        return fInside && ((fTop && fY <= std::max(top, kEdgeZone)) || (fSide && fX <= std::max(side, kEdgeZone) + 2));
    }

private:
    enum class Zone { None, Top, Side };
    bool sideReveals() const { return fModes.sidebar && !fModes.focus; }
    bool barsInSide() const { return fModes.barsInSidebar && sideReveals(); }
    bool topHidden() const { return barsInSide() ? !fSide : !fTop; }
    void enter(Zone zone, int64_t now)
    {
        if (zone == fZone) return;
        fZone = zone;
        fZoneSince = now;
    }
    Modes fModes;
    bool fTop = false, fSide = false, fInside = false, fWasOver = false;
    double fX = 0, fY = 0, fStepX = 0, fStepY = 0;
    Zone fZone = Zone::None;
    int64_t fZoneSince = 0, fLeftAt = -1;
};
}
