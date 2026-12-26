#include "Menu.h"
#include "DialogLook.h"
#include "MenuLook.h"
#include "Browser.h"
#include <algorithm>
#include <cmath>
#include <commctrl.h>
#include <dwmapi.h>
#include <map>
#include <tuple>
#include <uxtheme.h>

namespace summit::win {

void PopupMenu::add(const std::wstring& label, std::function<void()> action, bool enabled, bool checked, bool radio)
{
    fActions->list.push_back(std::move(action));
    const auto id = fActions->last();
    AppendMenuW(fMenu, MF_STRING | (enabled ? 0 : MF_GRAYED) | (checked ? MF_CHECKED : 0), id, label.c_str());
    if (checked && radio) CheckMenuRadioItem(fMenu, id, id, id, MF_BYCOMMAND);
}

void PopupMenu::icon(HBITMAP bitmap)
{
    MENUITEMINFOW item { sizeof(item) };
    item.fMask = MIIM_BITMAP;
    item.hbmpItem = bitmap;
    if (bitmap) SetMenuItemInfoW(fMenu, fActions->last(), FALSE, &item);
}

PopupMenu PopupMenu::sub(const std::wstring& label, bool enabled)
{
    auto menu = CreatePopupMenu();
    AppendMenuW(fMenu, MF_POPUP | (enabled ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(menu), label.c_str());
    return { menu, fActions };
}

void PopupMenu::separator()
{
    const auto count = GetMenuItemCount(fMenu);
    if (count > 0 && !(GetMenuState(fMenu, count - 1, MF_BYPOSITION) & MF_SEPARATOR)) AppendMenuW(fMenu, MF_SEPARATOR, 0, nullptr);
}

std::wstring PopupMenu::plain(std::wstring text, size_t limit)
{
    for (auto& c : text) if (c < 32) c = L' ';
    if (text.size() > limit) {
        text.resize(limit - 1);
        if (IS_HIGH_SURROGATE(text.back())) text.pop_back();
        text += L"…";
    }
    for (size_t at = 0; (at = text.find(L'&', at)) != text.npos; at += 2) text.insert(at, 1, L'&');
    return text;
}

bool PopupMenu::show(HWND owner, POINT point, UINT flags)
{
    tidyMenu(fMenu);
    const auto choice = TrackPopupMenuEx(fMenu, flags | TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, owner, nullptr);
    return choice > 0 && run(UINT(choice));
}

bool PopupMenu::run(UINT choice)
{
    if (choice <= fActions->first || choice > fActions->last()) return false;
    // The action may end the object that owns this menu.
    auto action = std::move(fActions->list[choice - fActions->first - 1]);
    if (action) action();
    return true;
}

HBITMAP colorDot(COLORREF ink, bool ring, int side, bool ticked, bool edged)
{
    static std::map<std::tuple<COLORREF, bool, int, bool, bool>, HBITMAP> made;
    if (side <= 0) return nullptr;
    auto& bitmap = made[{ ink, ring, side, ticked, edged }];
    if (bitmap) return bitmap;
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), side, -side, 1, 32, BI_RGB };
    void* bits = nullptr;
    if (!(bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0))) return nullptr;
    auto* out = static_cast<uint8_t*>(bits);
    const double middle = side / 2.0, outer = middle - .5, inner = ring ? outer - std::max(1.5, side / 5.0) : -1;
    const int tickInk = GetRValue(ink) * 299 + GetGValue(ink) * 587 + GetBValue(ink) * 114 > 150000 ? 0 : 255;
    // How far a point is from a line; its ends are parts of the side.
    const auto away = [side](double x, double y, double ax, double ay, double bx, double by) {
        const double dx = (bx - ax) * side, dy = (by - ay) * side, along = std::clamp(((x - ax * side) * dx + (y - ay * side) * dy) / (dx * dx + dy * dy), 0., 1.);
        return std::hypot(x - ax * side - along * dx, y - ay * side - along * dy);
    };
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x, out += 4) {
            const double from = std::hypot(x + .5 - middle, y + .5 - middle);
            const double cover = std::clamp(outer + .5 - from, 0., 1.) * (inner > 0 ? std::clamp(from - inner + .5, 0., 1.) : 1);
            // A tick, dark on a light color.
            const double tick = ticked ? std::clamp(side * .07 + .5 - std::min(away(x + .5, y + .5, .27, .52, .43, .68), away(x + .5, y + .5, .43, .68, .73, .34)), 0., 1.) : 0;
            // A grey that shows on white and on black.
            const double edge = edged ? std::clamp(from - outer + side / 16.0 + .5, 0., 1.) : 0;
            const auto part = [&](int value) { return uint8_t((value + (tickInk - value) * tick + (134 - value) * edge) * cover); };
            out[0] = part(GetBValue(ink));
            out[1] = part(GetGValue(ink));
            out[2] = part(GetRValue(ink));
            out[3] = uint8_t(255 * cover);
        }
    return bitmap;
}

// ---- Dark mode ----

bool darkMode()
{
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    HIGHCONTRASTW contrast { sizeof(contrast) };
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON)) return false;
    return !light;
}

// Windows has no documented way to follow the app colour setting in pop-up
// menus and common controls; File Explorer uses these uxtheme functions,
// which are exported by number since Windows 10 1903.
void allowDarkMenus()
{
    auto theme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!theme) return;
    using SetPreferredAppMode = int(WINAPI*)(int);
    using FlushMenuThemes = void(WINAPI*)();
    auto mode = reinterpret_cast<SetPreferredAppMode>(GetProcAddress(theme, MAKEINTRESOURCEA(135)));
    auto flush = reinterpret_cast<FlushMenuThemes>(GetProcAddress(theme, MAKEINTRESOURCEA(136)));
    if (mode && flush) {
        mode(1);
        flush();
    }
}

static constexpr COLORREF darkBack = RGB(32, 36, 42), darkField = RGB(24, 27, 32), darkInk = RGB(233, 240, 242);

void tipTheme(HWND tip, bool dark) { if (tip) setWindowTheme(tip, dark ? L"DarkMode_Explorer" : nullptr); }

void setWindowTheme(HWND window, const wchar_t* name)
{
    static auto function = reinterpret_cast<HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR)>(
        GetProcAddress(GetModuleHandleW(L"uxtheme.dll"), "SetWindowTheme"));
    if (function) function(window, name, nullptr);
}

// The dark theme leaves the text of a list's column titles black.
static LRESULT CALLBACK headerProc(HWND list, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    if (message == WM_NCDESTROY) RemoveWindowSubclass(list, headerProc, 8);
    if (message == WM_NOTIFY) {
        auto* draw = reinterpret_cast<NMCUSTOMDRAW*>(l);
        if (draw->hdr.code == NM_CUSTOMDRAW && draw->hdr.hwndFrom == ListView_GetHeader(list)) {
            if (draw->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (draw->dwDrawStage == CDDS_ITEMPREPAINT) SetTextColor(draw->hdc, darkInk);
            return CDRF_DODEFAULT;
        }
    }
    return DefSubclassProc(list, message, w, l);
}

COLORREF dialogBack(bool dark) { return dark ? darkBack : GetSysColor(COLOR_3DFACE); }
COLORREF dialogField(bool dark) { return dark ? darkField : GetSysColor(COLOR_WINDOW); }

void themeDialog(HWND dialog, bool dark)
{
    BOOL value = dark;
    DwmSetWindowAttribute(dialog, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof(value));
    EnumChildWindows(dialog, [](HWND child, LPARAM dark) -> BOOL {
        wchar_t name[64] {};
        GetClassNameW(child, name, 64);
        // A field with a scroll bar needs the other theme: its bar stays light otherwise.
        const bool field = (!_wcsicmp(name, L"Edit") && !(GetWindowLongW(child, GWL_STYLE) & WS_VSCROLL)) || !_wcsicmp(name, L"ComboBox");
        const bool header = !_wcsicmp(name, WC_HEADERW);
        setWindowTheme(child, dark ? (field ? L"DarkMode_CFD" : header ? L"DarkMode_ItemsView" : L"DarkMode_Explorer") : nullptr);
        if (!_wcsicmp(name, WC_LISTVIEWW)) {
            SendMessageW(child, LVM_SETBKCOLOR, 0, dark ? darkField : GetSysColor(COLOR_WINDOW));
            SendMessageW(child, LVM_SETTEXTBKCOLOR, 0, dark ? darkField : GetSysColor(COLOR_WINDOW));
            SendMessageW(child, LVM_SETTEXTCOLOR, 0, dark ? darkInk : GetSysColor(COLOR_WINDOWTEXT));
            if (dark) SetWindowSubclass(child, headerProc, 8, 0);
            else RemoveWindowSubclass(child, headerProc, 8);
        }
        lookOfControl(child);
        return TRUE;
    }, dark);
    lookOfButtons(dialog);
    InvalidateRect(dialog, nullptr, TRUE);
}

LRESULT dialogColor(UINT message, WPARAM w, LPARAM, bool dark)
{
    if (!dark) return 0;
    static HBRUSH back = CreateSolidBrush(darkBack), field = CreateSolidBrush(darkField);
    auto dc = reinterpret_cast<HDC>(w);
    const bool input = message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX;
    SetTextColor(dc, darkInk);
    SetBkColor(dc, input ? darkField : darkBack);
    return reinterpret_cast<LRESULT>(input ? field : back);
}

static LRESULT CALLBACK cueProc(HWND edit, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto* text = reinterpret_cast<std::wstring*>(data);
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(edit, cueProc, 7);
        delete text;
        return DefSubclassProc(edit, message, w, l);
    }
    const auto result = DefSubclassProc(edit, message, w, l);
    if (message != WM_PAINT || GetWindowTextLengthW(edit)) return result;
    HideCaret(edit);
    auto dc = GetDC(edit);
    RECT client;
    SendMessageW(edit, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&client));
    SendMessageW(GetParent(edit), IsWindowEnabled(edit) ? WM_CTLCOLOREDIT : WM_CTLCOLORSTATIC, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(edit));
    SetTextColor(dc, mix(GetBkColor(dc), GetTextColor(dc), 62));
    SetBkMode(dc, TRANSPARENT);
    auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(edit, WM_GETFONT, 0, 0)));
    client.left += LOWORD(SendMessageW(edit, EM_GETMARGINS, 0, 0));
    DrawTextW(dc, text->c_str(), -1, &client, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
    ReleaseDC(edit, dc);
    ShowCaret(edit);
    return result;
}

void setCue(HWND edit, const std::wstring& text)
{
    // Another text for the same field.
    if (DWORD_PTR old = 0; GetWindowSubclass(edit, cueProc, 7, &old)) {
        delete reinterpret_cast<std::wstring*>(old);
        RemoveWindowSubclass(edit, cueProc, 7);
        InvalidateRect(edit, nullptr, TRUE);
    }
    if (!text.empty()) SetWindowSubclass(edit, cueProc, 7, reinterpret_cast<DWORD_PTR>(new std::wstring(text)));
}

// ---- Forms ----

namespace {
struct Form {
    std::wstring title, text, accept;
    std::vector<FormField> fields;
    std::vector<std::wstring> values;
    const wchar_t* optionText = nullptr;
    bool option = false, question = false, dark = false;
    HFONT font = nullptr;
    UINT dpi = 96;
    HWND textControl = nullptr;
    HWND* shown = nullptr;
    ULONGLONG armed = 0; // no OK before
    void (*ready)(HWND dialog, HWND text) = nullptr;
    std::function<FormProblem(const std::vector<std::wstring>&)> check;
    FormProblem problem;
    HWND problemControl = nullptr;
    HFONT bold = nullptr;
};
constexpr int firstField = 100, optionID = 90, firstChoice = 1000;

void layoutForm(HWND dialog, Form& form)
{
    const auto px = [&](int n) { return MulDiv(n, form.dpi, 96); };
    const int width = px(form.fields.size() > 1 || form.question ? 440 : 400), margin = px(16);
    int y = margin;
    auto add = [&](DWORD ex, LPCWSTR type, const std::wstring& caption, DWORD style, int x, int top, int w, int h, int id) {
        auto control = CreateWindowExW(ex, type, caption.c_str(), WS_CHILD | WS_VISIBLE | style, x, top, w, h, dialog,
            reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(form.font), FALSE);
        return control;
    };
    auto height = [&](const std::wstring& caption) {
        auto dc = GetDC(dialog);
        auto old = SelectObject(dc, form.font);
        RECT r { 0, 0, width - 2 * margin, 0 };
        DrawTextW(dc, caption.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(dialog, dc);
        return int(r.bottom);
    };
    if (!form.text.empty()) {
        const int h = height(form.text);
        form.textControl = add(0, L"STATIC", form.text, SS_NOPREFIX, margin, y, width - 2 * margin, h, -1);
        y += h + px(14);
    }
    const int whole = width - 2 * margin, half = (whole - px(12)) / 2;
    for (size_t i = 0; i < form.fields.size(); ++i) {
        const bool beside = i && form.fields[i].beside, more = i + 1 < form.fields.size() && form.fields[i + 1].beside;
        const int left = beside ? margin + whole - half : margin, wide = beside || more ? half : whole;
        add(0, L"STATIC", form.fields[i].label, 0, left, y, wide, px(20), -1);
        auto edit = add(WS_EX_CLIENTEDGE, L"EDIT", form.fields[i].value, WS_TABSTOP | ES_AUTOHSCROLL | (form.fields[i].secret ? ES_PASSWORD : 0),
            left, y + px(21), wide, px(26), firstField + int(i));
        SendMessageW(edit, EM_SETLIMITTEXT, form.fields[i].limit, 0);
        setCue(edit, form.fields[i].hint);
        if (more) continue;
        y += px(57);
        if ((i == form.problem.field || (beside && i == form.problem.field + 1)) && !form.problem.text.empty()) {
            const auto normal = std::exchange(form.font, form.bold);
            const int h = height(form.problem.text);
            form.problemControl = add(0, L"STATIC", form.problem.text, SS_NOPREFIX, margin, y - px(4), width - 2 * margin, h, -1);
            form.font = normal;
            y += h + px(6);
        }
        // Nine in a row.
        const auto& choices = form.fields[i].choices;
        for (size_t c = 0; c < choices.size(); ++c)
            add(0, L"BUTTON", choices[c].second, (c ? 0 : WS_GROUP) | WS_TABSTOP | BS_OWNERDRAW, margin + int(c % 9) * px(41), y + int(c / 9) * px(38),
                px(36), px(34), firstChoice + int(i) * 100 + int(c));
        if (!choices.empty()) y += int((choices.size() + 8) / 9) * px(38) + px(6);
    }
    if (form.optionText) {
        add(0, L"BUTTON", form.optionText, WS_TABSTOP | BS_AUTOCHECKBOX, margin, y, width - 2 * margin, px(22), optionID);
        y += px(32);
    }
    y += px(4);
    const int button = std::max(px(92), px(28) + int(form.accept.size()) * px(7));
    add(0, L"BUTTON", form.accept, WS_TABSTOP | (form.question ? 0 : BS_DEFPUSHBUTTON), width - margin - px(100) - button, y, button, px(30), IDOK);
    add(0, L"BUTTON", L"Cancel", WS_TABSTOP | (form.question ? BS_DEFPUSHBUTTON : 0), width - margin - px(92), y, px(92), px(30), IDCANCEL);
    y += px(30) + margin;
    RECT frame { 0, 0, width, y };
    AdjustWindowRectExForDpi(&frame, DWORD(GetWindowLongW(dialog, GWL_STYLE)), FALSE, DWORD(GetWindowLongW(dialog, GWL_EXSTYLE)), form.dpi);
    RECT owner;
    GetWindowRect(GetParent(dialog) ? GetParent(dialog) : GetDesktopWindow(), &owner);
    const int w = frame.right - frame.left, h = frame.bottom - frame.top;
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromRect(&owner, MONITOR_DEFAULTTONEAREST), &monitor);
    if (form.problem.text.empty()) {
        const auto at = dialogPlace(GetParent(dialog), { w, h });
        SetWindowPos(dialog, nullptr, at.x, at.y, w, h, SWP_NOZORDER);
        return;
    }
    // It grows where it stands.
    RECT now;
    GetWindowRect(dialog, &now);
    SetWindowPos(dialog, nullptr, now.left, std::max<LONG>(monitor.rcWork.top, std::min<LONG>(now.top, monitor.rcWork.bottom - h)), w, h, SWP_NOZORDER);
}

void nameButtons(HWND dialog, const Form& form)
{
    SendMessageW(dialog, DM_SETDEFID, form.question ? IDCANCEL : IDOK, 0);
    // The dialog manager marks OK as well: only the one Enter presses.
    for (int id : { IDOK, IDCANCEL })
        SendDlgItemMessageW(dialog, id, BM_SETSTYLE, (id == IDCANCEL) == form.question ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
}

// The same dialog with the sentence under the field.
void showProblem(HWND dialog, Form& form)
{
    for (size_t i = 0; i < form.fields.size(); ++i) form.fields[i].value = form.values[i];
    form.problem.field = std::min(form.problem.field, form.fields.size() - 1);
    form.values.clear();
    SendMessageW(dialog, WM_SETREDRAW, FALSE, 0);
    while (auto child = GetWindow(dialog, GW_CHILD)) DestroyWindow(child);
    form.textControl = form.problemControl = nullptr;
    layoutForm(dialog, form);
    themeDialog(dialog, form.dark);
    if (form.ready) form.ready(dialog, form.textControl);
    nameButtons(dialog, form);
    const auto field = GetDlgItem(dialog, firstField + int(form.problem.field));
    SetFocus(field);
    SendMessageW(field, EM_SETSEL, 0, -1);
    SendMessageW(dialog, WM_SETREDRAW, TRUE, 0);
    RedrawWindow(dialog, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    MessageBeep(MB_ICONWARNING);
    sayProblem(form.problemControl, form.problem.text);
}

INT_PTR CALLBACK formProc(HWND dialog, UINT message, WPARAM w, LPARAM l)
{
    auto* form = reinterpret_cast<Form*>(GetWindowLongPtrW(dialog, DWLP_USER));
    switch (message) {
    case WM_INITDIALOG: {
        form = reinterpret_cast<Form*>(l);
        SetWindowLongPtrW(dialog, DWLP_USER, l);
        form->dpi = GetDpiForWindow(GetParent(dialog) ? GetParent(dialog) : dialog);
        form->font = CreateFontW(-MulDiv(12, form->dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (form->check) form->bold = CreateFontW(-MulDiv(12, form->dpi, 96), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        SetWindowTextW(dialog, form->title.c_str());
        layoutForm(dialog, *form);
        themeDialog(dialog, form->dark);
        if (form->ready) form->ready(dialog, form->textControl);
        auto first = GetDlgItem(dialog, form->fields.empty() ? (form->question ? IDCANCEL : IDOK) : firstField);
        for (size_t i = 0; i < form->fields.size(); ++i)
            if (form->fields[i].start) first = GetDlgItem(dialog, firstField + int(i));
        SetFocus(first);
        if (form->shown) *form->shown = dialog;
        if (!form->fields.empty()) SendMessageW(first, EM_SETSEL, 0, -1);
        nameButtons(dialog, *form);
        return FALSE;
    }
    case WM_CTLCOLORDLG: case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN:
        return form ? dialogColor(message, w, l, form->dark) : 0;
    case WM_NOTIFY: {
        // The dark theme leaves a check box's text black: draw it here.
        auto* header = reinterpret_cast<NMHDR*>(l);
        if (form && form->dark && header->idFrom == optionID && header->code == NM_CUSTOMDRAW) {
            auto* draw = reinterpret_cast<NMCUSTOMDRAW*>(l);
            SetWindowLongPtrW(dialog, DWLP_MSGRESULT, CDRF_DODEFAULT);
            if (draw->dwDrawStage == CDDS_PREPAINT) {
                RECT r = draw->rc;
                r.left += MulDiv(18, form->dpi, 96);
                SetTextColor(draw->hdc, darkInk);
                SetBkMode(draw->hdc, TRANSPARENT);
                DrawTextW(draw->hdc, form->optionText, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
                SetWindowLongPtrW(dialog, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
            }
            return TRUE;
        }
        return FALSE;
    }
    case WM_DRAWITEM: {
        const auto& draw = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
        const int index = int(draw.CtlID) - firstChoice;
        if (!form || index < 0 || size_t(index / 100) >= form->fields.size()) return FALSE;
        const Painter painter { draw.hDC };
        const COLORREF back = form->dark ? darkBack : GetSysColor(COLOR_3DFACE), ink = form->dark ? darkInk : GetSysColor(COLOR_BTNTEXT);
        painter.fill(draw.rcItem, back);
        POINT pointer;
        GetCursorPos(&pointer);
        const bool over = WindowFromPoint(pointer) == draw.hwndItem;
        if (over || (draw.itemState & ODS_SELECTED)) painter.fill(draw.rcItem, mix(back, ink, draw.itemState & ODS_SELECTED ? 24 : 12));
        const int side = MulDiv(22, form->dpi, 96);
        if (auto bitmap = chosenIcon(utf8(form->fields[size_t(index / 100)].choices[size_t(index % 100)].first), side))
            painter.icon(bitmap, side, (draw.rcItem.left + draw.rcItem.right - side) / 2, (draw.rcItem.top + draw.rcItem.bottom - side) / 2);
        if (draw.itemState & ODS_FOCUS) painter.frame(draw.rcItem, ink, MulDiv(2, form->dpi, 96));
        return TRUE;
    }
    case WM_COMMAND:
        if (const int index = int(LOWORD(w)) - firstChoice; HIWORD(w) == BN_CLICKED && index >= 0 && size_t(index / 100) < form->fields.size()) {
            const auto& choices = form->fields[size_t(index / 100)].choices;
            if (size_t(index % 100) < choices.size()) SetDlgItemTextW(dialog, firstField + index / 100, choices[size_t(index % 100)].first.c_str());
            return TRUE;
        }
        if (LOWORD(w) == IDOK && GetTickCount64() < form->armed) return TRUE;
        if (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL) {
            if (LOWORD(w) == IDOK) {
                for (size_t i = 0; i < form->fields.size(); ++i) {
                    auto edit = GetDlgItem(dialog, firstField + int(i));
                    std::wstring value(size_t(GetWindowTextLengthW(edit)) + 1, 0);
                    value.resize(size_t(GetWindowTextW(edit, value.data(), int(value.size()))));
                    form->values.push_back(std::move(value));
                }
                if (form->check && !form->fields.empty())
                    if (form->problem = form->check(form->values); !form->problem.text.empty()) {
                        showProblem(dialog, *form);
                        return TRUE;
                    }
                if (form->optionText) form->option = IsDlgButtonChecked(dialog, optionID) == BST_CHECKED;
            }
            EndDialog(dialog, LOWORD(w));
            return TRUE;
        }
        return FALSE;
    case WM_NCDESTROY:
        if (form && form->shown) *form->shown = nullptr;
        if (form && form->font) DeleteObject(form->font);
        if (form && form->bold) DeleteObject(form->bold);
        return FALSE;
    }
    return FALSE;
}

bool runForm(HWND owner, Form& form)
{
    form.dark = darkMode();
    // An empty template: layoutForm() places the controls for the window's DPI.
    struct { DLGTEMPLATE dialog; WORD menu, type, title; } layout {};
    layout.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.dialog, owner, formProc, reinterpret_cast<LPARAM>(&form)) == IDOK;
}
}

std::optional<std::vector<std::wstring>> askForm(HWND owner, const std::wstring& title, const std::vector<FormField>& fields,
    const std::wstring& accept, const std::wstring& text, HWND* shown, std::function<FormProblem(const std::vector<std::wstring>&)> check)
{
    Form form;
    form.shown = shown;
    form.title = title;
    form.text = text;
    form.accept = accept;
    form.fields = fields;
    form.check = std::move(check);
    if (!runForm(owner, form)) return std::nullopt;
    return std::move(form.values);
}

bool askQuestion(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& accept, const wchar_t* optionText, bool* option,
    HWND* shown, bool guarded)
{
    Form form;
    form.shown = shown;
    if (guarded) form.armed = GetTickCount64() + 500;
    form.title = title;
    form.text = text;
    form.accept = accept.find(L'&') == std::wstring::npos ? L"&" + accept : accept;
    form.question = true;
    form.optionText = optionText;
    const bool accepted = runForm(owner, form);
    if (option) *option = form.option;
    return accepted;
}

// ---- Shortcut recorder ----

namespace {
struct Recorder {
    HWND dialog = nullptr, said = nullptr;
    std::string keys;
    std::function<std::wstring(const std::string&)> conflict;
    ShortcutReader read;
};
// The field takes every key but Tab, Enter and Escape without Ctrl.
LRESULT CALLBACK recorderProc(HWND edit, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& recorder = *reinterpret_cast<Recorder*>(data);
    switch (message) {
    case WM_GETDLGCODE:
        if (GetKeyState(VK_CONTROL) < 0 || (recorder.read && GetKeyState(VK_MENU) < 0)) return DLGC_WANTALLKEYS;
        return DefSubclassProc(edit, message, w, l) & ~DLGC_HASSETSEL;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        MSG msg { edit, message, w, l };
        // Alt+F4 closes, as everywhere.
        if (recorder.read && w == VK_F4 && GetKeyState(VK_MENU) < 0) break;
        const auto [keys, label] = recorder.read ? recorder.read(msg) : std::pair(typesCharacter(msg) ? std::string() : pressedKeys(msg), std::wstring());
        if (keys.empty()) {
            if (typesCharacter(msg)) SetWindowTextW(recorder.said, L"These keys type a character on this keyboard. Choose others.");
            else if (w != VK_CONTROL && w != VK_SHIFT && w != VK_MENU) SetWindowTextW(recorder.said, recorder.read ? L"A shortcut has Ctrl or Alt and another key." : L"A shortcut has Ctrl and another key.");
            return 0;
        }
        recorder.keys = keys;
        SetWindowTextW(edit, recorder.read ? label.c_str() : shortcutLabel(keys).c_str());
        SetWindowTextW(recorder.said, recorder.conflict(keys).c_str());
        return 0;
    }
    case WM_CHAR: case WM_SYSCHAR: case WM_CONTEXTMENU: case WM_PASTE: return 0;
    case WM_NCDESTROY: RemoveWindowSubclass(edit, recorderProc, 1); break;
    }
    return DefSubclassProc(edit, message, w, l);
}
Recorder* recording;
}

std::optional<std::string> askShortcut(HWND owner, const std::wstring& command, std::function<std::wstring(const std::string&)> conflict, ShortcutReader read)
{
    Recorder recorder;
    recorder.conflict = std::move(conflict);
    recorder.read = std::move(read);
    recording = &recorder;
    Form form;
    form.title = L"Shortcut for " + command;
    form.accept = L"Save";
    form.fields = { { L"Press the new keys, such as Ctrl+Shift+Y", L"", L"Ctrl+…" } };
    form.text = L" \n ";
    form.ready = [](HWND dialog, HWND text) {
        recording->dialog = dialog;
        recording->said = text;
        SetWindowTextW(text, L"");
        SetWindowSubclass(GetDlgItem(dialog, firstField), recorderProc, 1, reinterpret_cast<DWORD_PTR>(recording));
    };
    const bool saved = runForm(owner, form);
    recording = nullptr;
    if (!saved || recorder.keys.empty()) return std::nullopt;
    return recorder.keys;
}

} // namespace summit::win
