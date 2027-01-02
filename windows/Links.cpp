#include "Browser.h"
#include "Containers.h"
#include "MainThread.h"
#include "core/LinkPrivacy.h"
#include "core/TabOrganizer.h"

// Where a link opens: the tab that already shows it (#731), where a rule says
// (#715, core/LinkRouting.h) and small windows (#716). docs/tabs-and-links.md,
// docs/windows.md.
namespace summit::win {

Window* Application::switchToOpenTab(const std::string& url, Tab* source, const Window* here)
{
    const auto mode = ParseSwitchToOpen(profile.tabPreferences.switchToOpen);
    if (mode == SwitchToOpen::Off || (source && source->unrecorded())) return nullptr;
    auto entry = [](const Tab& tab, bool here) { return LoadedTab { tab.id, tab.record.url, tab.container, here, tab.lastUsed }; };
    // Only a tab with the same cookies shows the same page.
    const auto container = source ? source->container : 0;
    // A link to a place on the page itself stays on it.
    if (source && FindOpenTab({ entry(*source, true) }, url, container, mode)) return nullptr;
    if (source) here = &source->window;
    std::vector<LoadedTab> open;
    for (const auto& window : windows) {
        if (window->privateMode || window->closing) continue;
        for (const auto& tab : window->tabs)
            if (tab.get() != source && !tab->unrecorded()) open.push_back(entry(*tab, window.get() == here));
    }
    const auto id = FindOpenTab(open, url, container, mode);
    for (const auto& window : windows) {
        auto* found = id ? window->findTab(id) : nullptr;
        if (!found) continue;
        // To the link's place on the page.
        const bool place = found->record.url != url && url.find('#') != std::string::npos;
        window->showTab(id);
        if (place) found->navigate(url, source != nullptr);
        if (!source || window.get() != here) {
            if (IsIconic(window->hwnd)) ShowWindow(window->hwnd, SW_RESTORE);
            SetForegroundWindow(GetLastActivePopup(window->hwnd));
        }
        return window.get();
    }
    return nullptr;
}

// An address from another application, or from the command line of a second
// start. Private windows are never used for one.
void Application::openOutside(Window& at, const std::string& url)
{
    if (switchToOpenTab(url, nullptr, &at)) return;
    if (at.tab()->record.url.empty() && !at.tab()->container) at.navigate(url);
    else at.open({ url });
}

// ---- Rules for links (#715) ----

namespace {
void present(Window& window)
{
    if (IsIconic(window.hwnd)) ShowWindow(window.hwnd, SW_RESTORE);
    SetForegroundWindow(window.hwnd);
}

// A rule means the page, not the redirector in front of it.
std::string withoutRedirector(const std::string& url) { return linkRules().Debounce(url, false).value_or(url); }
}

// Names that are not here: Summit for Windows has no profiles, and a container
// or space can be another device's. As if the rule were not there, except that a
// link meant for a private window never opens in an ordinary one (#715).
static bool elsewhere(const Application& app, const routing::Decision& decision)
{
    return decision.target != routing::Target::PrivateWindow
        && (!decision.profile.empty() || (!decision.space.empty() && !app.spaceNamed(decision.space))
            || (!decision.container.empty() && !(app.containers && app.containers->named(decision.container))));
}

bool Application::openRouted(const std::string& url, const routing::Decision& decision, Tab* from, bool select)
{
    if (elsewhere(*this, decision)) return false;
    const auto container = decision.container.empty() || decision.target == routing::Target::PrivateWindow ? 0 : containers->named(decision.container);
    // The rule chose the place: a site's own container does not take it back.
    const auto put = [this](int64_t before) {
        for (const auto& window : windows)
            for (const auto& tab : window->tabs) if (tab->id > before) tab->placed = true;
    };
    const auto* named = decision.target == routing::Target::Tab || decision.target == routing::Target::Window ? spaceNamed(decision.space) : nullptr;
    // In a tab of that space, which shows with it.
    if (named) {
        const auto place = named->id;
        // Where a followed link would load is right already.
        if (from && decision.target == routing::Target::Tab && from->window.spacesOn() && from->window.spaceOf(*from).id == place
            && (!container || from->container == container)) return false;
        auto* window = decision.target == routing::Target::Window ? open(false) : from ? &from->window.tabHome() : outsideWindow();
        if (!window || window->privateMode) return false;
        const auto opener = from ? from->id : 0;
        // The empty tab of the new window goes.
        const auto blank = decision.target == routing::Target::Window ? window->tab()->id : 0;
        const auto* made = window->open({ url }, false, nullptr, nullptr, container);
        if (!made) return false;
        const auto id = made->id;
        auto* tab = window->findTab(id);
        tab->space = place;
        tab->opener = opener;
        tab->placed = true;
        if (select) window->selectTab(id);
        else {
            window->follow();
            if (tab->unloaded()) tab->load();
        }
        if (blank && window->findTab(blank)) window->remove({ blank }, false);
        if (!from || (select && &from->window != window)) present(*window);
        return true;
    }
    switch (decision.target) {
    case routing::Target::Default: return false;
    // A link followed in a page opens in a tab anyway.
    case routing::Target::Tab:
        if (from && from->container == container) return false;
        if (auto* window = from ? &from->window.tabHome() : outsideWindow()) {
            if (!from || select) present(*window);
            if (container || from) {
                const auto before = Tab::newID();
                window->open({ url }, select, nullptr, from, container);
                put(before);
            } else openOutside(*window, url);
            return true;
        }
        return false;
    case routing::Target::SmallWindow: return openSmall(false, url, from && !select ? &from->window : nullptr, nullptr, container);
    case routing::Target::PrivateWindow:
    case routing::Target::Window: {
        WindowSession session;
        session.tabs.push_back({ url });
        session.containers.push_back(container);
        const auto before = Tab::newID();
        auto* window = open(decision.target == routing::Target::PrivateWindow, &session);
        if (container) put(before);
        if (window && !select && from) SetForegroundWindow(from->window.hwnd);
        else if (window) present(*window);
        return window || decision.target == routing::Target::PrivateWindow;
    }
    }
    return false;
}

bool Application::routeOutside(const std::string& url)
{
    if (profile.linkRouting.Empty()) return false;
    const auto address = withoutRedirector(url);
    return openRouted(address, routing::Route(profile.linkRouting, { address, "", true }), nullptr, true);
}

bool Application::routeFollowed(Tab& tab, const std::string& url, bool select)
{
    if (tab.unrecorded() || std::ranges::none_of(profile.linkRouting.rules, [](const auto& rule) { return rule.enabled && rule.pages; })) return false;
    const auto address = withoutRedirector(url);
    if (linkprivacy::SameSite(address, tab.record.url)) return false;
    const auto decision = routing::Route(profile.linkRouting, { address, "", false });
    if (decision.rule < 0 || decision.target == routing::Target::Default || elsewhere(*this, decision)
        || (decision.target == routing::Target::Tab && decision.space.empty()
            && (decision.container.empty() || containers->named(decision.container) == tab.container))) return false;
    // Not a window from inside the engine's question.
    onMain([this, id = tab.id, address, decision, select] {
        if (auto* from = tabWithID(id)) openRouted(address, decision, from, select);
    });
    return true;
}

std::optional<std::string> Application::rewrittenAddress(const std::string& url) const
{
    return profile.linkRouting.rewrites.empty() ? std::nullopt : routing::Rewrite(profile.linkRouting, url);
}

// The ordinary browser window used last, or a new one.
Window* Application::outsideWindow()
{
    Window* last = nullptr;
    for (const auto& window : windows)
        if (!window->privateMode && !window->compact && !window->closing && window->tab() && (!last || window->tab()->turn > last->tab()->turn)) last = window.get();
    return last ? last : open(false);
}

// ---- Small windows (#716) ----

// over: the window that stays in front.
Window* Application::openSmall(bool privateMode, const std::string& url, Window* over, Tab* from, uint32_t container)
{
    if (from && from->offTheRecord) {
        // Known before the page loads.
        const auto id = from->id;
        auto* window = open(privateMode, nullptr, false, true);
        from = tabWithID(id);
        if (!window || !from) return window;
        window->tab()->joinVisit(*from, url);
        window->tab()->navigate(url);
        present(over ? *over : *window);
        return window;
    }
    WindowSession session;
    session.tabs.push_back({ url });
    session.containers.push_back(container);
    auto* window = open(privateMode, &session, false, true);
    if (window) present(over ? *over : *window);
    return window;
}

void Window::setAbove(bool on)
{
    if (above == on || (on && !compact)) return;
    above = on;
    SetWindowPos(hwnd, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

bool Application::frontIsAbove() const
{
    const auto front = GetForegroundWindow();
    return std::ranges::any_of(windows, [front](const auto& window) { return window->above && window->hwnd == front; });
}

bool Window::canBeSmall() const { return !compact && !tor; }

void Application::moveToSmall(Tab& tab)
{
    if (!tab.window.canBeSmall()) return;
    const auto id = tab.id;
    auto* to = open(tab.window.privateMode, nullptr, false, true);
    if (!to) return;
    to->blankTab = to->tab()->id;
    if (auto* moving = tabWithID(id)) moveToWindow(*moving, *to);
    to->blankTab = 0;
}

// Those nobody used for the hours of the setting close, each once its page has
// nothing typed or running; their pages are in Recently Cleaned (#1371). Not
// the window of a web app.
void Application::watchSmallWindows()
{
    if (smallTimer) KillTimer(nullptr, std::exchange(smallTimer, 0));
    const int hours = SmallWindowHours(profile.smallWindowHours);
    if (!hours || ending) return;
    const auto front = GetForegroundWindow();
    std::vector<HygieneTab> small;
    for (const auto& window : windows) {
        if (!window->compact || !window->webApp.empty() || window->closing || !window->tab()) continue;
        auto one = window->hygieneTabs().front();
        one.id = int64_t(window->id);
        one.lastUsed = window->usedAt;
        one.shown = window->hwnd == front;
        small.push_back(std::move(one));
    }
    const auto now = TabUseNow();
    const auto due = SmallWindowsToClose(small, now, hours);
    for (const auto& window : windows) {
        if (std::ranges::find(due, int64_t(window->id)) == due.end()) continue;
        window->usedAt = now; // asked again after the same time
        const auto close = [hwnd = window->hwnd] {
            for (const auto& one : shared->windows)
                if (one->hwnd == hwnd && !one->closing && one->tab()) {
                    one->recordCleaned({ one->tab()->id });
                    return void(PostMessageW(hwnd, WM_CLOSE, 1, 0));
                }
        };
        if (!window->tab()->page) onMain(close);
        else ifIdle(window->tab()->id, [close](Tab* tab) { if (tab) close(); });
    }
    if (!due.empty())
        for (auto& one : small) if (std::ranges::find(due, one.id) != due.end()) one.lastUsed = now;
    if (const auto delay = CleanUpDelay(NextSmallWindowClose(small, hours), now); delay >= 0)
        smallTimer = SetTimer(nullptr, 0, UINT(delay * 1000), [](HWND, UINT, UINT_PTR, DWORD) { if (shared) shared->watchSmallWindows(); });
}

// The engine adds to the size of the page what getWindowFrame has more than
// the page has.
void Tab::popUpSized(WKRect frame)
{
    if (!std::exchange(sizeWaits, false) || window.app.profile.PopUpsAsTabs(true) || !child) return;
    RECT outer {}, inner {};
    GetWindowRect(window.hwnd, &outer);
    GetClientRect(child, &inner);
    const double scale = window.dpi / 96.;
    const auto asked = [scale](double wanted, LONG whole, LONG page) { return std::abs(wanted - whole) < 1 ? 0 : int(wanted - whole + page / scale); };
    const int width = asked(frame.size.width, outer.right - outer.left, inner.right), height = asked(frame.size.height, outer.bottom - outer.top, inner.bottom);
    if (width <= 0 && height <= 0) return;
    // Not inside the page's own message.
    onMain([id = id, width, height] {
        auto* tab = Application::shared ? summit::win::tabWithID(id) : nullptr;
        if (!tab || !tab->window.canBeSmall()) return;
        Application::shared->moveToSmall(*tab);
        // Another object stands for it in its new window.
        tab = summit::win::tabWithID(id);
        if (tab && tab->window.compact) tab->window.askSize(width, height);
    });
}

// Of the page, in CSS pixels; 0: as it is.
void Window::askSize(int width, int height)
{
    RECT outer {}, page {};
    GetWindowRect(hwnd, &outer);
    if (!tab() || !tab()->child || !GetClientRect(tab()->child, &page)) return;
    MONITORINFO monitor { sizeof(monitor) };
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    const auto size = [&](int wanted, int least, LONG now, LONG inside, LONG most) {
        return std::min<LONG>(most, wanted > 0 ? now - inside + px(std::clamp(wanted, least, 4000)) : now);
    };
    const LONG w = size(width, 320, outer.right - outer.left, page.right, work.right - work.left), h = size(height, 240, outer.bottom - outer.top, page.bottom, work.bottom - work.top);
    SetWindowPos(hwnd, nullptr, std::clamp(outer.left, work.left, work.right - w), std::clamp(outer.top, work.top, work.bottom - h), w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

Window& Window::tabHome()
{
    if (!compact || closing) return *this;
    Window* home = nullptr;
    for (const auto& window : app.windows)
        if (!window->compact && !window->closing && window->privateMode == privateMode && window->tor == tor && window->tab()
            && (!home || window->tab()->turn > home->tab()->turn)) home = window.get();
    // Not a tab of last time's windows, which may open with it.
    if (!home && (home = app.open(privateMode)) && home->tabs.size() == 1 && home->tab()->record.url.empty()) home->blankTab = home->tab()->id;
    return home ? *home : *this;
}

void Window::dropBlank()
{
    const auto blank = std::exchange(blankTab, 0);
    if (!blank || !findTab(blank) || tabs.size() < 2) return;
    if (tab()->id == blank) select(active ? 0 : 1);
    remove({ blank }, false);
}
}
