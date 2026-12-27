#include "PanelDialog.h"
#include "Browser.h"
#include "DialogLook.h"
#include "Menu.h"
#include <commctrl.h>
#include <shellapi.h>

namespace summit::win {

PanelDialog::~PanelDialog()
{
    for (auto face : { font, bold, small }) if (face) DeleteObject(face);
}

INT_PTR PanelDialog::run(HWND owner, const std::wstring& text, int w, int h, bool canSize)
{
    title = text;
    width = w;
    height = h;
    sizable = canSize;
    struct { DLGTEMPLATE dialog; WORD menu, type, title; } layout {};
    layout.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | (sizable ? WS_THICKFRAME : DS_MODALFRAME) | (modeless ? WS_MINIMIZEBOX : 0);
    layout.dialog.dwExtendedStyle = WS_EX_CONTROLPARENT | (modeless ? WS_EX_APPWINDOW : 0);
    const auto instance = GetModuleHandleW(nullptr);
    if (modeless) return reinterpret_cast<INT_PTR>(CreateDialogIndirectParamW(instance, &layout.dialog, nullptr, proc, reinterpret_cast<LPARAM>(this)));
    return DialogBoxIndirectParamW(instance, &layout.dialog, owner, proc, reinterpret_cast<LPARAM>(this));
}

bool PanelDialog::open(const std::wstring& text, int w, int h, bool canSize)
{
    modeless = true;
    if (!run(nullptr, text, w, h, canSize)) return false;
    ShowWindow(hwnd, SW_SHOW);
    return true;
}

void PanelDialog::finish(INT_PTR result)
{
    if (modeless) DestroyWindow(hwnd);
    else EndDialog(hwnd, result);
}

bool PanelDialog::key(MSG& message)
{
    const auto root = GetAncestor(message.hwnd, GA_ROOT);
    if (!root || DLGPROC(GetWindowLongPtrW(root, DWLP_DLGPROC)) != proc) return false;
    return IsDialogMessageW(root, &message);
}

HWND PanelDialog::add(const wchar_t* type, const std::wstring& text, DWORD style, int id, DWORD ex)
{
    auto control = CreateWindowExW(ex, type, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd,
        reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    return control;
}

void PanelDialog::place(HWND control, int x, int y, int w, int h)
{
    SetWindowPos(control, nullptr, x, y, std::max(0, w), std::max(0, h), SWP_NOZORDER | SWP_NOACTIVATE);
}

int PanelDialog::textHeight(HFONT face, const std::wstring& text, int width) const
{
    if (text.empty()) return 0;
    auto dc = GetDC(hwnd);
    auto old = SelectObject(dc, face);
    RECT r { 0, 0, std::max(1, width), 0 };
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    return r.bottom;
}

int PanelDialog::buttonWidth(int id) const
{
    auto dc = GetDC(hwnd);
    auto old = SelectObject(dc, font);
    const int text = Painter { dc }.width(font, windowText(item(id)));
    SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    return std::max(px(92), text + px(28));
}

void PanelDialog::style()
{
    dark = darkMode();
    color = dark ? decltype(color) { RGB(32, 36, 42), RGB(24, 27, 32), RGB(233, 240, 242), RGB(164, 178, 186), RGB(46, 84, 82), RGB(255, 255, 255) }
                 : decltype(color) { GetSysColor(COLOR_3DFACE), GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_GRAYTEXT),
                       GetSysColor(COLOR_HIGHLIGHT), GetSysColor(COLOR_HIGHLIGHTTEXT) };
    // Grey text is too light to read on white; high contrast has its own.
    HIGHCONTRASTW contrast { sizeof(contrast) };
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
    if (contrast.dwFlags & HCF_HIGHCONTRASTON) color.soft = color.ink;
    else if (!dark) color.soft = RGB(84, 101, 108);
    const HFONT old[] { font, bold, small };
    auto face = [&](int size, int weight) {
        return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    };
    font = face(13, FW_NORMAL);
    bold = face(13, FW_SEMIBOLD);
    small = face(12, FW_NORMAL);
    for (auto child = GetWindow(hwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        const auto used = reinterpret_cast<HFONT>(SendMessageW(child, WM_GETFONT, 0, 0));
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(used && used == old[1] ? bold : used && used == old[2] ? small : font), FALSE);
    }
    for (auto face : old) if (face) DeleteObject(face);
}

void PanelDialog::relayout()
{
    RECT client;
    GetClientRect(hwnd, &client);
    layout(client.right, client.bottom);
    InvalidateRect(hwnd, nullptr, TRUE);
}

INT_PTR CALLBACK PanelDialog::proc(HWND dialog, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_INITDIALOG) {
        auto& self = *reinterpret_cast<PanelDialog*>(l);
        SetWindowLongPtrW(dialog, DWLP_USER, l);
        self.hwnd = dialog;
        // This class scales its controls itself.
        SetDialogDpiChangeBehavior(dialog, DDC_DISABLE_ALL, DDC_DISABLE_ALL);
        const auto owner = GetParent(dialog);
        self.dpi = GetDpiForWindow(owner ? owner : dialog);
        SetWindowTextW(dialog, self.title.c_str());
        SendMessageW(dialog, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1))));
        self.style();
        auto first = self.create();
        themeDialog(dialog, self.dark);
        const auto look = DWORD(GetWindowLongW(dialog, GWL_STYLE)), ex = DWORD(GetWindowLongW(dialog, GWL_EXSTYLE));
        RECT frame { 0, 0, self.px(self.width), self.px(self.height) };
        AdjustWindowRectExForDpi(&frame, look, FALSE, ex, self.dpi);
        RECT over;
        GetWindowRect(owner ? owner : GetDesktopWindow(), &over);
        MONITORINFO monitor { sizeof(monitor) };
        GetMonitorInfoW(MonitorFromRect(&over, MONITOR_DEFAULTTONEAREST), &monitor);
        const auto& work = monitor.rcWork;
        const LONG wide = std::min(frame.right - frame.left, work.right - work.left), tall = std::min(frame.bottom - frame.top, work.bottom - work.top);
        self.least = { std::min<LONG>(wide, self.px(360)), std::min<LONG>(tall, self.px(300)) };
        const auto at = dialogPlace(owner, { wide, tall });
        SetWindowPos(dialog, nullptr, at.x, at.y, wide, tall, SWP_NOZORDER | SWP_NOACTIVATE);
        self.relayout();
        // Not SetFocus(): this makes a focused button the one that Return presses.
        SendMessageW(dialog, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(first ? first : GetNextDlgTabItem(dialog, nullptr, FALSE)), TRUE);
        return FALSE;
    }
    auto* self = reinterpret_cast<PanelDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!self) return FALSE;
    switch (message) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(dialog, DWLP_USER, 0);
        self->ended();
        return TRUE;
    case WM_CTLCOLORDLG: case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN: case WM_CTLCOLORLISTBOX:
        return dialogColor(message, w, l, self->dark);
    case WM_SIZE:
        self->relayout();
        return TRUE;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = { self->least.cx, self->least.cy };
        return TRUE;
    case WM_DPICHANGED: {
        self->least = { MulDiv(self->least.cx, LOWORD(w), self->dpi), MulDiv(self->least.cy, LOWORD(w), self->dpi) };
        self->dpi = LOWORD(w);
        self->style();
        self->restyled();
        const auto& to = *reinterpret_cast<RECT*>(l);
        SetWindowPos(dialog, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top, SWP_NOZORDER | SWP_NOACTIVATE);
        self->relayout();
        return TRUE;
    }
    case WM_SETTINGCHANGE: case WM_THEMECHANGED: case WM_SYSCOLORCHANGE:
        if (self->dark == darkMode() && message != WM_SYSCOLORCHANGE) return FALSE;
        self->style();
        themeDialog(dialog, self->dark);
        self->restyled();
        return TRUE;
    case WM_TIMER:
        self->timer(w);
        return TRUE;
    case WM_DRAWITEM:
        self->draw(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        return TRUE;
    case WM_DROPFILES: {
        const auto drop = reinterpret_cast<HDROP>(w);
        std::wstring path(DragQueryFileW(drop, 0, nullptr, 0), L'\0');
        DragQueryFileW(drop, 0, path.data(), UINT(path.size() + 1));
        DragFinish(drop);
        self->dropped(path);
        return TRUE;
    }
    case WM_HSCROLL:
        self->scrolled();
        return TRUE;
    case WM_NOTIFY: {
        if (self->notify(*reinterpret_cast<const NMHDR*>(l))) return TRUE;
        // The dark theme leaves the text of check boxes and radio buttons black: drawn here.
        const auto* draw = reinterpret_cast<NMCUSTOMDRAW*>(l);
        wchar_t type[16] {};
        if (!self->dark || draw->hdr.code != NM_CUSTOMDRAW || !GetClassNameW(draw->hdr.hwndFrom, type, 16) || _wcsicmp(type, L"Button")
            || ((GetWindowLongW(draw->hdr.hwndFrom, GWL_STYLE) & BS_TYPEMASK) != BS_AUTOCHECKBOX && (GetWindowLongW(draw->hdr.hwndFrom, GWL_STYLE) & BS_TYPEMASK) != BS_AUTORADIOBUTTON)) return FALSE;
        SetWindowLongPtrW(dialog, DWLP_MSGRESULT, CDRF_DODEFAULT);
        if (draw->dwDrawStage == CDDS_PREPAINT) {
            RECT r = draw->rc;
            r.left += self->px(18);
            SetTextColor(draw->hdc, IsWindowEnabled(draw->hdr.hwndFrom) ? self->color.ink : self->color.soft);
            SetBkMode(draw->hdc, TRANSPARENT);
            const bool cues = !(SendMessageW(dialog, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL);
            DrawTextW(draw->hdc, windowText(draw->hdr.hwndFrom).c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_LEFT | (cues ? 0 : DT_HIDEPREFIX));
            if (draw->uItemState & CDIS_FOCUS) DrawFocusRect(draw->hdc, &r);
            SetWindowLongPtrW(dialog, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
        }
        return TRUE;
    }
    case WM_COMMAND:
        // Enter in a dialog without an OK button presses the one with the focus.
        // An OK button that is there was pressed itself, also by its letter.
        if (LOWORD(w) == IDOK && !HIWORD(w) && !GetDlgItem(dialog, IDOK)) {
            const auto focus = GetFocus();
            if (GetParent(focus) == dialog && GetDlgCtrlID(focus) != IDOK && (SendMessageW(focus, WM_GETDLGCODE, 0, 0) & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON))) {
                SendMessageW(focus, BM_CLICK, 0, 0);
                return TRUE;
            }
        }
        if (LOWORD(w) == IDCANCEL) {
            if (self->closing()) self->finish(IDCANCEL);
        } else self->command(LOWORD(w), HIWORD(w));
        return TRUE;
    }
    return FALSE;
}

} // namespace summit::win
