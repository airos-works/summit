#pragma once
// Pinch to zoom a page, with two fingers on a touch screen or a touchpad
// (#921): core's PagePinch between a page's view and the engine. docs/linux.md.
#include <wpe/wpe-platform.h>
#include <wpe/webkit.h>

namespace summit::desktop {

// Finds the pinch in the view's touches from here on: those that the page
// does not take for itself. Once for a view; nothing with an engine that
// cannot pinch.
void WatchPinch(WebKitWebView*, WPEView*);

// A pinch on a touchpad, as the toolkit reports it: the scale is the one since
// Begin, the point is where the pointer is, in the view's logical pixels.
enum class PadPhase { Begin, Move, End };
void PadPinched(WebKitWebView*, PadPhase, double scale, double x, double y);

// The pinch cannot go on: the window loses the focus, the tab is left.
void StopPinch(WebKitWebView*);

// Back to normal size, about the view's middle (Ctrl+0).
void UnpinchPage(WebKitWebView*);

} // namespace summit::desktop
