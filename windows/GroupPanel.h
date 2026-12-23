#pragma once

#include "Browser.h"

namespace summit::win {

// The tabs of a closed group or of a folder of pinned tabs (#736), with a
// filter: docs/tabs-and-links.md. It comes when the pointer rests on the
// header or tile and takes the keyboard when it is clicked, or at once when
// a folder is clicked or chosen with the keyboard.
class GroupPanel {
public:
    static constexpr UINT kHover = 450, kLeave = 250;
    GroupPanel(Window&, int64_t item, bool focus);
    ~GroupPanel();
    static bool key(MSG&);
    HWND hwnd() const { return fHwnd; }
    int64_t item() const { return fItem; }
    bool focused() const { return fFocus; }
    // The window's tabs changed: shows them, or goes when there are none.
    void refresh();
    void changed(int64_t tab);

private:
    static constexpr int kWidth = 290, kRow = 30, kMostRows = 12;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK childProcedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT handle(UINT, WPARAM, LPARAM);
    bool pressed(unsigned key);
    void fill(int64_t chosen);
    void layout();
    void paint();
    void paintRow(const DRAWITEMSTRUCT&);
    void choose(int row, bool say);
    void open(int row);
    void menu(int row, POINT screen);
    void take(); // the keyboard
    std::vector<int64_t> ids() const;
    int px(int value) const { return fWindow.px(value); }

    Window& fWindow;
    HWND fHwnd = nullptr, fEdit = nullptr, fList = nullptr;
    int64_t fItem;
    bool fFocus = false;
    std::vector<int64_t> fRows;
};

}
