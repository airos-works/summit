// Summit for Linux: the profile's pinned tabs (#1030), as air/OS's
// (src/ui/BrowserWindowPins.cpp): favorites, which every space shows, and the
// pinned tabs of each space, the same in every ordinary window. The rules are
// in core/Pins.h. A pin has a tab in a window only once it is used there
// (Window::usePin); until then the interfaces draw it from favorites() and
// pinRows(). docs/spaces.md.
#include "Browser.h"
#include "core/SpaceLock.h"
#include "core/TabOrganizer.h"

#include <algorithm>

namespace summit::desktop {

// ---------------------------------------------------------------- the profile's

std::string Browser::containerName(uint32_t id) const
{
    // Not a temporary one's: such names are given again.
    const auto* container = isTemporaryContainer(id) ? nullptr : findContainer(id);
    return container ? container->name : std::string();
}

std::map<uint32_t, std::string> Browser::containerNames() const
{
    std::map<uint32_t, std::string> names;
    for (const auto& container : fContainers)
        if (!isTemporaryContainer(container.id))
            names[container.id] = container.name;
    return names;
}

uint32_t Browser::containerNumber(const std::string& name) const
{
    return summit::ContainerNamed(name, containerNames(), fProfile.earlierContainerNames);
}

uint32_t Browser::containerOfPin(const std::string& id) const
{
    const auto pin = fProfile.pins.find(id);
    return pin == fProfile.pins.end() ? 0 : summit::ContainerOfPin(id, pin->second, fProfile.pinsWithoutContainer,
        [this](const std::string& name) { return containerNumber(name); });
}

// fProfile.windows is always as the file has it, with a tab for every pin for
// older versions, whoever writes it (sync does too). openableSession() takes
// those out again.
void Browser::fitPinsForSaving()
{
    if (summit::PinsWanted() && fProfile.pinsKept)
        summit::WindowsForSaving(fProfile.windows, fProfile.pins, spaces(), [this](const std::string& name) { return containerNumber(name); });
}

std::vector<summit::WindowSession> Browser::openableSession() const
{
    auto windows = fProfile.windows;
    if (summit::PinsWanted()) {
        std::erase_if(windows, [](const auto& window) { return window.onlyPins; });
        for (auto& window : windows)
            summit::LeaveUnusedPins(window, fProfile.pins);
    }
    return windows;
}

// Before the first window opens, when the containers are there.
void Browser::loadPins()
{
    if (!summit::PinsWanted())
        return;
    const bool changed = summit::LoadPins(fProfile, [this](uint32_t id) { return containerName(id); });
    fitPinsForSaving();
    placePins();
    fPinsShown = fProfile.pins;
    if (changed)
        saveProfile();
    // When the first window is there.
    if (!fPlacedPins.empty())
        g_idle_add_once([](gpointer) { Browser::shared().loadSiteIcons(); }, nullptr);
}

void Browser::placePins()
{
    if (summit::PinsWanted())
        fPlacedPins = summit::PlacePins(fProfile.pins, spaces());
}

// The pins or the spaces are not what the windows show: changed here, in
// another window or by sync.
void Browser::pinsChanged()
{
    if (!summit::PinsWanted())
        return;
    auto placed = summit::PlacePins(fProfile.pins, spaces());
    if (fProfile.pins == fPinsShown && placed == fPlacedPins)
        return;
    fPlacedPins = std::move(placed);
    fPinsShown = fProfile.pins;
    for (auto& window : fWindows)
        window->refreshPins();
    loadSiteIcons();
    tabsChanged();
    saveSoon();
}

const summit::PlacedPin* Browser::placeOfPin(const std::string& id) const
{
    const auto found = std::find_if(fPlacedPins.begin(), fPlacedPins.end(), [&](const auto& placed) { return placed.id == id; });
    return found == fPlacedPins.end() ? nullptr : &*found;
}

// ---------------------------------------------------------------- the window

bool Window::pinsOn() const
{
    return summit::PinsWanted() && spacesOn() && !fSmall;
}

// THE ONE PLACE that says whether a tab may make or change a pin of the
// profile: by its menu, a drag, an extension or its page's title. Never one of
// a private or a Tor window, nor one off the record: a pin is kept, synced and
// shown in every window.
bool Window::mayPin(const Tab& tab) const
{
    return pinsOn() && &tab.window() == this && !tab.unrecorded() && !tab.isTor();
}

Tab* Window::tabOfPin(const std::string& id) const
{
    if (!id.empty() && pinsOn())
        for (const auto& tab : fTabs)
            if (tab->fPinned && tab->fPinID == id)
                return tab.get();
    return nullptr;
}

// An ordinary tab again; the pin stays as it is. lostPin: remembers it.
void Window::leavePin(Tab& tab, bool remember)
{
    const std::string pin = tab.fPinID;
    fBrowser->markPinned(tab, false);
    tab.fLostPin = remember ? pin : std::string();
}

void Window::morePinsSoon()
{
    if (!std::exchange(fMorePinsDue, true))
        g_timeout_add_full(G_PRIORITY_LOW, 60, [](gpointer id) -> gboolean {
            for (const auto& window : Browser::shared().windows())
                if (window->fId == GPOINTER_TO_SIZE(id)) {
                    window->fMorePinsDue = false;
                    window->fMorePinsNow = true;
                    if (!window->fTabs.empty())
                        window->refreshPins();
                    window->fMorePinsNow = false;
                    break;
                }
            return G_SOURCE_REMOVE;
        }, GSIZE_TO_POINTER(fId), nullptr);
}

// The window's pinned tabs as the profile's pins are now.
void Window::refreshPins()
{
    // Not while a window is being filled: Browser::showRestored does it.
    if (!pinsOn() || fClosing || fRestoring || fRefreshingPins)
        return;
    fRefreshingPins = true;
    StripChange quiet(*this, {});
    const auto& pins = fBrowser->profile().pins;
    // The tab of a pin that was removed and is there again (Undo).
    for (size_t i = 0; i < fTabs.size(); ++i) {
        Tab& tab = *fTabs[i];
        const auto found = tab.fLostPin.empty() ? pins.end() : pins.find(tab.fLostPin);
        if (found == pins.end())
            continue;
        const std::string pin = std::exchange(tab.fLostPin, {});
        if (tab.fPinned || !mayPin(tab) || tab.fGroup || tilingOf(tab) || tabOfPin(pin))
            continue;
        fBrowser->markPinned(tab, true, found->second.url);
        tab.fPinID = pin;
        i = SIZE_MAX; // it moved
    }
    // The strip across the top has a tab for every pin on show. (The sidebar
    // draws those without one.) A wide window's worth of them now, the others
    // a few at a time: the page does not wait for hundreds.
    size_t more = fMorePinsNow ? 40 : std::exchange(fPinTabsMade, true) && fMorePinsDue ? 0 : 60;
    if (!fBrowser->profile().verticalTabs)
        for (const auto& row : fBrowser->fPlacedPins) {
            if ((row.space != summit::kFavorites && row.space != activeSpace().id) || tabOfPin(row.id))
                continue;
            if (more--) {
                makePinTab(row.id);
                continue;
            }
            morePinsSoon();
            break;
        }
    // A pin's tab that went off the record stays the pin's.
    std::vector<std::pair<int64_t, std::string>> have;
    for (const auto& tab : fTabs)
        if (tab->fPinned && (!tab->fOtr || !tab->fPinID.empty()))
            have.push_back({ static_cast<int64_t>(tab->fId), tab->fPinID });
    const auto& placed = fBrowser->fPlacedPins;
    const auto plan = summit::PlanPins(pins, placed, have);
    std::vector<uint64_t> closing;
    for (const int64_t id : plan.gone) {
        Tab* tab = find(static_cast<uint64_t>(id));
        if (!tab->fPinID.empty() && summit::ClosesWithPin({ tab->fUrl == tab->fPinTarget, onScreen(*tab), !tab->unloaded() }))
            closing.push_back(tab->fId);
        leavePin(*tab, true);
    }
    for (const auto& tab : fTabs) {
        const auto found = !tab->fPinned || tab->fPinID.empty() ? pins.end() : pins.find(tab->fPinID);
        if (found == pins.end())
            continue;
        const auto& pin = found->second;
        const auto* place = fBrowser->placeOfPin(found->first);
        tab->fSpace = place ? place->space : std::string(summit::kFavorites);
        unsigned changes = tab->fPinTitle == pin.title ? 0 : TitleChanged;
        tab->fPinTitle = pin.title;
        if (tab->fPinTarget != pin.url) {
            // An unloaded pin at its old page waits at the new one.
            if (tab->unloaded() && tab->fUrl == tab->fPinTarget) {
                if (tab->fState)
                    webkit_web_view_session_state_unref(std::exchange(tab->fState, nullptr));
                tab->fUrl = pin.url;
                tab->fTitle = summit::PinLabel(pin);
                changes |= TitleChanged;
            }
            tab->fPinTarget = pin.url;
            changes |= AddressChanged;
        }
        if (changes && fDelegate)
            fDelegate->tabChanged(*tab, changes);
    }
    // In the pins' order, then the tabs pinned in this window alone, then the
    // others as they are.
    std::map<uint64_t, size_t> place;
    for (const int64_t id : plan.order)
        place.emplace(static_cast<uint64_t>(id), place.size());
    std::vector<Tab*> order;
    for (const auto& tab : fTabs)
        order.push_back(tab.get());
    std::stable_sort(order.begin(), order.end(), [&](const Tab* a, const Tab* b) {
        const auto rank = [&](const Tab* tab) {
            const auto found = place.find(tab->fId);
            return std::pair(!tab->fPinned, found == place.end() ? place.size() : found->second);
        };
        return rank(a) < rank(b);
    });
    applyOrder(order);
    // Its page is not on show and at the pin's address: nothing is lost, and
    // nobody closed it, so it is in no list of closed tabs.
    dropTabs(closing);
    fRefreshingPins = false;
    stripChanged();
    if (fDelegate)
        fDelegate->pinsChanged();
}

// Closes tabs that nothing is lost with, in no list of closed tabs.
void Window::dropTabs(const std::vector<uint64_t>& ids)
{
    if (ids.empty())
        return;
    StripChange quiet(*this, {});
    const bool forgetting = std::exchange(fForgetClosed, true);
    closeTabs(ids);
    fForgetClosed = forgetting;
}

bool Window::needsNoTab(const Tab& tab) const
{
    if (tab.mirror()) return false;
    if (!pinsOn() || !tab.fPinned || tab.fPinID.empty())
        return false;
    summit::PinnedTab about;
    about.atPin = !tab.fOtr && tab.fUrl == tab.fPinTarget;
    about.onScreen = onScreen(tab);
    about.loaded = !tab.unloaded();
    about.history = tab.fState || tab.fUnsentForm;
    about.ownLook = !tab.fName.empty() || !tab.fChosenIcon.empty();
    about.muted = tab.fMuted || tab.fZoom != 1;
    return summit::NeedsNoTab(about);
}

// The window shows another space, or its tabs elsewhere: tabs of pins that need
// none go, but those that the strip across the top shows.
void Window::fitPinTabs()
{
    if (!pinsOn() || fClosing || fRestoring || fBrowser->fQuitting)
        return;
    const bool strip = !fBrowser->profile().verticalTabs;
    std::vector<uint64_t> unused;
    for (const auto& tab : fTabs) {
        if (needsNoTab(*tab) && !(strip && inSpace(*tab, activeSpace().id)))
            unused.push_back(tab->fId);
    }
    dropTabs(unused);
    refreshPins();
}

// The pin's tab, made now when it has none in this window, not loaded.
Tab* Window::usePin(const std::string& id)
{
    Tab* tab = tabOfPin(id);
    if (!tab && (tab = makePinTab(id)))
        refreshPins(); // to its place
    return tab;
}

std::unique_ptr<Tab> Window::unloadedTab(const std::string& url, const std::string& title, uint32_t container)
{
    auto tab = std::unique_ptr<Tab>(new Tab(*this, fBrowser->fNextTabId++, fPrivate));
    tab->fUrl = url;
    tab->fTitle = title;
    tab->fAwaitsAnswer = false;
    tab->fContainer = !fPrivate && (container == summit::kUnknownContainer || fBrowser->findContainer(container)) ? container : 0;
    fBrowser->startSiteMute(*tab);
    return tab;
}

Tab* Window::makePinTab(const std::string& id)
{
    if (Tab* tab = tabOfPin(id))
        return tab;
    const auto& pins = fBrowser->profile().pins;
    const auto found = pins.find(id);
    if (!pinsOn() || fClosing || found == pins.end() || found->second.folder)
        return nullptr;
    const summit::Pin& pin = found->second;
    StripChange quiet(*this, {});
    // Pinned before it is in the window: the strip across the top makes one
    // for each pin, and each change of a tab costs there.
    auto made = unloadedTab(pin.url, pin.pageTitle.empty() ? summit::PinLabel(pin) : pin.pageTitle, fBrowser->containerOfPin(id));
    if (const auto icon = fBrowser->siteIcon(pin.url))
        made->fIcon = *icon;
    made->fPinned = true;
    made->fPinID = id;
    made->fPinTarget = pin.url;
    made->fPinTitle = pin.title;
    const auto* place = fBrowser->placeOfPin(id);
    made->fSpace = place ? place->space : std::string(summit::kFavorites);
    const size_t pinned = std::count_if(fTabs.begin(), fTabs.end(), [](const auto& tab) { return tab->fPinned; });
    // (The only tab of a window is selected and would load.)
    const bool restoring = std::exchange(fRestoring, true);
    Tab& tab = fBrowser->insertTab(*this, std::move(made), pinned, false);
    fRestoring = restoring;
    return &tab;
}

Tab* Window::showPin(const std::string& id)
{
    Tab* tab = usePin(id);
    if (tab) {
        select(*tab);
        fBrowser->ensurePage(*tab);
    }
    return tab;
}

// The space has no ordinary tab left: which of its pins shows then (made now),
// null for none. closed: the pin whose tab was closed.
Tab* Window::pinAfterClose(const std::string& closed)
{
    if (!pinsOn() || fClosing || fBrowser->fQuitting)
        return nullptr;
    for (const auto& tab : fTabs)
        if (!tab->fPinned && inSpace(*tab, activeSpace().id))
            return nullptr;
    std::vector<std::string> shown, used;
    std::vector<const Tab*> open;
    for (const auto& placed : fBrowser->fPlacedPins) {
        if ((placed.space != summit::kFavorites && placed.space != activeSpace().id) || placed.pin.folder)
            continue;
        shown.push_back(placed.id);
        if (const Tab* tab = tabOfPin(placed.id))
            open.push_back(tab);
    }
    std::sort(open.begin(), open.end(), [](const Tab* a, const Tab* b) { return a->fSelectionOrder > b->fSelectionOrder; });
    for (const Tab* tab : open)
        used.push_back(tab->fPinID);
    const std::string pin = summit::PinAfterClose(shown, used, closed);
    return pin.empty() ? nullptr : usePin(pin);
}

// ---------------------------------------------------------------- what the interfaces draw

std::vector<Window::PinRow> Window::pinRowsOf(const std::string& space, const std::set<std::string>& closed, const std::string& selected) const
{
    // How many pages each folder has, with those of the folders in it, and
    // whether one has something unread.
    std::map<std::string, size_t> pages;
    std::set<std::string> unread;
    for (const auto& placed : fBrowser->fPlacedPins) {
        if (placed.space != space || placed.pin.folder)
            continue;
        const Tab* tab = tabOfPin(placed.id);
        for (const auto* place = &placed; place && !place->parent.empty(); place = fBrowser->placeOfPin(place->parent)) {
            ++pages[place->parent];
            if (tab && tab->unread().count)
                unread.insert(place->parent);
        }
    }
    std::vector<PinRow> rows;
    for (const auto& placed : summit::PinRows(fBrowser->fPlacedPins, space, closed, selected)) {
        const auto& pin = placed.pin;
        PinRow row;
        row.id = placed.id;
        row.parent = placed.parent;
        row.depth = placed.depth;
        row.folder = pin.folder;
        row.title = summit::PinLabel(pin);
        row.icon = pin.icon;
        row.color = pin.color;
        row.url = pin.url;
        row.container = fBrowser->containerOfPin(placed.id);
        if (pin.folder) {
            row.closed = closed.contains(placed.id);
            row.pages = pages[placed.id];
            row.says = summit::PinFolderSays(row.title, row.pages);
            row.unread = row.closed && unread.contains(placed.id);
        } else if ((row.tab = tabOfPin(placed.id)))
            row.title = row.tab->displayTitle();
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<Window::PinRow> Window::favorites() const
{
    // A folder is one tile, with all that is in it.
    std::set<std::string> folders;
    for (const auto& placed : fBrowser->fPlacedPins)
        folders.insert(placed.id);
    return pinsOn() ? pinRowsOf(summit::kFavorites, folders, {}) : std::vector<PinRow>();
}

std::vector<Window::PinRow> Window::pinRows() const
{
    return pinsOn() ? pinRowsOf(activeSpace().id, fClosedPins, fSelected ? fSelected->fPinID : std::string()) : std::vector<PinRow>();
}

std::vector<Window::PinRow> Window::pinsInFolder(const std::string& id) const
{
    std::vector<PinRow> pages;
    const auto* folder = pinsOn() ? fBrowser->placeOfPin(id) : nullptr;
    if (!folder)
        return pages;
    const auto rows = pinRowsOf(folder->space, {}, {});
    auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& each) { return each.id == id; });
    while (row != rows.end() && ++row != rows.end() && row->depth > folder->depth)
        if (!row->folder)
            pages.push_back(*row);
    return pages;
}

void Window::togglePinFolder(const std::string& id)
{
    if (!fClosedPins.erase(id))
        fClosedPins.insert(id);
    if (fDelegate)
        fDelegate->pinsChanged();
    fBrowser->saveSoon();
}

// Not one that a tab can have, and exact in JSON.
uint64_t Browser::pinNumber(const std::string& id) const
{
    return fPinNumbers.emplace(id, (uint64_t(1) << 52) + fPinNumbers.size()).first->second;
}

std::vector<Window::ListedTab> Window::listedTabs(bool here) const
{
    std::vector<ListedTab> list;
    const auto add = [&](Tab& tab) {
        list.push_back({ tab.fId, &tab, tab.displayTitle(), tab.fUrl, tab.fContainer, tab.fPinned, tab.fSpace });
    };
    std::set<const Tab*> listed;
    if (pinsOn())
        for (const auto& placed : fBrowser->fPlacedPins) {
            const auto& pin = placed.pin;
            if (pin.folder || !summit::spacelock::MayShow(fBrowser->fProfile, placed) || (here && placed.space != summit::kFavorites && placed.space != activeSpace().id))
                continue;
            if (Tab* tab = tabOfPin(placed.id)) {
                listed.insert(tab);
                add(*tab);
            } else
                list.push_back({ fBrowser->pinNumber(placed.id), nullptr, summit::PinLabel(pin), pin.url,
                    fBrowser->containerOfPin(placed.id), true, placed.space });
        }
    for (const auto& tab : fTabs)
        if (!listed.contains(tab.get()) && (!here || inStrip(*tab)) && fBrowser->mayShow(*tab))
            add(*tab);
    return list;
}

Tab* Window::listedTab(uint64_t id)
{
    if (Tab* tab = find(id))
        return fBrowser->mayShow(*tab) ? tab : nullptr;
    for (const auto& [pin, number] : fBrowser->fPinNumbers)
        if (const auto* place = number == id ? fBrowser->placeOfPin(pin) : nullptr; place && summit::spacelock::MayShow(fBrowser->fProfile, *place))
            return usePin(std::string(pin));
    return nullptr;
}

// ---------------------------------------------------------------- changes

// A change of the profile's pins made in this window, for its Undo by that
// name. False when it changes nothing. The caller tells the windows
// (Browser::pinsChanged), when its own tab is right.
bool Window::changePins(const std::string& what, const std::function<bool(summit::PinMap&, const std::vector<summit::SpaceEntry>&)>& change)
{
    if (!pinsOn())
        return false;
    auto& profile = fBrowser->profile();
    auto pins = profile.pins;
    if (!change(pins, fBrowser->spaces()) || pins == profile.pins)
        return false;
    StripChange noted(*this, what);
    if (fPinChange)
        summit::AddPinChange(*fPinChange, profile.pins, pins);
    profile.pins = std::move(pins);
    fBrowser->placePins();
    fBrowser->saveSoon();
    return true;
}

// Pin Tab and Unpin Tab, also an extension's. space: kFavorites, or empty for
// the one on show.
bool Window::pinTab(Tab& tab, bool pinned, const std::string& space)
{
    if (&tab.window() != this || !pinsOn() || (pinned && tab.fPinned && !tab.fPinID.empty()))
        return false;
    if (!pinned) {
        const std::string pin = tab.fPinID;
        StripChange change(*this, "Unpin Tab");
        // First, so that it does not close with its pin.
        leavePin(tab, false);
        fBrowser->publish(*this);
        fBrowser->changed(tab, TitleChanged); // its page's now
        if (mayPin(tab))
            changePins("Unpin Tab", [&](auto& pins, const auto& spaces) { return !summit::RemovePin(pins, spaces, pin).empty(); });
        else
            refreshPins(); // off the record, only the tab leaves: the pin stays
        fBrowser->pinsChanged();
        return true;
    }
    if (!mayPin(tab)) {
        if (fDelegate)
            fDelegate->notice("A tab off the record cannot be pinned.");
        return false;
    }
    if (tab.containerMissing()) {
        if (fDelegate)
            fDelegate->notice("A tab whose container is missing cannot be pinned.");
        return false;
    }
    summit::Pin pin;
    pin.url = tab.restorableURL();
    if (tab.fHTTPStatus < 400) pin.pageTitle = tab.fTitle;
    // (An agent or an extension may pin one that is not on show.)
    pin.space = !space.empty() ? space : inSpace(tab, activeSpace().id) ? activeSpace().id : spaceOf(tab).id;
    pin.container = fBrowser->containerName(tab.fContainer);
    StripChange change(*this, "Pin Tab");
    std::string made, target;
    changePins("Pin Tab", [&](auto& pins, const auto& spaces) {
        made = summit::AddPin(pins, spaces, pin);
        if (!made.empty())
            target = pins.at(made).url; // as the profile has it: without a password
        return !made.empty();
    });
    if (made.empty()) {
        if (fDelegate)
            fDelegate->notice("This page cannot be pinned.");
        return false;
    }
    fBrowser->markPinned(tab, true, target);
    tab.fPinID = made;
    fBrowser->publish(*this);
    fBrowser->pinsChanged();
    return true;
}

// A pin's page has its title: for a pin that was made without one.
void Window::titlePin(const Tab& tab)
{
    if (!tab.fPinned || tab.fPinID.empty() || tab.fTitle.empty() || tab.fErrorPage || !mayPin(tab))
        return;
    // (A page without a title leaves its tab with what the pin is called.)
    const auto pin = fBrowser->profile().pins.find(tab.fPinID);
    if (pin == fBrowser->profile().pins.end() || summit::PinLabel(pin->second) == tab.fTitle)
        return;
    if (summit::TitlePin(fBrowser->profile().pins, tab.fPinID, tab.fUrl, tab.fTitle, tab.fHTTPStatus))
        fBrowser->pinsChanged();
}

// Edit Pin… (title: its own name) and Use Current Page as Pin (pageTitle).
bool Window::changePin(const Tab& tab, const std::string& what, const std::string& url, const std::string* title, const std::string& pageTitle)
{
    if (tab.fPinID.empty() || !mayPin(tab))
        return false;
    changePins(what, [&](auto& pins, const auto&) {
        const auto found = pins.find(tab.fPinID);
        if (found == pins.end())
            return false;
        // Another page: its title comes when it has loaded (titlePin).
        if (!url.empty() && found->second.url != url) {
            found->second.url = url;
            found->second.pageTitle = tab.fHTTPStatus < 400 ? pageTitle : std::string();
        }
        if (title)
            found->second.title = *title;
        summit::NormalizePins(pins);
        return pins.contains(tab.fPinID);
    });
    fBrowser->pinsChanged();
    return true;
}

std::optional<Window::PinNames> Window::pinNames(const std::string& id) const
{
    const auto pin = fBrowser->profile().pins.find(id);
    if (!pinsOn() || pin == fBrowser->profile().pins.end())
        return std::nullopt;
    if (pin->second.folder)
        return PinNames { pinFolderTitle(id), {}, true };
    const Tab* tab = tabOfPin(id);
    return PinNames { tab ? tab->displayTitle() : summit::PinLabel(pin->second),
        summit::TabLabel({}, tab ? tab->title() : pin->second.pageTitle, tab ? tab->url() : pin->second.url) };
}

void Window::renamePin(const std::string& id, const std::string& typed)
{
    Tab* tab = tabOfPin(id);
    const auto pin = fBrowser->profile().pins.find(id);
    if (pin == fBrowser->profile().pins.end())
        return;
    if (pin->second.folder) {
        pinCommand({ .what = PinCommand::Do::Name, .pin = id, .text = typed });
        return;
    }
    if (tab && !mayPin(*tab)) {
        renameTab(*tab, typed);
        return;
    }
    const std::string name = summit::CleanTabName(typed);
    StripChange change(*this, "Rename Pin");
    // (A name that the tab has in this window would hide it.)
    if (tab && !tab->fName.empty())
        renameTab(*tab, {});
    changePins("Rename Pin", [&](auto& pins, const auto&) {
        pins.at(id).title = name;
        return true;
    });
    fBrowser->pinsChanged();
}

// The tab that opened in another container is the pin's from now on, and the
// pin opens there. A temporary container is this tab's alone.
void Window::pinToContainer(Tab& from, Tab& to)
{
    const std::string pin = from.fPinID;
    // Out of a container that this device doesn't have: an answer for it alone.
    std::optional<StripChange> quiet;
    if (from.containerMissing() && !to.fContainer) {
        quiet.emplace(*this, std::string());
        if (mayPin(from))
            summit::OpenPinWithoutContainer(fBrowser->fProfile, pin);
    } else if (mayPin(from) && !fBrowser->isTemporaryContainer(to.fContainer)) {
        summit::ForgetPinAnswer(fBrowser->fProfile, pin);
        // First, so that Undo finds the pin at its old tab.
        changePins("Reopen in Container", [&](auto& pins, const auto&) {
            const auto found = pins.find(pin);
            if (found == pins.end())
                return false;
            found->second.container = fBrowser->containerName(to.fContainer);
            return true;
        });
    }
    const std::string target = from.fPinTarget;
    leavePin(from, false);
    fBrowser->markPinned(to, true, target);
    to.fPinID = pin;
    refreshPins();
    fBrowser->pinsChanged();
}

// The pin that a closed tab was, when this window has no tab for it.
std::string Window::pinOfClosed(const summit::ClosedPlace& place) const
{
    std::set<std::string> open;
    for (const auto& tab : fTabs)
        if (!tab->fPinID.empty())
            open.insert(tab->fPinID);
    return summit::PinOfClosed(fBrowser->profile().pins, fBrowser->spaces(), place,
        [this](uint32_t id) { return fBrowser->containerName(id); }, open);
}

// What the menus and the drags of the interfaces do. False: nothing changed.
bool Window::pinCommand(const PinCommand& command)
{
    if (!pinsOn() || fClosing)
        return false;
    using Do = PinCommand::Do;
    if (command.what == Do::Toggle) {
        togglePinFolder(command.pin);
        return true;
    }
    if (command.what == Do::OpenAll || command.what == Do::Links) {
        command.what == Do::Links ? copyFolderLinks(command.pin) : openPinFolder(command.pin);
        return true;
    }
    static const std::map<Do, const char*> kNames {
        { Do::Favorite, "Add to Favorites" }, { Do::Unfavorite, "Remove from Favorites" }, { Do::Into, "Move to Folder" },
        { Do::Out, "Remove from Folder" }, { Do::NewFolder, "New Folder" }, { Do::FolderAround, "Move to Folder" },
        { Do::FolderInside, "New Folder" }, { Do::Up, "Move Pin" }, { Do::Down, "Move Pin" }, { Do::Space, "Move to Space" },
        { Do::Name, "Name Folder" }, { Do::Icon, "Change Folder Icon" }, { Do::Color, "Change Folder Color" }, { Do::Ungroup, "Ungroup" },
        { Do::Delete, "Delete Folder" }, { Do::Place, "Move Pin" }, { Do::PlaceTab, "Unpin Tab" },
    };
    const std::string what = kNames.at(command.what), here = activeSpace().id;
    const std::string text = summit::CleanTabName(command.text);
    std::string pin = command.pin;
    Tab* tab = command.tab ? find(command.tab) : tabOfPin(pin);
    if (tab && pin.empty())
        pin = tab->fPinID;
    if (tab && command.what != Do::PlaceTab && !mayPin(*tab))
        return false;
    if (command.what == Do::PlaceTab) {
        // Below the pins: an ordinary tab at that place of the strip.
        if (pin.empty() || !(tab = usePin(pin)))
            return false;
        StripChange change(*this, what);
        pinTab(*tab, false);
        size_t place = 0;
        for (const auto& other : fTabs) {
            if (other->fId == command.beforeTab)
                break;
            place += other.get() != tab;
        }
        move(*tab, place);
        return true;
    }
    size_t pages = 0;
    std::string name;
    bool changed = false;
    {
        // An ordinary tab is pinned with it, as one change.
        std::optional<StripChange> change;
        const bool pins = command.what == Do::Favorite || command.what == Do::Into || command.what == Do::FolderAround || command.what == Do::Place;
        if (pin.empty() && pins && tab) {
            change.emplace(*this, command.what == Do::Place ? "Pin Tab" : what);
            const bool favorite = command.what == Do::Favorite || (command.what == Do::Place && command.space == summit::kFavorites);
            if (!pinTab(*tab, true, favorite ? summit::kFavorites : ""))
                return false;
            pin = tab->fPinID;
            changed = true;
        }
        changed |= changePins(what, [&](summit::PinMap& pins, const std::vector<summit::SpaceEntry>& spaces) {
            if (command.what == Do::NewFolder) {
                summit::Pin made;
                made.folder = true;
                made.title = text;
                made.space = here;
                return !text.empty() && !summit::AddPin(pins, spaces, made).empty();
            }
            const auto found = pins.find(pin);
            if (found == pins.end())
                return false;
            const auto placed = summit::PlacePins(pins, spaces);
            const auto at = [&](const std::string& which) -> const summit::PlacedPin* {
                const auto place = std::find_if(placed.begin(), placed.end(), [&](const auto& each) { return each.id == which; });
                return place == placed.end() ? nullptr : &*place;
            };
            const auto* place = at(pin);
            const auto* into = at(command.into);
            switch (command.what) {
            case Do::Favorite: return summit::MovePin(pins, spaces, pin, summit::kFavorites, "");
            case Do::Unfavorite: return summit::MovePin(pins, spaces, pin, here, "");
            case Do::Space: return summit::MovePin(pins, spaces, pin, command.space, "");
            case Do::Up:
            case Do::Down: return summit::ShiftPin(pins, spaces, pin, command.what == Do::Down);
            case Do::Into: return into && summit::MovePin(pins, spaces, pin, into->space, into->id);
            case Do::Out: {
                // Beside the folder, one level out.
                const auto* around = at(place->parent);
                return around && summit::MovePin(pins, spaces, pin, place->space, around->parent, around->id);
            }
            case Do::Place:
                return summit::MovePin(pins, spaces, pin, command.space.empty() ? here : command.space, command.into, command.before);
            case Do::FolderAround:
            case Do::FolderInside: {
                const bool inside = command.what == Do::FolderInside;
                summit::Pin made;
                made.folder = true;
                made.title = text;
                made.space = place->space;
                made.parent = inside ? pin : place->parent;
                const auto fresh = text.empty() ? std::string() : summit::AddPin(pins, spaces, made, inside ? "" : pin);
                return !fresh.empty() && (inside || summit::MovePin(pins, spaces, pin, place->space, fresh));
            }
            default: break;
            }
            if (!found->second.folder)
                return false;
            switch (command.what) {
            case Do::Name:
                found->second.title = text;
                return !text.empty();
            case Do::Icon:
                found->second.icon = summit::CleanTabIcon(command.text);
                return true;
            case Do::Color:
                found->second.color = command.text;
                return true;
            case Do::Ungroup: return !summit::UngroupPin(pins, spaces, pin).empty();
            case Do::Delete:
                name = summit::PinLabel(found->second);
                for (const auto& [each, gone] : summit::RemovePin(pins, spaces, pin))
                    pages += !gone.folder;
                return true;
            default: return false;
            }
        });
        fBrowser->pinsChanged();
        keepPinInSight(pin);
    }
    if (command.what == Do::Delete && changed && pages)
        offerUndoChange("Deleted the folder “" + name + "” with " + (pages == 1 ? "1 pinned tab" : std::to_string(pages) + " pinned tabs"));
    return changed;
}

bool Window::canPlacePin(const std::string& pin, const std::string& space, const std::string& into) const
{
    if (const Tab* tab = tabOfPin(pin); tab && !mayPin(*tab))
        return false;
    return pinsOn() && summit::CanMovePin(fBrowser->profile().pins, fBrowser->spaces(), pin, space, into);
}

bool Window::folderHasSelected(const std::string& id) const
{
    const auto* place = fSelected && !fSelected->fPinID.empty() && pinsOn() ? fBrowser->placeOfPin(fSelected->fPinID) : nullptr;
    while (place && place->parent != id)
        place = place->parent.empty() ? nullptr : fBrowser->placeOfPin(place->parent);
    return place != nullptr;
}

void Window::moveByUser(Tab& tab, size_t index)
{
    const auto* own = tab.fPinned && pinsOn() ? fBrowser->placeOfPin(tab.fPinID) : nullptr;
    if (!own) {
        move(tab, index);
        return;
    }
    std::vector<const summit::PlacedPin*> others; // without it, as move() counts
    for (const auto& other : fTabs)
        if (other.get() != &tab)
            others.push_back(other->fPinned ? fBrowser->placeOfPin(other->fPinID) : nullptr);
    const auto* next = index < others.size() ? others[index] : nullptr;
    const auto* last = index && index <= others.size() ? others[index - 1] : nullptr;
    // Beside one of its own folder or space, if one is there.
    const auto with = [&](const summit::PlacedPin* pin) { return pin && pin->space == own->space && pin->parent == own->parent; };
    const bool before = with(next) || (next && !with(last));
    if (const auto* beside = before ? next : last) {
        PinCommand command { .what = PinCommand::Do::Place, .pin = tab.fPinID, .into = beside->parent, .space = beside->space };
        if (before)
            command.before = next->id;
        else {
            const auto& placed = fBrowser->fPlacedPins;
            for (size_t i = size_t(last - placed.data()) + 1; i < placed.size(); ++i)
                if (placed[i].space == last->space && placed[i].parent == last->parent && placed[i].id != tab.fPinID) {
                    command.before = placed[i].id;
                    break;
                }
        }
        pinCommand(command);
    }
    // The strip may have it elsewhere than the pins do.
    if (const auto at = indexOf(tab); at && fDelegate)
        fDelegate->tabMoved(tab, *at);
}

// The message with an Undo for the change just made.
void Window::offerUndoChange(const std::string& message)
{
    fUndo.clear();
    fOfferedSerial = fChangeSerial;
    if (fDelegate)
        fDelegate->offerUndoClose(message);
}

// The selected tab's pin went to another space: the window stays where it is
// and shows another tab, or goes there when it has none here.
void Window::keepPinInSight(const std::string& pin)
{
    const auto* place = fBrowser->placeOfPin(pin);
    if (!fSelected || !place || pin.empty() || fSelected->fPinID != pin || inSpace(*fSelected, activeSpace().id))
        return;
    const std::string space = place->space;
    Tab* last = nullptr;
    for (const auto& tab : fTabs)
        if (tab.get() != fSelected && inSpace(*tab, activeSpace().id) && (!last || tab->fSelectionOrder > last->fSelectionOrder))
            last = tab.get();
    if (last)
        select(*last);
    else
        selectSpace(space);
}

} // namespace summit::desktop
