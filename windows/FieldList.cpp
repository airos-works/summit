#include "FieldList.h"
#include "Paint.h"
#include "TabCards.h"
#include <cmath>
#include <windowsx.h>

namespace summit::win {
namespace {
constexpr int kMost = 6; // rows on screen
constexpr UINT_PTR kWatch = 1;
}

FieldList::~FieldList()
{
    actions = {};
    if (hwnd) DestroyWindow(hwnd);
}

Window* FieldList::window() const
{
    auto* found = tab ? tabWithID(tab) : nullptr;
    return found ? &found->window : nullptr;
}

void FieldList::open(Tab& from, const double (&box)[4], double width, std::vector<Row> list, const wchar_t* single, const wchar_t* several, Actions does)
{
    close();
    if (!from.child || !(width > 0) || list.empty()) return;
    GetWindowRect(from.child, &page);
    GetWindowRect(from.window.hwnd, &frame);
    // The page's own zoom and the display's scale are both in this.
    const double scale = (page.right - page.left) / width;
    auto at = [&](double value, LONG start, LONG most) { return start + LONG(std::lround(std::clamp(value * scale, 0., double(most)))); };
    field = { at(box[0], page.left, page.right - page.left), at(box[1], page.top, page.bottom - page.top),
        at(box[2], page.left, page.right - page.left), at(box[3], page.top, page.bottom - page.top) };
    if (!hwnd) hwnd = cardWindow(L"SummitFieldList", L"Saved entries", procedure, from.window.hwnd, this, WS_EX_NOACTIVATE | WS_EX_TOPMOST);
    else SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(from.window.hwnd));
    if (!hwnd) return;
    tab = from.id;
    one = single;
    many = several;
    actions = std::move(does);
    rows.clear();
    opened = GetTickCount64();
    SetTimer(hwnd, kWatch, 100, nullptr);
    update(std::move(list));
}

void FieldList::update(std::vector<Row> list)
{
    if (!tab) return;
    const bool changed = rows.size() != list.size() || !std::ranges::equal(rows, list, [](auto& a, auto& b) { return a.label == b.label && a.detail == b.detail; });
    if (!changed) return;
    const auto before = rows.size();
    rows = std::move(list);
    selected = hover = -1;
    first = 0;
    if (rows.empty()) {
        ShowWindow(hwnd, SW_HIDE);
        if (auto* owner = window()) owner->announce(L"No " + many + L" match");
        return;
    }
    place();
    if (auto* owner = window(); owner && before != rows.size())
        owner->announce(std::to_wstring(rows.size()) + L" " + (rows.size() == 1 ? one : many) + L". Down arrow to choose.");
}

void FieldList::close()
{
    if (!tab) return;
    auto* owner = window();
    tab = 0;
    KillTimer(hwnd, kWatch);
    ShowWindow(hwnd, SW_HIDE);
    rows.clear();
    auto closed = std::exchange(actions, {}).closed;
    if (owner) owner->announce(L"List closed");
    if (closed) closed();
}

// Another tab, another window or program, a moved or resized window.
bool FieldList::stillThere() const
{
    const auto* found = tabWithID(tab);
    if (!found || !found->child || !found->visible || found->failed || found->window.closing || GetForegroundWindow() != found->window.hwnd) return false;
    RECT now, around;
    GetWindowRect(found->child, &now);
    GetWindowRect(found->window.hwnd, &around);
    return EqualRect(&now, &page) && EqualRect(&around, &frame);
}

int FieldList::rowHeight() const
{
    const auto* owner = window();
    if (!owner) return 1;
    return owner->px(std::ranges::any_of(rows, [](const auto& row) { return !row.detail.empty(); }) ? 46 : 32);
}

void FieldList::place()
{
    const auto* owner = window();
    if (!owner) return;
    const int edge = owner->px(4), gap = owner->px(2);
    const int height = int(std::min<size_t>(rows.size(), kMost)) * rowHeight() + 2 * edge;
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromRect(&field, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    const int width = std::min<int>(std::clamp<int>(field.right - field.left, owner->px(260), owner->px(480)), work.right - work.left);
    const int left = std::clamp<int>(field.left, work.left, std::max<int>(work.left, work.right - width));
    int top = field.bottom + gap;
    if (top + height > work.bottom && field.top - gap - height >= work.top) top = field.top - gap - height;
    SetWindowPos(hwnd, HWND_TOPMOST, left, top, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void FieldList::paint(HDC target, RECT client) const
{
    const auto* owner = window();
    if (!owner) return;
    auto dc = CreateCompatibleDC(target);
    auto bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    auto old = SelectObject(dc, bitmap);
    const auto color = owner->colors();
    const Painter painter { dc };
    SetBkMode(dc, TRANSPARENT);
    painter.fill(client, color.input);
    painter.frame(client, mix(color.input, color.ink, 22), 1);
    const int edge = owner->px(4), side = owner->px(10), tall = rowHeight();
    for (int i = first; i < int(rows.size()) && i < first + kMost; ++i) {
        const int top = edge + (i - first) * tall;
        const RECT row { edge, top, client.right - edge, top + tall };
        if (i == selected) painter.fill(row, mix(color.input, color.accent, 38), owner->px(5));
        else if (i == hover) painter.fill(row, mix(color.input, color.ink, 10), owner->px(5));
        const int middle = rows[i].detail.empty() ? row.bottom : top + tall / 2 + owner->px(2);
        painter.text({ row.left + side, top + (rows[i].detail.empty() ? 0 : owner->px(4)), row.right - side, middle }, owner->font, color.ink, rows[i].label.c_str(), DT_LEFT);
        if (!rows[i].detail.empty())
            painter.text({ row.left + side, middle, row.right - side, row.bottom - owner->px(4) }, owner->smallFont, color.soft, rows[i].detail.c_str(), DT_LEFT);
    }
    if (rows.size() > kMost) {
        // Where in the list these rows are.
        const int room = client.bottom - 2 * edge, bar = std::max<int>(owner->px(16), room * kMost / int(rows.size()));
        const int top = edge + (room - bar) * first / (int(rows.size()) - kMost);
        painter.fill({ client.right - owner->px(5), top, client.right - owner->px(2), top + bar }, color.faint, owner->px(1));
    }
    BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

int FieldList::rowAt(int y) const
{
    const auto* owner = window();
    if (!owner || y < owner->px(4)) return -1;
    const int row = first + (y - owner->px(4)) / rowHeight();
    return row < int(rows.size()) && row < first + kMost ? row : -1;
}

void FieldList::select(int row)
{
    selected = row;
    if (row >= 0) first = std::clamp(first, std::max(0, row - kMost + 1), row);
    InvalidateRect(hwnd, nullptr, FALSE);
    auto* owner = window();
    if (!owner || row < 0) return;
    auto text = rows[row].label;
    if (!rows[row].detail.empty()) text += L", " + rows[row].detail;
    owner->announce(text + L", " + std::to_wstring(row + 1) + L" of " + std::to_wstring(rows.size()));
}

void FieldList::choose(int row)
{
    if (row < 0 || row >= int(rows.size())) return;
    auto chosen = std::exchange(actions, {}).choose;
    close();
    if (chosen) chosen(size_t(row));
}

bool FieldList::handle(const MSG& message)
{
    if (!tab || message.hwnd == hwnd) return false;
    switch (message.message) {
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_POINTERDOWN:
    case WM_NCLBUTTONDOWN: case WM_NCRBUTTONDOWN: case WM_LBUTTONDBLCLK:
        close();
        return false;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: break;
    default: return false;
    }
    if (!IsWindowVisible(hwnd) || !stillThere()) return false;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) return false;
    const int count = int(rows.size());
    switch (message.wParam) {
    case VK_DOWN:
        if (!shift) return select(selected + 1 < count ? selected + 1 : 0), true;
        return false;
    case VK_UP:
        if (!shift) return select(selected > 0 ? selected - 1 : count - 1), true;
        return false;
    case VK_ESCAPE:
        close();
        return true;
    case VK_RETURN:
        if (selected < 0) return close(), false; // the form's
        choose(selected);
        return true;
    case VK_DELETE:
        if (!shift || selected < 0 || !actions.remove) return false;
        actions.remove(size_t(selected));
        return true;
    }
    return false;
}

LRESULT CALLBACK FieldList::procedure(HWND hwnd, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<FieldList*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, message, w, l);
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER:
        if (self->tab && !self->stillThere()) self->close();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        RECT client;
        GetClientRect(hwnd, &client);
        self->paint(BeginPaint(hwnd, &paint), client);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_MOUSEMOVE: {
        const int row = self->rowAt(GET_Y_LPARAM(l));
        if (row != std::exchange(self->hover, row)) InvalidateRect(hwnd, nullptr, FALSE);
        TRACKMOUSEEVENT leave { sizeof(leave), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&leave);
        return 0;
    }
    case WM_MOUSELEAVE:
        self->hover = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_GESTURENOTIFY:
        TouchPan::enable(hwnd);
        break;
    case WM_GESTURE:
        if (auto delta = self->pan.move(l, self->rowHeight())) {
            self->first = std::clamp(self->first + *delta, 0, std::max(0, int(self->rows.size()) - kMost));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_MOUSEWHEEL: {
        self->wheel += GET_WHEEL_DELTA_WPARAM(w);
        const int steps = self->wheel / WHEEL_DELTA;
        self->wheel %= WHEEL_DELTA;
        self->first = std::clamp(self->first - steps, 0, std::max(0, int(self->rows.size()) - kMost));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP:
        // A page may put a field under a click that was meant for something else.
        if (GetTickCount64() - self->opened > 400) self->choose(self->rowAt(GET_Y_LPARAM(l)));
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        if (self->hwnd == hwnd) self->hwnd = nullptr; // with its window
        self->tab = 0;
        if (auto closed = std::exchange(self->actions, {}).closed) closed();
        break;
    }
    return DefWindowProcW(hwnd, message, w, l);
}
}
