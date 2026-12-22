#pragma once
// Small commands about the page (#740). docs/linux.md.
#include <wpe/wpe-platform.h>
#include <wpe/webkit.h>

namespace summit::desktop {

// A turn of the wheel with Ctrl held zooms the page, unless the page itself
// uses it (a map, a drawing). True when the event is dealt with, or will be
// once the page answered; false: it goes to the page as any other.
bool WheelZoom(WebKitWebView*, WPEView*, WPEEvent*);

} // namespace summit::desktop
