#include "Browser.h"
#include "core/TabOrganizer.h"

// Where a link opens: the tab that already shows it (#731), docs/tabs-and-links.md.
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
        if (place) found->navigate(url);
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
}
