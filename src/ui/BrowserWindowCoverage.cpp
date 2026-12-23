// Which windows cover this one on a composited desktop (#619). Elsewhere
// app_server tells a direct window (BrowserWindow::DirectConnected) when
// others cover it entirely, and its pages stop drawing. A composited window
// has no direct connection, and app_server lets it draw all of its buffer
// whatever lies over it, so Summit looks at the windows itself: once a second
// while the window is not the active one and its pages draw, less often while
// they do not, and twice a second while it is covered.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "CompositedDesktop.h"
#include "FeatureMessages.h"
#include "FrameHistory.h"
#include "core/WindowCoverage.h"
#include <MessageRunner.h>
#include <Screen.h>
#include <interface/WindowInfo.h>
#include <app/AppMisc.h>
#include <stdlib.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace summit {
#if SUMMIT_AIROS
namespace {
constexpr bigtime_t kLookInterval = 1000000, kLookIntervalQuiet = 4000000, kLookIntervalCovered = 500000;
// B_TRANSPARENT_WINDOW: what lies below shows through it.
constexpr uint32 kTransparentWindow = 0x80000000;

struct Freed {
    void operator()(void* memory) const { free(memory); }
};

// Whether windows in front of the one with the client token leave none of it
// visible in the current workspace.
bool CoveredByOtherWindows(int32 clientToken, BRect frame, BRect screenFrame)
{
    int32* list = nullptr;
    int32 count = 0;
    if (BPrivate::get_window_order(-1, &list, &count) != B_OK || !list) return false;
    const std::unique_ptr<int32, Freed> tokens(list);
    std::vector<ScreenRect> front;
    // From the front to the back.
    for (int32 i = 0; i < count; ++i) {
        const std::unique_ptr<client_window_info, Freed> info(get_window_info(list[i]));
        if (!info) continue;
        if (info->team == getpid() && info->client_token == clientToken) {
            auto rounded = [](BRect rect) {
                return ScreenRect {int32(std::floor(rect.left)), int32(std::floor(rect.top)), int32(std::floor(rect.right)), int32(std::floor(rect.bottom))};
            };
            return EntirelyCovered(rounded(frame), rounded(screenFrame), front);
        }
        if (info->show_hide_level > 0 || info->is_mini || (info->flags & kTransparentWindow)) continue;
        front.push_back({info->window_left, info->window_top, info->window_right, info->window_bottom});
    }
    // Not in this workspace: minimized and hidden windows are handled as such.
    return false;
}
}
#endif

void BrowserWindow::LookForCover()
{
#if SUMMIT_AIROS
    if (!CompositedDesktop()) return;
    fLookRunner.reset();
    bool covered = false;
    bigtime_t next = 0;
    if (!IsActive()) {
        uint64_t frames = 0;
        for (const auto& tab : fTabs)
            if (tab.view && tab.frames) frames += tab.frames->Total();
        const bool drew = frames != fFramesAtLook;
        fFramesAtLook = frames;
        if ((drew || fCoveredByOthers.load()) && !IsHidden() && !IsMinimized())
            covered = CoveredByOtherWindows(_get_object_token_(this), Frame(), BScreen(this).Frame());
        next = covered ? kLookIntervalCovered : drew ? kLookInterval : kLookIntervalQuiet;
    }
    if (fCoveredByOthers.exchange(covered) != covered) {
        fCoveredSince = system_time();
        UpdateCoverage();
    }
    // An active window is seen: the next look is when another one is.
    if (next) {
        BMessage look(kLookForCover);
        fLookRunner = std::make_unique<BMessageRunner>(BMessenger(this), &look, next, 1);
    }
#endif
}
}
#endif
