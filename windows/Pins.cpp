#include "Browser.h"
#include "Containers.h"
#include "MainThread.h"
#include "core/SpaceLock.h"
#include "core/Pins.h"
#include "core/TabOrganizer.h"
#include <algorithm>
#include <set>
#include <utility>

// The profile's pinned tabs (#1030): favorites, which every space shows, and
// the pinned tabs of each space, the same in every ordinary window. The rules
// are core/Pins.h's. docs/spaces.md.
namespace summit::win {

// ---- The profile's ----

// Before the first window opens. The windows come with the pins' tabs that
// were used alone.
void Application::loadPins()
{
    if (!PinsWanted()) return;
    LoadPins(profile, [this](uint32_t id) { return containerName(id); });
    pinsShown = profile.pins;
    placedShown = placedPins();
}

// Profile::windows is as the file has it, with a tab for every pin for older
// versions, whoever writes it (Sync does too). Before windows open from it:
// without those again.
void Application::lightPins()
{
    if (!PinsWanted()) return;
    std::erase_if(profile.windows, [](const auto& window) { return window.onlyPins; });
    for (auto& window : profile.windows) LeaveUnusedPins(window, profile.pins);
}

void Application::fitPins()
{
    if (PinsWanted() && profile.pinsKept) WindowsForSaving(profile.windows, profile.pins, spaces(), [this](const std::string& name) { return containerNumber(name); });
}

const std::vector<PlacedPin>& Application::placedPins() const
{
    if (!placed) placed = PlacePins(profile.pins, spaces());
    return *placed;
}

const PlacedPin* Application::placeOfPin(const std::string& id) const
{
    const auto& all = placedPins();
    const auto found = std::ranges::find(all, id, &PlacedPin::id);
    return id.empty() || found == all.end() ? nullptr : &*found;
}

std::string Application::pinOfPage(const std::string& url) const
{
    if (PinsWanted())
        for (const auto& each : placedPins()) if (each.pin.url == url) return each.id;
    return {};
}

void Application::openStartPins(Window& window)
{
    bool show = std::exchange(selectStartPin, false);
    for (const auto& pin : std::exchange(startPins, {}))
        if (auto* made = window.usePin(pin)) {
            if (std::exchange(show, false)) window.selectTab(made->id);
            else if (!(profile.restoreSession && profile.startUnloaded) && made->unloaded() && !made->lockedAway()) made->load();
        }
}

void Application::pinsChanged()
{
    if (!PinsWanted()) return;
    placed.reset();
    pinSpaces.reset();
    if (containers) containers->findAgain();
    if (profile.pins == pinsShown && placedPins() == placedShown) return;
    pinsShown = profile.pins;
    placedShown = placedPins();
    for (size_t i = 0; i < windows.size(); ++i) windows[i]->refreshPins();
    schedule();
}

// ---- The window ----

bool Window::pinsOn() const { return PinsWanted() && spacesOn() && webApp.empty(); }

// THE ONE PLACE that says whether a tab may make or change a pin of the
// profile: by its menu, a drag, an extension or its page's title. Never one of
// a private or a Tor window, nor one off the record: a pin is kept, synced and
// shown in every window.
bool Window::mayPin(const Tab& target) const { return pinsOn() && &target.window == this && !target.unrecorded(); }

Tab* Window::tabOfPin(const std::string& id) const
{
    if (id.empty() || !pinsOn()) return nullptr;
    for (const auto& item : tabs) {
        if (item->pin != id) continue;
        if (const auto* entry = strip.Find(item->id); entry && entry->pinned) return item.get();
    }
    return nullptr;
}

// A pin without a tab has a number as a tab has, which its tab then gets: the
// keyboard focus and a card stay with it. Folders have some that no tab and no
// group has.
int64_t Window::pinKey(const std::string& id) const
{
    if (const auto* own = tabOfPin(id)) return own->id;
    auto& number = pinNumbers[id];
    if (!number) {
        static int64_t folders = int64_t(1) << 29;
        const auto pin = app.profile.pins.find(id);
        number = pin != app.profile.pins.end() && pin->second.folder ? -++folders : Tab::newID();
    }
    return number;
}

std::string Window::pinAt(int64_t key) const
{
    if (!key || !pinsOn()) return {};
    if (key > 0)
        if (const auto* item = findTab(key)) {
            const auto* entry = strip.Find(key);
            return entry && entry->pinned ? item->pin : std::string();
        }
    for (const auto& [id, number] : pinNumbers) if (number == key && app.profile.pins.contains(id)) return id;
    return {};
}

bool Window::pinFolderAt(int64_t key) const { return key < 0 && !pinAt(key).empty(); }

void Window::selectTab(int64_t id)
{
    if (!findTab(id))
        if (const auto pin = pinAt(id); !pin.empty()) usePin(pin);
    select(indexOf(id));
}

std::vector<int64_t> Window::listedKeys() const
{
    std::vector<int64_t> keys;
    if (pinsOn())
        for (const auto& each : app.placedPins())
            if ((each.space == kFavorites || each.space == activeSpace().id) && !each.pin.folder && spacelock::MayShow(app.profile, each)) keys.push_back(pinKey(each.id));
    for (const auto* item : stripTabs())
        if (std::ranges::find(keys, item->id) == keys.end()) keys.push_back(item->id);
    return keys;
}

// An ordinary tab again; the pin stays as it is.
void Window::leavePin(Tab& target, bool remember)
{
    const auto pin = std::exchange(target.pin, {});
    const auto* place = app.placeOfPin(pin);
    target.lostPin = remember ? pin : std::string();
    target.pinTarget.clear();
    target.pinTitle.clear();
    target.space = place && place->space != kFavorites ? place->space : newTabSpace();
    strip.SetPinned(target.id, false);
}

void Window::refreshPins()
{
    if (!pinsOn() || closing || tabs.empty() || refreshingPins) return;
    refreshingPins = true;
    const auto& pins = app.profile.pins;
    // The tab of a pin that was removed and is there again (Undo).
    for (const auto& item : tabs) {
        const auto found = item->lostPin.empty() ? pins.end() : pins.find(item->lostPin);
        if (found == pins.end()) continue;
        item->lostPin.clear();
        const auto* entry = strip.Find(item->id);
        if (!entry || entry->pinned || entry->group || !mayPin(*item) || tilingOf(item->id) || tabOfPin(found->first)) continue;
        strip.SetPinned(item->id, true);
        item->pin = found->first;
        item->pinTarget = found->second.url;
    }
    std::vector<std::pair<int64_t, std::string>> have;
    for (const auto& entry : strip.tabs)
        if (const auto* item = entry.pinned ? findTab(entry.id) : nullptr) have.push_back({ entry.id, item->pin });
    const auto plan = PlanPins(pins, app.placedPins(), have);
    std::vector<int64_t> unused;
    for (const auto id : plan.gone) {
        auto* item = findTab(id);
        if (!item->pin.empty() && ClosesWithPin({ item->record.url == item->pinTarget, onScreen(*item), !item->unloaded() })) unused.push_back(id);
        leavePin(*item, true);
    }
    for (const auto id : plan.order) {
        auto* item = findTab(id);
        const auto& pin = pins.at(item->pin);
        item->pinTitle = pin.title;
        if (const auto* place = app.placeOfPin(item->pin); place && place->space != kFavorites) item->space = place->space;
        if (item->pinTarget == pin.url) continue;
        // An unloaded pin waiting at its old page waits at the new one.
        if (item->unloaded() && item->record.url == item->pinTarget) {
            item->record.url = pin.url;
            item->record.title = PinLabel(pin);
            item->record.sessionState.clear();
        }
        item->pinTarget = pin.url;
    }
    auto order = plan.order;
    for (const auto& entry : strip.tabs) if (std::ranges::find(order, entry.id) == order.end()) order.push_back(entry.id);
    strip.SetOrder(order);
    const bool stayed = std::exchange(staysPut, true);
    follow();
    staysPut = stayed;
    // Its page is not on show and at the pin's address: nothing is lost, and
    // nobody closed it, so it is in no list of closed tabs.
    dropPinTabs(unused);
    refreshingPins = false;
    if (tab()) tab()->changed(); // its name
}

void Window::dropPinTabs(const std::vector<int64_t>& ids)
{
    if (ids.empty()) return;
    std::vector<std::string> focused;
    if (focusInStrip && std::ranges::find(ids, focusKey) != ids.end()) focused.push_back(pinAt(focusKey));
    const bool stayed = std::exchange(staysPut, true);
    remove(ids, false);
    staysPut = stayed;
    if (!focused.empty() && app.profile.pins.contains(focused.front())) focusKey = pinKey(focused.front());
    invalidate();
}

// The window shows another space, or a menu that made a tab for its pin is
// gone. Not while one is open, or a dialog, or a drag: they are about a tab.
void Window::tidyPins()
{
    if (!pinsOn() || std::exchange(tidyingPins, true)) return;
    onMain([hwnd = hwnd] {
        if (!Application::shared || Application::shared->ending) return;
        for (const auto& window : Application::shared->windows) {
            if (window->hwnd != hwnd) continue;
            window->tidyingPins = false;
            GUITHREADINFO state { sizeof(state) };
            const bool busy = window->drag.key || window->rowName || !IsWindowEnabled(hwnd)
                || (GetGUIThreadInfo(GetCurrentThreadId(), &state) && state.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE));
            if (busy || window->closing || window->tabs.empty()) return;
            std::vector<int64_t> unused;
            for (const auto& item : window->tabs) {
                const auto* entry = window->strip.Find(item->id);
                if (!entry || !entry->pinned || item->mirror || item->pin.empty() || item->unrecorded()) continue;
                PinnedTab about;
                about.atPin = item->record.url == item->pinTarget;
                about.onScreen = window->onScreen(*item);
                about.loaded = item->page || item->failed;
                about.history = !item->record.sessionState.empty();
                about.ownLook = !item->record.tabName.empty() || !item->record.tabIcon.empty();
                about.muted = item->muted || item->zoom != 1;
                if (NeedsNoTab(about)) unused.push_back(item->id);
            }
            window->dropPinTabs(unused);
            return;
        }
    });
}

Tab* Window::usePin(const std::string& id)
{
    auto* item = tabOfPin(id);
    if (!item && (item = makePinTab(id))) refreshPins(); // to its place
    return item;
}

Tab* Window::makePinTab(const std::string& id)
{
    if (auto* item = tabOfPin(id)) return item;
    const auto found = app.profile.pins.find(id);
    if (!pinsOn() || closing || found == app.profile.pins.end() || found->second.folder) return nullptr;
    const auto& pin = found->second;
    const auto number = pinKey(id);
    pinNumbers.erase(id);
    auto& added = tabs.emplace_back(std::make_unique<Tab>(*this, PageRecord { pin.url, pin.pageTitle.empty() ? PinLabel(pin) : pin.pageTitle }, number));
    added->pin = id;
    added->container = app.containerOfPin(id);
    added->placed = true;
    added->pinTarget = pin.url;
    added->pinTitle = pin.title;
    strip.Insert(number, strip.PinnedCount());
    strip.SetPinned(number, true);
    return added.get();
}

// The space has no ordinary tab left without this one: the pin that shows
// then (its tab is made now), null for none.
Tab* Window::pinAfterClose(const Tab& closed)
{
    if (!pinsOn() || closing || app.ending) return nullptr;
    const auto here = activeSpace().id;
    for (const auto& item : tabs)
        if (item.get() != &closed && !strip.Find(item->id)->pinned && inSpace(*item, here)) return nullptr;
    std::vector<std::string> shown, used;
    std::vector<const Tab*> open;
    for (const auto& each : app.placedPins()) {
        if ((each.space != kFavorites && each.space != here) || each.pin.folder) continue;
        shown.push_back(each.id);
        if (const auto* item = tabOfPin(each.id)) open.push_back(item);
    }
    std::ranges::sort(open, std::greater(), &Tab::turn);
    for (const auto* item : open) used.push_back(item->pin);
    const auto pin = PinAfterClose(shown, used, closed.pin);
    auto* next = pin.empty() ? nullptr : usePin(pin);
    return next == &closed ? nullptr : next;
}

// ---- What the strip draws ----

std::vector<Window::PinRow> Window::pinRowsOf(const std::string& space, const std::set<std::string>& closed, const std::string& selected) const
{
    const auto& placed = app.placedPins();
    // How many pages each folder has, with those of the folders in it, and
    // whether one has something unread.
    std::map<std::string, size_t> pages;
    std::set<std::string> unread;
    std::map<std::string, const PlacedPin*> places;
    for (const auto& each : placed) if (each.space == space) places[each.id] = &each;
    std::map<std::string, Tab*> open;
    for (const auto& item : tabs)
        if (const auto* entry = item->pin.empty() ? nullptr : strip.Find(item->id); entry && entry->pinned) open.emplace(item->pin, item.get());
    for (const auto& [id, place] : places) {
        if (place->pin.folder) continue;
        const auto found = open.find(id);
        const bool counts = found != open.end() && app.profile.tabPreferences.unreadBadges && ParseUnreadTitle(found->second->record.title).count;
        for (auto parent = place->parent; !parent.empty();) {
            ++pages[parent];
            if (counts) unread.insert(parent);
            const auto next = places.find(parent);
            if (next == places.end()) break;
            parent = next->second->parent;
        }
    }
    std::vector<PinRow> rows;
    for (const auto& each : PinRows(placed, space, closed, selected)) {
        if (!spacelock::MayShow(app.profile, each)) continue;
        const auto& pin = each.pin;
        PinRow row;
        row.id = each.id;
        row.parent = each.parent;
        row.space = each.space;
        row.depth = each.depth;
        row.folder = pin.folder;
        row.icon = pin.icon;
        row.color = pin.color;
        row.url = pin.url;
        row.container = app.containerOfPin(each.id);
        row.title = wide(PinLabel(pin));
        if (const auto found = open.find(each.id); found != open.end()) {
            row.tab = found->second;
            row.key = row.tab->id;
            row.title = label(*row.tab);
        } else row.key = pinKey(each.id);
        if (pin.folder) {
            row.closed = closed.contains(each.id);
            row.pages = pages[each.id];
            row.unread = row.closed && unread.contains(each.id);
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<Window::PinRow> Window::favorites() const
{
    if (!pinsOn()) return {};
    // A folder is one tile, with all that is in it.
    std::set<std::string> folders;
    for (const auto& each : app.placedPins()) if (each.space == kFavorites) folders.insert(each.id);
    return pinRowsOf(kFavorites, folders, {});
}

std::vector<Window::PinRow> Window::pinRows() const
{
    return pinsOn() ? pinRowsOf(activeSpace().id, closedPins, tab() ? tab()->pin : std::string()) : std::vector<PinRow>();
}

std::vector<Window::PinRow> Window::pinsInFolder(const std::string& id) const
{
    std::vector<PinRow> pages;
    const auto* folder = pinsOn() ? app.placeOfPin(id) : nullptr;
    if (!folder) return pages;
    auto rows = pinRowsOf(folder->space, {}, {});
    auto row = std::ranges::find(rows, id, &PinRow::id);
    while (row != rows.end() && ++row != rows.end() && row->depth > folder->depth)
        if (!row->folder) pages.push_back(std::move(*row));
    return pages;
}

void Window::closePinFolder(const std::string& id, bool closed)
{
    if (closed ? !closedPins.insert(id).second : !closedPins.erase(id)) return;
    layout();
    invalidate();
    accessCollapsed(-pinKey(id), closed);
    app.schedule();
}

// ---- Changes ----

// A change of the profile's pins made in this window, for the Undo of the
// change that began with changing(). False when it changes nothing. The caller
// tells the windows (Application::pinsChanged) when its own tab is right.
bool Window::changePins(const std::function<bool(PinMap&, const std::vector<SpaceEntry>&)>& change)
{
    if (!pinsOn()) return false;
    auto& profile = app.profile;
    auto pins = profile.pins;
    if (!change(pins, app.spaces()) || pins == profile.pins) return false;
    if (pinChange) AddPinChange(*pinChange, profile.pins, pins);
    profile.pins = std::move(pins);
    app.placed.reset();
    app.pinSpaces.reset();
    return true;
}

// Pin tab and Unpin tab, also an extension's. space: kFavorites, or empty for
// the one on show.
bool Window::pinTab(Tab& target, bool on, const std::string& where)
{
    if (&target.window != this || !pinsOn()) return false;
    const auto* entry = strip.Find(target.id);
    if (!entry || (on && entry->pinned && !target.pin.empty()) || (!on && !entry->pinned)) return false;
    const bool may = mayPin(target);
    if (!on) {
        const auto pin = target.pin;
        changing("Unpin tab");
        // First, so that it does not close with its pin. Off the record only
        // the tab leaves: the pin stays.
        if (may) changePins([&](auto& pins, const auto& spaces) { return !RemovePin(pins, spaces, pin).empty(); });
        leavePin(target, false);
        app.publish(*this);
        app.pinsChanged();
        follow();
        return true;
    }
    if (!may) {
        showToast(L"A tab off the record can’t be pinned.");
        return false;
    }
    if (target.containerMissing()) {
        showToast(L"A tab whose container is missing can’t be pinned.");
        return false;
    }
    Pin pin;
    pin.url = target.record.url;
    if (target.httpStatus < 400) pin.pageTitle = target.record.title;
    // (An agent or an extension may pin one that is not on show.)
    pin.space = !where.empty() ? where : inSpace(target, activeSpace().id) ? activeSpace().id : spaceOf(target).id;
    pin.container = app.containerName(target.container);
    std::string made;
    auto tried = app.profile.pins;
    if (AddPin(tried, app.spaces(), pin).empty()) {
        showToast(L"This page can’t be pinned.");
        return false;
    }
    changing("Pin tab");
    changePins([&](auto& pins, const auto& spaces) { return !(made = AddPin(pins, spaces, pin)).empty(); });
    dropTile(target.id);
    strip.SetPinned(target.id, true);
    target.pin = made;
    target.lostPin.clear();
    target.pinTitle.clear();
    target.pinTarget = app.profile.pins.at(made).url; // as the profile has it: without a password
    if (&target == tab()) revealSelected = true;
    // A peer refresh can publish its old order. Share this tab's new
    // identity and position before the other windows reconcile their pins.
    app.publish(*this);
    app.pinsChanged();
    // Pinned, it stays awake.
    app.updateFreezing();
    return true;
}

// A pin's page has its title: for a pin that was made without one.
void Window::titlePin(const Tab& target)
{
    if (target.pin.empty() || target.record.title.empty() || target.failed || !mayPin(target) || tabOfPin(target.pin) != &target) return;
    if (TitlePin(app.profile.pins, target.pin, target.record.url, target.record.title, target.httpStatus)) app.pinsChanged();
}

// Edit pin… (title: its own name) and Use current page as pin (pageTitle).
bool Window::changePin(Tab& target, const char* what, const std::string& url, const std::string* title, const std::string& pageTitle)
{
    if (target.pin.empty() || !mayPin(target)) return false;
    const auto id = target.pin;
    changing(what);
    changePins([&](auto& pins, const auto&) {
        const auto found = pins.find(id);
        if (found == pins.end()) return false;
        // Another page: its title comes when it has loaded (titlePin).
        if (!url.empty() && found->second.url != url) {
            found->second.url = url;
            found->second.pageTitle = target.httpStatus < 400 ? pageTitle : std::string();
        }
        if (title) found->second.title = *title;
        NormalizePins(pins);
        return pins.contains(id);
    });
    app.pinsChanged();
    return true;
}

// The pin that a closed tab was, when this window has no tab for it.
std::string Window::pinOfClosed(const ClosedPlace& place) const
{
    std::set<std::string> open;
    for (const auto& item : tabs) if (!item->pin.empty()) open.insert(item->pin);
    return PinOfClosed(app.profile.pins, app.spaces(), place, [this](uint32_t number) { return app.containerName(number); }, open);
}

// False: nothing changed.
bool Window::pinCommand(const PinCommand& command)
{
    if (!pinsOn() || closing) return false;
    using Do = PinCommand::Do;
    static const std::map<Do, const char*> names {
        { Do::Favorite, "Add to favorites" }, { Do::Unfavorite, "Remove from favorites" }, { Do::Into, "Move to folder" }, { Do::Out, "Remove from folder" },
        { Do::NewFolder, "New folder" }, { Do::FolderAround, "Move to folder" }, { Do::FolderInside, "New folder" }, { Do::Up, "Move pin" }, { Do::Down, "Move pin" },
        { Do::Space, "Move to space" }, { Do::Name, "Name folder" }, { Do::Look, "Change folder icon" }, { Do::Ungroup, "Ungroup folder" }, { Do::Delete, "Delete folder" },
        { Do::Place, "Move pin" }, { Do::PlaceTab, "Unpin tab" },
    };
    const auto what = command.what;
    const auto here = activeSpace().id, text = CleanTabName(command.text);
    auto pin = command.pin;
    auto* target = command.tab ? findTab(command.tab) : tabOfPin(pin);
    if (target && pin.empty() && strip.Find(target->id)->pinned) pin = target->pin;
    if (what == Do::PlaceTab) {
        // Below the pins: an ordinary tab at that place of the strip.
        if (pin.empty() || !(target = usePin(pin))) return false;
        const auto id = target->id;
        pinTab(*target, false);
        // The drag may have come from the sidebar of another space (#1360).
        if (auto* moved = findTab(id)) moved->space = here;
        const auto* before = strip.Find(command.beforeTab);
        strip.Drop(id, before ? strip.Index(before->id) : strip.tabs.size(), before ? before->group : 0);
        follow();
        return true;
    }
    if (target && !mayPin(*target)) return false;
    const bool pins = what == Do::Favorite || what == Do::Into || what == Do::FolderAround || what == Do::Place;
    if (pin.empty() && !(pins && target) && what != Do::NewFolder) return false;
    // An ordinary tab is pinned with it, as one change.
    changing(pin.empty() && what == Do::Place ? "Pin tab" : names.at(what));
    bool changed = false;
    if (pin.empty() && what != Do::NewFolder) {
        const bool favorite = what == Do::Favorite || (what == Do::Place && command.space == kFavorites);
        if (!pinTab(*target, true, favorite ? std::string(kFavorites) : std::string())) return false;
        pin = target->pin;
        changed = true;
    }
    size_t pages = 0;
    std::wstring name;
    changed |= changePins([&](PinMap& all, const std::vector<SpaceEntry>& spaces) {
        if (what == Do::NewFolder) {
            Pin made;
            made.folder = true;
            made.title = text;
            made.space = here;
            return !text.empty() && !AddPin(all, spaces, made).empty();
        }
        const auto found = all.find(pin);
        if (found == all.end()) return false;
        const auto placed = PlacePins(all, spaces);
        const auto at = [&](const std::string& which) {
            const auto place = std::ranges::find(placed, which, &PlacedPin::id);
            return place == placed.end() ? nullptr : &*place;
        };
        const auto* place = at(pin);
        const auto* into = at(command.into);
        switch (what) {
        case Do::Favorite: return MovePin(all, spaces, pin, kFavorites, "");
        case Do::Unfavorite: return MovePin(all, spaces, pin, here, "");
        case Do::Space: return MovePin(all, spaces, pin, command.space, "");
        case Do::Up: case Do::Down: return ShiftPin(all, spaces, pin, what == Do::Down);
        case Do::Into: return into && MovePin(all, spaces, pin, into->space, into->id);
        case Do::Out: {
            // Beside the folder, one level out.
            const auto* around = at(place->parent);
            return around && MovePin(all, spaces, pin, place->space, around->parent, around->id);
        }
        case Do::Place: return MovePin(all, spaces, pin, command.space.empty() ? here : command.space, command.into, command.before);
        case Do::FolderAround: case Do::FolderInside: {
            const bool inside = what == Do::FolderInside;
            Pin made;
            made.folder = true;
            made.title = text;
            made.space = place->space;
            made.parent = inside ? pin : place->parent;
            const auto fresh = text.empty() ? std::string() : AddPin(all, spaces, made, inside ? "" : pin);
            return !fresh.empty() && (inside || MovePin(all, spaces, pin, place->space, fresh));
        }
        default: break;
        }
        if (!found->second.folder) return false;
        switch (what) {
        case Do::Name:
            found->second.title = text;
            return !text.empty();
        case Do::Look:
            found->second.icon = CleanTabIcon(command.text);
            found->second.color = command.color;
            return true;
        case Do::Ungroup: return !UngroupPin(all, spaces, pin).empty();
        case Do::Delete:
            name = wide(PinLabel(found->second));
            for (const auto& [id, gone] : RemovePin(all, spaces, pin)) pages += !gone.folder;
            return true;
        default: return false;
        }
    });
    // The selected tab's pin went to another space: the window stays where it
    // is and shows another tab, or goes along when it has none here.
    if (const auto* shown = tab(); changed && shown && shown->pin == pin && !inSpace(*shown, here)) {
        const Tab* next = nullptr;
        for (const auto& item : tabs)
            if (item.get() != shown && inSpace(*item, here) && (!next || item->turn > next->turn)) next = item.get();
        if (next) selectTab(next->id);
    }
    app.pinsChanged();
    if (what == Do::Delete && changed && pages)
        showToast(L"Deleted the folder “" + name + L"” with " + (pages == 1 ? std::wstring(L"1 pinned tab") : std::to_wstring(pages) + L" pinned tabs") + L".",
            L"Undo", [this] { undoTabs(false); });
    return changed;
}

bool Window::canPlacePin(const std::string& pin, const std::string& where, const std::string& into) const
{
    if (const auto* item = tabOfPin(pin); item && !mayPin(*item)) return false;
    return pinsOn() && CanMovePin(app.profile.pins, app.spaces(), pin, where, into);
}
}
