#include "TouchPan.h"
#include "Preferences.h"
#include "DialogLook.h"
#include "Browser.h"
#include "Menu.h"
#include "core/Commands.h"
#include "core/SettingsIndex.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <windowsx.h>

namespace summit::win {
namespace {
using Kind = PreferenceRow::Kind;
constexpr UINT_PTR kMarkTimer = 1;
constexpr int kSearch = 10, kPages = 11, kPanel = 12, kFirst = 100;
constexpr UINT kRefresh = WM_APP + 1;

class PreferencesWindow {
public:
    explicit PreferencesWindow(Application& app) : app(app) { }
    bool open();
    void show(std::string_view page, std::string_view row);
    void refresh();
    bool key(MSG&);
    HWND hwnd = nullptr;

private:
    struct Control { HWND window; size_t row; int part; };
    struct Card { RECT rect; };
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK panelProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK comboProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK listProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT message(UINT, WPARAM, LPARAM);
    LRESULT panelMessage(UINT, WPARAM, LPARAM);
    int px(int n) const { return MulDiv(n, dpi, 96); }
    void theme();
    void layout();
    void build();
    void fill();
    void place();
    void scroll(int to);
    void reveal(HWND);
    void search();
    HWND kept {}; // had the focus when the window was left
    void selectPage(int);
    static LRESULT CALLBACK sideProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void go(std::string_view page, std::string_view row, std::string_view command = {});
    void command(HWND control, int code);
    // `again`: also what is known to be wrong, so that the reason is said again.
    void commit(const Control&, bool again = false);
    void markWrong();
    void sayWrong();
    void paint(HDC);
    LRESULT custom(NMCUSTOMDRAW*);
    void drawItem(const DRAWITEMSTRUCT&);
    HWND make(const wchar_t* type, const std::wstring& text, DWORD style, size_t row, int part, DWORD ex = 0);
    int textHeight(HFONT, const std::wstring&, int width) const;
    const std::vector<PreferenceRow>& rows() const { return results.empty() && !searching ? pages[current].rows : results; }
    HWND find(size_t row, int part) const;

    Application& app;
    UINT dpi = 96;
    Appearance look;
    bool dark = false, filling = false, searching = false, building = false;
    HFONT font = nullptr, bold = nullptr, little = nullptr, strong = nullptr, title = nullptr, icons = nullptr;
    HBRUSH backBrush = nullptr, cardBrush = nullptr, fieldBrush = nullptr;
    struct { COLORREF back, side, card, field, line, ink, soft, accent, over; } color {};
    HWND cameFrom = nullptr; // the window in front when it was opened
    HWND searchField = nullptr, list = nullptr, panel = nullptr;
    std::vector<PreferencePage> pages;
    std::vector<PreferenceRow> results;
    struct Target { std::string page, row, command; };
    std::vector<Target> targets; // of the results
    size_t current = 0;
    std::vector<Control> controls;
    std::vector<RECT> cards, rowRects;
    TouchPan pan;
    int offset = 0, height = 0;
    std::string marked;
    // An entry that was not taken (#839): it stays, with the reason under its
    // name, until it is right or another page is shown.
    struct { std::string row; std::wstring typed, reason; bool say = false; ULONGLONG left = 0; } wrong;
    HWND hovered = nullptr;
};
PreferencesWindow* window;

// The parts of a row, in the order screen readers name them: a label comes
// right before its control.
enum { Label = 0, Field = 1, Detail = 2, FirstButton = 3 };

bool PreferencesWindow::open()
{
    static bool registered = false;
    auto instance = GetModuleHandleW(nullptr);
    if (!std::exchange(registered, true)) {
        WNDCLASSEXW type { sizeof(type) };
        type.hInstance = instance;
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
        type.lpfnWndProc = proc;
        type.lpszClassName = L"SummitPreferences";
        RegisterClassExW(&type);
        type.lpfnWndProc = panelProc;
        type.hIcon = nullptr;
        type.lpszClassName = L"SummitPreferencesPanel";
        RegisterClassExW(&type);
    }
    HWND front = nullptr;
    for (const auto& one : app.windows) if (GetForegroundWindow() == one->hwnd || !front) front = one->hwnd;
    dpi = front ? GetDpiForWindow(front) : GetDpiForSystem();
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromWindow(front, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    const int width = std::min<int>(px(940), work.right - work.left), tall = std::min<int>(px(700), work.bottom - work.top);
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, L"SummitPreferences", L"Settings — Summit", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            work.left + (work.right - work.left - width) / 2, work.top + (work.bottom - work.top - tall) / 2, width, tall,
            nullptr, nullptr, instance, this)) return false;
    return true;
}

HWND PreferencesWindow::make(const wchar_t* type, const std::wstring& text, DWORD style, size_t row, int part, DWORD ex)
{
    auto control = CreateWindowExW(ex, type, text.c_str(), WS_CHILD | WS_CLIPSIBLINGS | style, 0, 0, 0, 0, panel,
        reinterpret_cast<HMENU>(INT_PTR(kFirst + controls.size())), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(part == Detail ? little : font), FALSE);
    controls.push_back({ control, row, part });
    return control;
}

HWND PreferencesWindow::find(size_t row, int part) const
{
    for (const auto& one : controls) if (one.row == row && one.part == part) return one.window;
    return nullptr;
}

void PreferencesWindow::theme()
{
    look = appearance();
    dark = look.dark;
    color = dark ? decltype(color) { RGB(28, 32, 37), RGB(22, 26, 31), RGB(41, 46, 53), RGB(27, 31, 36), RGB(58, 65, 73), RGB(233, 240, 242), RGB(164, 178, 186), RGB(113, 207, 193), RGB(52, 59, 67) }
                 : decltype(color) { RGB(243, 246, 247), RGB(231, 237, 240), RGB(255, 255, 255), RGB(255, 255, 255), RGB(221, 229, 232), RGB(25, 40, 44), RGB(84, 101, 108), RGB(26, 111, 107), RGB(216, 226, 230) };
    color.accent = accentOn(color.card, color.accent);
    if (look.highContrast) {
        const auto window = GetSysColor(COLOR_WINDOW), text = GetSysColor(COLOR_WINDOWTEXT);
        color = { window, window, window, window, text, text, text, GetSysColor(COLOR_HIGHLIGHT), mix(window, text, 25) };
    }
    BOOL value = dark;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &value, sizeof(value));
    for (HGDIOBJ old : { HGDIOBJ(font), HGDIOBJ(bold), HGDIOBJ(little), HGDIOBJ(strong), HGDIOBJ(title), HGDIOBJ(icons), HGDIOBJ(backBrush), HGDIOBJ(cardBrush), HGDIOBJ(fieldBrush) })
        if (old) DeleteObject(old);
    auto face = [&](int size, int weight, const wchar_t* name = L"Segoe UI") {
        return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
    };
    font = face(14, FW_NORMAL);
    bold = face(14, FW_SEMIBOLD);
    little = face(12, FW_NORMAL);
    strong = face(12, FW_SEMIBOLD);
    title = face(24, FW_SEMIBOLD);
    icons = face(16, FW_NORMAL, iconFace());
    backBrush = CreateSolidBrush(color.back);
    cardBrush = CreateSolidBrush(color.card);
    fieldBrush = CreateSolidBrush(color.field);
    SendMessageW(searchField, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    SetWindowTheme(searchField, dark ? L"DarkMode_CFD" : nullptr, nullptr);
    SendMessageW(list, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    SendMessageW(list, LB_SETITEMHEIGHT, 0, px(36));
    SetWindowTheme(panel, dark ? L"DarkMode_Explorer" : nullptr, nullptr);
}

void PreferencesWindow::layout()
{
    RECT client;
    GetClientRect(hwnd, &client);
    const int side = std::min<int>(px(220), client.right * 2 / 5);
    MoveWindow(searchField, px(14), px(14), side - px(28), px(28), TRUE);
    MoveWindow(list, px(8), px(54), side - px(16), std::max<int>(0, client.bottom - px(62)), TRUE);
    MoveWindow(panel, side, 0, std::max<int>(0, client.right - side), client.bottom, TRUE);
}

int PreferencesWindow::textHeight(HFONT face, const std::wstring& text, int width) const
{
    if (text.empty()) return 0;
    auto dc = GetDC(panel);
    auto old = SelectObject(dc, face);
    RECT r { 0, 0, std::max(1, width), 0 };
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(panel, dc);
    return r.bottom;
}

// Makes the controls of the page's rows.
void PreferencesWindow::build()
{
    building = true;
    SendMessageW(panel, WM_SETREDRAW, FALSE, 0);
    for (const auto& one : controls) DestroyWindow(one.window);
    controls.clear();
    hovered = nullptr;
    const auto& list = rows();
    for (size_t i = 0; i < list.size(); ++i) {
        const auto& row = list[i];
        const DWORD tab = WS_TABSTOP;
        switch (row.kind) {
        case Kind::Heading: make(L"STATIC", row.title, SS_NOPREFIX | SS_ENDELLIPSIS, i, Label); break;
        case Kind::Toggle: make(L"BUTTON", row.title, tab | BS_AUTOCHECKBOX | BS_NOTIFY, i, Field); break;
        case Kind::Choice: {
            make(L"STATIC", row.title, SS_NOPREFIX, i, Label);
            auto combo = make(L"COMBOBOX", L"", tab | CBS_DROPDOWNLIST | WS_VSCROLL, i, Field);
            SetWindowSubclass(combo, comboProc, 1, reinterpret_cast<DWORD_PTR>(this));
            break;
        }
        case Kind::Text: {
            make(L"STATIC", row.title, SS_NOPREFIX, i, Label);
            auto edit = make(L"EDIT", L"", tab | ES_AUTOHSCROLL, i, Field, WS_EX_CLIENTEDGE);
            setCue(edit, row.hint);
            break;
        }
        case Kind::Action:
            if (searching) make(L"BUTTON", row.title + L", " + row.words, tab | BS_NOTIFY, i, Field); // a result: the whole row
            else {
                make(L"STATIC", row.title, SS_NOPREFIX, i, Label);
                for (size_t b = 0; b < row.buttons.size(); ++b) make(L"BUTTON", row.buttons[b].label, tab | BS_NOTIFY, i, FirstButton + int(b));
            }
            break;
        case Kind::List: {
            make(L"STATIC", row.title, SS_NOPREFIX, i, Label);
            auto box = make(L"LISTBOX", L"", tab | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, i, Field);
            SendMessageW(box, LB_SETITEMHEIGHT, 0, px(28));
            SetWindowSubclass(box, listProc, 1, reinterpret_cast<DWORD_PTR>(this));
            for (size_t b = 0; b < row.buttons.size(); ++b) make(L"BUTTON", row.buttons[b].label, tab | BS_NOTIFY, i, FirstButton + int(b));
            break;
        }
        case Kind::Note: break;
        }
        if (!row.detail.empty() || row.kind == Kind::Note) make(L"STATIC", L"", SS_NOPREFIX, i, Detail);
    }
    for (const auto& one : controls) {
        const auto kind = list[one.row].kind;
        const bool field = one.part == Field && (kind == Kind::Choice || kind == Kind::Text);
        SetWindowTheme(one.window, dark ? field ? L"DarkMode_CFD" : L"DarkMode_Explorer" : nullptr, nullptr);
        if (kind == Kind::Heading) SendMessageW(one.window, WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
    }
    fill();
    place();
    for (const auto& one : controls) ShowWindow(one.window, SW_SHOWNA);
    SendMessageW(panel, WM_SETREDRAW, TRUE, 0);
    building = false;
    RedrawWindow(panel, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

// Puts the rows' values into their controls.
void PreferencesWindow::fill()
{
    filling = true;
    const auto& list = rows();
    auto say = [](HWND control, const std::wstring& text) { if (windowText(control) != text) SetWindowTextW(control, text.c_str()); };
    for (const auto& one : controls) {
        const auto& row = list[one.row];
        const auto control = one.window;
        if (one.part != Label && one.part != Detail) EnableWindow(control, row.enabled);
        if (one.part == Detail) {
            say(control, row.detail);
            if (row.kind == Kind::Text) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(row.wrong ? strong : little), FALSE);
        }
        else if (one.part == Label) say(control, row.title);
        else if (one.part == Field && row.kind == Kind::Toggle) {
            if ((SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED) != row.on) SendMessageW(control, BM_SETCHECK, row.on ? BST_CHECKED : BST_UNCHECKED, 0);
        } else if (one.part == Field && row.kind == Kind::Choice) {
            bool same = SendMessageW(control, CB_GETCOUNT, 0, 0) == LRESULT(row.choices.size());
            for (size_t i = 0; same && i < row.choices.size(); ++i) {
                std::wstring text(size_t(std::max<LRESULT>(0, SendMessageW(control, CB_GETLBTEXTLEN, i, 0))), 0);
                SendMessageW(control, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(text.data()));
                same = text == row.choices[i];
            }
            if (!same) {
                SendMessageW(control, CB_RESETCONTENT, 0, 0);
                auto dc = GetDC(panel);
                int widest = 0;
                for (const auto& choice : row.choices) {
                    SendMessageW(control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.c_str()));
                    widest = std::max(widest, Painter { dc }.width(font, choice));
                }
                ReleaseDC(panel, dc);
                SendMessageW(control, CB_SETDROPPEDWIDTH, WPARAM(widest + px(24)), 0);
            }
            SendMessageW(control, CB_SETCURSEL, WPARAM(row.chosen), 0);
        } else if (one.part == Field && row.kind == Kind::Text) {
            if (GetFocus() != control) say(control, row.text);
        } else if (one.part == Field && row.kind == Kind::List) {
            const auto selected = SendMessageW(control, LB_GETCURSEL, 0, 0), top = SendMessageW(control, LB_GETTOPINDEX, 0, 0);
            SendMessageW(control, WM_SETREDRAW, FALSE, 0);
            SendMessageW(control, LB_RESETCONTENT, 0, 0);
            for (const auto& item : row.items) {
                auto text = item;
                if (const auto at = text.find(L'\t'); at != text.npos) text.replace(at, 1, L", ");
                SendMessageW(control, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
            }
            if (!row.items.empty()) {
                SendMessageW(control, LB_SETCURSEL, std::clamp<LRESULT>(row.select >= 0 ? row.select : selected, -1, LRESULT(row.items.size()) - 1), 0);
                SendMessageW(control, LB_SETTOPINDEX, WPARAM(top), 0);
            }
            SendMessageW(control, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(control, nullptr, TRUE);
        } else if (one.part >= FirstButton && size_t(one.part - FirstButton) < row.buttons.size()) {
            const auto& button = row.buttons[one.part - FirstButton];
            say(control, button.label);
            if (button.needsItem) EnableWindow(control, row.enabled && SendMessageW(find(one.row, Field), LB_GETCURSEL, 0, 0) >= 0);
        }
    }
    filling = false;
}

void PreferencesWindow::place()
{
    RECT client;
    GetClientRect(panel, &client);
    const auto& list = rows();
    const int margin = px(28), inner = px(16), width = std::max<int>(px(200), client.right - 2 * margin);
    const int left = margin + inner, right = margin + width - inner, full = right - left;
    // Beside the text, or below it when the window is narrow.
    const bool beside = full >= px(430);
    const int side = beside ? std::clamp(full * 9 / 20, px(200), px(340)) : full;
    cards.clear();
    rowRects.assign(list.size(), {});
    auto defer = BeginDeferWindowPos(int(controls.size()));
    auto move = [&](HWND control, int x, int y, int w, int h) {
        if (!control) return;
        // A label of another size wraps anew, so it does not keep its picture.
        RECT was;
        GetWindowRect(control, &was);
        const bool same = was.right - was.left == std::max(1, w) && was.bottom - was.top == std::max(1, h);
        defer = DeferWindowPos(defer, control, nullptr, x, y - offset, std::max(1, w), std::max(1, h), SWP_NOZORDER | SWP_NOACTIVATE | (same ? 0 : SWP_NOCOPYBITS));
    };
    int y = px(74);
    bool open = false;
    auto close = [&] { if (open) cards.back().bottom = y; open = false; };
    const int line = textHeight(font, L"Ag", 1000);
    // A combo box's arrow and the space around its text.
    const int arrow = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(hwnd)) + px(18);
    auto buttons = [&](size_t i, int from, int top) {
        // Left to right, on more lines when they do not fit.
        int x = from, yy = top;
        auto dc = GetDC(panel);
        const Painter painter { dc };
        for (size_t b = 0; b < list[i].buttons.size(); ++b) {
            const int w = std::max(px(84), painter.width(font, list[i].buttons[b].label) + px(28));
            if (x > from && x + w > right) { x = from; yy += px(38); }
            move(find(i, FirstButton + int(b)), x, yy, std::min(w, right - from), px(30));
            x += w + px(8);
        }
        ReleaseDC(panel, dc);
        return yy + px(30);
    };
    for (size_t i = 0; i < list.size(); ++i) {
        const auto& row = list[i];
        if (row.kind == Kind::Heading) {
            close();
            y += i ? px(22) : 0;
            move(find(i, Label), margin, y, width, line + px(2));
            y += line + px(10);
            continue;
        }
        if (!open) {
            cards.push_back({ margin, y, margin + width, y });
            open = true;
        }
        const int top = y;
        y += px(12);
        const auto detail = find(i, Detail);
        switch (row.kind) {
        case Kind::Toggle: {
            // The control is the whole row, its text and switch drawn in it.
            const int text = full - px(60);
            const int h = textHeight(font, row.title, text);
            move(find(i, Field), left - px(8), y - px(5), full + px(16), h + px(10));
            y += h;
            if (detail) {
                const int d = textHeight(little, row.detail, text);
                move(detail, left, y + px(6), text, d);
                y += d + px(6);
            }
            break;
        }
        case Kind::Choice: case Kind::Text: {
            // A choice shows its longest entry whole; the text keeps some room.
            int fieldWide = side;
            if (row.kind == Kind::Choice && beside) {
                auto dc = GetDC(panel);
                for (const auto& choice : row.choices) fieldWide = std::max(fieldWide, Painter { dc }.width(font, choice) + arrow);
                ReleaseDC(panel, dc);
            }
            const bool next = beside && fieldWide <= full - px(198);
            if (!next) fieldWide = full;
            const int text = next ? full - fieldWide - px(18) : full;
            const int h = textHeight(font, row.title, text), d = detail ? textHeight(row.wrong ? strong : little, row.detail, text) + px(3) : 0;
            const int tall = px(28);
            const int block = next ? std::max(h + d, tall) : h + d;
            const int from = y + (next && h + d < tall ? (tall - h - d) / 2 : 0);
            move(find(i, Label), left, from, text, h);
            if (detail) move(detail, left, from + h + px(3), text, d - px(3));
            const auto field = find(i, Field);
            const int fieldTop = next ? y + (block - tall) / 2 : y + block + px(6);
            // A combo box's height includes its list.
            move(field, next ? right - fieldWide : left, fieldTop, fieldWide, row.kind == Kind::Choice ? tall + px(260) : tall);
            y = next ? y + block : fieldTop + tall;
            break;
        }
        case Kind::Action: {
            if (searching) {
                const int h = line + px(4) + textHeight(little, L"Ag", 1000);
                move(find(i, Field), left - px(8), y - px(6), full + px(16), h + px(12));
                y += h;
                break;
            }
            int wide = 0;
            auto dc = GetDC(panel);
            for (const auto& button : row.buttons) wide += std::max(px(84), Painter { dc }.width(font, button.label) + px(28)) + px(8);
            ReleaseDC(panel, dc);
            wide -= px(8);
            const bool fits = full - wide - px(18) >= px(180);
            const int text = fits ? full - wide - px(18) : full;
            const int h = textHeight(font, row.title, text), d = detail ? textHeight(little, row.detail, text) + px(3) : 0;
            const int block = fits ? std::max(h + d, px(30)) : h + d;
            const int from = y + (fits && h + d < px(30) ? (px(30) - h - d) / 2 : 0);
            move(find(i, Label), left, from, text, h);
            if (detail) move(detail, left, from + h + px(3), text, d - px(3));
            if (fits) {
                buttons(i, right - wide, y + (block - px(30)) / 2);
                y += block;
            } else y = buttons(i, left, y + block + px(8));
            break;
        }
        case Kind::List: {
            const int h = textHeight(font, row.title, full);
            move(find(i, Label), left, y, full, h);
            y += h;
            if (detail) {
                const int d = textHeight(little, row.detail, full);
                move(detail, left, y + px(3), full, d);
                y += d + px(3);
            }
            y += px(8);
            const int shown = std::clamp<int>(int(row.items.size()), 1, 10);
            move(find(i, Field), left, y, full, shown * px(28) + px(2));
            y += shown * px(28) + px(2);
            if (!row.buttons.empty()) y = buttons(i, left, y + px(8));
            break;
        }
        case Kind::Note: {
            const int d = textHeight(little, row.detail, full);
            move(detail, left, y, full, d);
            y += d;
            break;
        }
        default: break;
        }
        y += px(12);
        rowRects[i] = { margin, top, margin + width, y };
    }
    close();
    height = y + px(28);
    if (defer) EndDeferWindowPos(defer);
    SCROLLINFO info { sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS };
    info.nMax = height - 1;
    info.nPage = UINT(client.bottom);
    info.nPos = offset;
    SetScrollInfo(panel, SB_VERT, &info, TRUE);
    const int most = std::max<int>(0, height - client.bottom);
    if (offset > most) scroll(most);
}

void PreferencesWindow::scroll(int to)
{
    RECT client;
    GetClientRect(panel, &client);
    to = std::clamp<int>(to, 0, std::max<int>(0, height - client.bottom));
    if (to == offset) return;
    const int by = offset - to;
    offset = to;
    ScrollWindowEx(panel, 0, by, nullptr, nullptr, nullptr, nullptr, SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
    SetScrollPos(panel, SB_VERT, offset, TRUE);
    UpdateWindow(panel);
}

void PreferencesWindow::reveal(HWND control)
{
    for (const auto& one : controls) {
        if (one.window != control || one.row >= rowRects.size()) continue;
        RECT client, area = rowRects[one.row];
        GetClientRect(panel, &client);
        // A long list's own part, not all of it.
        if (area.bottom - area.top > client.bottom) {
            GetWindowRect(control, &area);
            MapWindowPoints(nullptr, panel, reinterpret_cast<POINT*>(&area), 2);
            OffsetRect(&area, 0, offset);
        }
        if (area.top - px(14) < offset) scroll(area.top - px(14));
        else if (area.bottom + px(14) > offset + client.bottom) scroll(area.bottom + px(14) - client.bottom);
        return;
    }
}

void PreferencesWindow::show(std::string_view page, std::string_view row)
{
    if (const auto front = GetForegroundWindow(); front != hwnd && GetWindowThreadProcessId(front, nullptr) == GetCurrentThreadId()) cameFrom = front;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    if (!page.empty() || !row.empty()) go(page, row);
    else if (GetFocus() == nullptr || !IsChild(hwnd, GetFocus())) SetFocus(searchField);
}

// The row that has a setting of core/SettingsIndex, where it is not one of its own.
static std::string_view rowOf(std::string_view id)
{
    // "sync:provider": Sync has its own dialog.
    if (id.starts_with("sync:")) return "sync-settings";
    if (id == "shortcuts-reset-all" || id == "shortcuts-arc") return "shortcuts-search";
    if (id == "proxy-none" || id == "proxy-system") return "proxy-manual";
    return id;
}

// Shows a page, and one of its rows marked for a moment.
void PreferencesWindow::go(std::string_view page, std::string_view row, std::string_view command)
{
    row = rowOf(row);
    if (!row.empty() && page.empty())
        for (const auto& one : pages)
            for (const auto& item : one.rows) if (item.id == row) page = one.id;
    for (size_t i = 0; i < pages.size(); ++i) if (pages[i].id == page) current = i;
    searching = false;
    results.clear();
    targets.clear();
    filling = true;
    SetWindowTextW(searchField, L"");
    filling = false;
    selectPage(int(current));
    offset = 0;
    build();
    if (row.empty()) {
        SetFocus(list);
        return;
    }
    marked = row;
    SetTimer(hwnd, kMarkTimer, 2200, nullptr);
    const auto& shown = rows();
    for (size_t i = 0; i < shown.size(); ++i) {
        if (shown[i].id != row) continue;
        for (int part : { int(Field), int(FirstButton) })
            if (auto control = find(i, part); control && IsWindowEnabled(control)) {
                if (const int item = command.empty() ? -1 : shortcutItem(command); item >= 0) {
                    SendMessageW(control, LB_SETTOPINDEX, WPARAM(std::max(0, item - 2)), 0);
                    SendMessageW(control, LB_SETCURSEL, WPARAM(item), 0);
                }
                SetFocus(control);
                reveal(control);
                break;
            }
    }
    InvalidateRect(panel, nullptr, FALSE);
}

void PreferencesWindow::selectPage(int index)
{
    const bool former = std::exchange(filling, true);
    SendMessageW(list, LB_SETCURSEL, WPARAM(index), 0);
    filling = former;
}

// UI Automation selects a section without the message a click sends.
LRESULT CALLBACK PreferencesWindow::sideProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<PreferencesWindow*>(data);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, sideProc, 1);
    const auto result = DefSubclassProc(hwnd, msg, w, l);
    if (msg == LB_SETCURSEL && !self.filling)
        PostMessageW(self.hwnd, WM_COMMAND, MAKEWPARAM(kPages, LBN_SELCHANGE), reinterpret_cast<LPARAM>(hwnd));
    return result;
}

void PreferencesWindow::search()
{
    const auto typed = Trim(utf8(windowText(searchField)));
    offset = 0;
    results.clear();
    targets.clear();
    searching = !typed.empty();
    if (searching) {
        auto add = [&](const PreferencePage& page, const PreferenceRow& row) {
            for (const auto& one : targets) if (one.row == row.id) return;
            PreferenceRow result;
            result.kind = Kind::Action;
            result.title = row.title;
            result.words = page.title;
            targets.push_back({ page.id, row.id });
            results.push_back(std::move(result));
        };
        std::vector<std::pair<double, std::pair<size_t, size_t>>> found;
        for (const auto& hit : settings::Search(typed, settings::kWindows, 30)) {
            const auto id = rowOf(hit.setting->id);
            for (size_t p = 0; p < pages.size(); ++p)
                for (size_t r = 0; r < pages[p].rows.size(); ++r)
                    if (pages[p].rows[r].id == id) found.push_back({ hit.score, { p, r } });
        }
        // Rows the shared index does not have, by their own words.
        for (size_t p = 0; p < pages.size(); ++p)
            for (size_t r = 0; r < pages[p].rows.size(); ++r) {
                const auto& row = pages[p].rows[r];
                if (row.kind == Kind::Heading || row.id.empty() || settings::Find(row.id)) continue;
                double score = commands::Score(typed, utf8(row.title));
                for (size_t from = 0; from < row.words.size();) {
                    const auto to = std::min(row.words.find(L", ", from), row.words.size());
                    score = std::max(score, commands::Score(typed, utf8(row.words.substr(from, to - from))) * 0.9);
                    from = to + 2;
                }
                // From a word's start, as SettingsIndex counts.
                if (score >= 3e4) found.push_back({ score, { p, r } });
            }
        std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& [score, at] : found) if (results.size() < 20) add(pages[at.first], pages[at.first].rows[at.second]);
        // Below them the commands of the page Shortcuts (#1275).
        const auto commands = settings::SearchCommands(typed, 10, [](std::string_view id) { return shortcutItem(id) >= 0; });
        const auto settingsFound = results.size();
        if (!commands.empty()) {
            PreferenceRow heading;
            heading.kind = Kind::Heading;
            heading.title = L"Commands";
            results.push_back(std::move(heading));
            targets.push_back({});
        }
        for (const auto& hit : commands) {
            const auto keys = shortcutFor(hit.command->id);
            PreferenceRow result;
            result.kind = Kind::Action;
            result.title = wide(std::string(hit.command->label));
            result.words = keys.empty() ? L"No keys" : keys;
            results.push_back(std::move(result));
            targets.push_back({ "shortcuts", "shortcuts-search", std::string(hit.command->id) });
        }
        const auto said = wide(settings::FoundText(settingsFound, commands.size()));
        // For a screen reader, once the typing stops.
        sayProblem(searchField, said);
        if (results.empty()) {
            PreferenceRow none;
            none.detail = said;
            results.push_back(std::move(none));
            targets.push_back({});
        }
        selectPage(-1);
    } else selectPage(int(current));
    build();
}

void PreferencesWindow::refresh()
{
    if (building) return;
    auto next = preferencePages(app);
    const auto page = pages.empty() ? std::string() : pages[current].id;
    std::vector<std::pair<Kind, std::string>> before, after;
    auto shape = [](const std::vector<PreferenceRow>& list, auto& out) {
        for (const auto& row : list) out.push_back({ row.kind, row.id + (row.detail.empty() ? "" : "+") + std::to_string(row.buttons.size()) });
    };
    if (!pages.empty()) shape(pages[current].rows, before);
    pages = std::move(next);
    markWrong();
    for (size_t i = 0; i < pages.size(); ++i) if (pages[i].id == page) current = i;
    current = std::min(current, pages.size() - 1);
    if (SendMessageW(list, LB_GETCOUNT, 0, 0) != LRESULT(pages.size())) {
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        for (const auto& one : pages) SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(one.title.c_str()));
        if (!searching) selectPage(int(current));
    }
    if (searching) return;
    shape(pages[current].rows, after);
    if (before == after && !controls.empty()) {
        fill();
        place();
        RedrawWindow(panel, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return;
    }
    // Another set of rows: the focus stays on the same one.
    std::string focused;
    int part = 0;
    for (const auto& one : controls)
        if (one.window == GetFocus() && one.row < before.size()) {
            focused = before[one.row].second;
            part = one.part;
        }
    const int keep = offset;
    build();
    scroll(keep);
    if (focused.empty()) return;
    for (size_t i = 0; i < after.size(); ++i)
        if (after[i].second.substr(0, after[i].second.find_first_of("+0123456789")) == focused.substr(0, focused.find_first_of("+0123456789")))
            if (auto control = find(i, part)) {
                SetFocus(control);
                return;
            }
    SetFocus(list);
}

void PreferencesWindow::commit(const Control& one, bool again)
{
    const auto row = rows()[one.row];
    const auto text = windowText(one.window);
    if ((text == row.text && !(row.wrong && again)) || !row.commit) return;
    if (auto reason = row.commit(text); !reason.empty()) wrong = { row.id, text, std::move(reason), true, again ? 0 : GetTickCount64() };
    else if (wrong.row == row.id) wrong = {};
    PostMessageW(hwnd, kRefresh, 0, 0);
}

void PreferencesWindow::markWrong()
{
    for (auto& page : pages)
        for (auto& row : page.rows)
            if (row.kind == Kind::Text && row.id == wrong.row && row.enabled) {
                row.text = wrong.typed;
                row.detail = wrong.reason;
                row.wrong = true;
            }
}

// After refresh(), which has put the sentence beside the field.
void PreferencesWindow::sayWrong()
{
    if (!wrong.say) return;
    wrong.say = false;
    for (size_t i = 0; i < rows().size(); ++i) {
        if (!rows()[i].wrong) continue;
        const auto field = find(i, Field);
        if (GetFocus() == field) reveal(field);
        MessageBeep(MB_ICONWARNING);
        sayProblem(find(i, Detail), wrong.reason);
    }
}

void PreferencesWindow::command(HWND control, int code)
{
    if (filling || building) return;
    const Control* found = nullptr;
    for (const auto& one : controls) if (one.window == control) found = &one;
    if (!found) return;
    const auto one = *found;
    // A copy: what it does may rebuild the rows.
    const auto row = rows()[one.row];
    wchar_t type[32] {};
    GetClassNameW(control, type, 32);
    const bool button = !_wcsicmp(type, L"Button"), combo = !_wcsicmp(type, L"ComboBox"), edit = !_wcsicmp(type, L"Edit"), box = !_wcsicmp(type, L"ListBox");
    if ((button && code == BN_SETFOCUS) || (combo && code == CBN_SETFOCUS) || (edit && code == EN_SETFOCUS) || (box && code == LBN_SETFOCUS)) {
        reveal(control);
        if (button) InvalidateRect(control, nullptr, FALSE);
        return;
    }
    if (button && code == BN_KILLFOCUS) InvalidateRect(control, nullptr, FALSE);
    if (edit && code == EN_KILLFOCUS) commit(one);
    if (combo && code == CBN_SELCHANGE) {
        const int chosen = int(SendMessageW(control, CB_GETCURSEL, 0, 0));
        if (chosen >= 0 && chosen != row.chosen && row.choose) {
            row.choose(chosen);
            PostMessageW(hwnd, kRefresh, 0, 0);
        }
    }
    if (box && code == LBN_SELCHANGE) {
        for (const auto& other : controls)
            if (other.row == one.row && other.part >= FirstButton && row.buttons[other.part - FirstButton].needsItem)
                EnableWindow(other.window, SendMessageW(control, LB_GETCURSEL, 0, 0) >= 0);
    }
    const int item = row.kind == Kind::List ? int(SendMessageW(find(one.row, Field), LB_GETCURSEL, 0, 0)) : -1;
    if (box && code == LBN_DBLCLK && item >= 0 && !row.buttons.empty())
        for (const auto& first : row.buttons)
            if (first.needsItem) {
                first.action(item);
                PostMessageW(hwnd, kRefresh, 0, 0);
                break;
            }
    if (button && (code == BN_CLICKED || code == BN_DBLCLK)) {
        if (searching && one.part == Field) {
            const auto target = targets[one.row];
            go(target.page, target.row, target.command);
            return;
        }
        if (row.kind == Kind::Toggle && row.toggle) row.toggle(SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED);
        else if (one.part >= FirstButton) {
            row.buttons[one.part - FirstButton].action(item);
            if (IsWindow(control) && GetActiveWindow() == hwnd) SetFocus(control);
        }
        PostMessageW(hwnd, kRefresh, 0, 0);
    }
}

// Check boxes are drawn as a row with a switch; they stay check boxes for
// the keyboard and screen readers. Search results are a row with an arrow.
LRESULT PreferencesWindow::custom(NMCUSTOMDRAW* draw)
{
    const auto control = draw->hdr.hwndFrom;
    const Control* found = nullptr;
    for (const auto& one : controls) if (one.window == control) found = &one;
    if (!found || found->part != Field) return CDRF_DODEFAULT;
    const auto& row = rows()[found->row];
    if (row.kind != Kind::Toggle && !searching) return CDRF_DODEFAULT;
    if (draw->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    RECT whole;
    GetClientRect(control, &whole);
    auto memory = CreateCompatibleDC(draw->hdc);
    auto bitmap = CreateCompatibleBitmap(draw->hdc, whole.right, whole.bottom);
    auto old = SelectObject(memory, bitmap);
    SetBkMode(memory, TRANSPARENT);
    const Painter painter { memory };
    painter.fill(whole, color.card);
    const bool hot = draw->uItemState & CDIS_HOT, focus = GetFocus() == control, enabled = IsWindowEnabled(control);
    if (hot || focus) painter.fill(whole, hot ? mix(color.card, color.ink, 5) : color.card, px(6));
    const auto ink = enabled ? color.ink : mix(color.card, color.soft, 55);
    auto words = [&](RECT r, HFONT face, COLORREF tint, const std::wstring& text) {
        SelectObject(memory, face);
        SetTextColor(memory, tint);
        DrawTextW(memory, text.c_str(), -1, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
    };
    if (searching) {
        const int line = textHeight(font, L"Ag", 1000);
        words({ px(8), px(6), whole.right - px(36), px(6) + line }, font, ink, row.title);
        words({ px(8), px(10) + line, whole.right - px(36), whole.bottom }, little, color.soft, row.words);
        painter.text({ whole.right - px(34), 0, whole.right - px(6), whole.bottom }, icons, color.soft, L"\uE76C");
    } else {
        words({ px(8), px(5), whole.right - px(68), whole.bottom }, font, ink, row.title);
        const int w = px(40), h = px(20), x = whole.right - px(8) - w, y = (whole.bottom - h) / 2;
        const bool on = SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
        // Drawn four times as large, for a smooth edge.
        RECT track { 0, 0, w * 4, h * 4 };
        auto large = CreateCompatibleDC(draw->hdc);
        auto canvas = CreateCompatibleBitmap(draw->hdc, w * 4, h * 4);
        auto former = SelectObject(large, canvas);
        const Painter big { large };
        const auto rim = enabled ? on ? color.accent : color.soft : mix(color.card, color.soft, 45);
        big.fill(track, hot ? mix(color.card, color.ink, 5) : color.card);
        big.fill(track, rim, h * 2);
        if (!on) {
            InflateRect(&track, -px(1) * 4 - 2, -px(1) * 4 - 2);
            big.fill(track, color.card, h * 2);
        }
        const int knob = px(12) * 4, inset = (h * 4 - knob) / 2;
        const int from = on ? w * 4 - inset - knob : inset;
        big.fill({ from, inset, from + knob, inset + knob }, on ? color.card : rim, knob / 2);
        SetStretchBltMode(memory, HALFTONE);
        SetBrushOrgEx(memory, 0, 0, nullptr);
        StretchBlt(memory, x, y, w, h, large, 0, 0, w * 4, h * 4, SRCCOPY);
        SelectObject(large, former);
        DeleteObject(canvas);
        DeleteDC(large);
    }
    if (focus) painter.frame(whole, color.accent, std::max(1, px(2)));
    BitBlt(draw->hdc, 0, 0, whole.right, whole.bottom, memory, 0, 0, SRCCOPY);
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    return CDRF_SKIPDEFAULT;
}

// The pages at the left, and the items of a row's list.
void PreferencesWindow::drawItem(const DRAWITEMSTRUCT& item)
{
    const bool side = item.hwndItem == list;
    const Painter painter { item.hDC };
    SetBkMode(item.hDC, TRANSPARENT);
    const auto back = side ? color.side : color.field;
    painter.fill(item.rcItem, back);
    if (item.itemID == UINT(-1)) return;
    const bool selected = item.itemState & ODS_SELECTED, focus = (item.itemState & ODS_FOCUS) && GetFocus() == item.hwndItem;
    auto r = item.rcItem;
    if (side) {
        if (item.itemID >= pages.size()) return;
        InflateRect(&r, -px(2), -px(2));
        if (selected) {
            painter.fill(r, color.over, px(6));
            painter.fill({ r.left, r.top + px(8), r.left + px(3), r.bottom - px(8) }, color.accent, px(1));
        }
        painter.text({ r.left + px(6), r.top, r.left + px(36), r.bottom }, icons, selected ? color.accent : color.soft, pages[item.itemID].glyph);
        painter.text({ r.left + px(42), r.top, r.right - px(4), r.bottom }, selected ? bold : font, color.ink, pages[item.itemID].title.c_str(), DT_LEFT);
        if (focus) painter.frame(r, color.accent, std::max(1, px(2)));
        return;
    }
    for (const auto& one : controls) {
        if (one.window != item.hwndItem || item.itemID >= rows()[one.row].items.size()) continue;
        if (selected) painter.fill(r, focus ? mix(color.field, color.accent, 35) : color.over);
        const auto& text = rows()[one.row].items[item.itemID];
        const auto tab = text.find(L'\t');
        const auto left = text.substr(0, tab), right = tab == text.npos ? std::wstring() : text.substr(tab + 1);
        int end = r.right - px(10);
        if (!right.empty()) {
            const int w = std::min<int>(painter.width(font, right), (r.right - r.left) / 2);
            painter.text({ end - w, r.top, end, r.bottom }, font, color.soft, right.c_str(), DT_RIGHT);
            end -= w + px(12);
        }
        painter.text({ r.left + px(10), r.top, end, r.bottom }, font, color.ink, left.c_str(), DT_LEFT);
    }
}

void PreferencesWindow::paint(HDC target)
{
    RECT client;
    GetClientRect(panel, &client);
    auto dc = CreateCompatibleDC(target);
    auto bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    auto old = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    const Painter painter { dc };
    painter.fill(client, color.back);
    const auto heading = searching ? L"Search results" : pages[current].title;
    painter.text({ px(28), px(20) - offset, client.right - px(28), px(60) - offset }, title, color.ink, heading.c_str(), DT_LEFT);
    for (auto card : cards) {
        OffsetRect(&card, 0, -offset);
        painter.fill(card, color.line, px(8));
        InflateRect(&card, -1, -1);
        painter.fill(card, color.card, px(8));
    }
    const auto& list = rows();
    for (size_t i = 0; i < rowRects.size() && i < list.size(); ++i) {
        auto r = rowRects[i];
        if (IsRectEmpty(&r)) continue;
        OffsetRect(&r, 0, -offset);
        if (i + 1 < list.size() && list[i + 1].kind != Kind::Heading) painter.fill({ r.left + px(16), r.bottom, r.right - px(16), r.bottom + 1 }, color.line);
        if (!marked.empty() && list[i].id == marked) {
            InflateRect(&r, -px(4), -px(4));
            painter.frame(r, color.accent, px(2));
        }
        if (list[i].kind == Kind::List && list[i].items.empty()) continue;
    }
    BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

bool PreferencesWindow::key(MSG& msg)
{
    if (msg.hwnd != hwnd && !IsChild(hwnd, msg.hwnd)) return false;
    if (msg.message == WM_KEYDOWN) {
        const bool ctrl = GetKeyState(VK_CONTROL) < 0;
        const auto focus = GetFocus();
        wchar_t type[32] {};
        if (focus) GetClassNameW(focus, type, 32);
        if (ctrl && msg.wParam == 'W') { SendMessageW(hwnd, WM_CLOSE, 0, 0); return true; }
        if (ctrl && msg.wParam == 'F') {
            SetFocus(searchField);
            SendMessageW(searchField, EM_SETSEL, 0, -1);
            return true;
        }
        if (ctrl && msg.wParam == VK_TAB && !searching) {
            const auto count = pages.size();
            go(pages[(current + (GetKeyState(VK_SHIFT) < 0 ? count - 1 : 1)) % count].id, {});
            return true;
        }
        const bool dropped = !_wcsicmp(type, L"ComboBox") && SendMessageW(focus, CB_GETDROPPEDSTATE, 0, 0);
        if (msg.wParam == VK_ESCAPE && !dropped) {
            if (searching) go(pages[current].id, {});
            else SendMessageW(hwnd, WM_CLOSE, 0, 0);
            return true;
        }
        if (msg.wParam == VK_RETURN && !dropped) {
            if (!_wcsicmp(type, L"Button")) SendMessageW(focus, BM_CLICK, 0, 0);
            else if (focus == searchField) {
                const auto first = std::ranges::find_if(targets, [](const Target& one) { return !one.page.empty(); });
                if (searching && first != targets.end()) {
                    const auto target = *first;
                    go(target.page, target.row, target.command);
                }
            } else for (const auto& one : std::vector(controls))
                if (one.window == focus && one.part == Field && rows()[one.row].kind == Kind::Text) commit(one, true);
            return true;
        }
        if (msg.wParam == VK_DOWN && focus == searchField && searching) {
            for (size_t i = 0; i < results.size(); ++i)
                if (auto first = find(i, Field)) {
                    SetFocus(first);
                    break;
                }
            return true;
        }
        if ((msg.wParam == VK_PRIOR || msg.wParam == VK_NEXT) && !_wcsicmp(type, L"Button")) {
            RECT client;
            GetClientRect(panel, &client);
            scroll(offset + (msg.wParam == VK_NEXT ? 1 : -1) * client.bottom * 4 / 5);
            return true;
        }
    }
    return IsDialogMessageW(hwnd, &msg);
}

LRESULT CALLBACK PreferencesWindow::comboProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    // The wheel scrolls the page, not a closed box's value.
    if (msg == WM_MOUSEWHEEL && !SendMessageW(hwnd, CB_GETDROPPEDSTATE, 0, 0))
        return SendMessageW(reinterpret_cast<PreferencesWindow*>(data)->panel, msg, w, l);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, comboProc, 1);
    return DefSubclassProc(hwnd, msg, w, l);
}

LRESULT CALLBACK PreferencesWindow::listProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<PreferencesWindow*>(data);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, listProc, 1);
    // At its end the page scrolls on.
    if (msg == WM_MOUSEWHEEL) {
        RECT client;
        GetClientRect(hwnd, &client);
        const auto count = SendMessageW(hwnd, LB_GETCOUNT, 0, 0), top = SendMessageW(hwnd, LB_GETTOPINDEX, 0, 0);
        const bool up = GET_WHEEL_DELTA_WPARAM(w) > 0;
        if (up ? !top : top + client.bottom / self.px(28) >= count) return SendMessageW(self.panel, msg, w, l);
    }
    const auto result = DefSubclassProc(hwnd, msg, w, l);
    // UI Automation selects without the message a click sends.
    if (msg == LB_SETCURSEL)
        PostMessageW(GetParent(hwnd), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd), LBN_SELCHANGE), reinterpret_cast<LPARAM>(hwnd));
    if (msg == WM_PAINT && !SendMessageW(hwnd, LB_GETCOUNT, 0, 0)) {
        for (const auto& one : self.controls)
            if (one.window == hwnd) {
                const auto& row = self.rows()[one.row];
                RECT client;
                GetClientRect(hwnd, &client);
                client.left += self.px(10);
                auto dc = GetDC(hwnd);
                SetBkMode(dc, TRANSPARENT);
                Painter { dc }.text(client, self.little, self.color.soft, row.empty.empty() ? L"None" : row.empty.c_str(), DT_LEFT);
                ReleaseDC(hwnd, dc);
            }
    }
    if (msg == WM_NCPAINT)
        if (auto dc = GetWindowDC(hwnd)) {
            RECT frame;
            GetWindowRect(hwnd, &frame);
            OffsetRect(&frame, -frame.left, -frame.top);
            Painter { dc }.frame(frame, mix(self.color.card, self.color.soft, 45), 1);
            ReleaseDC(hwnd, dc);
        }
    return result;
}

LRESULT PreferencesWindow::panelMessage(UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        auto dc = BeginPaint(panel, &ps);
        if (!pages.empty()) paint(dc);
        EndPaint(panel, &ps);
        return 0;
    }
    case WM_SIZE:
        if (!pages.empty() && !building) {
            place();
            // The labels too: moving one keeps its old line breaks.
            RedrawWindow(panel, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        }
        return 0;
    case WM_VSCROLL: {
        RECT client;
        GetClientRect(panel, &client);
        SCROLLINFO info { sizeof(info), SIF_TRACKPOS };
        GetScrollInfo(panel, SB_VERT, &info);
        switch (LOWORD(w)) {
        case SB_LINEUP: scroll(offset - px(40)); break;
        case SB_LINEDOWN: scroll(offset + px(40)); break;
        case SB_PAGEUP: scroll(offset - client.bottom * 4 / 5); break;
        case SB_PAGEDOWN: scroll(offset + client.bottom * 4 / 5); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: scroll(info.nTrackPos); break;
        }
        return 0;
    }
    case WM_GESTURENOTIFY:
        TouchPan::enable(panel);
        break;
    case WM_GESTURE:
        if (auto delta = pan.move(l)) {
            scroll(offset + *delta);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL: {
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        scroll(offset - GET_WHEEL_DELTA_WPARAM(w) * int(std::min(lines, 12u)) * px(20) / WHEEL_DELTA);
        return 0;
    }
    case WM_COMMAND: command(reinterpret_cast<HWND>(l), HIWORD(w)); return 0;
    case WM_NOTIFY:
        if (auto* header = reinterpret_cast<NMHDR*>(l); header->code == NM_CUSTOMDRAW) return custom(reinterpret_cast<NMCUSTOMDRAW*>(l));
        break;
    case WM_MEASUREITEM: reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight = px(28); return TRUE;
    case WM_DRAWITEM: drawItem(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: {
        const auto dc = reinterpret_cast<HDC>(w);
        const auto control = reinterpret_cast<HWND>(l);
        bool heading = false, detail = false, off = false;
        for (const auto& one : controls)
            if (one.window == control && one.row < rows().size()) {
                heading = rows()[one.row].kind == Kind::Heading;
                detail = one.part == Detail && !rows()[one.row].wrong;
                off = !rows()[one.row].enabled;
            }
        SetTextColor(dc, off ? mix(color.card, color.soft, 55) : detail ? color.soft : color.ink);
        SetBkColor(dc, heading ? color.back : color.card);
        return reinterpret_cast<LRESULT>(heading ? backBrush : cardBrush);
    }
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX:
        SetTextColor(reinterpret_cast<HDC>(w), color.ink);
        SetBkColor(reinterpret_cast<HDC>(w), color.field);
        return reinterpret_cast<LRESULT>(fieldBrush);
    }
    return DefWindowProcW(panel, msg, w, l);
}

LRESULT PreferencesWindow::message(UINT msg, WPARAM w, LPARAM l)
{
    auto instance = GetModuleHandleW(nullptr);
    switch (msg) {
    case WM_CREATE:
        // A hidden label names the field for screen readers.
        CreateWindowExW(0, L"STATIC", L"Search settings", WS_CHILD, 0, 0, 0, 0, hwnd, nullptr, instance, nullptr);
        searchField = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(INT_PTR(kSearch)), instance, nullptr);
        setCue(searchField, L"Search settings");
        CreateWindowExW(0, L"STATIC", L"Sections", WS_CHILD, 0, 0, 0, 0, hwnd, nullptr, instance, nullptr);
        list = CreateWindowExW(0, L"LISTBOX", L"Sections", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, 0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(INT_PTR(kPages)), instance, nullptr);
        SetWindowSubclass(list, sideProc, 1, reinterpret_cast<DWORD_PTR>(this));
        panel = CreateWindowExW(WS_EX_CONTROLPARENT, L"SummitPreferencesPanel", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(INT_PTR(kPanel)), instance, this);
        theme();
        layout();
        refresh();
        if (controls.empty()) build();
        return 0;
    case kRefresh:
        refresh();
        sayWrong();
        return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = { px(520), px(360) };
        return 0;
    case WM_SIZE: layout(); return 0;
    case WM_DPICHANGED: {
        dpi = HIWORD(w);
        const auto& r = *reinterpret_cast<RECT*>(l);
        theme();
        SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        build();
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    case WM_SETTINGCHANGE: case WM_THEMECHANGED: case WM_SYSCOLORCHANGE:
        if (panel && !pages.empty() && !(look == appearance())) {
            theme();
            build();
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        break;
    case WM_ACTIVATE:
        // Rows show what changed in other windows meanwhile.
        if (LOWORD(w) && !pages.empty()) PostMessageW(hwnd, kRefresh, 0, 0);
        else if (!LOWORD(w) && IsChild(hwnd, GetFocus())) kept = GetFocus();
        break;
    // Back from a dialog or another window: where the keys were.
    case WM_SETFOCUS: SetFocus(IsChild(hwnd, kept) && IsWindowEnabled(kept) && IsWindowVisible(kept) ? kept : searchField); return 0;
    case WM_ERASEBKGND: {
        RECT client;
        GetClientRect(hwnd, &client);
        Painter { reinterpret_cast<HDC>(w) }.fill(client, color.side);
        return 1;
    }
    case WM_MOUSEWHEEL: return SendMessageW(panel, msg, w, l);
    case WM_MEASUREITEM: reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight = px(36); return TRUE;
    case WM_DRAWITEM: drawItem(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_CTLCOLORLISTBOX: {
        static HBRUSH side;
        if (side) DeleteObject(side);
        side = CreateSolidBrush(color.side);
        return reinterpret_cast<LRESULT>(side);
    }
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(w), color.ink);
        SetBkColor(reinterpret_cast<HDC>(w), color.field);
        return reinterpret_cast<LRESULT>(fieldBrush);
    case WM_TIMER:
        if (w == kMarkTimer) {
            KillTimer(hwnd, kMarkTimer);
            marked.clear();
            InvalidateRect(panel, nullptr, FALSE);
        }
        return 0;
    case WM_COMMAND:
        if (reinterpret_cast<HWND>(l) == searchField && HIWORD(w) == EN_CHANGE && !filling) search();
        else if (reinterpret_cast<HWND>(l) == list && HIWORD(w) == LBN_SELCHANGE) {
            const auto chosen = SendMessageW(list, LB_GETCURSEL, 0, 0);
            // The click also ended an entry that is wrong: back to it, once.
            const auto left = std::exchange(wrong.left, 0);
            if (left && GetTickCount64() - left < 1000) go({}, wrong.row);
            else if (chosen >= 0 && size_t(chosen) < pages.size()) go(pages[chosen].id, {});
        } else if (reinterpret_cast<HWND>(l) == list) InvalidateRect(list, nullptr, FALSE);
        return 0;
    case WM_CLOSE: {
        // Text being typed counts; what is wrong with it is shown once.
        for (const auto& one : std::vector(controls))
            if (one.window == GetFocus() && one.part == Field && rows()[one.row].kind == Kind::Text) commit(one);
        if (wrong.say) return 0;
        // Windows leaves no window active when a screen reader used one of the
        // controls, which is then in front itself.
        const bool active = GetAncestor(GetForegroundWindow(), GA_ROOT) == hwnd;
        const auto back = cameFrom;
        DestroyWindow(hwnd); // this
        if (active && IsWindowVisible(back) && IsWindowEnabled(back)) SetForegroundWindow(back);
        return 0;
    }
    case WM_DESTROY:
        // Text being typed counts.
        for (const auto& one : std::vector(controls))
            if (one.window == GetFocus() && one.part == Field && rows()[one.row].kind == Kind::Text) commit(one);
        building = true;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

LRESULT CALLBACK PreferencesWindow::proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<PreferencesWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<PreferencesWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, w, l);
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        for (HGDIOBJ old : { HGDIOBJ(self->font), HGDIOBJ(self->bold), HGDIOBJ(self->little), HGDIOBJ(self->title), HGDIOBJ(self->icons), HGDIOBJ(self->backBrush), HGDIOBJ(self->cardBrush), HGDIOBJ(self->fieldBrush) })
            DeleteObject(old);
        window = nullptr;
        delete self;
        return 0;
    }
    return self->message(msg, w, l);
}

LRESULT CALLBACK PreferencesWindow::panelProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<PreferencesWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->panel = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<PreferencesWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->panelMessage(msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
}
}

void showPreferences(std::string_view page, std::string_view row)
{
    if (!window) {
        window = new PreferencesWindow(*Application::shared);
        if (!window->open()) {
            delete window;
            window = nullptr;
            return;
        }
    }
    // Not behind a small window that stays above others (#841).
    if (GetForegroundWindow() != window->hwnd)
        SetWindowPos(window->hwnd, Application::shared->frontIsAbove() ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    window->show(page, row);
}

void refreshPreferences() { if (window) PostMessageW(window->hwnd, kRefresh, 0, 0); }
HWND preferencesWindow() { return window ? window->hwnd : nullptr; }
bool preferencesMessage(MSG& msg) { return window && window->key(msg); }
}
