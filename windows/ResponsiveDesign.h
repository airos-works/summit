#pragma once

#include "Browser.h"

namespace summit::win {

// Responsive Design Mode (#948, docs/developer-tools.md): the bar above a
// page that is laid out at a device's size. The devices and the agents are
// linux/common/Responsive.h's. A window has one while its selected tab is in
// the mode.
class ResponsiveBar {
public:
    explicit ResponsiveBar(Window&);
    ~ResponsiveBar();
    static bool owns(HWND);
    static bool key(MSG&);
    HWND hwnd() const { return fHwnd; }
    int height() const { return 40; } // at 96 dpi
    void place(const RECT&);
    void restyle();
    // The selected tab's state into the controls.
    void refresh();

private:
    enum Part { DeviceLabel = 10, Device, Width, Times, Height, Rotate, AgentLabel, Agent, Exit, Unseen };
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    HWND item(int part) const { return GetDlgItem(fHwnd, part); }
    int px(int value) const { return fWindow.px(value); }
    void layout();
    void paint();
    void paintButton(const DRAWITEMSTRUCT&);
    void press(int part);
    void sized();

    Window& fWindow;
    HWND fHwnd = nullptr;
    RECT fFields[2] {}, fRoom {};
    std::wstring fText;
    bool fFilling = false;
    std::shared_ptr<int> fAlive = std::make_shared<int>(0);
};
}
