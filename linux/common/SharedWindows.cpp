// Ordinary windows can share a strip while each WebKitWebView continues
// to belong to exactly one Tab. The GTK and Qt containers stay put. Only
// the page widget has to be re-created on handover, as in transferTab.
#include "Browser.h"
#include "TabCards.h"

#include <algorithm>

namespace summit::desktop {

summit::TabStrip Browser::stripOf(const Window& window) const
{
    summit::TabStrip strip;
    for (auto& tab : window.fTabs)
        strip.tabs.push_back({ static_cast<int64_t>(tab->id()), tab->fPinned, tab->fGroup, tab->fPinFolder });
    for (auto& group : window.fGroups)
        strip.groups.push_back({ group.id, group.title, group.color, group.collapsed, group.parent });
    for (auto& folder : window.fPinFolders)
        strip.folders.push_back({ folder.id, folder.title });
    return strip;
}

bool Browser::share(Window& window)
{
    if (!fProfile.tabPreferences.shareAcrossWindows || fSharing || window.fPrivate || window.fTor
        || window.fSmall || !window.fWebApp.empty() || window.fType != "normal" || window.fRestoring
        || window.fClosing || fQuitting || fShared.Contains(window.id()))
        return false;
    auto selected = window.selected() ? window.selected()->id() : 0;
    if (!selected && !fShared.Strip().tabs.empty()) {
        selected = fShared.Strip().tabs.front().id;
        for (auto& peer : fWindows) {
            if (!fShared.Contains(peer->id()) || !peer->selected()) continue;
            selected = peer->selected()->id();
            window.fSpace = peer->fSpace;
            if (peer.get() == fFocused) break;
        }
    }
    if (!fShared.Join(window.id(), summit::BrowsingKind::Ordinary, stripOf(window), selected)) return false;
    fSharing = true;
    for (auto& peer : fWindows)
        if (fShared.Contains(peer->id())) followShared(*peer);
    fSharing = false;
    return true;
}

void Browser::sharingChanged()
{
    if (fProfile.tabPreferences.shareAcrossWindows) {
        for (auto& window : fWindows) share(*window);
        return;
    }
    fSharing = true;
    std::vector<Window*> empty;
    for (auto& window : fWindows) {
        if (!fShared.Contains(window->id())) continue;
        empty.push_back(window.get());
        auto& tabs = window->fTabs;
        for (auto it = tabs.begin(); it != tabs.end();) {
            auto& tab = **it;
            if (!tab.mirror()) { ++it; continue; }
            if (window->selected() == &tab) window->fSelected = nullptr;
            if (window->fDelegate) window->fDelegate->tabRemoving(tab);
            it = tabs.erase(it);
        }
    }
    fShared = {};
    fSharing = false;
    for (auto* window : empty) {
        if (window->selected()) continue;
        if (window->fTabs.empty()) window->newTab();
        else window->select(*window->fTabs.front());
    }
    saveSoon();
}

void Browser::copyRow(Tab& tab, const Tab& live)
{
    tab.fUrl = live.unrecorded() ? std::string() : live.fUrl;
    tab.fAwaitsAnswer = live.fAwaitsAnswer;
    tab.fHTTPStatus = live.fHTTPStatus;
    tab.fTitle = live.unrecorded() ? std::string() : live.fTitle;
    tab.fIcon = live.unrecorded() ? Icon() : live.fIcon;
    tab.fName = live.fName;
    tab.fChosenIcon = live.fChosenIcon;
    tab.fContainer = live.fContainer;
    tab.fLastUsed = live.fLastUsed;
    tab.fPinned = live.fPinned;
    tab.fPinID = live.fPinID;
    tab.fPinTitle = live.fPinTitle;
    tab.fPinTarget = live.fPinTarget;
    tab.fGroup = live.fGroup;
    tab.fPinFolder = live.fPinFolder;
    tab.fSpace = live.fSpace;
    tab.fStripKey = live.fStripKey;
}

void Browser::publish(Window& source)
{
    if (fSharing || source.fClosing || source.fRestoring || !fShared.Contains(source.id())) return;
    if (!fShared.Publish(source.id(), fShared.Revision(), stripOf(source))) return;
    fSharing = true;
    for (auto& peer : fWindows) {
        if (peer.get() == &source || !fShared.Contains(peer->id())) continue;
        // Pinning and dragging can start on a picture as well.
        for (auto& tab : source.fTabs) {
            if (tab->mirror()) {
                if (auto* live = peer->find(tab->id()); live && !live->mirror()) {
                    bool pin = live->fPinned != tab->fPinned;
                    live->fPinned = tab->fPinned;
                    live->fPinID = tab->fPinID;
                    live->fPinTitle = tab->fPinTitle;
                    live->fPinTarget = tab->fPinTarget;
                    live->fSpace = tab->fSpace;
                    live->fGroup = tab->fGroup;
                    live->fPinFolder = tab->fPinFolder;
                    if (pin && peer->fDelegate) peer->fDelegate->tabPinnedChanged(*live);
                }
            }
        }
    }
    for (auto& peer : fWindows)
        if (fShared.Contains(peer->id())) followShared(*peer);
    fSharing = false;
}

void Browser::followShared(Window& window)
{
    auto& tabs = window.fTabs;
    auto* delegate = window.fDelegate;
    auto selected = fShared.Selected(window.id());
    const auto before = stripOf(window);
    const auto& strip = fShared.Strip();
    if (before.groups != strip.groups || before.folders != strip.folders) {
        window.fGroups.clear();
        window.fPinFolders.clear();
        for (auto& group : strip.groups)
            window.fGroups.push_back({ group.id, group.title, group.color, group.collapsed, group.parent });
        for (auto& folder : strip.folders)
            window.fPinFolders.push_back({ folder.id, folder.title });
        if (delegate) delegate->tabGroupsChanged();
    }
    for (auto it = tabs.begin(); it != tabs.end();) {
        auto& tab = **it;
        if (!tab.mirror() || fShared.Owner(tab.id())) { ++it; continue; }
        if (window.fSelected == &tab) window.fSelected = nullptr;
        if (delegate) delegate->tabRemoving(tab);
        it = tabs.erase(it);
    }
    size_t index = 0;
    for (auto& row : fShared.Strip().tabs) {
        auto* live = findTab(row.id);
        if (!live) continue;
        auto* tab = window.find(row.id);
        if (!tab) {
            auto owned = std::unique_ptr<Tab>(new Tab(window, row.id, false));
            tab = owned.get();
            tab->fMirror = true;
            copyRow(*tab, *live);
            tabs.insert(tabs.begin() + index, std::move(owned));
            if (delegate) delegate->tabInserted(*tab, index);
        } else {
            if (tab->mirror()) {
                const bool pin = tab->fPinned != live->fPinned;
                copyRow(*tab, *live);
                if (pin && delegate) delegate->tabPinnedChanged(*tab);
            }
            if (const auto at = window.indexOf(*tab); at && *at != index) {
                std::rotate(tabs.begin() + index, tabs.begin() + *at, tabs.begin() + *at + 1);
                if (delegate) delegate->tabMoved(*tab, index);
            }
        }
        ++index;
    }
    if (!window.fSelected && selected) {
        window.fSelected = window.find(selected);
        if (window.fSelected && delegate) {
            delegate->tabSelected(*window.fSelected);
            if (window.fSelected->mirror()) {
                auto* live = findTab(selected);
                if (live) {
                    fTabCards->forOtherWindow(*live);
                    delegate->pagePicture(*window.fSelected, fTabCards->card(*live).picture.get());
                }
            }
        }
    }
}

void Browser::updatePictures(Tab& tab, const Icon* picture)
{
    if (!fShared.Owner(tab.id()) || tab.unrecorded()) return;
    for (auto& window : fWindows) {
        auto* other = window->find(tab.id());
        if (other && other->mirror() && window->selected() == other && window->fDelegate)
            window->fDelegate->pagePicture(*other, picture);
    }
}

Tab* Browser::takePage(Tab& picture)
{
    if (!picture.mirror()) return &picture;
    auto* live = findTab(picture.id());
    if (!live || fSharing) return nullptr;
    auto& from = live->window();
    auto& to = picture.window();
    const auto source = from.indexOf(*live), target = to.indexOf(picture);
    if (!source || !target || !fShared.Adopt({ static_cast<int64_t>(live->id()),
            static_cast<int64_t>(from.id()), static_cast<int64_t>(to.id()) })) return nullptr;
    fSharing = true;
    cancelSwipe(*live);
    if (!from.fClosing && from.selected() == live) fTabCards->forOtherWindow(*live);
    hidePrompts(*live);
    if (from.fDelegate && live->view()) from.fDelegate->pageDestroying(*live);
    if (to.fDelegate) to.fDelegate->pagePicture(picture, nullptr);
    std::swap(from.fTabs[*source], to.fTabs[*target]);
    std::swap(picture.interfaceData, live->interfaceData);
    std::swap(picture.fWindow, live->fWindow);
    std::swap(picture.fHighlighted, live->fHighlighted);
    if (to.fSelected == &picture) to.fSelected = live;
    if (from.fSelected == live) {
        from.fSelected = &picture;
        if (from.fDelegate && !from.fClosing)
            from.fDelegate->pagePicture(picture, fTabCards->card(*live).picture.get());
    }
    if (live->view() && to.fDelegate) to.fDelegate->pageCreated(*live);
    fSharing = false;
    tabsChanged();
    updatePrompts();
    return live;
}

bool Browser::releasePages(Window& window)
{
    if (!fShared.Contains(window.id())) return false;
    window.fClosing = true;
    const bool others = std::any_of(fWindows.begin(), fWindows.end(), [&](auto& peer) {
        return peer.get() != &window && fShared.Contains(peer->id());
    });
    for (auto move : fShared.BeforeClose(window.id())) {
        for (auto& peer : fWindows) {
            if (peer->id() != static_cast<uint64_t>(move.to)) continue;
            if (auto* tab = peer->find(move.tab)) takePage(*tab);
        }
    }
    fShared.Leave(window.id());
    // Mirror rows do not own a page, a closed-session record or an
    // extension tab. Their widgets disappear with the window.
    if (others) {
        window.fSelected = nullptr;
        std::erase_if(window.fTabs, [](auto& tab) { return tab->mirror(); });
    }
    return others;
}

} // namespace summit::desktop
