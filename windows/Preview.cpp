#include "Browser.h"
#include "Menu.h"
#include "core/LinkPreview.h"
#include <dwmapi.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKView.h>

// The link preview (#645): a page over the one its link is on, outside the
// tab list until Open as Tab or Split keeps it (core/LinkPreview.h).
namespace summit::win {
namespace {
constexpr wchar_t kShadeClass[] = L"SummitPreviewShade", kFrameClass[] = L"SummitPreview";
constexpr int kHeader = 46;
enum { KeepTab = 1, KeepSplit, ClosePreview };

Window* windowOf(HWND hwnd) { return reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)); }

LRESULT CALLBACK shadeProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP) {
        if (auto* window = windowOf(hwnd)) window->closePreview();
        return 0;
    }
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, w, l);
}

LRESULT CALLBACK frameProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    auto* window = windowOf(hwnd);
    if (!window) return DefWindowProcW(hwnd, msg, w, l);
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: window->paintPreview(); return 0;
    case WM_ACTIVATE:
        // The browser window stays the active one to look at.
        if (LOWORD(w)) SendMessageW(window->hwnd, WM_NCACTIVATE, TRUE, 0);
        return 0;
    case WM_SETFOCUS:
        if (window->preview.tab && window->preview.tab->child && !window->preview.tab->failed) SetFocus(window->preview.tab->child);
        return 0;
    case WM_CTLCOLORBTN:
        SetDCBrushColor(HDC(w), window->colors().bar);
        return LRESULT(GetStockObject(DC_BRUSH));
    case WM_COMMAND:
        if (LOWORD(w) == KeepTab) window->keepPreview(false);
        else if (LOWORD(w) == KeepSplit) window->keepPreview(true);
        else if (LOWORD(w) == ClosePreview || LOWORD(w) == IDCANCEL) window->closePreview();
        return 0;
    case WM_CLOSE: window->closePreview(); return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

void registerClasses()
{
    static const bool done = [] {
        for (auto [name, proc] : { std::pair { kShadeClass, shadeProc }, { kFrameClass, frameProc } }) {
            WNDCLASSW type {};
            type.lpfnWndProc = proc;
            type.hInstance = GetModuleHandleW(nullptr);
            type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            type.hbrBackground = HBRUSH(GetStockObject(BLACK_BRUSH));
            type.lpszClassName = name;
            RegisterClassW(&type);
        }
        return true;
    }();
    (void)done;
}
}

bool Window::previewClick(WKNavigationActionRef action) const
{
    const auto click = clickOf(action);
    if (compact || !click.time || click.middle || click.ctrl) return false;
    switch (ParsePreviewClick(app.profile.tabPreferences.linkPreviewClick)) {
    case PreviewClick::Shift: return click.shift && !click.alt;
    case PreviewClick::Alt: return click.alt && !click.shift;
    case PreviewClick::Off: break;
    }
    return false;
}

bool Window::previewLink(Tab& source, const std::string& link)
{
    const LinkPreview rule { preview.source, preview.tab ? preview.tab->id : 0 };
    const auto url = rule.Target(link, source.id, tab() ? tab()->id : 0, true);
    if (url.empty() || minimized || fullscreenTab) return false;
    registerClasses();
    auto instance = GetModuleHandleW(nullptr);
    preview.source = source.id;
    preview.shade = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kShadeClass, L"", WS_POPUP, 0, 0, 0, 0, hwnd, nullptr, instance, nullptr);
    preview.frame = CreateWindowExW(WS_EX_CONTROLPARENT | WS_EX_TOOLWINDOW, kFrameClass, L"Link preview", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd, nullptr, instance, nullptr);
    if (!preview.shade || !preview.frame) {
        closePreview();
        return false;
    }
    SetLayeredWindowAttributes(preview.shade, 0, dark ? 140 : 90, LWA_ALPHA);
    for (auto popup : { preview.shade, preview.frame }) SetWindowLongPtrW(popup, GWLP_USERDATA, LONG_PTR(this));
    const DWORD corner = 2; // DWMWCP_ROUND, Windows 11
    DwmSetWindowAttribute(preview.frame, 33, &corner, sizeof(corner));
    for (auto [id, name] : { std::pair { KeepTab, L"&Open as tab" }, { KeepSplit, L"&Split" }, { ClosePreview, L"&Close" } }) {
        preview.buttons[id - 1] = CreateWindowExW(0, L"BUTTON", name, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0,
            preview.frame, HMENU(INT_PTR(id)), instance, nullptr);
        SendMessageW(preview.buttons[id - 1], WM_SETFONT, WPARAM(smallFont), FALSE);
    }
    themeDialog(preview.frame, dark);
    preview.tab = std::make_unique<Tab>(*this, PageRecord {});
    preview.tab->opener = source.id;
    preview.tab->joinVisit(source, url);
    preview.tab->container = source.container;
    layoutPreview();
    preview.tab->navigate(url);
    ShowWindow(preview.shade, SW_SHOWNA);
    ShowWindow(preview.frame, SW_SHOW);
    SetFocus(preview.tab->child && !preview.tab->failed ? preview.tab->child : preview.frame);
    return true;
}

// The page's place in the frame's window.
RECT Window::previewPage() const
{
    RECT client {};
    GetClientRect(preview.frame, &client);
    return { px(1), px(kHeader), client.right - px(1), client.bottom - px(1) };
}

void Window::layoutPreview()
{
    if (!preview.frame) return;
    RECT area = pageRect;
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&area), 2);
    SetWindowPos(preview.shade, nullptr, area.left, area.top, area.right - area.left, area.bottom - area.top, SWP_NOACTIVATE | SWP_NOZORDER);
    const int width = area.right - area.left, height = area.bottom - area.top;
    // Room around it to see, and click, the page it is over.
    const int side = std::min(px(70), width / 12), above = std::min(px(26), height / 16);
    SetWindowPos(preview.frame, nullptr, area.left + side, area.top + above, width - 2 * side, height - 2 * above, SWP_NOACTIVATE | SWP_NOZORDER);
    int x = width - 2 * side - px(8);
    for (int i = 2; i >= 0; --i) {
        const int wide = px(i == 0 ? 104 : 72);
        x -= wide;
        SetWindowPos(preview.buttons[i], nullptr, x, px(8), wide - px(6), px(kHeader - 16), SWP_NOACTIVATE | SWP_NOZORDER);
    }
    if (preview.tab) preview.tab->resized(previewPage());
    InvalidateRect(preview.frame, nullptr, FALSE);
}

void Window::paintPreview()
{
    PAINTSTRUCT ps {};
    auto dc = BeginPaint(preview.frame, &ps);
    RECT client {}, first {};
    GetClientRect(preview.frame, &client);
    GetWindowRect(preview.buttons[0], &first);
    MapWindowPoints(nullptr, preview.frame, reinterpret_cast<POINT*>(&first), 2);
    const auto color = colors();
    const Painter paint { dc };
    SetBkMode(dc, TRANSPARENT);
    paint.fill(client, color.bar);
    paint.frame(client, mix(color.bar, color.ink, 25), px(1));
    if (auto* shown = preview.tab.get()) {
        const int size = px(16), middle = (px(kHeader) - size) / 2;
        if (auto bitmap = icon(*shown, size)) paint.icon(bitmap, size, px(14), middle);
        auto title = label(*shown);
        const auto host = wide(DisplayAddress(shown->record.url));
        auto capture = shown->captureKinds() ? shown->captureNotice() : std::wstring();
        const RECT line { px(40), px(4), first.left - px(12), px(24) }, below { px(40), px(22), first.left - px(12), px(42) };
        paint.text(line, smallFont, color.ink, shown->loading && shown->record.title.empty() ? L"Loading…" : title.c_str(), DT_LEFT);
        paint.text(below, tinyFont, capture.empty() ? color.soft : RGB(216, 60, 50), capture.empty() ? host.c_str() : capture.c_str(), DT_LEFT);
        if (shown->failed) paint.text({ px(20), px(kHeader), client.right - px(20), client.bottom }, font, color.soft, shown->error.c_str());
        if (shown->loading) paint.fill({ 0, px(kHeader) - px(2), LONG(client.right * std::clamp(shown->progress, .03, 1.)), px(kHeader) }, color.accent);
    }
    EndPaint(preview.frame, &ps);
}

void Window::closePreview()
{
    if (!preview.frame && !preview.shade) return;
    auto gone = std::move(preview);
    preview = {};
    gone.tab.reset();
    for (auto popup : { gone.frame, gone.shade }) {
        if (!popup) continue;
        SetWindowLongPtrW(popup, GWLP_USERDATA, 0);
        DestroyWindow(popup);
    }
    if (!closing) {
        SetActiveWindow(hwnd);
        if (tab() && tab()->child) tab()->focus();
    }
}

void Window::keepPreview(bool split)
{
    const LinkPreview rule { preview.source, preview.tab ? preview.tab->id : 0 };
    if (!rule.Finish(rule.page, true)) return;
    auto kept = std::move(preview.tab);
    auto* page = kept.get();
    const auto source = preview.source;
    if (page->view) {
        page->show(false);
        WKViewSetParentWindow(page->view.get(), hwnd);
    }
    closePreview();
    insertTab(std::move(kept), findTab(source));
    if (auto* from = split ? findTab(source) : nullptr) tile(*page, *from, TileSide::Right);
    else selectTab(page->id);
}

bool Window::previewKey(const MSG& msg)
{
    if (!preview.frame || (msg.hwnd != preview.frame && !IsChild(preview.frame, msg.hwnd))) return false;
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, inPage = preview.tab->child && (msg.hwnd == preview.tab->child || IsChild(preview.tab->child, msg.hwnd));
    if (msg.wParam == VK_ESCAPE || (ctrl && msg.wParam == 'W')) closePreview();
    else if (ctrl && msg.wParam == VK_RETURN) keepPreview(shift);
    else if (msg.wParam == VK_F6 || (msg.wParam == VK_TAB && !inPage)) {
        // Page, Open as Tab, Split, Close, page.
        int at = -1;
        for (int i = 0; i < 3; ++i) if (GetFocus() == preview.buttons[i]) at = i;
        at += shift ? -1 : 1;
        if (at == -2) at = 2;
        SetFocus(at < 0 || at > 2 ? preview.tab->failed ? preview.frame : preview.tab->child : preview.buttons[at]);
    } else if (!inPage && msg.wParam == VK_RETURN) SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
    else return false;
    return true;
}
}
