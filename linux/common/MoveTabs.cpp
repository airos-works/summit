// Merge All Windows, Move Tab to Window and Move Tab to Profile (#733): what
// GNOME and KDE share (docs/linux.md). Within a profile a tab keeps its page
// and history (Browser::transferTab); private windows, Tor windows and
// ordinary ones never take each other's tabs, nor do web apps' windows and
// popups take or give any.
#include "common/Browser.h"

#include "core/Address.h"
#include "core/BrowserProfiles.h"

#include <algorithm>

namespace summit::desktop {

bool Window::takesTabsOf(const Window& other) const
{
    return &other != this && !fClosing && !other.fClosing && fPrivate == other.fPrivate && fTor == other.fTor
        && fType == "normal" && other.fType == "normal" && fWebApp.empty() && other.fWebApp.empty();
}

std::vector<Browser::TabTarget> Browser::windowsForTab(const Tab& tab) const
{
    std::vector<TabTarget> targets;
    for (const auto& window : fWindows) {
        if (!window->takesTabsOf(tab.window()) || window->tabs().empty())
            continue;
        const Tab* selected = window->selected() ? window->selected() : window->tabs().front().get();
        std::string label = selected->displayTitle();
        if (label.empty())
            label = "New Tab";
        label = summit::DisplayText(label, 50);
        if (const size_t more = window->tabs().size() - 1)
            label += " and " + std::to_string(more) + (more == 1 ? " more tab" : " more tabs");
        targets.push_back({ std::to_string(window->id()), std::move(label) });
    }
    return targets;
}

std::vector<Browser::TabTarget> Browser::profilesForTab(const Tab& tab) const
{
    std::vector<TabTarget> targets;
    // A private page's address stays out of a profile with a history.
    if (tab.unrecorded() || tab.isTor() || !tab.window().webApp().empty() || summit::WebActionURL(tab.url()).empty())
        return targets;
    for (const auto& profile : profiles().entries)
        if (profile.id != CurrentProfileID())
            targets.push_back({ profile.id, profile.name });
    return targets;
}

bool Browser::moveToWindow(Tab& tab, uint64_t id)
{
    for (const auto& window : fWindows) {
        if (window->id() != id || !window->takesTabsOf(tab.window()))
            continue;
        Window& target = *window;
        if (!transferTab(tab, target, target.tabs().size()))
            return false;
        target.select(tab);
        if (target.delegate())
            target.delegate()->presentWindow();
        return true;
    }
    return false;
}

std::string Browser::moveToProfile(Tab& tab, const std::string& id)
{
    const std::string url = summit::WebActionURL(tab.url());
    if (url.empty() || tab.unrecorded() || tab.isTor())
        return "This page cannot be opened in another profile.";
    if (auto error = openProfile(id, url); !error.empty())
        return error;
    // Its page is the other profile's now; Undo brings it back here.
    tab.window().closeTabs({ tab.id() });
    return {};
}

bool Browser::canMergeWindows(const Window& into) const
{
    return std::any_of(fWindows.begin(), fWindows.end(), [&](const auto& window) { return into.takesTabsOf(*window); });
}

size_t Browser::mergeWindows(Window& into)
{
    std::vector<uint64_t> sources;
    for (const auto& window : fWindows)
        if (into.takesTabsOf(*window))
            sources.push_back(window->id());
    size_t moved = 0;
    for (uint64_t id : sources) {
        Window* source = nullptr;
        for (const auto& window : fWindows)
            if (window->id() == id)
                source = window.get();
        if (!source)
            continue;
        // Not the tabs that only stand for a pin, which this window has too (#1030).
        std::vector<uint64_t> unused;
        for (const auto& tab : source->fTabs)
            if (source->needsNoTab(*tab))
                unused.push_back(tab->id());
        source->dropTabs(unused);
        const auto groups = source->fGroups;
        const auto folders = source->fPinFolders;
        struct Place {
            uint64_t tab, before;
            int64_t group, folder;
            std::string space;
        };
        std::vector<Place> tabs;
        for (auto tab = source->fTabs.rbegin(); tab != source->fTabs.rend(); ++tab)
            tabs.insert(tabs.begin(), { (*tab)->id(), tabs.empty() ? 0 : tabs.front().tab, (*tab)->fGroup, (*tab)->fPinFolder, (*tab)->fSpace });
        // The one shown last, before the one that followed it: taken earlier,
        // its window would show, and load, one after the other.
        std::stable_partition(tabs.begin(), tabs.end(), [&](const Place& place) { return !source->fSelected || place.tab != source->fSelected->id(); });
        // In their order, the pinned ones after the pinned ones here; each
        // window closes with its last tab. Groups are put in order at the end.
        into.fGroupsBusy = true;
        for (const auto& [tabId, before, group, folder, space] : tabs) {
            Tab* tab = source->find(tabId);
            Tab* next = before ? into.find(before) : nullptr;
            const auto index = next && next->fPinned == (tab && tab->fPinned) ? into.indexOf(*next) : std::nullopt;
            if (!tab || !transferTab(*tab, into, index.value_or(into.tabs().size())))
                continue;
            ++moved;
            // Each stays in its space (#685).
            if (space != summit::kFavorites)
                tab->fSpace = space;
            // Their folders of pins and their groups come along, whole, with
            // the groups around these.
            auto entryOf = [](const auto& list, int64_t id) { return std::find_if(list.begin(), list.end(), [id](const auto& entry) { return entry.id == id; }); };
            if (auto found = entryOf(folders, folder); found != folders.end()) {
                if (!into.pinFolder(folder))
                    into.fPinFolders.push_back(*found);
                tab->fPinFolder = folder;
            }
            if (entryOf(groups, group) == groups.end())
                continue;
            for (auto found = entryOf(groups, group); found != groups.end() && !into.group(found->id); found = entryOf(groups, found->parent))
                into.fGroups.push_back(*found);
            tab->fGroup = group;
        }
        into.fGroupsBusy = false;
        into.normalizeGroups();
    }
    if (into.spacesOn())
        into.stripChanged();
    into.groupsChanged();
    saveSoon();
    return moved;
}

} // namespace summit::desktop
