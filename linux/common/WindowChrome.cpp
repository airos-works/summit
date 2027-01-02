// Summit for Linux: Compact Mode and Focus Mode (#686), as air/OS's
// (src/ui/BrowserWindowCompact.cpp): the window's chrome hides until the
// pointer rests at the window's edge. The rules are core/ChromeReveal.h; the
// interfaces feed it the pointer and show what WindowDelegate::chromeChanged
// says. docs/browser-ui.md.
#include "Browser.h"

#include "core/Address.h"
#include "core/Protocol.h"

namespace summit::desktop {

namespace {
int64_t Now() { return g_get_monotonic_time() / 1000; }
}

void Window::setCompactMode(bool on)
{
    if (on == fCompact || fType == "popup")
        return;
    fCompact = on;
    // New windows take the last choice.
    if (!fPrivate && fWebApp.empty())
        fBrowser->profile().compactMode = on;
    updateChrome(true);
    fBrowser->saveSoon();
}

void Window::setFocusMode(bool on)
{
    if (on == fFocus || fType == "popup")
        return;
    fFocus = on;
    // A web app's windows open as its last one was (#630).
    for (auto& app : fBrowser->profile().webApps)
        if (!fWebApp.empty() && app.id == fWebApp)
            app.focusMode = on;
    updateChrome(true);
    fBrowser->saveSoon();
}

void Window::restoreChrome(const summit::WindowSession& saved)
{
    fCompact = saved.compact;
    fFocus = saved.focus;
    updateChrome(true);
}

// ---------------------------------------------------------------- scrolled away (#732)

summit::ChromeReveal::Shown Window::chromeShown() const
{
    auto shown = fReveal.shown();
    shown.top &= !fScrolled.Hidden();
    return shown;
}

bool Window::chromeTracksPointer() const
{
    return chromeHides() || fBrowser->profile().hideToolbarWhileScrolling;
}

void Window::pageScrolled(const summit::scrollchrome::Position& position)
{
    // Compact and Focus Mode have their own rules.
    if (!fDelegate || fReveal.hides() || fPageFullscreen || addressInSidebar() || !fBrowser->profile().hideToolbarWhileScrolling)
        return;
    const auto use = fDelegate->chromeInUse();
    if (!fScrolled.Hidden())
        fScrolled.SetHeight(use.top);
    const bool over = fPointerY >= 0 && fPointerY <= (fScrolled.Hidden() ? 2 : use.top);
    bool changed = fScrolled.SetNeeded(use.held || over);
    changed |= fScrolled.Scrolled(position, Now());
    if (changed)
        fDelegate->chromeChanged();
}

void Window::showScrolledChrome()
{
    if (fScrolled.Show() && fDelegate)
        fDelegate->chromeChanged();
}

void Window::updateChrome(bool modeChanged)
{
    const summit::ChromeReveal::Modes modes { fCompact, fFocus, fBrowser->profile().verticalTabs && fWebApp.empty(),
        addressInSidebar(), fPageFullscreen || fType == "popup" };
    const bool modesChanged = fReveal.setModes(modes), shown = fScrolled.Show();
    const bool changed = modesChanged || shown;
    timeChrome();
    if ((changed || modeChanged) && fDelegate)
        fDelegate->chromeChanged();
}

void Window::setNarrow(bool narrow)
{
    if (fNarrow == narrow)
        return;
    fNarrow = narrow;
    updateChrome();
}

bool Window::addressInSidebar() const
{
    const auto& profile = fBrowser->profile();
    return profile.addressInSidebar && !fNarrow && profile.verticalTabs && !profile.verticalTabsCollapsed && !fFocus && !fSmall && fWebApp.empty() && fType != "popup";
}

void Window::setPageFullscreen(bool fullscreen)
{
    fPageFullscreen = fullscreen;
    updateChrome();
}

void Window::revealChrome(bool top, bool side)
{
    const bool revealed = fReveal.reveal(top, side), shown = top && fScrolled.Show();
    const bool changed = revealed || shown;
    timeChrome();
    if (changed && fDelegate)
        fDelegate->chromeChanged();
}

void Window::chromePointerMoved(double x, double y, double width, double height)
{
    fPointerY = y;
    if (y < 2 && fScrolled.Hidden())
        showScrolledChrome();
    if (!fReveal.hides())
        return;
    // Its rules are for a sidebar on the left.
    fReveal.pointerMoved(fBrowser->sidebarOnRight() ? width - x : x, y, width, height, Now());
    timeChrome();
}

void Window::chromePointerLeft()
{
    fPointerY = -1;
    if (!fReveal.hides())
        return;
    fReveal.pointerLeft(Now());
    timeChrome();
}

// The checks run only while a rest at an edge is timed or something is
// revealed: a window whose chrome stays hidden wakes for nothing.
void Window::timeChrome()
{
    if (!fReveal.ticking()) {
        if (fChromeSource)
            g_source_remove(std::exchange(fChromeSource, 0));
        return;
    }
    if (fChromeSource)
        return;
    fChromeSource = g_timeout_add(summit::ChromeReveal::kTick, +[](gpointer data) -> gboolean {
        auto* window = static_cast<Window*>(data);
        const auto use = window->fDelegate ? window->fDelegate->chromeInUse() : WindowDelegate::ChromeInUse {};
        const bool changed = window->fReveal.tick(Now(), use.top, use.side, use.held);
        if (window->fReveal.ticking()) {
            if (changed && window->fDelegate)
                window->fDelegate->chromeChanged();
            return G_SOURCE_CONTINUE;
        }
        window->fChromeSource = 0;
        if (changed && window->fDelegate)
            window->fDelegate->chromeChanged();
        return G_SOURCE_REMOVE;
    }, this);
}

// A tab opened in the background while the tabs are out of sight: a short
// notice says so (one for tabs opened together).
void Window::noticeBackgroundTab(const Tab& tab)
{
    if (fRestoring || !fReveal.hides() || fReveal.tabsShown() || !fSelected || fClosing || summit::IsExtensionPageURL(tab.url()))
        return;
    fOpenedBehind.push_back(tab.id());
    if (fOpenedBehind.size() > 1)
        return;
    g_idle_add_once([](gpointer data) {
        const auto id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(data));
        for (auto& window : Browser::shared().windows()) {
            if (window->id() != id)
                continue;
            const auto opened = std::exchange(window->fOpenedBehind, {});
            const Tab* tab = opened.size() == 1 ? window->find(opened.front()) : nullptr;
            if (!window->fDelegate || (opened.size() == 1 && (!tab || tab == window->selected())))
                return;
            std::string name = tab ? summit::AddressHost(tab->url()) : std::string();
            if (name.empty())
                name = "New Tab";
            window->fDelegate->notice(tab ? "Opened in the background: " + name
                                          : "Opened " + std::to_string(opened.size()) + " tabs in the background");
            return;
        }
    }, reinterpret_cast<gpointer>(static_cast<uintptr_t>(fId)));
}

} // namespace summit::desktop
