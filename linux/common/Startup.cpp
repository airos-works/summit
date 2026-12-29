// Starting Summit (#728): what GNOME and KDE share (docs/linux.md). The
// profile has the choice (restoreSession, startUnloaded) and the pages to
// open; opening at login is the desktop's: a file in its autostart folder
// (DefaultBrowser.cpp).
#include "common/Browser.h"
#include "common/Extensions.h"

#include "core/Address.h"

#include <algorithm>
#include <sstream>

namespace summit::desktop {

StartChoice Browser::startChoice() const
{
    return !fProfile.restoreSession ? StartChoice::Fresh : fProfile.startUnloaded ? StartChoice::Unloaded : StartChoice::Restore;
}

void Browser::setStartChoice(StartChoice choice)
{
    fProfile.restoreSession = choice != StartChoice::Fresh;
    fProfile.startUnloaded = choice == StartChoice::Unloaded;
    saveSoon();
}

std::string Browser::startPagesText() const
{
    std::string text;
    for (const auto& page : fProfile.startPages)
        text += (text.empty() ? "" : " ") + page;
    return text;
}

bool Browser::setStartPages(const std::string& text)
{
    // Addresses, between spaces or lines; a word that is none is refused
    // rather than searched for at every start.
    std::vector<std::string> pages;
    std::istringstream words(text);
    std::string word;
    while (words >> word) {
        while (!word.empty() && (word.back() == ',' || word.back() == ';'))
            word.pop_back();
        if (word.empty())
            continue;
        const auto address = summit::ResolveAddress(word);
        if (address.search || address.url.empty() || pages.size() >= summit::Profile::kMaxStartPages)
            return false;
        if (std::find(pages.begin(), pages.end(), address.url) == pages.end())
            pages.push_back(address.url);
    }
    fProfile.startPages = std::move(pages);
    saveSoon();
    return true;
}

std::vector<std::string> Browser::takeStartPages()
{
    // At the start only: not for the windows opened after running without
    // any, nor for a session restored later (Safe Mode).
    if (std::exchange(fStartPagesTaken, true) || fAutomation)
        return {};
    return fProfile.startPages;
}

void Browser::openStartPages(Window& window, const std::vector<std::string>& pages, size_t from, bool select)
{
    Tab* first = nullptr;
    for (size_t i = from; i < pages.size(); ++i) {
        // Restored already: not twice.
        Tab* tab = nullptr;
        for (const auto& candidate : window.tabs())
            if (!tab && candidate->url() == pages[i])
                tab = candidate.get();
        if (!tab)
            tab = &window.newTab(pages[i], false);
        if (!first)
            first = tab;
    }
    if (select && first)
        window.select(*first);
}

bool Browser::openSessionWindows(std::vector<summit::WindowSession> session, bool step)
{
    finishRestoring();
    std::erase_if(session, [](const auto& window) { return window.tabs.empty(); });
    if (session.empty() || !sessionWindowOpener)
        return false;
    // Below that all of them open in a moment.
    constexpr size_t kManyTabs = 100;
    size_t tabs = 0;
    for (const auto& window : session)
        tabs += window.tabs.size();
    // Extensions that already run would see a part of the tabs.
    const bool running = fExtensions && fExtensions->anyLoaded();
    // Shared strips and configured start pages use the first saved window.
    if (!step || session.size() < 2 || tabs < kManyTabs || running
        || fProfile.tabPreferences.shareAcrossWindows || !fProfile.startPages.empty()) {
        for (const auto& window : session)
            sessionWindowOpener(window);
        return true;
    }
    const auto front = std::move(session.back());
    session.pop_back();
    const size_t others = fWindows.size();
    fWindowsRestored = others;
    // Known before the window opens: it may save the session.
    fWindowsToRestore = std::move(session);
    fRestoringNext = true;
    sessionWindowOpener(front);
    fRestoringNext = false;
    fRestoredFront = fWindows.size() > others ? fWindows.back()->id() : 0;
    // In between the window draws and takes what is typed and clicked.
    // After input and GTK drawing (120), before naming tabs for extensions (130).
    fRestoreSource = g_idle_add_full(G_PRIORITY_HIGH_IDLE + 25, [](gpointer data) -> gboolean {
        auto& browser = *static_cast<Browser*>(data);
        browser.restoreNextWindow();
        if (browser.restoringWindows())
            return G_SOURCE_CONTINUE;
        browser.fRestoreSource = 0;
        return G_SOURCE_REMOVE;
    }, this, nullptr);
    return true;
}

void Browser::restoreNextWindow()
{
    if (fWindowsToRestore.empty() || fRestoringNext || fQuitting)
        return;
    fRestoringNext = true;
    // Opened first and taken off the list after: a session saved meanwhile
    // has it once, whole.
    const auto& saved = fWindowsToRestore.front();
    const size_t before = fWindows.size();
    const uint64_t shown = fFocused ? fFocused->id() : fRestoredFront;
    sessionWindowOpener(saved);
    fWindowsToRestore.erase(fWindowsToRestore.begin());
    if (fWindows.size() > before) {
        // To its place in the session, before the one in front.
        const size_t place = std::min(fWindowsRestored++, fWindows.size() - 1);
        std::rotate(fWindows.begin() + place, fWindows.end() - 1, fWindows.end());
    }
    fRestoringNext = false;
    // The window that was in front stays there.
    for (const auto& window : fWindows)
        if (window->id() == shown && window->delegate())
            window->delegate()->presentWindow();
    if (fWindowsToRestore.empty())
        saveSoon();
}

void Browser::finishRestoring()
{
    if (fRestoringNext || fQuitting)
        return;
    while (!fQuitting && !fWindowsToRestore.empty())
        restoreNextWindow();
    if (fRestoreSource)
        g_source_remove(std::exchange(fRestoreSource, 0));
}

void Browser::showRestored(Window& window, Tab& shown)
{
    window.fRestoring = false;
    share(window);
    window.select(shown);
    window.fitPinTabs();
    // Selected before: its page, and those tiled with it.
    for (const auto& tab : window.tabs())
        if (window.onScreen(*tab))
            ensurePage(*tab);
}

void Browser::selectRestored(Window& window, size_t selected)
{
    window.fRestoring = false;
    if (window.tabs().empty())
        return;
    const auto pages = takeStartPages();
    if (!fProfile.startUnloaded) {
        Tab& shown = selected < window.tabs().size() ? *window.tabs()[selected] : *window.tabs().front();
        showRestored(window, shown);
        openStartPages(window, pages, 0, false);
        return;
    }
    window.refreshPins();
    // None loads until it is selected: a blank tab shows, the one of the
    // last start if it is still there, or the first of the pages to open.
    if (!pages.empty()) {
        openStartPages(window, pages, 0, true);
        return;
    }
    for (const auto& tab : window.tabs()) {
        if (!tab->pinned() && (tab->url().empty() || tab->url() == "about:blank")) {
            window.select(*tab);
            return;
        }
    }
    window.newTab("about:blank");
}

} // namespace summit::desktop
