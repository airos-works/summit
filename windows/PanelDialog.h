#pragma once

#include <windows.h>
#include <string>

namespace summit::win {

// A dialog that makes and places its controls itself: right at every scale,
// in light and dark. A control's label comes right before it, which is what
// screen readers call it.
class PanelDialog {
public:
    virtual ~PanelDialog();
    PanelDialog(const PanelDialog&) = delete;
    PanelDialog& operator=(const PanelDialog&) = delete;
    // width, height: of the inside, at 100 %. The result of finish().
    INT_PTR run(HWND owner, const std::wstring& title, int width, int height, bool sizable = false);
    // A window beside the others. finish() closes it; ended() comes last.
    bool open(const std::wstring& title, int width, int height, bool sizable = false);
    // The keys of such a window, from the message loop.
    static bool key(MSG&);

protected:
    PanelDialog() = default;
    // Makes the controls; the first with WS_TABSTOP gets the focus unless
    // this returns another.
    virtual HWND create() = 0;
    virtual void layout(int width, int height) = 0;
    virtual void command(int id, int code) = 0;
    virtual void timer(UINT_PTR) { }
    // What a control says (WM_NOTIFY); true when that is all.
    virtual bool notify(const NMHDR&) { return false; }
    // After a slider moved.
    virtual void scrolled() { }
    // After the scale or the colours changed.
    virtual void restyled() { }
    virtual void draw(const DRAWITEMSTRUCT&) { }
    // Whether the dialog may close (Escape, Cancel, the close box).
    virtual bool closing() { return true; }
    virtual void ended() { }
    // A file dropped on it, after DragAcceptFiles().
    virtual void dropped(const std::wstring&) { }

    HWND add(const wchar_t* type, const std::wstring& text, DWORD style, int id, DWORD ex = 0);
    HWND item(int id) const { return GetDlgItem(hwnd, id); }
    void place(int id, int x, int y, int w, int h) const { place(item(id), x, y, w, h); }
    static void place(HWND, int x, int y, int w, int h);
    int px(int n) const { return MulDiv(n, dpi, 96); }
    int textHeight(HFONT, const std::wstring&, int width) const;
    int buttonWidth(int id) const;
    void finish(INT_PTR result);
    void relayout();

    HWND hwnd = nullptr;
    UINT dpi = 96;
    bool dark = false;
    HFONT font = nullptr, bold = nullptr, small = nullptr;
    struct { COLORREF back, field, ink, soft, chosen, chosenInk; } color {};

private:
    static INT_PTR CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    void style();
    int width = 0, height = 0;
    SIZE least {};
    bool sizable = false, modeless = false;
    std::wstring title;
};

} // namespace summit::win
