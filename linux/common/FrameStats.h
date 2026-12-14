// Summit for Linux: the frames the engine delivers to each page view, for the
// MCP tools frame_stats and page_frame (air/OS's FrameHistory and
// BWebKitView::CopyPresentedFrame). The shells report each frame as it
// arrives and once it is on screen, and hand over their last frame on request.
#pragma once

#include "core/Mcp.h"
#include <cstdint>
#include <functional>
#include <vector>

typedef struct _WPEView WPEView;

namespace summit::desktop::frames {

// Main loop only.
// A frame reached the view.
void Delivered(WPEView*);
// The view's last frame reached the screen (or was replaced before it did):
// the time since Delivered is its wait in the window's queue.
void Shown(WPEView*);
// The view is going.
void Forget(WPEView*);

// What the last `seconds` held (air/OS's FrameReport): total, fps, gaps
// (median, 95th percentile, longest, counts over 33/50/100 ms, the five
// longest), the longest queue wait. Linux has no direct present: direct 0.
summit::mcp::Json Report(WPEView*, double seconds);

// The last frame as the browser got it: device pixels, BGRA premultiplied
// (B, G, R, A bytes), rows of stride bytes.
struct Picture {
    int width = 0, height = 0, stride = 0;
    std::vector<uint8_t> pixels;
};
// Each shell sets how it reads its view's last frame (main loop).
void SetGrabber(std::function<bool(WPEView*, Picture&)>);
bool Grab(WPEView*, Picture&);

} // namespace summit::desktop::frames
