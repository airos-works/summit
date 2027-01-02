#include "TabCards.h"
#include "GroupPanel.h"
#include "MediaPanel.h"
#include "Menu.h"
#include "Paint.h"
#include "core/EnergySaver.h"
#include "core/Shortcuts.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <oleacc.h>
#include <windowsx.h>
#include <WebKit/WKPagePrivate.h>

namespace summit::win {
namespace {
constexpr wchar_t kCard[] = L"SummitTabCard", kSwitcher[] = L"SummitTabSwitcher";
constexpr int kEdge = 12, kCardWidth = 300;
constexpr int kTile = 208, kTileHeight = 170, kGap = 6;
constexpr size_t kMostPictures = 8 * 1024 * 1024 / (PagePictures::kWidth * PagePictures::kHeight * 4);

// The engine paints the part of a page asked for, in its web process (#711).
// Older engine builds do not have it: the cards then have no pictures.
using TakeSnapshot = void (*)(WKPageRef, int x, int y, int width, int height, void*, void (*)(const uint8_t*, int, int, int, void*));
TakeSnapshot takeSnapshot()
{
    static const auto call = [] {
        HMODULE engine = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
        return engine ? reinterpret_cast<TakeSnapshot>(GetProcAddress(engine, "WKSummitTakeSnapshot")) : nullptr;
    }();
    return call;
}

struct Asked {
    int64_t tab;
    std::string url;
};

void drawPicture(HDC dc, const RECT& r, HBITMAP image)
{
    auto source = CreateCompatibleDC(dc);
    auto old = SelectObject(source, image);
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, source, 0, 0, PagePictures::kWidth, PagePictures::kHeight, SRCCOPY);
    SelectObject(source, old);
    DeleteDC(source);
}

// A page's picture, or its site's icon in the middle of the place for it.
void drawPage(const Painter& painter, const Window& window, Tab& tab, RECT r)
{
    const auto color = window.colors();
    if (auto image = window.app.pictures ? window.app.pictures->find(tab) : nullptr) drawPicture(painter.dc, r, image);
    else {
        painter.fill(r, color.input);
        const int size = window.px(32);
        if (auto mark = icon(tab, size)) painter.icon(mark, size, (r.left + r.right - size) / 2, (r.top + r.bottom - size) / 2);
    }
    painter.frame(r, mix(color.bar, color.ink, 18), 1);
}
}

HWND cardWindow(const wchar_t* name, const wchar_t* title, WNDPROC procedure, HWND owner, void* self, DWORD extra)
{
    WNDCLASSW type {};
    type.style = CS_DROPSHADOW;
    type.lpfnWndProc = procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = name;
    RegisterClassW(&type); // Fails, harmlessly, after the first time.
    auto hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | extra, name, title, WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, owner, nullptr, type.hInstance, self);
    const DWORD corner = 2; // DWMWCP_ROUND, Windows 11
    if (hwnd) DwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));
    return hwnd;
}

// Below its item, beside it with vertical tabs, never over the strip.
void placeCard(Window& window, HWND card, int64_t key, int width, int height)
{
    const StripItem* at = nullptr;
    for (const auto& item : window.stripItems) if (item.key == key) at = &item;
    RECT strip = window.vertical() ? window.sideRect : window.stripRect;
    RECT from = at ? at->rect : strip;
    MapWindowPoints(window.hwnd, nullptr, reinterpret_cast<POINT*>(&strip), 2);
    MapWindowPoints(window.hwnd, nullptr, reinterpret_cast<POINT*>(&from), 2);
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromRect(&from, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    const int gap = window.px(4);
    POINT corner;
    if (window.vertical()) {
        const LONG before = strip.left - gap - width, after = strip.right + gap;
        if (window.sideOnRight()) corner.x = before >= work.left ? before : std::min(after, work.right - width);
        else corner.x = after + width <= work.right ? after : std::max(work.left, before);
        corner.y = std::clamp(from.top, work.top, std::max(work.top, work.bottom - height));
    } else {
        corner.x = std::clamp(from.left, work.left, std::max(work.left, work.right - width));
        corner.y = strip.bottom + gap;
        if (corner.y + height > work.bottom) corner.y = std::max(work.top, strip.top - gap - height);
    }
    SetWindowPos(card, nullptr, corner.x, corner.y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(card, nullptr, FALSE);
}

// ---- Pictures ----

bool PagePictures::possible(const Tab& tab)
{
    return takeSnapshot() && !tab.unrecorded() && !tab.failed && !tab.record.url.empty() && tab.record.url != "summit:home";
}

HBITMAP PagePictures::find(const Tab& tab) const
{
    const auto found = fPictures.find(tab.id);
    return found != fPictures.end() && !tab.unrecorded() && found->second.url == tab.record.url ? found->second.image : nullptr;
}

void PagePictures::ask(Tab& tab)
{
    if (!possible(tab) || !tab.page || tab.loading || !tab.child) return;
    auto& picture = fPictures[tab.id];
    const auto now = GetTickCount64();
    if ((picture.asked && now - picture.asked < 3000) || (picture.url == tab.record.url && picture.image && now - picture.taken < 10000)) return;
    RECT client {};
    GetClientRect(tab.child, &client);
    const int width = MulDiv(client.right, 96, tab.window.dpi);
    if (width <= 0) return;
    picture.asked = now;
    takeSnapshot()(tab.page, 0, 0, width, width * kHeight / kWidth, new Asked { tab.id, tab.record.url }, taken);
}

void PagePictures::taken(const uint8_t* pixels, int width, int height, int stride, void* context)
{
    const std::unique_ptr<Asked> asked(static_cast<Asked*>(context));
    auto* tab = tabWithID(asked->tab);
    auto* app = Application::shared;
    if (!app || !app->pictures || !tab || tab->record.url != asked->url || tab->unrecorded()) return;
    auto& all = app->pictures->fPictures;
    auto& picture = all[asked->tab];
    picture.asked = 0;
    if (!pixels || width <= 0 || height <= 0 || stride < width * 4) return;
    // Smaller, once; the pixels are the engine's and gone after this.
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), stride / 4, -height, 1, 32, BI_RGB };
    auto screen = GetDC(nullptr);
    auto dc = CreateCompatibleDC(screen);
    auto image = CreateCompatibleBitmap(screen, kWidth, kHeight);
    auto old = SelectObject(dc, image);
    RECT whole { 0, 0, kWidth, kHeight };
    FillRect(dc, &whole, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchDIBits(dc, 0, 0, kWidth, std::min(kHeight, MulDiv(height, kWidth, width)), 0, 0, width, height, pixels, &info, DIB_RGB_COLORS, SRCCOPY);
    SelectObject(dc, old);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    if (picture.image) DeleteObject(picture.image);
    picture = { asked->url, image, GetTickCount64(), 0 };
    for (auto& window : app->windows)
        if (auto* current = window->tab(); current && current->mirror && current->id == asked->tab)
            window->invalidate();
    // The oldest go first, and those of closed tabs.
    std::erase_if(all, [](auto& each) {
        if (tabWithID(each.first)) return false;
        if (each.second.image) DeleteObject(each.second.image);
        return true;
    });
    while (all.size() > kMostPictures) {
        const auto oldest = std::ranges::min_element(all, {}, [](const auto& each) { return each.second.taken; });
        if (oldest->second.image) DeleteObject(oldest->second.image);
        all.erase(oldest);
    }
    tab->window.cardChanged(tab->id);
}

void PagePictures::forget()
{
    for (auto& [id, picture] : fPictures) if (picture.image) DeleteObject(picture.image);
    fPictures.clear();
}

// ---- The card of a tab ----

TabCard::TabCard(Window& window, Tab& tab, bool focus) : fWindow(window), fTab(tab.id), fFocus(focus)
{
    fHwnd = cardWindow(kCard, L"Tab", procedure, window.hwnd, this, WS_EX_CONTROLPARENT | (focus ? 0 : WS_EX_NOACTIVATE));
    if (!fHwnd) return;
    auto button = [&](Part part) {
        return CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, fHwnd, HMENU(INT_PTR(part)), GetModuleHandleW(nullptr), nullptr);
    };
    fPlay = button(Play);
    fTime = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS | TBS_BOTH, 0, 0, 0, 0, fHwnd, HMENU(INT_PTR(Time)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(fTime, TBM_SETRANGE, FALSE, MAKELPARAM(0, 1000));
    SendMessageW(fTime, TBM_SETPAGESIZE, 0, 50);
    fPin = button(Pin);
    fMute = button(Mute);
    show(tab);
    if (!focus) return;
    SetForegroundWindow(fHwnd);
    SetFocus(fPin);
}

TabCard::~TabCard()
{
    auto window = std::exchange(fHwnd, nullptr);
    if (!window) return;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    DestroyWindow(window);
}

bool TabCard::key(MSG& msg)
{
    auto root = GetAncestor(msg.hwnd, GA_ROOT);
    wchar_t name[32];
    if (!root || !GetClassNameW(root, name, 32) || std::wstring_view(name) != kCard) return false;
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && (SendMessageW(msg.hwnd, WM_GETDLGCODE, 0, 0) & DLGC_BUTTON)) {
        SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
        return true;
    }
    return IsDialogMessageW(root, &msg);
}

void TabCard::show(Tab& tab)
{
    fTab = tab.id;
    if (fWindow.app.pictures && !fWindow.onScreen(tab)) fWindow.app.pictures->ask(tab);
    refresh();
    SetTimer(fHwnd, 1, 2000, nullptr); // the memory
    SetTimer(fHwnd, 3, 1000, nullptr); // the player
    if (plays(tab)) MediaPanel::ask(tab);
    ShowWindow(fHwnd, fFocus ? SW_SHOW : SW_SHOWNOACTIVATE);
}

bool TabCard::plays(const Tab& tab) { return tab.page && !tab.failed && (tab.audible || tab.media.known); }

// A click on the card of a tab under the pointer leaves the keyboard where it was.
void TabCard::backToPage()
{
    if (!fFocus && fWindow.tab()) SetFocus(fWindow.tab()->child ? fWindow.tab()->keys() : fWindow.hwnd);
}

std::wstring TabCard::state(const Tab& tab) const
{
    std::vector<std::wstring> parts;
    if (auto words = containerWords(tab); !words.empty()) {
        words[0] = towupper(words[0]);
        parts.push_back(words);
    }
    if (tab.unloaded()) parts.push_back(L"Unloaded");
    if (const auto kinds = tab.captureKinds()) parts.push_back(kinds & 2 ? L"Uses the camera" : kinds & 1 ? L"Uses the microphone" : L"Shares the screen");
    if (tab.audible) parts.push_back(tab.muted ? L"Playing, muted" : L"Playing sound");
    else if (tab.muted) parts.push_back(L"Muted");
    if (tab.page)
        if (const auto pid = WKPageGetProcessIdentifier(tab.page); const auto bytes = processMemory(DWORD(pid))) {
            int sharing = -1;
            for (const auto& window : fWindow.app.windows)
                for (const auto& other : window->tabs) sharing += other->page && WKPageGetProcessIdentifier(other->page) == pid;
            parts.push_back(L"Memory: " + wide(energy::MemoryText(int64_t(bytes)))
                + (sharing > 0 ? L" with " + std::to_wstring(sharing) + (sharing == 1 ? L" other tab" : L" other tabs") : L""));
        }
    std::wstring text;
    for (const auto& part : parts) text += (text.empty() ? L"" : L"  ·  ") + part;
    return text;
}

void TabCard::refresh()
{
    const auto* tab = fWindow.findTab(fTab);
    if (!tab || !fHwnd) return;
    const auto* place = fWindow.strip.Find(fTab);
    auto name = [](HWND button, const wchar_t* text) {
        if (windowText(button) == text) return;
        SetWindowTextW(button, text);
        InvalidateRect(button, nullptr, FALSE);
    };
    name(fPin, place && place->pinned ? L"Unpin tab" : L"Pin tab");
    name(fMute, tab->muted ? L"Unmute tab" : L"Mute tab");
    const auto& media = tab->media;
    const auto title = media.title.empty() ? label(*tab) : media.title;
    name(fPlay, ((media.paused ? L"Play " : L"Pause ") + title).c_str());
    name(fTime, (L"Position in " + title).c_str());
    EnableWindow(fPlay, media.known);
    // Not under a hand that moves it.
    if (GetCapture() != fTime && media.duration > 0) SendMessageW(fTime, TBM_SETPOS, TRUE, LPARAM(1000 * std::clamp(media.time / media.duration, 0., 1.)));
    // Its name is all it says, for a screen reader.
    const auto address = wide(DisplayAddress(tab->record.url)), more = state(*tab);
    auto all = label(*tab);
    if (!address.empty()) all += L", " + address;
    if (!more.empty()) all += L", " + more;
    SetWindowTextW(fHwnd, all.c_str());
    layout();
}

void TabCard::layout()
{
    auto* tab = fWindow.findTab(fTab);
    if (!tab) return;
    const int width = px(kCardWidth), edge = px(kEdge);
    int y = px(62);
    // A page on the screen needs no picture of it.
    const bool pictured = !fWindow.onScreen(*tab) && PagePictures::possible(*tab) && (tab->page || (fWindow.app.pictures && fWindow.app.pictures->find(*tab)));
    fPicture = {};
    if (pictured) {
        const int inner = width - 2 * edge;
        fPicture = { edge, y, width - edge, y + inner * PagePictures::kHeight / PagePictures::kWidth };
        y = fPicture.bottom + px(8);
    }
    fState = {};
    if (!state(*tab).empty()) {
        fState = { edge, y, width - edge, y + px(20) };
        y = fState.bottom + px(6);
    }
    const bool player = plays(*tab), moves = player && tab->media.seekable && tab->media.duration > 0;
    fClock = {};
    if (player) {
        MoveWindow(fPlay, edge, y, px(32), px(30), TRUE);
        fClock = { edge + px(40), y, width - edge, y + px(30) };
        if (moves) {
            const int clock = px(tab->media.duration >= 3600 ? 104 : 78);
            fClock.left = width - edge - clock;
            MoveWindow(fTime, edge + px(36), y + px(3), fClock.left - edge - px(36), px(24), TRUE);
        }
        y += px(36);
    }
    for (const auto& [part, shown] : { std::pair { fPlay, player }, { fTime, moves } })
        if (bool(GetWindowLongPtrW(part, GWL_STYLE) & WS_VISIBLE) != shown) ShowWindow(part, shown ? SW_SHOWNA : SW_HIDE);
    const int half = (width - 2 * edge - px(6)) / 2;
    MoveWindow(fPin, edge, y, half, px(30), TRUE);
    MoveWindow(fMute, edge + half + px(6), y, half, px(30), TRUE);
    const int height = y + px(30) + edge;
    placeCard(fWindow, fHwnd, fTab, width, height);
}

void TabCard::paint()
{
    buffered(fHwnd, [this](HDC dc, const RECT& client) {
        const auto color = fWindow.colors();
        const Painter painter { dc };
        painter.fill(client, color.bar);
        if (auto* tab = fWindow.findTab(fTab)) {
            const int edge = px(kEdge);
            painter.text({ edge, px(10), client.right - edge, px(32) }, fWindow.font, color.ink, label(*tab).c_str(), DT_LEFT);
            painter.text({ edge, px(33), client.right - edge, px(52) }, fWindow.smallFont, color.soft, wide(DisplayAddress(tab->record.url)).c_str(), DT_LEFT);
            if (!IsRectEmpty(&fPicture)) drawPage(painter, fWindow, *tab, fPicture);
            if (!IsRectEmpty(&fState)) painter.text(fState, fWindow.smallFont, color.soft, state(*tab).c_str(), DT_LEFT);
            if (const auto& media = tab->media; !IsRectEmpty(&fClock) && media.known) {
                const bool moves = media.seekable && media.duration > 0;
                painter.text(fClock, fWindow.smallFont, color.soft, moves ? (clockText(media.time) + L" / " + clockText(media.duration)).c_str() : media.duration < 0 ? L"Live" : L"", moves ? DT_RIGHT : DT_LEFT);
            }
        }
        painter.frame(client, mix(color.bar, color.ink, 22), 1);
    });
}

void TabCard::paintButton(const DRAWITEMSTRUCT& item)
{
    const auto color = fWindow.colors();
    const Painter painter { item.hDC };
    POINT point;
    GetCursorPos(&point);
    const bool over = WindowFromPoint(point) == item.hwndItem, down = item.itemState & ODS_SELECTED;
    painter.fill(item.rcItem, color.bar);
    painter.fill(item.rcItem, down ? mix(color.bar, color.ink, 20) : over ? color.over : color.input, px(5));
    SetBkMode(item.hDC, TRANSPARENT);
    const auto* tab = fWindow.findTab(fTab);
    if (item.CtlID == Play) painter.text(item.rcItem, fWindow.icons, item.itemState & ODS_DISABLED ? color.faint : color.accent, tab && tab->media.paused ? L"\uE768" : L"\uE769");
    else painter.text(item.rcItem, fWindow.font, color.ink, windowText(item.hwndItem).c_str());
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) painter.frame(item.rcItem, color.accent, px(2));
}

LRESULT CALLBACK TabCard::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<TabCard*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || self->fHwnd != hwnd) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT TabCard::handle(UINT msg, WPARAM w, LPARAM l)
{
    auto& window = fWindow;
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_DRAWITEM: paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_MOUSEACTIVATE: return fFocus ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_SETCURSOR:
        InvalidateRect(fPin, nullptr, FALSE);
        InvalidateRect(fMute, nullptr, FALSE);
        InvalidateRect(fPlay, nullptr, FALSE);
        break;
    case WM_CTLCOLORSTATIC:
        SetDCBrushColor(HDC(w), window.colors().bar);
        return LRESULT(GetStockObject(DC_BRUSH));
    case WM_HSCROLL:
        // A seek waits for the end of the drag.
        if (auto* tab = window.findTab(fTab); tab && HWND(l) == fTime) {
            if (LOWORD(w) != TB_THUMBTRACK && LOWORD(w) != TB_ENDTRACK) MediaPanel::ask(*tab, "seek", int(SendMessageW(fTime, TBM_GETPOS, 0, 0)) * 10);
            if (LOWORD(w) == TB_ENDTRACK) backToPage();
        }
        return 0;
    case WM_TIMER:
        if (w == 2) {
            KillTimer(fHwnd, 2);
            if (GetActiveWindow() != fHwnd) PostMessageW(fHwnd, WM_CLOSE, 0, 0);
        } else if (w == 3) {
            if (auto* tab = window.findTab(fTab); tab && plays(*tab)) MediaPanel::ask(*tab);
        } else refresh();
        return 0;
    case WM_COMMAND: {
        auto* tab = window.findTab(fTab);
        if (LOWORD(w) == IDCANCEL || !tab) {
            window.closeCard(); // this
            return 0;
        }
        if (HIWORD(w) != BN_CLICKED) return 0;
        if (LOWORD(w) == Mute) {
            window.mute(*tab, !tab->muted);
            refresh();
            backToPage();
        } else if (LOWORD(w) == Play) {
            MediaPanel::ask(*tab, tab->media.paused ? "play" : "pause");
            backToPage();
        } else if (LOWORD(w) == Pin) {
            const auto* place = window.strip.Find(fTab);
            const auto id = fTab;
            const bool pinned = place && place->pinned;
            window.closeCard(); // this: the tab moves away
            window.pin(*window.findTab(id), !pinned);
        }
        return 0;
    }
    case WM_ACTIVATE:
        if (!fFocus) break;
        if (LOWORD(w)) SendMessageW(window.hwnd, WM_NCACTIVATE, TRUE, 0);
        // A screen reader that moves the focus takes it away for a moment.
        else SetTimer(fHwnd, 2, 120, nullptr);
        return 0;
    case WM_CLOSE:
        window.closeCard(); // this
        return 0;
    }
    return DefWindowProcW(fHwnd, msg, w, l);
}

// ---- The switcher ----

TabSwitcher::TabSwitcher(Window& window) : fWindow(window)
{
    fHwnd = cardWindow(kSwitcher, L"Tabs", procedure, window.hwnd, this, WS_EX_NOACTIVATE);
    refresh();
    if (fHwnd) ShowWindow(fHwnd, SW_SHOWNOACTIVATE);
}

TabSwitcher::~TabSwitcher()
{
    auto window = std::exchange(fHwnd, nullptr);
    if (!window) return;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    DestroyWindow(window);
}

// The page of cards the chosen one is on.
size_t TabSwitcher::first() const
{
    const auto& order = fWindow.cycle.Order();
    const auto at = size_t(std::ranges::find(order, fWindow.cycle.Current()) - order.begin());
    const auto most = size_t(fColumns * fRows);
    return at < order.size() ? at / most * most : 0;
}

RECT TabSwitcher::place(size_t slot) const
{
    const int x = px(kEdge) + int(slot % size_t(fColumns)) * px(kTile + kGap), y = px(kEdge) + int(slot / size_t(fColumns)) * px(kTileHeight + kGap);
    return { x, y, x + px(kTile), y + px(kTileHeight) };
}

void TabSwitcher::refresh()
{
    if (!fHwnd) return;
    const auto& order = fWindow.cycle.Order();
    RECT owner {};
    GetWindowRect(fWindow.hwnd, &owner);
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromWindow(fWindow.hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    const int room = std::min<int>(std::max<int>(owner.right - owner.left, px(480)), work.right - work.left) - 2 * px(kEdge);
    const int count = std::max<int>(1, int(order.size()));
    fColumns = std::clamp(std::min(room / px(kTile + kGap), 5), 1, count);
    fRows = std::clamp((count + fColumns - 1) / fColumns, 1, std::max(1, std::min(2, int(work.bottom - work.top - 2 * px(kEdge)) / px(kTileHeight + kGap))));
    const int width = 2 * px(kEdge) + fColumns * px(kTile + kGap) - px(kGap), height = 2 * px(kEdge) + fRows * px(kTileHeight + kGap) - px(kGap);
    const int left = std::clamp<int>((owner.left + owner.right - width) / 2, work.left, std::max<int>(work.left, work.right - width));
    const int top = std::clamp<int>((owner.top + owner.bottom - height) / 2, work.top, std::max<int>(work.top, work.bottom - height));
    SetWindowPos(fHwnd, HWND_TOP, left, top, width, height, SWP_NOACTIVATE);
    InvalidateRect(fHwnd, nullptr, FALSE);
    const auto start = first();
    for (size_t i = start; i < std::min(order.size(), start + size_t(fColumns * fRows)); ++i)
        if (auto* tab = fWindow.findTab(order[i]); tab && fWindow.app.pictures) fWindow.app.pictures->ask(*tab);
    // It has no focus: say which one would be selected.
    if (const auto id = fWindow.cycle.Current(); id != std::exchange(fSaid, id))
        if (const auto* tab = fWindow.findTab(id)) {
            const auto at = std::ranges::find(order, id) - order.begin() + 1;
            fWindow.announce(label(*tab) + L", " + std::to_wstring(at) + L" of " + std::to_wstring(order.size()));
        }
}

void TabSwitcher::paint()
{
    buffered(fHwnd, [this](HDC dc, const RECT& client) {
        const auto color = fWindow.colors();
        const Painter painter { dc };
        painter.fill(client, color.bar);
        const auto& order = fWindow.cycle.Order();
        const auto start = first();
        for (size_t i = start; i < std::min(order.size(), start + size_t(fColumns * fRows)); ++i) {
            auto* tab = fWindow.findTab(order[i]);
            if (!tab) continue;
            const auto r = place(i - start);
            if (tab->id == fWindow.cycle.Current()) {
                painter.fill(r, color.over, px(6));
                painter.frame(r, color.accent, px(2));
            }
            RECT picture { r.left + px(8), r.top + px(8), r.right - px(8), r.top + px(8) + (px(kTile) - px(16)) * PagePictures::kHeight / PagePictures::kWidth };
            drawPage(painter, fWindow, *tab, picture);
            const int size = px(16), line = picture.bottom + px(8);
            if (auto mark = icon(*tab, size)) painter.icon(mark, size, r.left + px(8), line + px(2));
            painter.text({ r.left + px(30), line, r.right - px(8), line + px(20) }, fWindow.font, tab->unloaded() ? color.soft : color.ink, label(*tab).c_str(), DT_LEFT);
        }
        painter.frame(client, mix(color.bar, color.ink, 22), 1);
    });
}

LRESULT CALLBACK TabSwitcher::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<TabSwitcher*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || self->fHwnd != hwnd) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT TabSwitcher::handle(UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_LBUTTONUP: {
        const POINT point { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        const auto& order = fWindow.cycle.Order();
        const auto start = first();
        for (size_t i = start; i < std::min(order.size(), start + size_t(fColumns * fRows)); ++i) {
            const auto r = place(i - start);
            if (!PtInRect(&r, point)) continue;
            auto& window = fWindow;
            const auto id = order[i];
            window.endCycle(true); // this
            window.selectTab(id);
            return 0;
        }
        return 0;
    }
    }
    return DefWindowProcW(fHwnd, msg, w, l);
}

// ---- The window's side ----

void Window::cardHover(int64_t key)
{
    panelHover(key);
    // Not over a group's header, nor while tabs are dragged.
    if (!app.profile.tabPreferences.hoverCards || drag.key || cycle.Active()) return;
    auto* target = key > 0 ? findTab(key) : nullptr;
    if (card && card->focused()) return;
    if (card && target) {
        if (card->tab() != key) card->show(*target);
        KillTimer(hwnd, cardTimer);
        return;
    }
    if (target || card) SetTimer(hwnd, cardTimer, card ? TabCard::kLeave : TabCard::kHover, nullptr);
    else KillTimer(hwnd, cardTimer);
}

void Window::cardDue()
{
    KillTimer(hwnd, cardTimer);
    POINT point;
    GetCursorPos(&point);
    const auto under = WindowFromPoint(point);
    ScreenToClient(hwnd, &point);
    const auto* item = under == hwnd ? stripHit(point) : nullptr;
    if (card) {
        if (card->focused()) return;
        if (GetAncestor(under, GA_ROOT) == card->hwnd() || (item && item->key == card->tab())) SetTimer(hwnd, cardTimer, TabCard::kLeave, nullptr);
        else closeCard();
        return;
    }
    // Not over a window in front, nor behind a menu.
    auto* target = item && item->key > 0 && !drag.key ? findTab(item->key) : nullptr;
    GUITHREADINFO thread { sizeof(thread) };
    if (target && GetForegroundWindow() == hwnd && GetGUIThreadInfo(GetCurrentThreadId(), &thread) && !(thread.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE))) {
        card = std::make_unique<TabCard>(*this, *target, false);
        SetTimer(hwnd, cardTimer, TabCard::kLeave, nullptr);
    }
}

void Window::closeCard()
{
    closePanel();
    KillTimer(hwnd, cardTimer);
    if (!card) return;
    const bool back = card->focused() && GetForegroundWindow() == card->hwnd();
    card.reset();
    if (back) focusChrome(true, tab() ? tab()->id : 0);
}

// Show tab details in a tab's menu: the card with the focus.
void Window::showDetails(Tab& target)
{
    closeCard();
    card = std::make_unique<TabCard>(*this, target, true);
}

void Window::cardChanged(int64_t id)
{
    if (card && card->tab() == id) card->refresh();
    if (panel) panel->changed(id);
    if (switcher) switcher->refresh();
}

// The tabs Ctrl+Tab goes through from the selected one on: the most recently
// used first, or in the strip's order.
std::vector<int64_t> Window::cycleIDs() const
{
    std::vector<const Tab*> list;
    for (const auto& item : tabs) if (!item->lockedAway()) list.push_back(item.get());
    if (app.profile.recentTabOrder)
        std::ranges::stable_sort(list, [&](const Tab* a, const Tab* b) {
            if ((a == tab()) != (b == tab())) return a == tab();
            return a->turn != b->turn ? a->turn > b->turn : a->lastUsed > b->lastUsed;
        });
    else {
        std::erase_if(list, [&](const Tab* each) {
            return each != tab() && (!inStrip(*each) || strip.Hidden(each->id));
        });
        if (const auto at = std::ranges::find(list, tab()); at != list.end()) std::rotate(list.begin(), at, list.end());
    }
    std::vector<int64_t> ids;
    for (const auto* each : list) ids.push_back(each->id);
    return ids;
}

// Ctrl+Tab and the keys while it is held. True when the message was one.
bool Window::cycleKey(const MSG& msg)
{
    if (cycle.Active() && msg.message == WM_KEYUP && msg.wParam == VK_CONTROL) {
        // The page gets the release of the key it saw pressed.
        endCycle(false);
        return false;
    }
    if (msg.message != WM_KEYDOWN) return false;
    const auto& preferences = app.profile.tabPreferences;
    if (msg.wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
        const bool back = GetKeyState(VK_SHIFT) < 0;
        const auto command = shortcuts::CommandWith(app.profile.shortcuts, back ? "Mod+Shift+Tab" : "Mod+Tab");
        if (!cycle.Active() && ((!app.profile.recentTabOrder && !preferences.switcherCards) || (!command.empty() && command != "next-tab" && command != "previous-tab"))) return false;
        const bool started = !cycle.Active();
        closeCard();
        dismiss();
        cycle.Step(cycleIDs(), back);
        if (switcher) switcher->refresh();
        else if (started) SetTimer(hwnd, cycleTimer, TabSwitcher::kDelay, nullptr);
        return true;
    }
    if (!cycle.Active()) return false;
    const int row = switcher ? switcher->columns() : 1;
    auto move = [&](int by) {
        for (int i = 0; i < std::abs(by); ++i) cycle.Step(cycleIDs(), by < 0);
        if (switcher) switcher->refresh();
        return true;
    };
    switch (msg.wParam) {
    case VK_ESCAPE: endCycle(true); return true;
    case VK_RETURN: endCycle(false); return true;
    case VK_LEFT: return move(-1);
    case VK_RIGHT: return move(1);
    case VK_UP: return move(-row);
    case VK_DOWN: return move(row);
    }
    return true;
}

// The cards show after a moment; and a release of Ctrl another window got.
void Window::cycleDue()
{
    if (!cycle.Active()) {
        KillTimer(hwnd, cycleTimer);
        return;
    }
    if (GetAsyncKeyState(VK_CONTROL) >= 0) return endCycle(false);
    if (!switcher && app.profile.tabPreferences.switcherCards && cycle.Order().size() > 1) switcher = std::make_unique<TabSwitcher>(*this);
}

void Window::endCycle(bool cancel)
{
    KillTimer(hwnd, cycleTimer);
    switcher.reset();
    if (!cycle.Active()) return;
    if (cancel) return cycle.Cancel();
    const auto id = cycle.Finish(cycleIDs());
    if (id && tab() && id != tab()->id) selectTab(id);
}

void accessibleName(HWND control, const wchar_t* name)
{
    IAccPropServices* names = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(CAccPropServices), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IAccPropServices), reinterpret_cast<void**>(&names)))) return;
    static const GUID property = { 0x608d3df8, 0x8128, 0x4aa7, { 0xa4, 0x28, 0xf5, 0x5e, 0x49, 0x26, 0x72, 0x91 } }; // PROPID_ACC_NAME
    names->SetHwndPropStr(control, DWORD(OBJID_CLIENT), CHILDID_SELF, property, name);
    names->Release();
}
}
