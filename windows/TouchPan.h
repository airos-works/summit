#pragma once

#include <windows.h>
#include <optional>

namespace summit::win {

// Windows recognizes a pan and supplies its inertia. Leave taps, long
// presses and other gestures to the control's usual window procedure.
class TouchPan {
public:
    static void enable(HWND hwnd)
    {
        const DWORD direction = GC_PAN_WITH_SINGLE_FINGER_VERTICALLY;
        GESTURECONFIG config { GID_PAN, GC_PAN | direction | GC_PAN_WITH_INERTIA, 0 };
        SetGestureConfig(hwnd, 0, 1, &config, sizeof(config));
    }

    // WM_GESTURE. Consume only pans we handle. A list with whole rows
    // keeps the fraction of a row until the next move.
    std::optional<int> move(LPARAM l, int unit = 1)
    {
        GESTUREINFO info { sizeof(info) };
        auto handle = reinterpret_cast<HGESTUREINFO>(l);
        if (!GetGestureInfo(handle, &info) || info.dwID != GID_PAN)
            return {};
        CloseGestureInfoHandle(handle);
        const int position = info.ptsLocation.y;
        if (info.dwFlags & GF_BEGIN) last = position;
        const int delta = (last - position) / unit;
        last -= delta * unit;
        return delta;
    }

private:
    int last = 0;
};

}
