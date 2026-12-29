#pragma once

#include "Browser.h"

namespace summit::win {
// Another view takes the place of a tab's page, and Windows leaves the
// keyboard with nobody when the view that has it is destroyed. While this
// lives the page may be replaced; its end gives the keys to what is there.
class PageFocus {
public:
    explicit PageFocus(const Tab& tab)
        : window(tab.window.hwnd)
        , had(tab.child && (GetFocus() == tab.child || IsChild(tab.child, GetFocus())))
    {
    }
    // The window passes the focus on: to the page, or to the address field.
    ~PageFocus()
    {
        if (had && !GetFocus() && IsWindow(window)) SetFocus(window);
    }
    PageFocus(const PageFocus&) = delete;
    PageFocus& operator=(const PageFocus&) = delete;

private:
    const HWND window;
    const bool had;
};
}
