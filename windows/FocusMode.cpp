#include "Browser.h"
#include "core/ChromeReveal.h"

// Compact Mode and Focus Mode (docs/browser-ui.md, #948): the bars and tabs
// go until the pointer rests at the window's edge or the keyboard needs them.
// The rules are core/ChromeReveal.h; the page is pushed aside, not covered.
namespace summit::win {
namespace {
int64_t now() { return int64_t(GetTickCount64()); }
}

// At the start of every layout, which goes by lift and sideWidth().
void Window::applyModes()
{
    const bool before = reveal.hides();
    reveal.setModes({ compactMode, focusMode, vertical(), fullscreen || compact });
    if (reveal.hides()) {
        const auto shown = reveal.shown();
        slide = {};
        lift = shown.top ? 0 : barsHeight() - (shown.strip ? px(3) : 0);
    } else if (before) lift = 0;
    timeModes();
}

// Runs only while a rest at an edge is timed or something is revealed.
void Window::timeModes()
{
    if (reveal.ticking()) {
        if (!std::exchange(modesTimed, true)) SetTimer(hwnd, modesTimer, UINT(ChromeReveal::kTick), nullptr);
    } else if (std::exchange(modesTimed, false)) KillTimer(hwnd, modesTimer);
}

void Window::modesPointer()
{
    if (!reveal.hides()) return;
    POINT point;
    if (!GetCursorPos(&point)) return;
    RECT client;
    GetClientRect(hwnd, &client);
    const bool here = GetAncestor(WindowFromPoint(point), GA_ROOT) == hwnd;
    ScreenToClient(hwnd, &point);
    // The title bar is beyond the edge.
    if (!here || point.y < 0) reveal.pointerLeft(now());
    else {
        const double scale = px(100) / 100.;
        // The rules know a sidebar at the left.
        reveal.pointerMoved((sideOnRight() ? client.right - 1 - point.x : point.x) / scale, point.y / scale, client.right / scale, client.bottom / scale, now());
    }
    timeModes();
}

void Window::modesTick()
{
    if (closing || !reveal.hides()) return timeModes();
    modesPointer();
    const double scale = px(100) / 100.;
    const auto shown = reveal.shown();
    if (reveal.tick(now(), shown.top ? pageRect.top / scale : 0, shown.side ? (sideRect.right - sideRect.left) / scale : 0, barsHeld())) {
        layout();
        invalidate();
    }
    timeModes();
}

// A field, a menu or the keyboard needs the bars.
void Window::needBars()
{
    showBars();
    if (!reveal.reveal(true, true)) return;
    layout();
    invalidate();
}

bool Window::tabsAway() const { return reveal.hides() && !reveal.tabsShown(); }

void Window::setModes(bool compactOn, bool focusOn)
{
    if (compact || (compactOn == compactMode && focusOn == focusMode)) return;
    const bool on = (compactOn && !compactMode) || (focusOn && !focusMode);
    const bool focusBefore = focusMode;
    compactMode = compactOn;
    focusMode = focusOn;
    // New windows take the last choice.
    if (!privateMode) app.profile.compactMode = compactOn;
    hideSearchButton();
    scrolled.Show();
    layout();
    if (on && tab()->child && !barsHeld()) tab()->focus();
    if (on) showToast((focusOn && !focusBefore ? L"Focus Mode: the page alone. " : L"Compact Mode: more room for pages. ")
        + std::wstring(L"The toolbar comes back at the window’s top edge and with Ctrl+L. ") + shortcutFor(focusOn && !focusBefore ? "focus-mode" : "compact-mode") + L" ends it.");
    else hideToast();
    invalidate();
    if (!privateMode) app.schedule();
}
}
