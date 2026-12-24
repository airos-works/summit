#include "ResponsiveDesign.h"
#include "TabCards.h"
#include "MainThread.h"
#include "Menu.h"
#include "Paint.h"
#include <commctrl.h>
#include <uxtheme.h>
#include <windowsx.h>

namespace summit::win {
using namespace desktop;

namespace {
constexpr wchar_t kBar[] = L"SummitResponsiveBar";
}

ResponsiveBar::ResponsiveBar(Window& window) : fWindow(window)
{
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW type { sizeof(type) };
    type.lpfnWndProc = procedure;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = kBar;
    RegisterClassExW(&type);
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, kBar, L"Responsive Design Mode", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, window.hwnd, nullptr, instance, this)) return;
    auto make = [&](const wchar_t* control, const wchar_t* text, Part part, DWORD style) {
        return CreateWindowExW(0, control, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, fHwnd, HMENU(INT_PTR(part)), instance, nullptr);
    };
    // A label right before its control, in the order of the Tab key.
    make(L"STATIC", L"&Device", DeviceLabel, SS_CENTERIMAGE);
    const auto devices = make(WC_COMBOBOXW, L"", Device, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST);
    for (const auto& device : ResponsiveDevices()) ComboBox_AddString(devices, wide(device.name).c_str());
    ComboBox_AddString(devices, L"Custom");
    make(L"STATIC", L"×", Times, SS_CENTERIMAGE | SS_CENTER);
    // UI Automation names a field after the label before it: these two have no size and are only heard.
    make(L"STATIC", L"Width", Unseen, 0);
    const auto width = make(L"EDIT", L"", Width, WS_TABSTOP | ES_NUMBER | ES_CENTER);
    make(L"STATIC", L"Height", Unseen, 0);
    const auto height = make(L"EDIT", L"", Height, WS_TABSTOP | ES_NUMBER | ES_CENTER);
    for (auto field : { width, height }) SendMessageW(field, EM_SETLIMITTEXT, 4, 0);
    make(L"BUTTON", L"&Rotate", Rotate, WS_TABSTOP | BS_OWNERDRAW);
    make(L"STATIC", L"&User agent", AgentLabel, SS_CENTERIMAGE);
    const auto agents = make(WC_COMBOBOXW, L"", Agent, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST);
    for (const auto& agent : ResponsiveAgents()) ComboBox_AddString(agents, wide(agent.name).c_str());
    make(L"BUTTON", L"E&xit", Exit, WS_TABSTOP | BS_OWNERDRAW);
    restyle();
    refresh();
}

ResponsiveBar::~ResponsiveBar()
{
    auto window = std::exchange(fHwnd, nullptr);
    if (!window) return;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    DestroyWindow(window);
}

void ResponsiveBar::place(const RECT& area)
{
    MoveWindow(fHwnd, area.left, area.top, area.right - area.left, area.bottom - area.top, TRUE);
    refresh();
    layout();
    ShowWindow(fHwnd, SW_SHOWNA);
    InvalidateRect(fHwnd, nullptr, TRUE);
}

void ResponsiveBar::restyle()
{
    for (auto child = GetWindow(fHwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        SendMessageW(child, WM_SETFONT, WPARAM(fWindow.smallFont), TRUE);
        const int id = GetDlgCtrlID(child);
        SetWindowTheme(child, fWindow.dark ? id == Device || id == Agent ? L"DarkMode_CFD" : L"DarkMode_Explorer" : L"Explorer", nullptr);
    }
    layout();
    InvalidateRect(fHwnd, nullptr, TRUE);
}

void ResponsiveBar::layout()
{
    RECT client {};
    GetClientRect(fHwnd, &client);
    const int gap = px(6), tall = px(28), top = (client.bottom - tall) / 2;
    auto dc = GetDC(fHwnd);
    const Painter painter { dc };
    const auto wide = [&](Part part, int more) {
        auto text = windowText(item(part));
        std::erase(text, L'&');
        return painter.width(fWindow.smallFont, text) + px(more);
    };
    SelectObject(dc, fWindow.smallFont);
    TEXTMETRICW metrics;
    GetTextMetricsW(dc, &metrics);
    const int device = wide(DeviceLabel, 4), rotate = wide(Rotate, 20), agent = wide(AgentLabel, 4), exit = wide(Exit, 20);
    ReleaseDC(fHwnd, dc);
    // In a narrow window the labels give way; screen readers still have them.
    const int fields = px(120) + gap + 2 * px(54) + px(18) + 2 * gap + rotate + 2 * gap + px(130) + gap + exit + px(20);
    const bool labels = client.right >= fields + device + agent + 2 * gap;
    int x = px(10);
    const auto put = [&](Part part, int width, int after) {
        MoveWindow(item(part), x, top, width, part == Device || part == Agent ? px(300) : tall, TRUE);
        x += width + after;
    };
    const auto field = [&](Part part, int index) {
        fFields[index] = { x, top, x + px(54), top + tall };
        MoveWindow(item(part), x + px(4), top + (tall - metrics.tmHeight) / 2, px(46), metrics.tmHeight, TRUE);
        x += px(54);
    };
    // The list is as high as the other controls.
    for (auto list : { Device, Agent }) SendMessageW(item(list), CB_SETITEMHEIGHT, WPARAM(-1), tall - px(6));
    for (auto label : { DeviceLabel, AgentLabel }) ShowWindow(item(label), labels ? SW_SHOWNA : SW_HIDE);
    if (labels) put(DeviceLabel, device, gap);
    put(Device, px(120), gap);
    field(Width, 0);
    put(Times, px(18), 0);
    field(Height, 1);
    x += gap;
    put(Rotate, rotate, 2 * gap);
    if (labels) put(AgentLabel, agent, gap);
    put(Agent, px(130), gap);
    fRoom = { x, top, client.right - px(10) - exit - gap, top + tall };
    MoveWindow(item(Exit), std::max<int>(x, client.right - px(10) - exit), top, exit, tall, TRUE);
}

void ResponsiveBar::refresh()
{
    const auto* tab = fWindow.tab();
    if (!tab) return;
    const auto& state = tab->responsive;
    fFilling = true;
    const auto text = [&](Part part, int value) {
        // Not while it is typed.
        if (GetFocus() == item(part) && SendMessageW(item(part), EM_GETMODIFY, 0, 0)) return;
        if (const auto now = std::to_wstring(value); windowText(item(part)) != now) SetWindowTextW(item(part), now.c_str());
    };
    text(Width, state.width);
    text(Height, state.height);
    ComboBox_SetCurSel(item(Device), state.device < 0 ? int(ResponsiveDevices().size()) : state.device);
    for (size_t i = 0; i < ResponsiveAgents().size(); ++i)
        if (state.agent == ResponsiveAgents()[i].id) ComboBox_SetCurSel(item(Agent), int(i));
    fFilling = false;
    const auto room = fWindow.frameOf(*tab);
    const int width = MulDiv(room.right - room.left, 96, int(fWindow.dpi)), height = MulDiv(room.bottom - room.top, 96, int(fWindow.dpi));
    const auto said = fWindow.dpi == 96 ? L"" : L"@" + std::to_wstring(fWindow.dpi / 96) + (fWindow.dpi % 96 ? L"." + std::to_wstring(fWindow.dpi % 96 * 100 / 96) : L"") + L"×";
    auto words = width < state.width || height < state.height
        ? L"Window too small: " + std::to_wstring(std::min(width, state.width)) + L" × " + std::to_wstring(std::min(height, state.height)) : std::wstring(said);
    if (words == fText) return;
    fText = std::move(words);
    InvalidateRect(fHwnd, nullptr, FALSE);
}

void ResponsiveBar::sized()
{
    auto* tab = fWindow.tab();
    if (!tab || !tab->responsive.active) return;
    auto state = tab->responsive;
    const int width = _wtoi(windowText(item(Width)).c_str()), height = _wtoi(windowText(item(Height)).c_str());
    for (auto part : { Width, Height }) SendMessageW(item(part), EM_SETMODIFY, FALSE, 0);
    if (width > 0) state.width = width;
    if (height > 0) state.height = height;
    fWindow.setResponsive(*tab, state);
    refresh();
}

void ResponsiveBar::press(int part)
{
    auto* tab = fWindow.tab();
    if (!tab || !tab->responsive.active) return;
    auto state = tab->responsive;
    switch (part) {
    case Device:
        if (const int at = ComboBox_GetCurSel(item(Device)); at >= 0 && size_t(at) < ResponsiveDevices().size()) {
            const auto& device = ResponsiveDevices()[size_t(at)];
            state.device = at;
            state.width = device.width;
            state.height = device.height;
        } else state.device = -1;
        break;
    case Rotate: std::swap(state.width, state.height); break;
    case Agent:
        if (const int at = ComboBox_GetCurSel(item(Agent)); at >= 0 && size_t(at) < ResponsiveAgents().size()) state.agent = ResponsiveAgents()[size_t(at)].id;
        break;
    case Exit:
    case IDCANCEL: state.active = false; break;
    default: return;
    }
    fWindow.setResponsive(*tab, state); // may end this
}

bool ResponsiveBar::owns(HWND control)
{
    wchar_t name[32];
    const auto bar = GetParent(control);
    return bar && GetClassNameW(bar, name, 32) && std::wstring_view(name) == kBar;
}

bool ResponsiveBar::key(MSG& msg)
{
    const auto bar = GetParent(msg.hwnd);
    auto* self = reinterpret_cast<ResponsiveBar*>(GetWindowLongPtrW(bar, GWLP_USERDATA));
    if (!self) return false;
    const bool field = msg.hwnd == self->item(Width) || msg.hwnd == self->item(Height), list = msg.hwnd == self->item(Device) || msg.hwnd == self->item(Agent);
    const auto down = [](int key) { return GetKeyState(key) < 0; };
    if (msg.message == WM_KEYDOWN) {
        const auto key = msg.wParam;
        if (list && ComboBox_GetDroppedState(msg.hwnd)) return false;
        // Back to the page; the mode stays.
        if (key == VK_ESCAPE) {
            if (auto* tab = self->fWindow.tab(); tab && tab->child) SetFocus(tab->keys());
            return true;
        }
        if (key == VK_RETURN) {
            if (field) self->sized();
            else if (!list) SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
            return true;
        }
        if (field && down(VK_CONTROL) && !down(VK_MENU) && !down(VK_SHIFT) && (key == 'A' || key == 'Z' || key == 'C' || key == 'V' || key == 'X')) {
            if (key != 'A') return false;
            SendMessageW(msg.hwnd, EM_SETSEL, 0, -1);
            return true;
        }
        // The browser's keys. F4 opens a list.
        if (down(VK_CONTROL) || (key >= VK_F1 && key <= VK_F12 && !(list && key == VK_F4))) return self->fWindow.handle(msg);
    }
    // Alt and a letter of the bar is its own, and Alt+Down in a list.
    if (msg.message == WM_SYSKEYDOWN && !wcschr(L"DRUX", wchar_t(msg.wParam)) && !(list && (msg.wParam == VK_DOWN || msg.wParam == VK_UP))) return self->fWindow.handle(msg);
    return IsDialogMessageW(bar, &msg);
}

LRESULT CALLBACK ResponsiveBar::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCCREATE) {
        auto* made = static_cast<ResponsiveBar*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        made->fHwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(made));
    }
    auto* self = reinterpret_cast<ResponsiveBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self && self->fHwnd == hwnd ? self->handle(msg, w, l) : DefWindowProcW(hwnd, msg, w, l);
}

LRESULT ResponsiveBar::handle(UINT msg, WPARAM w, LPARAM l)
{
    const auto color = fWindow.colors();
    auto brush = [&](COLORREF back) {
        SetTextColor(HDC(w), color.ink);
        SetBkColor(HDC(w), back);
        SetDCBrushColor(HDC(w), back);
        return LRESULT(GetStockObject(DC_BRUSH));
    };
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: return brush(color.input);
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: return brush(color.bar);
    case WM_DRAWITEM: paintButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_LBUTTONDOWN:
        for (int i = 0; i < 2; ++i) {
            const POINT point { short(LOWORD(l)), short(HIWORD(l)) };
            if (PtInRect(&fFields[i], point)) SetFocus(item(i ? Height : Width));
        }
        return 0;
    case WM_COMMAND: {
        const int part = LOWORD(w), code = HIWORD(w);
        if (fFilling) return 0;
        // A field counts when it is left or with Enter, not at each digit.
        const bool typed = (part == Width || part == Height) && code == EN_KILLFOCUS, pressed = (part == Rotate || part == Exit || part == IDCANCEL) && code == BN_CLICKED,
                   chosen = (part == Device || part == Agent) && code == CBN_SELCHANGE;
        // Later: leaving the mode ends this.
        if (typed || pressed || chosen) onMain([this, part, typed, alive = std::weak_ptr(fAlive)] {
            if (!alive.expired()) typed ? sized() : press(part);
        });
        return 0;
    }
    }
    return DefWindowProcW(fHwnd, msg, w, l);
}

void ResponsiveBar::paint()
{
    buffered(fHwnd, [this](HDC dc, const RECT& client) {
        const auto color = fWindow.colors();
        const Painter painter { dc };
        painter.fill(client, color.bar);
        for (const auto& field : fFields) painter.fill(field, color.input, px(6));
        if (fRoom.right > fRoom.left) painter.text(fRoom, fWindow.smallFont, color.soft, fText.c_str(), DT_LEFT);
        painter.fill({ 0, client.bottom - 1, client.right, client.bottom }, mix(color.bar, color.ink, 22));
    });
}

void ResponsiveBar::paintButton(const DRAWITEMSTRUCT& item)
{
    const auto color = fWindow.colors();
    const Painter painter { item.hDC };
    painter.fill(item.rcItem, color.bar);
    painter.fill(item.rcItem, item.itemState & ODS_SELECTED ? mix(color.input, color.ink, 20) : color.input, px(6));
    RECT area = item.rcItem;
    SelectObject(item.hDC, fWindow.smallFont);
    SetTextColor(item.hDC, color.ink);
    SetBkMode(item.hDC, TRANSPARENT);
    DrawTextW(item.hDC, windowText(item.hwndItem).c_str(), -1, &area, DT_CENTER | DT_VCENTER | DT_SINGLELINE | (item.itemState & ODS_NOACCEL ? DT_HIDEPREFIX : 0));
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) painter.frame(item.rcItem, color.accent, px(2));
}

// ---- The tab and the window ----

// Where its page is in the room there is.
RECT Tab::responsiveRect(RECT room) const
{
    if (!responsive.active) return room;
    const LONG width = std::min<LONG>(room.right - room.left, window.px(responsive.width)), height = std::min<LONG>(room.bottom - room.top, window.px(responsive.height));
    const LONG left = room.left + (room.right - room.left - width) / 2, top = room.top + (room.bottom - room.top - height) / 2;
    return { left, top, left + width, top + height };
}

bool Window::canBeResponsive() const { return !tor && tab() && !tab()->popped && (tab()->responsive.active || (tab()->page && !tab()->failed)); }

void Window::toggleResponsive()
{
    if (!canBeResponsive()) return;
    auto state = tab()->responsive.active ? tab()->responsive : lastResponsive;
    state.active = !tab()->responsive.active;
    if (state.active) needBars();
    setResponsive(*tab(), state);
}

void Window::setResponsive(Tab& tab, desktop::ResponsiveState state)
{
    state = ResponsiveNormalized(std::move(state));
    if (state == tab.responsive) return;
    const auto agent = [](const desktop::ResponsiveState& state) { const auto* given = ResponsiveUserAgent(state); return std::string(given ? given : ""); };
    const bool other = agent(state) != agent(tab.responsive);
    tab.responsive = state;
    if (state.active) {
        lastResponsive = state;
        lastResponsive.active = false;
    }
    const bool had = responsive && IsChild(responsive->hwnd(), GetFocus());
    layout();
    if (had && !responsive && tab.child) SetFocus(tab.keys());
    invalidate();
    if (!other || !tab.page) return;
    // As in Safari, the page loads again with the agent it now has.
    tab.applyUserAgent();
    if (!tab.failed) WKPageReload(tab.page);
}

// Before the rows above the page are counted.
void Window::applyResponsive()
{
    const bool wanted = tab() && tab()->responsive.active && !fullscreen;
    if (wanted == bool(responsive)) return;
    if (wanted) responsive = std::make_unique<ResponsiveBar>(*this);
    else responsive = nullptr;
}
}
