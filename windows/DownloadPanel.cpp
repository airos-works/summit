#include "DownloadPanel.h"
#include "DragFile.h"
#include "Menu.h"
#include "Palette.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>

namespace summit::win {
namespace {
constexpr wchar_t kClass[] = L"SummitDownloadPanel";
constexpr int kWidth = 440, kRow = 64, kFoot = 48, kMost = 6;
constexpr int kClear = 10, kFolder = 11, kRows = 100;
constexpr UINT_PTR kLeft = 1, kAway = 2, kMove = 3;
// Closed by a click on its own button, which must not open it again.
ULONGLONG closedAt = 0;
using State = DownloadStatus::State;

// How far a meter without an end has moved, 0 to 1.
double sweep() { return double(GetTickCount64() % 1600) / 1600; }

void meter(const Painter& painter, RECT area, double value, COLORREF track, COLORREF color)
{
    const int width = area.right - area.left, radius = std::max<int>(1, (area.bottom - area.top) / 2);
    painter.fill(area, track, radius);
    if (value < 0) {
        const int part = width / 3, start = int((width + part) * sweep()) - part;
        const RECT moving { area.left + std::max(0, start), area.top, area.left + std::min(width, start + part), area.bottom };
        if (moving.right > moving.left) painter.fill(moving, color, radius);
    } else if (const int done = int(width * std::min(1., value))) painter.fill({ area.left, area.top, area.left + std::max(done, 2 * radius), area.bottom }, color, radius);
}
}

// ---- The window's side ----

void Window::toggleDownloads(bool quiet)
{
    if (downloadPanel) {
        const bool opened = !downloadPanel->quiet();
        downloadPanel.reset();
        // The button takes over one that showed by itself.
        if (opened || quiet) return;
    } else if (!quiet && GetTickCount64() - closedAt < 250) return;
    RECT client;
    GetClientRect(hwnd, &client);
    const int width = client.right;
    RECT anchor { width - px(41), tabRow.bottom - px(8), width - px(9), tabRow.bottom - px(8) };
    for (const auto& button : buttons)
        if (button.id == Downloads) anchor = button.rect;
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
    downloadPanel = std::make_unique<DownloadPanel>(*this, anchor, quiet);
}

void Window::downloadStarted()
{
    if (downloadPanel || fullscreen || minimized || media || (palette && palette->visible())) return;
    toggleDownloads(true);
}

// The toolbar's button comes with the first download.
void Window::downloadsChanged()
{
    const bool shown = std::ranges::any_of(buttons, [](const auto& button) { return button.id == Downloads; });
    if (shown == app.downloads->items().empty() && !fullscreen) {
        // Moving the field would close the list under it: later.
        if (palette && palette->visible()) SetTimer(hwnd, noticeTimer, 500, nullptr);
        else {
            layout();
            invalidate();
        }
    }
    for (const auto& button : buttons)
        if (button.id == Downloads) InvalidateRect(hwnd, &button.rect, FALSE);
    if (downloadPanel) downloadPanel->refresh();
}

// The meter under the arrow of the toolbar's button.
void Window::paintDownloads(const Painter& painter, const Colors& color, const Button& button) const
{
    const auto progress = app.downloads->progress();
    const auto ink = progress ? color.accent : app.downloads->failed() ? RGB(216, 98, 58) : color.ink;
    auto glyph = button.rect;
    if (progress) glyph.bottom -= px(6);
    painter.text(glyph, icons, ink, button.glyph);
    if (progress) meter(painter, { button.rect.left + px(6), button.rect.bottom - px(8), button.rect.right - px(6), button.rect.bottom - px(5) },
        *progress, mix(color.bar, color.ink, 22), color.accent);
}

// ---- The panel ----

DownloadPanel::DownloadPanel(Window& window, RECT anchor, bool quiet) : fWindow(window), fAnchor(anchor), fDpi(window.dpi), fQuiet(quiet)
{
    auto instance = GetModuleHandleW(nullptr);
    static const bool registered = [&] {
        WNDCLASSW type {};
        type.style = CS_DROPSHADOW;
        type.lpfnWndProc = procedure;
        type.hInstance = instance;
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = kClass;
        return RegisterClassW(&type) != 0;
    }();
    if (!registered) return;
    fHwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, kClass, L"Downloads", WS_POPUP | WS_CLIPCHILDREN,
        0, 0, 0, 0, fWindow.hwnd, nullptr, instance, this);
    if (!fHwnd) return;
    const DWORD corner = 2; // DWMWCP_ROUND, Windows 11
    DwmSetWindowAttribute(fHwnd, 33, &corner, sizeof(corner));
    fTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, fHwnd, nullptr, instance, nullptr);
    tipTheme(fTip, fWindow.dark);
    fScroll = CreateWindowExW(0, L"SCROLLBAR", L"", WS_CHILD | SBS_VERT, 0, 0, 0, 0, fHwnd, nullptr, instance, nullptr);
    SetWindowTheme(fScroll, fWindow.dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    build();
    ShowWindow(fHwnd, fQuiet ? SW_SHOWNOACTIVATE : SW_SHOW);
    if (fQuiet) SetTimer(fHwnd, kAway, 5000, nullptr);
    else SetFocus(fRows.empty() ? fFolder : fRows.front().parts[Main]);
    SetTimer(fHwnd, kMove, 60, nullptr);
    if (!fQuiet) list().seen();
}

DownloadPanel::~DownloadPanel()
{
    closedAt = GetTickCount64();
    for (auto& [name, icon] : fIcons) if (icon) DestroyIcon(icon);
    auto window = std::exchange(fHwnd, nullptr);
    if (!window) return;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    DestroyWindow(window);
}

DownloadList& DownloadPanel::list() const { return *fWindow.app.downloads; }
int DownloadPanel::px(int value) const { return MulDiv(value, fDpi, 96); }
void DownloadPanel::close() { fWindow.downloadPanel.reset(); /* this */ }

bool DownloadPanel::key(MSG& msg)
{
    auto root = GetAncestor(msg.hwnd, GA_ROOT);
    wchar_t name[32];
    if (!root || !GetClassNameW(root, name, 32) || std::wstring_view(name) != kClass) return false;
    auto* self = reinterpret_cast<DownloadPanel*>(GetWindowLongPtrW(root, GWLP_USERDATA));
    if (self && msg.message == WM_KEYDOWN) {
        const int id = GetDlgCtrlID(msg.hwnd), row = id >= kRows ? id / kRows - 1 : -1;
        const int last = int(self->fRows.size()) - 1;
        auto go = [&](int to) {
            const int all = int(self->list().items().size());
            self->scrollTo(to < 0 ? self->fFirst + to : to > last ? self->fFirst + to - last : self->fFirst);
            if (all && !self->fRows.empty()) SetFocus(self->fRows[size_t(std::clamp(to, 0, int(self->fRows.size()) - 1))].parts[Main]);
        };
        if (row >= 0 && msg.wParam == VK_DOWN) return go(row + 1), true;
        if (row >= 0 && msg.wParam == VK_UP) return go(row - 1), true;
        if (row >= 0 && msg.wParam == VK_NEXT) return go(row + kMost), true;
        if (row >= 0 && msg.wParam == VK_PRIOR) return go(row - kMost), true;
        // Delete takes a download that ended off the list.
        if (row >= 0 && msg.wParam == VK_DELETE) return self->act(size_t(row), Forget), true;
        if ((msg.wParam == 'J' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0)) return self->close(), true;
        // Enter presses the button that has the focus, as Space does.
        if (msg.wParam == VK_RETURN && (SendMessageW(msg.hwnd, WM_GETDLGCODE, 0, 0) & DLGC_BUTTON)) {
            PostMessageW(msg.hwnd, BM_CLICK, 0, 0);
            return true;
        }
    }
    return IsDialogMessageW(root, &msg);
}

void DownloadPanel::refresh()
{
    if (!fHwnd) return;
    const auto& items = list().items();
    const int all = int(items.size()), most = std::min(all, kMost);
    bool same = int(fRows.size()) == most && fFirst + most <= all;
    for (int i = 0; same && i < most; ++i) same = fRows[size_t(i)].id == items[size_t(fFirst + i)]->id;
    if (same) update();
    else build();
}

void DownloadPanel::build()
{
    const auto& items = list().items();
    const int most = std::min(int(items.size()), kMost);
    fFirst = std::clamp(fFirst, 0, int(items.size()) - most);
    auto instance = GetModuleHandleW(nullptr);
    auto button = [&](int id) {
        auto made = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_TABSTOP | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, fHwnd, HMENU(INT_PTR(id)), instance, nullptr);
        TOOLINFOW tool { sizeof(TOOLINFOW), TTF_IDISHWND | TTF_SUBCLASS, fHwnd, UINT_PTR(made) };
        tool.lpszText = LPSTR_TEXTCALLBACKW;
        SendMessageW(fTip, TTM_ADDTOOLW, 0, LPARAM(&tool));
        return made;
    };
    // The rows' buttons are used again for other downloads: one that a click
    // is on, or that has the keyboard, stays.
    while (int(fRows.size()) > most) {
        for (auto part : fRows.back().parts) {
            if (GetFocus() == part) SetFocus(fHwnd);
            DestroyWindow(part);
        }
        fRows.pop_back();
    }
    while (int(fRows.size()) < most) {
        Row row;
        for (int i = 0; i < Parts; ++i) row.parts[i] = button(int(fRows.size() + 1) * kRows + i);
        onDrag(row.parts[Main], [this, index = fRows.size()] { drag(index); });
        fRows.push_back(row);
    }
    if (!fClear) {
        fClear = button(kClear);
        SetWindowTextW(fClear, L"Clear list");
        fFolder = button(kFolder);
        SetWindowTextW(fFolder, L"Open Downloads folder");
    }
    // The keyboard goes through the rows, then these.
    SetWindowPos(fClear, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(fFolder, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    for (size_t i = 0; i < fRows.size(); ++i) fRows[i].id = items[size_t(fFirst) + i]->id;
    update();
    layout();
}

void DownloadPanel::update()
{
    auto set = [](HWND control, const std::wstring& text) { if (windowText(control) != text) SetWindowTextW(control, text.c_str()); };
    for (auto& row : fRows) {
        const auto* item = list().find(row.id);
        if (!item) continue;
        const auto state = item->record.state;
        const auto name = wide(item->record.filename);
        set(row.parts[Main], name + L"\n" + list().statusText(*item));
        set(row.parts[Act], state == State::Active ? L"Pause" : state == State::Paused ? item->canGoOn() ? L"Resume" : L"Start again"
            : state == State::Succeeded ? L"Show in folder" : L"Try again");
        set(row.parts[Forget], item->pending() ? L"Cancel" : L"Remove from the list");
        // Not while the engine lets go of a paused one's file, nor while Windows checks a finished one.
        const bool act = state == State::Active ? bool(item->handle) : !item->closing, forget = state != State::Active || item->handle;
        for (const auto& [part, can] : { std::pair(row.parts[Act], act), std::pair(row.parts[Forget], forget) }) {
            if (bool(IsWindowEnabled(part)) == can) continue;
            if (!can && GetFocus() == part) SetFocus(row.parts[Main]);
            EnableWindow(part, can);
        }
        if (!(GetWindowLongPtrW(row.parts[Forget], GWL_STYLE) & WS_VISIBLE)) ShowWindow(row.parts[Forget], SW_SHOWNA);
        for (auto part : row.parts) InvalidateRect(part, nullptr, FALSE);
    }
    const bool clear = std::ranges::any_of(list().items(), [](auto& item) { return !item->pending(); });
    if (bool(IsWindowEnabled(fClear)) != clear) EnableWindow(fClear, clear);
}

void DownloadPanel::layout()
{
    const int all = int(list().items().size()), rows = int(fRows.size());
    const bool scroll = all > rows;
    const int bar = scroll ? GetSystemMetricsForDpi(SM_CXVSCROLL, UINT(fDpi)) : 0;
    const int width = px(kWidth), top = px(6), body = rows ? rows * px(kRow) : px(64), height = top + body + px(kFoot);
    const int size = px(32), right = width - px(8) - bar;
    for (int i = 0; i < rows; ++i) {
        const int y = top + i * px(kRow), middle = y + (px(kRow) - size) / 2;
        auto& row = fRows[size_t(i)];
        MoveWindow(row.parts[Main], px(6), y, right - 2 * size - px(4) - px(6), px(kRow), TRUE);
        MoveWindow(row.parts[Act], right - 2 * size - px(2), middle, size, size, TRUE);
        MoveWindow(row.parts[Forget], right - size, middle, size, size, TRUE);
    }
    if (scroll) {
        MoveWindow(fScroll, width - bar - 1, top, bar, body, TRUE);
        SCROLLINFO info { sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS, 0, all - 1, UINT(rows), fFirst, 0 };
        SetScrollInfo(fScroll, SB_CTL, &info, TRUE);
    }
    ShowWindow(fScroll, scroll ? SW_SHOWNA : SW_HIDE);
    const int foot = top + body + px(8), wideFolder = px(170);
    MoveWindow(fClear, px(10), foot, px(96), px(32), TRUE);
    MoveWindow(fFolder, width - px(10) - wideFolder, foot, wideFolder, px(32), TRUE);
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromRect(&fAnchor, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    const int left = std::clamp<int>(fWindow.addressInside() ? fAnchor.left : fAnchor.right - width, work.left, std::max<int>(work.left, work.right - width));
    const int y = std::clamp<int>(fAnchor.bottom + px(4), work.top, std::max<int>(work.top, work.bottom - height));
    SetWindowPos(fHwnd, nullptr, left, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(fHwnd, nullptr, TRUE);
}

void DownloadPanel::scrollTo(int first)
{
    const int most = std::max(0, int(list().items().size()) - int(fRows.size()));
    first = std::clamp(first, 0, most);
    if (first == fFirst) return;
    fFirst = first;
    build();
}

void DownloadPanel::act(size_t index, Part part)
{
    if (index >= fRows.size()) return;
    const auto id = fRows[index].id;
    auto* item = list().find(id);
    if (!item) return;
    const auto state = item->record.state;
    if (part == Forget && item->pending()) list().cancel(id);
    else if (part == Forget) list().remove(id);
    else if (part == Main && state == State::Succeeded) {
        // A question keeps the panel; the program that opens closes it.
        fAsking = true;
        list().open(id, fWindow.hwnd);
        if (fWindow.downloadPanel.get() == this) close();
    } else if (part == Act && state == State::Active) list().pause(id);
    else if (part == Act && state == State::Succeeded) {
        list().show(id, fWindow.hwnd);
        if (fWindow.downloadPanel.get() == this) close();
    } else if (part == Act) list().retry(id);
}

// A finished file goes to another program, a folder or a page.
void DownloadPanel::drag(size_t index)
{
    const auto* item = index < fRows.size() ? list().find(fRows[index].id) : nullptr;
    if (!item || item->record.state != State::Succeeded) return;
    const auto panel = fHwnd;
    // The place it is dropped on may come to the front.
    fAsking = true;
    dragFile(panel, item->target());
    if (!IsWindow(panel)) return; // this
    fAsking = false;
    if (GetActiveWindow() != panel) SetTimer(panel, fQuiet ? kAway : kLeft, fQuiet ? 1000 : 120, nullptr);
}

void DownloadPanel::menu(size_t index, POINT screen)
{
    if (index >= fRows.size()) return;
    const auto id = fRows[index].id;
    const auto* item = list().find(id);
    if (!item) return;
    const auto state = item->record.state;
    const bool done = state == State::Succeeded;
    auto& window = fWindow;
    auto& downloads = list();
    PopupMenu menu;
    menu.add(L"&Open", [&window, &downloads, id] { window.downloadPanel.reset(); downloads.open(id, window.hwnd); }, done);
    menu.add(L"&Show in folder", [&window, &downloads, id] { window.downloadPanel.reset(); downloads.show(id, window.hwnd); }, done);
    menu.add(L"&Copy download address", [&window, url = wide(item->record.requestURL.empty() ? item->record.url : item->record.requestURL)] { copyText(window.hwnd, url); });
    menu.separator();
    if (item->pending()) {
        if (state == State::Active) menu.add(L"&Pause", [&downloads, id] { downloads.pause(id); }, bool(item->handle));
        else menu.add(item->canGoOn() ? L"&Resume" : L"S&tart again", [&downloads, id] { downloads.retry(id); }, !item->closing);
        menu.add(L"Ca&ncel", [&downloads, id] { downloads.cancel(id); }, state == State::Paused || item->handle);
    } else {
        if (!done) menu.add(L"&Try again", [&downloads, id] { downloads.retry(id); });
        menu.add(L"&Remove from the list", [&downloads, id] { downloads.remove(id); });
    }
    fAsking = true;
    menu.show(fHwnd, screen);
    if (window.downloadPanel.get() == this) fAsking = false;
}

void DownloadPanel::paint()
{
    PAINTSTRUCT ps {};
    auto dc = BeginPaint(fHwnd, &ps);
    RECT client;
    GetClientRect(fHwnd, &client);
    SetBkMode(dc, TRANSPARENT);
    const auto color = fWindow.colors();
    const Painter painter { dc };
    painter.fill(client, color.bar);
    if (fRows.empty()) painter.text({ 0, px(6), client.right, client.bottom - px(kFoot) }, fWindow.font, color.soft, L"No downloads");
    painter.fill({ 0, client.bottom - px(kFoot) + px(2), client.right, client.bottom - px(kFoot) + px(2) + 1 }, mix(color.bar, color.ink, 14));
    painter.frame(client, mix(color.bar, color.ink, 22), 1);
    EndPaint(fHwnd, &ps);
}

void DownloadPanel::paintRow(const Painter& painter, const RECT& area, const DownloadList::Item& item)
{
    const auto color = fWindow.colors();
    const auto state = item.record.state;
    const auto name = wide(item.record.filename);
    const int size = px(32), left = area.left + px(8), text = left + size + px(10), right = area.right - px(6);
    // The picture Windows has for the kind of file; the file is not read.
    const auto dot = name.rfind(L'.');
    const auto kind = dot == name.npos ? std::wstring(L"file") : name.substr(dot);
    auto [found, added] = fIcons.try_emplace(kind);
    if (added) {
        SHFILEINFOW info {};
        if (SHGetFileInfoW(kind.c_str(), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info), SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES)) found->second = info.hIcon;
    }
    if (found->second) DrawIconEx(painter.dc, left, area.top + (area.bottom - area.top - size) / 2, found->second, size, size, 0, nullptr, DI_NORMAL);
    const bool running = item.pending();
    const int y = area.top + px(running ? 6 : 11);
    painter.text({ text, y, right, y + px(20) }, fWindow.font, color.ink, name.c_str(), DT_LEFT);
    if (running) meter(painter, { text, y + px(24), right, y + px(28) }, item.saving ? -1
            : state == State::Paused ? std::max(0., DownloadFraction(item.record.received, item.record.expected)) : DownloadFraction(item.record.received, item.record.expected),
        mix(color.bar, color.ink, 18), state == State::Paused ? color.soft : color.accent);
    const int below = y + px(running ? 32 : 21);
    painter.text({ text, below, right, below + px(18) }, fWindow.smallFont, state == State::Failed && !fWindow.highContrast ? fWindow.dark ? RGB(255, 150, 120) : RGB(180, 60, 24) : color.soft,
        list().statusText(item).c_str(), DT_LEFT);
}

void DownloadPanel::paintButton(const DRAWITEMSTRUCT& item)
{
    const auto color = fWindow.colors();
    const RECT area = item.rcItem;
    // The meters move: drawn aside, then shown at once.
    auto dc = CreateCompatibleDC(item.hDC);
    auto bitmap = CreateCompatibleBitmap(item.hDC, area.right, area.bottom);
    auto old = SelectObject(dc, bitmap);
    SetBkMode(dc, TRANSPARENT);
    const Painter painter { dc };
    painter.fill(area, color.bar);
    POINT point;
    GetCursorPos(&point);
    const bool over = WindowFromPoint(point) == item.hwndItem, off = item.itemState & ODS_DISABLED;
    const size_t index = item.CtlID >= UINT(kRows) ? item.CtlID / kRows - 1 : fRows.size();
    const auto* entry = index < fRows.size() ? list().find(fRows[index].id) : nullptr;
    const auto part = Part(item.CtlID % kRows);
    const bool opens = !entry || part != Main || entry->record.state == State::Succeeded;
    const bool foot = item.CtlID < UINT(kRows);
    if (foot && !off) painter.fill(area, mix(color.bar, color.ink, over ? 18 : 9), px(5));
    else if (!off && opens && (over || (item.itemState & ODS_SELECTED)))
        painter.fill(area, item.itemState & ODS_SELECTED ? mix(color.bar, color.ink, 20) : color.over, px(5));
    if (foot) painter.text(area, fWindow.smallFont, off ? color.faint : color.ink, windowText(item.hwndItem).c_str());
    else if (entry && part == Main) paintRow(painter, area, *entry);
    else if (entry) {
        const auto state = entry->record.state;
        const wchar_t* glyph = part == Forget ? entry->pending() ? L"\uE711" : L"\uE74D" : state == State::Active ? L"\uE769"
            : state == State::Paused && entry->canGoOn() ? L"\uE768" : state == State::Succeeded ? L"\uE838" : L"\uE72C";
        painter.text(area, fWindow.icons, off ? color.faint : color.ink, glyph);
    }
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) painter.frame(area, color.accent, px(2));
    BitBlt(item.hDC, 0, 0, area.right, area.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

LRESULT CALLBACK DownloadPanel::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<DownloadPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self || self->fHwnd != hwnd) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT DownloadPanel::handle(UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_DRAWITEM: paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_CTLCOLORBTN: case WM_CTLCOLORSTATIC:
        SetDCBrushColor(HDC(w), fWindow.colors().bar);
        return LRESULT(GetStockObject(DC_BRUSH));
    case WM_SETCURSOR:
        for (const auto& row : fRows) for (auto part : row.parts) InvalidateRect(part, nullptr, FALSE);
        for (auto control : { fClear, fFolder }) InvalidateRect(control, nullptr, FALSE);
        break;
    case WM_TIMER:
        if (w == kLeft) {
            KillTimer(fHwnd, kLeft);
            if (GetActiveWindow() != fHwnd && !fAsking) PostMessageW(fHwnd, WM_CLOSE, 0, 0);
        } else if (w == kAway) {
            // Not from under the pointer.
            POINT point;
            RECT frame;
            GetCursorPos(&point);
            GetWindowRect(fHwnd, &frame);
            if (GetActiveWindow() == fHwnd) KillTimer(fHwnd, kAway);
            else if (PtInRect(&frame, point)) SetTimer(fHwnd, kAway, 1000, nullptr);
            else PostMessageW(fHwnd, WM_CLOSE, 0, 0);
        } else if (w == kMove) {
            // Meters without an end move.
            for (const auto& row : fRows)
                if (const auto* item = list().find(row.id); item && item->active() && (item->saving || item->record.expected <= 0)) InvalidateRect(row.parts[Main], nullptr, FALSE);
        }
        return 0;
    case WM_NOTIFY:
        if (auto* note = reinterpret_cast<NMHDR*>(l); note->code == TTN_GETDISPINFOW) {
            auto* info = reinterpret_cast<NMTTDISPINFOW*>(l);
            const int id = GetDlgCtrlID(HWND(note->idFrom));
            const size_t index = id >= kRows ? size_t(id / kRows - 1) : fRows.size();
            const auto* item = index < fRows.size() ? list().find(fRows[index].id) : nullptr;
            static std::wstring text;
            // A row says where its file is; the footer's buttons say it all.
            text = item && id % kRows == Main ? wide(item->record.path) : item ? windowText(HWND(note->idFrom)) : std::wstring();
            info->lpszText = text.data();
        }
        return 0;
    case WM_GESTURENOTIFY:
        TouchPan::enable(fHwnd);
        break;
    case WM_GESTURE:
        if (auto delta = pan.move(l, px(kRow))) {
            scrollTo(fFirst + *delta);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        scrollTo(fFirst - GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA);
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO info { sizeof(info), SIF_TRACKPOS };
        GetScrollInfo(fScroll, SB_CTL, &info);
        switch (LOWORD(w)) {
        case SB_LINEUP: scrollTo(fFirst - 1); break;
        case SB_LINEDOWN: scrollTo(fFirst + 1); break;
        case SB_PAGEUP: scrollTo(fFirst - kMost); break;
        case SB_PAGEDOWN: scrollTo(fFirst + kMost); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: scrollTo(info.nTrackPos); break;
        }
        return 0;
    }
    case WM_CONTEXTMENU: {
        const int id = GetDlgCtrlID(HWND(w));
        if (id < kRows) return 0;
        POINT point { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        if (point.x == -1 && point.y == -1) {
            RECT area;
            GetWindowRect(HWND(w), &area);
            point = { area.left + px(20), area.top + px(20) };
        }
        menu(size_t(id / kRows - 1), point);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(w) == IDCANCEL) {
            close();
            return 0;
        }
        if (HIWORD(w) != BN_CLICKED) return 0;
        if (LOWORD(w) == kClear) list().clear();
        else if (LOWORD(w) == kFolder) {
            list().show(0, fWindow.hwnd);
            if (fWindow.downloadPanel.get() == this) close();
        } else if (LOWORD(w) >= kRows) act(size_t(LOWORD(w) / kRows - 1), Part(LOWORD(w) % kRows));
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w)) {
            // One that showed by itself stays once it is used.
            fQuiet = false;
            list().seen();
            SendMessageW(fWindow.hwnd, WM_NCACTIVATE, TRUE, 0);
        } else SetTimer(fHwnd, kLeft, 120, nullptr); // a screen reader takes the focus for a moment
        return 0;
    case WM_DPICHANGED: case WM_CLOSE:
        close();
        return 0;
    }
    return DefWindowProcW(fHwnd, msg, w, l);
}
}
