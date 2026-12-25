#pragma once
// Small commands about the page (#740). docs/linux.md.
#include <wpe/wpe-platform.h>
#include <wpe/webkit.h>

#include <functional>
#include <optional>
#include <string>

namespace summit::desktop {

// A turn of the wheel with Ctrl held zooms the page, unless the page itself
// uses it (a map, a drawing). True when the event is dealt with, or will be
// once the page answered; false: it goes to the page as any other.
bool WheelZoom(WebKitWebView*, WPEView*, WPEEvent*);

// Lets the page's own listeners see such a turn at a point of the view, in
// pixels. "page": one of them used it, "zoom": none did, "frame": it is over a
// frame of another site, which cannot be asked; nothing: no answer. The page
// stays alive until then.
void AskWheel(WebKitWebView*, double x, double y, double deltaX, double deltaY, std::function<void(std::optional<std::string>)> done);

} // namespace summit::desktop
