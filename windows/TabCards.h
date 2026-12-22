#pragma once

#include "Browser.h"

namespace summit::win {

// Small pictures of pages for the two kinds of cards. They are taken when a
// card needs one, kept in memory only (at most 8 MB), and never taken of
// private or Tor windows.
class PagePictures {
public:
    ~PagePictures() { forget(); }
    static constexpr int kWidth = 480, kHeight = 300;
    // Whether the tab can have one at all, so that its place is kept.
    static bool possible(const Tab&);
    // The last one of the page the tab shows; null: none yet.
    HBITMAP find(const Tab&) const;
    // Takes a new one unless the last is recent. The cards hear of it.
    void ask(Tab&);
    void forget();
    static void taken(const uint8_t* pixels, int width, int height, int stride, void* context);

private:
    struct Picture {
        std::string url;
        HBITMAP image = nullptr;
        ULONGLONG taken = 0, asked = 0;
    };
    std::map<int64_t, Picture> fPictures;
};

// The card of the tab under the pointer (#713), docs/browser-ui.md.
class TabCard {
public:
    static constexpr UINT kHover = 450, kLeave = 250;
    // focus: opened from the menu, for the keyboard.
    TabCard(Window&, Tab&, bool focus);
    ~TabCard();
    static bool key(MSG&);
    HWND hwnd() const { return fHwnd; }
    int64_t tab() const { return fTab; }
    bool focused() const { return fFocus; }
    // Goes to another tab at once.
    void show(Tab&);
    // Something it says changed.
    void refresh();

private:
    enum Part { Pin = 1, Mute };
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    void layout();
    void paint();
    void paintButton(const DRAWITEMSTRUCT&);
    std::wstring state(const Tab&) const;
    int px(int value) const { return MulDiv(value, fWindow.dpi, 96); }

    Window& fWindow;
    HWND fHwnd = nullptr, fPin = nullptr, fMute = nullptr;
    int64_t fTab = 0;
    bool fFocus = false;
    RECT fPicture {}, fState {};
};

// The window's tabs while Ctrl+Tab is held (#714). It never has the focus.
class TabSwitcher {
public:
    static constexpr UINT kDelay = 180;
    explicit TabSwitcher(Window&);
    ~TabSwitcher();
    void refresh();
    // The cards beside each other, for the up and down keys.
    int columns() const { return fColumns; }

private:
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    void paint();
    int px(int value) const { return MulDiv(value, fWindow.dpi, 96); }
    RECT place(size_t slot) const;
    size_t first() const;

    Window& fWindow;
    HWND fHwnd = nullptr;
    int fColumns = 1, fRows = 1;
    int64_t fSaid = 0;
};
}
