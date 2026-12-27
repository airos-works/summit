#pragma once

#include "TouchPan.h"
#include "Downloads.h"

namespace summit::win {

// The downloads panel under the toolbar's button (Ctrl+J): each download with
// its meter and what can be done with it, as on Summit's other platforms.
// What it lists belongs to the application (Downloads.h).
class DownloadPanel {
public:
    // anchor: the button it opens under, in the screen. quiet: it shows by
    // itself for a moment and leaves the keyboard with the page.
    DownloadPanel(Window&, RECT anchor, bool quiet);
    ~DownloadPanel();
    // Keys for the panel's controls. True when the message was one.
    static bool key(MSG&);
    HWND hwnd() const { return fHwnd; }
    bool quiet() const { return fQuiet; }
    void refresh();

private:
    // Main: the row, which opens the file. Act: cancel, show in its folder
    // or try again. Forget: off the list.
    enum Part { Main, Act, Forget, Parts };
    struct Row {
        uint64_t id = 0;
        HWND parts[Parts] {};
    };
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    DownloadList& list() const;
    void build();
    void layout();
    void update();
    void scrollTo(int first);
    void paint();
    void paintButton(const DRAWITEMSTRUCT&);
    void paintRow(const Painter&, const RECT&, const DownloadList::Item&);
    void act(size_t row, Part);
    void menu(size_t row, POINT screen);
    void drag(size_t row);
    void close();
    int px(int value) const;

    Window& fWindow;
    HWND fHwnd = nullptr, fTip = nullptr, fScroll = nullptr, fClear = nullptr, fFolder = nullptr;
    RECT fAnchor {};
    TouchPan pan;
    int fDpi = 96, fFirst = 0;
    bool fQuiet = false, fAsking = false;
    std::vector<Row> fRows;
    std::map<std::wstring, HICON> fIcons;
};
}
