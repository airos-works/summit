// The GTK and Qt shells both drive the default GLib main context.
#pragma once

#include <wpe/wpe-platform.h>

namespace summit::desktop::frames {

// A frame we will never sample. Acknowledge it and return the buffer,
// including any unfinished GPU work, to WPE.
void SkipFrame(WPEView*, WPEBuffer*);

// Tells the engine that a frame was shown, or never will be: it draws the
// next. A page out of view is told so for its first frames at once and then
// once a second. Its compositor would otherwise go on at the screen's rate,
// with nothing to pace it, when the page's main thread hung before it heard
// that the page is hidden (#697). In view again, at once.
void Acknowledge(WPEView*, WPEBuffer*);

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
