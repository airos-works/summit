// What the page answers to a finger that comes down (#906). Read by the
// page's window (TouchInputWin.cpp), written by the page (TouchPageWin.cpp).
#pragma once

#include <cstdint>

namespace WebKit::SummitTouch {

enum Target : uint8_t {
    PanX = 1 << 0,          // touch-action allows it, and something here scrolls that way
    PanY = 1 << 1,
    Zoom = 1 << 2,          // touch-action allows two fingers to zoom
    MouseNow = 1 << 3,      // a scroll bar: the finger is the mouse from the start
    StoppedFling = 1 << 4,  // the finger stopped a page that was still gliding
    Prevented = 1 << 5,     // the page prevented pointerdown: no mouse events
    Draggable = 1 << 6,    // a long press and move can start a drag
    TouchPrevented = 1 << 7, // a non-passive touch listener took the gesture
};
constexpr uint8_t kAllTargets = PanX | PanY | Zoom | MouseNow | StoppedFling | Prevented | Draggable;

enum Phase : uint8_t { Began, Moved, Ended, Cancelled };
constexpr uint8_t kLastPhase = Cancelled;

} // namespace WebKit::SummitTouch
