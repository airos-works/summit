#pragma once

#include "Browser.h"
#include "core/FindReplace.h"

namespace summit::win {

// Find and replace in the page's text field that has the focus (#710): the
// bar below the toolbar, with the steps core's FindReplace.h describes. One
// for a window, there while it is open.
class ReplaceBar {
public:
    explicit ReplaceBar(Window&);
    ~ReplaceBar();
    // Whether it is one of a bar's controls: key() has its messages first.
    static bool owns(HWND);
    static bool key(MSG&);
    HWND hwnd() const { return fHwnd; }
    // At 96 dpi, for a bar of that many pixels.
    int height(int width) const;
    void place(const RECT&);
    // The colours, the font or the scale changed.
    void restyle();
    // For the field with the focus now; again when the page changed.
    void start();

private:
    enum Part { Find = 1, Previous, Next, Close, With, One, All, Undo, Case, Words };
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    HWND item(Part part) const { return GetDlgItem(fHwnd, part); }
    int px(int value) const { return fWindow.px(value); }
    bool narrow(int width) const { return width < px(700); }
    void layout();
    void paint();
    void paintButton(const DRAWITEMSTRUCT&);
    void press(int part);
    void options();
    void run(findreplace::Action);
    void answered(findreplace::Action, const std::optional<findreplace::Result>&);
    void show(std::wstring text);
    void askWithoutUndo(int seconds);

    Window& fWindow;
    HWND fHwnd = nullptr, fTip = nullptr;
    RECT fFields[2] {}, fStatusArea {};
    std::wstring fStatus;
    findreplace::Options fOptions;
    findreplace::Result fLast;
    int64_t fTab = 0;
    int fReplaced = 0;
    bool fCanUndo = false, fWorking = false;
    // Answers to an earlier step are not for this one.
    std::shared_ptr<uint64_t> fSerial = std::make_shared<uint64_t>(0);
    findreplace::Action fRepeat {};
};

}
