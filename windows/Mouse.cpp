#include "Browser.h"
#include "MainThread.h"
#include "Paint.h"
#include "Script.h"
#include "core/Commands.h"
#include "core/PageSelection.h"
#include <cmath>
#include <windowsx.h>

// Mouse gestures and the extra mouse buttons (#717): core/MouseGestures.h
// reads the drawing, this holds the right button back from the page, shows
// the trail and runs the command. docs/tabs-and-links.md.
namespace summit::win {
namespace {
constexpr wchar_t kTrail[] = L"SummitGestureTrail";
// What the trail's window does not show.
constexpr COLORREF kClear = RGB(1, 2, 3);

LRESULT CALLBACK trailProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps {};
        auto screen = BeginPaint(hwnd, &ps);
        RECT client;
        GetClientRect(hwnd, &client);
        auto dc = CreateCompatibleDC(screen);
        auto bitmap = CreateCompatibleBitmap(screen, client.right, client.bottom);
        auto old = SelectObject(dc, bitmap);
        SetBkMode(dc, TRANSPARENT);
        const Painter painter { dc };
        painter.fill(client, kClear);
        for (const auto& window : Application::shared->windows) if (window->gesture.trail == hwnd) window->paintTrail(dc, client);
        BitBlt(screen, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
}

void Window::paintTrail(HDC dc, const RECT& client)
{
    const auto color = colors();
    std::vector<POINT> points;
    for (const auto& [x, y] : gesture.strokes.Points()) {
        POINT point { LONG(std::lround(x * dpi / 96)), LONG(std::lround(y * dpi / 96)) };
        ScreenToClient(gesture.trail, &point);
        points.push_back(point);
    }
    if (points.size() > 1) {
        auto pen = CreatePen(PS_SOLID, px(4), color.accent);
        auto old = SelectObject(dc, pen);
        Polyline(dc, points.data(), int(points.size()));
        SelectObject(dc, old);
        DeleteObject(pen);
    }
    // What letting go does, in the middle near the bottom.
    const auto* command = commands::Find(gesture.strokes.Action(app.profile.mouse));
    const auto text = wide(mouse::StrokeArrows(gesture.strokes.Strokes())) + (command ? L"  " + wide(std::string(command->label)) : std::wstring());
    if (text.empty()) return;
    const Painter painter { dc };
    const int width = std::min<int>(painter.width(font, text) + px(32), client.right - px(16));
    const int left = (client.right - width) / 2, top = client.bottom - px(80);
    const RECT box { left, top, left + width, top + px(36) };
    painter.fill(box, color.bar, px(8));
    painter.text(box, font, command ? color.ink : color.soft, text.c_str());
}

void Window::endGesture()
{
    gesture.strokes.Cancel();
    if (gesture.trail) DestroyWindow(std::exchange(gesture.trail, nullptr));
    if (GetCapture() == hwnd) ReleaseCapture();
}

void Window::finishSwipe(bool commit)
{
    KillTimer(hwnd, swipeTimer);
    const auto owner = std::exchange(swipeTab, 0);
    const auto go = historySwipe.End();
    if (swipeLabel) ShowWindow(swipeLabel, SW_HIDE);
    if (commit && go && app.profile.mouse.historySwipe && GetForegroundWindow() == hwnd && tab() && tab()->id == owner)
        command(go < 0 ? Back : Forward);
}

void Window::wheelResult(Tab& source, double dx, double dy, bool fingers, bool used, bool end, bool pending)
{
    if (swipeTab && swipeTab != source.id) finishSwipe(false);
    if (!app.profile.mouse.historySwipe || !fingers || GetForegroundWindow() != hwnd || !source.child
        || !source.page || tab() != &source || source.coversPage()) {
        if (swipeTab) finishSwipe(false);
        return;
    }
    swipeTab = source.id;
    historySwipe.Result(dx, dy, true, used, pending, WKPageCanGoBack(source.page), WKPageCanGoForward(source.page),
        GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYOUTRTL, int64_t(GetTickCount64()));
    if (pending) KillTimer(hwnd, swipeTimer);
    else SetTimer(hwnd, swipeTimer, end ? 1 : UINT(HistorySwipe::kPause), nullptr);
    auto text = historySwipe.Label();
    if (text.empty()) {
        if (swipeLabel) ShowWindow(swipeLabel, SW_HIDE);
        return;
    }
    if (!swipeLabel)
        swipeLabel = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, L"STATIC", L"",
            WS_CHILD | WS_DISABLED | SS_CENTER | SS_CENTERIMAGE, 0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    RECT page {};
    GetWindowRect(source.child, &page);
    MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT*>(&page), 2);
    SetWindowTextW(swipeLabel, wide(text).c_str());
    SetWindowPos(swipeLabel, HWND_TOP, (page.left + page.right - px(100)) / 2, page.bottom - px(60),
        px(100), px(36), SWP_SHOWWINDOW | SWP_NOACTIVATE);
}

// True when the message is not for the page.
bool Window::mouseKey(const MSG& msg)
{
    const auto& settings = app.profile.mouse;
    if (msg.message == WM_XBUTTONDOWN || msg.message == WM_XBUTTONDBLCLK || msg.message == WM_XBUTTONUP) {
        if (GetAncestor(msg.hwnd, GA_ROOT) != hwnd) return false;
        if (msg.message == WM_XBUTTONUP) {
            const int button = GET_XBUTTON_WPARAM(msg.wParam) == XBUTTON1 ? 4 : 5;
            if (const auto number = commandNumber(CommandForButton(settings, button))) command(number);
        }
        return true;
    }
    const double x = msg.pt.x * 96. / dpi, y = msg.pt.y * 96. / dpi;
    if (gesture.strokes.Active()) {
        switch (msg.message) {
        case WM_MOUSEMOVE:
            if (!gesture.strokes.Move(x, y)) return true;
            if (!gesture.trail) {
                static const bool registered = [] {
                    WNDCLASSW type {};
                    type.lpfnWndProc = trailProc;
                    type.hInstance = GetModuleHandleW(nullptr);
                    type.lpszClassName = kTrail;
                    return RegisterClassW(&type) != 0;
                }();
                if (!registered) return true;
                RECT area = pageRect;
                MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&area), 2);
                gesture.trail = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kTrail, L"", WS_POPUP,
                    area.left, area.top, area.right - area.left, area.bottom - area.top, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
                if (!gesture.trail) return true;
                SetLayeredWindowAttributes(gesture.trail, kClear, 0, LWA_COLORKEY);
                ShowWindow(gesture.trail, SW_SHOWNOACTIVATE);
            }
            InvalidateRect(gesture.trail, nullptr, FALSE);
            return true;
        case WM_RBUTTONUP: {
            const auto run = gesture.strokes.End(settings);
            const bool drawn = gesture.strokes.WasGesture();
            const auto page = gesture.page;
            const auto press = gesture.press;
            endGesture();
            if (run) {
                if (const auto number = commandNumber(*run)) command(number);
            } else if (!drawn && IsWindow(page)) {
                // A plain click, at the place of the press: the page's menu.
                SendMessageW(page, WM_RBUTTONDOWN, press.wParam, press.lParam);
                if (IsWindow(page)) SendMessageW(page, WM_RBUTTONUP, press.wParam & ~WPARAM(MK_RBUTTON), press.lParam);
            }
            return true;
        }
        case WM_KEYDOWN:
            if (msg.wParam != VK_ESCAPE) return false;
            [[fallthrough]];
        case WM_LBUTTONDOWN: case WM_MBUTTONDOWN: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
            endGesture();
            // The release to come belongs to nothing.
            gesture.swallow = true;
            return true;
        }
        return false;
    }
    if (msg.message == WM_RBUTTONUP && std::exchange(gesture.swallow, false)) return true;
    if (msg.message != WM_RBUTTONDOWN && msg.message != WM_RBUTTONDBLCLK) return false;
    gesture.swallow = false;
    if (!settings.gestures || fullscreenTab) return false;
    const Tab* pressed = nullptr;
    for (const auto& item : tabs) if (item->visible && item->child && (msg.hwnd == item->child || IsChild(item->child, msg.hwnd))) pressed = item.get();
    if (!pressed) return false;
    if (pressed != tab()) selectTab(pressed->id);
    dismiss();
    gesture.page = msg.hwnd;
    gesture.press = msg;
    gesture.press.message = WM_RBUTTONDOWN;
    gesture.strokes.Begin(x, y);
    SetCapture(hwnd);
    return true;
}

// ---- The page's selection (#740) ----

void Window::jumpToSelection()
{
    if (!tab() || !tab()->page) return;
    askWorld(*tab(), L"summit-selection", std::string("String(") + pageselection::kJumpToSelectionScript + ")", [](Tab&, std::optional<std::string> found) {
        if (found != "true") MessageBeep(MB_OK);
    });
}

std::wstring Window::searchEngineName() const
{
    return tor ? L"DuckDuckGo" : wide(CurrentSearchEngine(unrecorded()).name);
}

// A new tab beside this one, with this window's search engine.
void Window::searchSelection()
{
    if (!tab() || !tab()->page) return;
    askWorld(*tab(), L"summit-selection", pageselection::kSelectionForFindScript, [](Tab& tab, std::optional<std::string> selected) {
        const auto terms = pageselection::FindText(selected.value_or(""));
        if (terms.empty() || tab.window.closing) {
            MessageBeep(MB_OK);
            return;
        }
        // Not inside its page's own answer.
        onMain([id = tab.id, terms] {
            auto* tab = tabWithID(id);
            if (!tab || tab->window.closing) return;
            tab->window.searchFor(*tab, terms);
        });
    });
}

void Window::searchFor(Tab& from, const std::string& terms)
{
    PageRecord page;
    page.url = tor ? summit::tor::kTorSearchPrefix + PercentEncode(terms) : SearchURL(terms, unrecorded());
    open(std::move(page), true, nullptr, &from);
}

// The find field gets the selected text; an open find bar shows it.
void Window::findSelection()
{
    if (!tab() || !tab()->page) return;
    askWorld(*tab(), L"summit-selection", pageselection::kSelectionForFindScript, [](Tab& tab, std::optional<std::string> selected) {
        const auto text = pageselection::FindText(selected.value_or(""));
        auto& window = tab.window;
        if (text.empty() || window.closing) MessageBeep(MB_OK);
        else {
            // Only the next Find next moves the selection.
            window.fillingFind = true;
            SetWindowTextW(window.find, wide(text).c_str());
            window.fillingFind = false;
            if (!window.finding) window.showToast(L"Find next (F3) looks for “" + wide(DisplayText(text, 60)) + L"”.");
        }
    });
}
}
