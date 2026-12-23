#include "PageTools.h"
#include "GroupPanel.h"
#include "MainThread.h"
#include "MediaPanel.h"
#include "Palette.h"
#include "Script.h"
#include "core/ScrollChrome.h"
#include <WebKit/WKPage.h>
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKString.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>

namespace summit::win {
namespace {
template<typename Call> Call engineCall(const char* name)
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
    return engine ? reinterpret_cast<Call>(GetProcAddress(engine, name)) : nullptr;
}
// engine/windows/page-tools.patch. An engine without them has no page tools.
const auto setScript = engineCall<void (*)(WKUserContentControllerRef, WKStringRef world, WKStringRef handler, WKStringRef source, bool allFrames, WKScriptMessageHandlerCallback, const void*)>("WKSummitSetWorldScript");

Owned<WKStringRef> text(const char* value) { return adopt(WKStringCreateWithUTF8CString(value)); }

enum Tool : size_t { Scrolling };
}

const PageTools::Script PageTools::scripts[] = {
    { scrollchrome::kWorldName, scrollchrome::kHandlerName, scrollchrome::kScript, scrollchrome::kStopScript, false, &PageTools::scrolled },
};

PageKind pageKind(const Tab& tab)
{
    return tab.window.tor ? PageKind::Tor : tab.window.privateMode ? PageKind::Private : PageKind::Ordinary;
}

PageTools::PageTools(Application& app)
    : fApp(app)
{
}

PageTools::~PageTools() = default;

template<typename Call> void PageTools::eachPage(Call call)
{
    for (const auto& window : fApp.windows) {
        for (const auto& tab : window->tabs)
            if (tab->page) call(*tab);
        if (auto* preview = window->preview.tab.get(); preview && preview->page) call(*preview);
    }
}

bool PageTools::on(size_t script, PageKind) const
{
    const auto& profile = fApp.profile;
    switch (script) {
    case Scrolling: return profile.hideToolbarWhileScrolling;
    default: return false;
    }
}

void PageTools::install(WKUserContentControllerRef ref, PageKind kind)
{
    auto known = std::ranges::find(fControllers, ref, &Controller::ref);
    const bool again = known != fControllers.end();
    if (!again) known = fControllers.insert(known, { ref, kind });
    else std::ranges::fill(known->on, false);
    update(*known, again);
}

// Only what changed: a handler that is taken away and put back is dead for
// the scripts of open pages. again: that happened to all of them.
void PageTools::update(Controller& controller, bool again)
{
    for (size_t i = 0; setScript && i < std::size(scripts); ++i) {
        const auto& script = scripts[i];
        const bool now = on(i, controller.kind);
        if (std::exchange(controller.on[i], now) == now) continue;
        setScript(controller.ref, text(script.world).get(), text(script.handler).get(), now ? text(script.source).get() : nullptr, script.allFrames, message, &script);
        // Open pages follow without loading again.
        const auto world = wide(script.world);
        eachPage([&](Tab& tab) {
            if (pageKind(tab) != controller.kind) return;
            if (!now || again) askWorld(tab, world.c_str(), script.stop, {});
            if (now) askWorld(tab, world.c_str(), script.source, {});
        });
    }
}

void PageTools::changed()
{
    for (auto& controller : fControllers) update(controller);
    if (fApp.profile.hideToolbarWhileScrolling) return;
    for (const auto& window : fApp.windows) window->showBars();
}

void PageTools::message(WKScriptMessageRef message, WKCompletionListenerRef listener, const void* context)
{
    if (listener) WKCompletionListenerComplete(listener, text("").get());
    auto* app = Application::shared;
    auto frame = WKScriptMessageGetFrameInfo(message);
    auto page = frame ? WKFrameInfoGetPage(frame) : nullptr;
    auto body = WKScriptMessageGetBody(message);
    if (!app || !app->tools || !page || !body || WKGetTypeID(body) != WKStringGetTypeID() || WKStringGetLength(static_cast<WKStringRef>(body)) > 65536) return;
    Tab* sender = nullptr;
    app->tools->eachPage([&](Tab& tab) { if (tab.page == page) sender = &tab; });
    const auto& script = *static_cast<const Script*>(context);
    // The last words of a script whose setting was just turned off.
    if (sender && !sender->window.closing && app->tools->on(size_t(&script - scripts), pageKind(*sender)))
        (app->tools.get()->*script.said)(*sender, utf8(string(static_cast<WKStringRef>(body))), frame);
}

void PageTools::starting(Tab& tab)
{
    if (tab.window.tab() != &tab) return;
    tab.window.revealBars();
}

// ------------------------------------------------- the toolbar and scrolling

void PageTools::scrolled(Tab& tab, const std::string& said, WKFrameInfoRef)
{
    if (tab.window.tab() != &tab) return;
    if (const auto position = scrollchrome::ParseMessage(said)) tab.window.pageScrolled(*position);
}

// The bars above the page's notices, without them.
int Window::barsHeight() const
{
    return px((vertical() || compact ? 0 : 38) + (finding ? 88 : 50));
}

// The keyboard, a menu, a list or a drag needs them, or the pointer is at the
// window's top edge, on its title bar, or on the bars while they are there.
bool Window::barsInUse() const
{
    if (finding || editing || drag.key || drag.resizing || media || panel || asking || (palette && palette->visible())) return true;
    const auto focus = GetFocus();
    if (focus == address || focus == find || (focus == hwnd && focusKey)) return true;
    GUITHREADINFO thread { sizeof(thread) };
    if (GetGUIThreadInfo(GetCurrentThreadId(), &thread) && (thread.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE))) return true;
    return pointerAtBars();
}

bool Window::pointerAtBars() const
{
    POINT point;
    if (!GetCursorPos(&point) || GetAncestor(WindowFromPoint(point), GA_ROOT) != hwnd) return false;
    ScreenToClient(hwnd, &point);
    return point.y < (scrolled.Hidden() ? px(2) : barsHeight());
}

void Window::pageScrolled(const scrollchrome::Position& position)
{
    if (!app.profile.hideToolbarWhileScrolling || fullscreen || minimized || closing || !tab() || tab()->popped) return;
    scrolled.SetHeight(barsHeight() * 96. / dpi);
    bool changed = scrolled.SetNeeded(barsInUse());
    changed |= scrolled.Scrolled(position, int64_t(GetTickCount64()));
    if (changed) slideBars();
}

// Back with a slide, or (showBars) at once: a menu or a field opens there.
void Window::revealBars()
{
    if (scrolled.Show()) slideBars();
}

void Window::showBars()
{
    scrolled.Show();
    if (lift) placeBars(0);
}

void Window::placeBars(int up)
{
    KillTimer(hwnd, slideTimer);
    slide = {};
    lift = up;
    layout();
    invalidate();
}

void Window::slideBars()
{
    const int target = scrolled.Hidden() ? barsHeight() : 0;
    if (target == lift) return;
    BOOL animated = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animated, 0);
    if (!animated || minimized || !IsWindowVisible(hwnd)) return placeBars(target);
    slide = { lift, target, GetTickCount64() };
    SetTimer(hwnd, slideTimer, USER_TIMER_MINIMUM, nullptr);
}

void Window::stepBars()
{
    constexpr double kSlide = 200; // ms
    const double t = double(GetTickCount64() - slide.start) / kSlide;
    if (!slide.start || t >= 1) return placeBars(slide.start ? slide.to : lift);
    // Fast first, then to a stop.
    const double done = 1 - (1 - t) * (1 - t) * (1 - t);
    // Not all of the way before the end: the page's height changes there.
    const int next = std::max(1, slide.from + int((slide.to - slide.from) * done));
    if (next == lift) return;
    lift = next;
    layout();
    invalidate();
    UpdateWindow(hwnd);
}

// While they are away: the pointer at the top edge brings them back, and
// they stay until it has left them.
void Window::barsPointer(const MSG& msg)
{
    if ((msg.message != WM_MOUSEMOVE && msg.message != WM_NCMOUSEMOVE) || !scrolled.Hidden() || !pointerAtBars()) return;
    if (scrolled.SetNeeded(true)) slideBars();
}
}
