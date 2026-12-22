#pragma once
// Mouse gestures and the extra mouse buttons over a page (#717, core's
// MouseGestures.h), for both interfaces' page widgets: they ask here before
// a pointer event goes to the page. docs/linux.md.
#include "core/MouseGestures.h"

#include <string>
#include <utility>
#include <vector>

typedef struct _WebKitWebView WebKitWebView;

namespace summit::desktop {

class PageMouse {
public:
    // Buttons as GDK numbers them: 1 to 3, and from 8 on the extra ones
    // ("4" and up in the profile). Each answers whether the page gets
    // nothing of the event. Coordinates: the widget's.
    bool pressed(WebKitWebView*, unsigned button, double x, double y);
    bool moved(double x, double y);
    struct Release {
        bool taken = false;
        std::string command; // to run
        bool click = false;  // the page gets a right click at x, y after all
        double x = 0, y = 0;
    };
    Release released(unsigned button);
    // Escape, a wheel turn, the pointer's grab lost: true when a gesture
    // was being drawn, or could have been.
    bool cancel();

    // The trail, once it is a drawing, and what it would do ("↓→ Close Tab").
    bool drawing() const { return fRecognizer.Active() && fRecognizer.WasGesture(); }
    const std::vector<std::pair<double, double>>& points() const { return fRecognizer.Points(); }
    std::string label() const;

private:
    summit::mouse::Recognizer fRecognizer;
    bool fSwallow = false; // the right button's release after cancel()
};

} // namespace summit::desktop
