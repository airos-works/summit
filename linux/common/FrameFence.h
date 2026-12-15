// The GTK and Qt shells both drive the default GLib main context.
#pragma once

#include <wpe/wpe-platform.h>

namespace summit::desktop::frames {

// A frame we will never sample. Acknowledge it and return the buffer,
// including any unfinished GPU work, to WPE.
void SkipFrame(WPEView*, WPEBuffer*);

// One wait per widget. Zero-initialize this with the widget and cancel it
// before detaching the widget. The buffer owns its fence throughout the wait.
struct FrameFence {
    using Show = void (*)(void*, WPEBuffer*);

    // True for immediate presentation. Otherwise this frame is either
    // dropped or handed to show once the fence signals.
    bool ready(WPEView*, WPEBuffer*, void* widget, Show);
    void cancel();

private:
    guint fSource;
};

} // namespace summit::desktop::frames
