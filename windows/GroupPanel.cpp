#include "GroupPanel.h"
#include "MainThread.h"
#include "Menu.h"
#include "Paint.h"
#include "TabCards.h"
#include <commctrl.h>
#include <oleacc.h>
#include <uxtheme.h>
#include <windowsx.h>

namespace summit::win {
namespace {
constexpr wchar_t kPanel[] = L"SummitGroupPanel";
constexpr int kEdge = 10;
enum Part { Filter = 1, List };

// Lower case for the filter, as the language of Windows has it.
std::wstring folded(const std::wstring& text)
{
    std::wstring result(text.size(), L'\0');
    if (!text.empty()) LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_LOWERCASE | LCMAP_LINGUISTIC_CASING, text.data(), int(text.size()), result.data(), int(result.size()), nullptr, nullptr, 0);
    return result;
}

Window* windowOf(HWND hwnd)
{
    for (const auto& window : Application::shared->windows) if (window->hwnd == hwnd && !window->closing) return window.get();
    return nullptr;
}

void named(HWND control, const wchar_t* name)
{
    IAccPropServices* names = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(CAccPropServices), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IAccPropServices), reinterpret_cast<void**>(&names)))) return;
    static const GUID property = { 0x608d3df8, 0x8128, 0x4aa7, { 0xa4, 0x28, 0xf5, 0x5e, 0x49, 0x26, 0x72, 0x91 } }; // PROPID_ACC_NAME
    names->SetHwndPropStr(control, DWORD(OBJID_CLIENT), CHILDID_SELF, property, name);
    names->Release();
}
}

GroupPanel::GroupPanel(Window& window, int64_t item, bool focus) : fWindow(window), fItem(item), fFocus(focus)
{
    const auto title = window.strip.FindGroup(-item) ? window.groupName(-item) : window.folderName(-item);
    fHwnd = cardWindow(kPanel, title.c_str(), procedure, window.hwnd, this, WS_EX_CONTROLPARENT | (focus ? 0 : WS_EX_NOACTIVATE));
    if (!fHwnd) return;
    const auto instance = GetModuleHandleW(nullptr);
    fEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0, fHwnd, HMENU(INT_PTR(Filter)), instance, nullptr);
    fList = CreateWindowExW(0, L"LISTBOX", L"Tabs", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
        0, 0, 0, 0, fHwnd, HMENU(INT_PTR(List)), instance, nullptr);
    SendMessageW(fEdit, WM_SETFONT, WPARAM(window.font), FALSE);
    SendMessageW(fList, WM_SETFONT, WPARAM(window.font), FALSE);
    SendMessageW(fEdit, EM_SETCUEBANNER, TRUE, LPARAM(L"Filter tabs"));
    SendMessageW(fList, LB_SETITEMHEIGHT, 0, px(kRow));
    SetWindowTheme(fList, window.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    if (window.accessNamed) {
        named(fEdit, L"Filter tabs");
        named(fList, L"Tabs");
    }
    SetWindowSubclass(fEdit, childProcedure, 1, DWORD_PTR(this));
    SetWindowSubclass(fList, childProcedure, 1, DWORD_PTR(this));
    fill(window.tab() ? window.tab()->id : 0);
    ShowWindow(fHwnd, focus ? SW_SHOW : SW_SHOWNOACTIVATE);
    if (!focus) return;
    SetForegroundWindow(fHwnd);
    SetFocus(fEdit);
}

GroupPanel::~GroupPanel()
{
    auto window = std::exchange(fHwnd, nullptr);
    if (!window) return;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    RemoveWindowSubclass(fEdit, childProcedure, 1);
    RemoveWindowSubclass(fList, childProcedure, 1);
    DestroyWindow(window);
}

std::vector<int64_t> GroupPanel::ids() const
{
    return fWindow.strip.FindGroup(-fItem) ? fWindow.strip.Members(-fItem) : fWindow.strip.Pins(-fItem);
}

void GroupPanel::fill(int64_t chosen)
{
    const auto words = folded(windowText(fEdit));
    const auto first = words.find_first_not_of(L' '), last = words.find_last_not_of(L' ');
    const auto wanted = first == words.npos ? std::wstring() : words.substr(first, last - first + 1);
    fRows.clear();
    SendMessageW(fList, WM_SETREDRAW, FALSE, 0);
    SendMessageW(fList, LB_RESETCONTENT, 0, 0);
    for (auto id : ids()) {
        const auto* tab = fWindow.findTab(id);
        if (!tab) continue;
        const auto title = label(*tab);
        if (folded(title + L"\n" + wide(tab->record.url)).find(wanted) == std::wstring::npos) continue;
        fRows.push_back(id);
        // What a screen reader says.
        SendMessageW(fList, LB_ADDSTRING, 0, LPARAM((tab->unloaded() ? title + L", not loaded" : title).c_str()));
    }
    SendMessageW(fList, WM_SETREDRAW, TRUE, 0);
    const auto at = std::ranges::find(fRows, chosen);
    layout();
    choose(at != fRows.end() ? int(at - fRows.begin()) : 0, false);
}

void GroupPanel::layout()
{
    // As high as all its tabs need, also while the filter hides some: the
    // field stays where it is.
    const int rows = std::clamp(int(ids().size()), 1, kMostRows), edge = px(kEdge), width = px(kWidth);
    const int field = px(68), list = rows * px(kRow);
    RECT text { 0, 0, 100, 100 };
    auto dc = GetDC(fEdit);
    auto old = SelectObject(dc, fWindow.font);
    DrawTextW(dc, L"Ag", 2, &text, DT_CALCRECT | DT_SINGLELINE);
    SelectObject(dc, old);
    ReleaseDC(fEdit, dc);
    MoveWindow(fEdit, edge + px(8), px(36) + (px(30) - text.bottom) / 2, width - 2 * edge - px(16), text.bottom, TRUE);
    MoveWindow(fList, px(4), field + px(4), width - px(8), list, TRUE);
    ShowWindow(fList, fRows.empty() ? SW_HIDE : SW_SHOWNA);
    placeCard(fWindow, fHwnd, fItem, width, field + px(4) + list + px(6));
}

void GroupPanel::refresh()
{
    const auto now = ids();
    const auto* group = fWindow.strip.FindGroup(-fItem);
    if (now.empty() || (group && !group->collapsed)) {
        onMain([hwnd = fWindow.hwnd] { if (auto* window = windowOf(hwnd)) window->closePanel(); });
        return;
    }
    const auto row = int(SendMessageW(fList, LB_GETCURSEL, 0, 0));
    fill(row >= 0 && row < int(fRows.size()) ? fRows[size_t(row)] : 0);
}

void GroupPanel::changed(int64_t tab)
{
    if (std::ranges::find(fRows, tab) != fRows.end()) refresh();
}

void GroupPanel::choose(int row, bool say)
{
    if (row < 0 || row >= int(fRows.size())) return;
    SendMessageW(fList, LB_SETCURSEL, WPARAM(row), 0);
    InvalidateRect(fList, nullptr, FALSE);
    if (say)
        if (const auto* tab = fWindow.findTab(fRows[size_t(row)]))
            fWindow.announce(label(*tab) + L", " + std::to_wstring(row + 1) + L" of " + std::to_wstring(fRows.size()));
}

// Later: this is gone by then, and a list box still works on the click.
void GroupPanel::open(int row)
{
    if (row < 0 || row >= int(fRows.size())) return;
    onMain([hwnd = fWindow.hwnd, id = fRows[size_t(row)]] {
        auto* window = windowOf(hwnd);
        if (!window) return;
        window->closePanel();
        window->selectTab(id);
    });
}

// A pin in a folder has no tile: its menu is here.
void GroupPanel::menu(int row, POINT screen)
{
    if (row < 0 || row >= int(fRows.size())) return;
    onMain([hwnd = fWindow.hwnd, id = fRows[size_t(row)], screen] {
        auto* window = windowOf(hwnd);
        if (!window) return;
        window->closePanel();
        if (auto* tab = window->findTab(id)) window->tabMenu(*tab, screen);
    });
}

void GroupPanel::take()
{
    if (!fFocus) {
        fFocus = true;
        SetWindowLongPtrW(fHwnd, GWL_EXSTYLE, GetWindowLongPtrW(fHwnd, GWL_EXSTYLE) & ~LONG_PTR(WS_EX_NOACTIVATE));
        SetForegroundWindow(fHwnd);
    }
    SetFocus(fEdit);
}

bool GroupPanel::key(MSG& msg)
{
    auto root = GetAncestor(msg.hwnd, GA_ROOT);
    wchar_t name[32];
    if (!root || !GetClassNameW(root, name, 32) || std::wstring_view(name) != kPanel) return false;
    auto* self = reinterpret_cast<GroupPanel*>(GetWindowLongPtrW(root, GWLP_USERDATA));
    // Shift+F10 is a system key.
    if (self && (msg.message == WM_KEYDOWN || (msg.message == WM_SYSKEYDOWN && msg.wParam == VK_F10)) && self->pressed(unsigned(msg.wParam))) return true;
    return IsDialogMessageW(root, &msg);
}

bool GroupPanel::pressed(unsigned key)
{
    const int count = int(fRows.size()), row = int(SendMessageW(fList, LB_GETCURSEL, 0, 0));
    const bool typing = GetFocus() == fEdit;
    switch (key) {
    case VK_ESCAPE: PostMessageW(fHwnd, WM_CLOSE, 0, 0); return true;
    case VK_RETURN: open(row); return true;
    case VK_DOWN: choose(std::min(row + 1, count - 1), true); return true;
    case VK_UP: choose(std::max(row - 1, 0), true); return true;
    case VK_NEXT: choose(std::min(row + 8, count - 1), true); return true;
    case VK_PRIOR: choose(std::max(row - 8, 0), true); return true;
    case VK_HOME: case VK_END:
        if (typing) return false;
        choose(key == VK_HOME ? 0 : count - 1, true);
        return true;
    case VK_APPS: break;
    case VK_F10:
        if (GetKeyState(VK_SHIFT) >= 0) return false;
        break;
    default: return false;
    }
    RECT place {};
    SendMessageW(fList, LB_GETITEMRECT, WPARAM(std::max(row, 0)), LPARAM(&place));
    POINT point { place.left + px(24), place.bottom };
    ClientToScreen(fList, &point);
    menu(row, point);
    return true;
}

LRESULT CALLBACK GroupPanel::childProcedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& self = *reinterpret_cast<GroupPanel*>(data);
    if (hwnd == self.fEdit) {
        if (msg == WM_LBUTTONDOWN && !self.fFocus) self.take();
        return DefSubclassProc(hwnd, msg, w, l);
    }
    auto row = [&] {
        const auto at = DWORD(SendMessageW(hwnd, LB_ITEMFROMPOINT, 0, MAKELPARAM(GET_X_LPARAM(l), GET_Y_LPARAM(l))));
        return HIWORD(at) ? -1 : int(LOWORD(at));
    };
    switch (msg) {
    case WM_MOUSEMOVE:
        if (const int over = row(); over >= 0 && over != int(SendMessageW(hwnd, LB_GETCURSEL, 0, 0))) self.choose(over, false);
        return 0;
    // A click opens a tab, as in a menu.
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: return 0;
    case WM_LBUTTONUP: self.open(row()); return 0;
    case WM_RBUTTONUP: {
        POINT point { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ClientToScreen(hwnd, &point);
        self.menu(row(), point);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT client;
        GetClientRect(hwnd, &client);
        Painter { reinterpret_cast<HDC>(w) }.fill(client, self.fWindow.colors().bar);
        return 1;
    }
    }
    return DefSubclassProc(hwnd, msg, w, l);
}

LRESULT CALLBACK GroupPanel::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<GroupPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || self->fHwnd != hwnd) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT GroupPanel::handle(UINT msg, WPARAM w, LPARAM l)
{
    auto& window = fWindow;
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_MEASUREITEM: reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight = px(kRow); return TRUE;
    case WM_DRAWITEM: paintRow(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_CTLCOLOREDIT: {
        const auto color = window.colors();
        SetTextColor(HDC(w), color.ink);
        SetBkColor(HDC(w), color.input);
        SetDCBrushColor(HDC(w), color.input);
        return LRESULT(GetStockObject(DC_BRUSH));
    }
    case WM_CTLCOLORLISTBOX:
        SetDCBrushColor(HDC(w), window.colors().bar);
        return LRESULT(GetStockObject(DC_BRUSH));
    case WM_MOUSEACTIVATE: return fFocus ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_LBUTTONDOWN: take(); return 0;
    case WM_COMMAND:
        if (LOWORD(w) == Filter && HIWORD(w) == EN_CHANGE) {
            fill(0);
            InvalidateRect(fHwnd, nullptr, FALSE);
            if (fRows.empty()) window.announce(L"No tabs found");
        } else if (LOWORD(w) == IDCANCEL) window.closePanel(); // this
        return 0;
    case WM_TIMER:
        KillTimer(fHwnd, w);
        if (GetActiveWindow() != fHwnd) PostMessageW(fHwnd, WM_CLOSE, 0, 0);
        return 0;
    case WM_ACTIVATE:
        if (!fFocus) break;
        if (LOWORD(w)) {
            SendMessageW(window.hwnd, WM_NCACTIVATE, TRUE, 0);
            break;
        }
        // A screen reader that moves the focus takes it away for a moment.
        SetTimer(fHwnd, 1, 120, nullptr);
        return 0;
    case WM_CLOSE: window.closePanel(); return 0; // this
    }
    return DefWindowProcW(fHwnd, msg, w, l);
}

void GroupPanel::paint()
{
    buffered(fHwnd, [this](HDC dc, const RECT& client) {
        const auto color = fWindow.colors();
        const Painter painter { dc };
        const int edge = px(kEdge);
        painter.fill(client, color.bar);
        painter.text({ edge, px(8), client.right - edge, px(32) }, fWindow.font, color.ink, windowText(fHwnd).c_str(), DT_LEFT);
        painter.fill({ edge, px(36), client.right - edge, px(66) }, color.input, px(6));
        if (fRows.empty()) painter.text({ edge, px(72), client.right - edge, px(72 + kRow) }, fWindow.smallFont, color.soft, L"No tabs found");
        painter.frame(client, mix(color.bar, color.ink, 22), 1);
    });
}

void GroupPanel::paintRow(const DRAWITEMSTRUCT& item)
{
    const auto color = fWindow.colors();
    const Painter painter { item.hDC };
    const RECT area = item.rcItem;
    painter.fill(area, color.bar);
    if (item.itemID >= fRows.size()) return;
    auto* tab = fWindow.findTab(fRows[item.itemID]);
    if (!tab) return;
    const bool here = fWindow.tab() == tab;
    SetBkMode(item.hDC, TRANSPARENT);
    if (item.itemState & ODS_SELECTED) painter.fill({ area.left + px(2), area.top + 1, area.right - px(2), area.bottom - 1 }, color.over, px(6));
    if (here) painter.fill({ area.left + px(2), area.top + px(6), area.left + px(5), area.bottom - px(6) }, color.accent, px(1));
    const int size = px(16), x = area.left + px(10), y = (area.top + area.bottom - size) / 2;
    if (auto bitmap = icon(*tab, size)) painter.icon(bitmap, size, x, y, tab->unloaded() ? 110 : 255);
    else painter.text({ x - px(2), y, x + size + px(2), y + size }, fWindow.icons, color.soft, L"\uE80F");
    painter.text({ x + size + px(8), area.top, area.right - px(8), area.bottom }, fWindow.smallFont, here ? color.ink : tab->unloaded() ? mix(color.ink, color.bar, 35) : color.ink,
        label(*tab).c_str(), DT_LEFT);
}

// ---- The window's side ----

void Window::panelHover(int64_t key)
{
    if (panel && panel->focused()) return;
    const auto* group = key < 0 ? strip.FindGroup(-key) : nullptr;
    const bool has = key < 0 && !drag.key && (group ? group->collapsed : strip.FindFolder(-key) != nullptr);
    if (panel && panel->item() == key) KillTimer(hwnd, panelTimer);
    else if (has || panel) SetTimer(hwnd, panelTimer, panel ? GroupPanel::kLeave : GroupPanel::kHover, nullptr);
    else KillTimer(hwnd, panelTimer);
}

void Window::panelDue()
{
    KillTimer(hwnd, panelTimer);
    if (panel && panel->focused()) return;
    POINT point;
    GetCursorPos(&point);
    const auto under = WindowFromPoint(point);
    ScreenToClient(hwnd, &point);
    const auto* item = under == hwnd ? stripHit(point) : nullptr;
    if (panel) {
        if (GetAncestor(under, GA_ROOT) == panel->hwnd() || (item && item->key == panel->item())) {
            SetTimer(hwnd, panelTimer, GroupPanel::kLeave, nullptr);
            return;
        }
        closePanel();
    }
    if (!item || item->key > 0 || drag.key) return;
    const auto* group = strip.FindGroup(-item->key);
    if (group && !group->collapsed) return;
    // Not over a window in front, nor behind a menu.
    GUITHREADINFO thread { sizeof(thread) };
    if (GetForegroundWindow() != hwnd || !GetGUIThreadInfo(GetCurrentThreadId(), &thread) || thread.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE)) return;
    openPanel(item->key, false);
    if (panel) SetTimer(hwnd, panelTimer, GroupPanel::kLeave, nullptr);
}

void Window::openPanel(int64_t key, bool focus)
{
    closeCard();
    if (key >= 0 || (!strip.FindGroup(-key) && !strip.FindFolder(-key))) return;
    panel = std::make_unique<GroupPanel>(*this, key, focus);
}

void Window::closePanel()
{
    KillTimer(hwnd, panelTimer);
    if (!panel) return;
    const bool back = panel->focused() && GetForegroundWindow() == panel->hwnd();
    const auto item = panel->item();
    panel.reset();
    if (back) focusChrome(true, item);
}
}
