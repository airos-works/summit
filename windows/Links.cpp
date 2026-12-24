#include "Browser.h"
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
    if (mode == SwitchToOpen::Off || (source && source->window.privateMode)) return nullptr;
    auto entry = [](const Tab& tab, bool here) { return LoadedTab { tab.id, tab.record.url, 0, here, tab.lastUsed }; };
    // A link to a place on the page itself stays on it.
    if (source && FindOpenTab({ entry(*source, true) }, url, 0, mode)) return nullptr;
    if (source) here = &source->window;
    std::vector<LoadedTab> open;
    for (const auto& window : windows) {
        if (window->privateMode || window->closing) continue;
        for (const auto& tab : window->tabs)
            if (tab.get() != source) open.push_back(entry(*tab, window.get() == here));
    }
    const auto id = FindOpenTab(open, url, 0, mode);
    for (const auto& window : windows) {
        auto* found = id ? window->findTab(id) : nullptr;
        if (!found) continue;
        // To the link's place on the page.
        const bool place = found->record.url != url && url.find('#') != std::string::npos;
        window->selectTab(id);
        if (place) found->navigate(url, source != nullptr);
        if (!source || window.get() != here) {
            if (IsIconic(window->hwnd)) ShowWindow(window->hwnd, SW_RESTORE);
            SetForegroundWindow(window->hwnd);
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
    if (at.tab()->record.url.empty()) at.navigate(url);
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

// Names of another device's: Summit for Windows has no profiles, containers or
// spaces. As if the rule were not there, except that a link meant for a
// private window never opens in an ordinary one (#715).
static bool elsewhere(const routing::Decision& decision)
{
    return decision.target != routing::Target::PrivateWindow && !(decision.profile + decision.container + decision.space).empty();
}

bool Application::openRouted(const std::string& url, const routing::Decision& decision, Tab* from, bool select)
{
    if (elsewhere(decision)) return false;
    switch (decision.target) {
    case routing::Target::Default: return false;
    // A link followed in a page opens in a tab anyway.
    case routing::Target::Tab:
        if (from) return false;
        if (auto* window = outsideWindow()) {
            present(*window);
            openOutside(*window, url);
            return true;
        }
        return false;
    case routing::Target::SmallWindow: return openSmall(false, url, from && !select ? &from->window : nullptr);
    case routing::Target::PrivateWindow:
    case routing::Target::Window: {
        WindowSession session;
        session.tabs.push_back({ url });
        auto* window = open(decision.target == routing::Target::PrivateWindow, &session);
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
    if (tab.window.privateMode || std::ranges::none_of(profile.linkRouting.rules, [](const auto& rule) { return rule.enabled && rule.pages; })) return false;
    const auto address = withoutRedirector(url);
    if (linkprivacy::SameSite(address, tab.record.url)) return false;
    const auto decision = routing::Route(profile.linkRouting, { address, "", false });
    if (decision.rule < 0 || decision.target == routing::Target::Default || decision.target == routing::Target::Tab
        || elsewhere(decision)) return false;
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
Window* Application::openSmall(bool privateMode, const std::string& url, Window* over)
{
    WindowSession session;
    session.tabs.push_back({ url });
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

Window& Window::tabHome()
{
    if (!compact || closing) return *this;
    Window* home = nullptr;
    for (const auto& window : app.windows)
        if (!window->compact && !window->closing && window->privateMode == privateMode && window->tor == tor && window->tab()
            && (!home || window->tab()->turn > home->tab()->turn)) home = window.get();
    if (!home && (home = app.open(privateMode))) home->blankTab = home->tab()->id;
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
