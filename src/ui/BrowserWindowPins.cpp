// The profile's pinned tabs in a window (#1030): favorites and the pins of
// each space, the same in every ordinary window. The rules are in core
// (Pins.h); a front end only does what they say. A pin has a tab here only
// once it is used: until then fUnusedPins has what the strip, the menus and
// the lists show of it, under the number its tab gets later.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "Containers.h"
#include "SharedProfile.h"
#include "core/Address.h"
#include "core/Pins.h"
#include "core/Profile.h"
#include "core/Protocol.h"
#include "core/Spaces.h"
#include "core/TabHygiene.h"
#include "core/TabOrganizer.h"
#include <StringView.h>
#include <algorithm>
#include <set>

namespace summit {

bool BrowserWindow::PinsOn() const
{
    return PinsWanted() && !fPrivate && fWebApp.empty() && !fPopup && !fExtensionPopup && !fSmall;
}

int64 BrowserWindow::PinNumber(const std::string& pin)
{
    auto& number = fPinNumbers[pin];
    if (!number) number = pin.empty() ? 0 : fNextID++;
    return number;
}

const PlacedPin* BrowserWindow::PlaceOfPin(const std::string& pin) const
{
    for (const auto& placed : fPlacedPins) if (placed.id == pin) return &placed;
    return nullptr;
}

// Every tab as the strip has them, the pins without a tab among the pinned
// ones. here: those that the strip shows now.
std::vector<const BrowserWindow::Tab*> BrowserWindow::ListedTabs(bool here) const
{
    std::vector<const Tab*> tabs;
    if (!PinsOn()) {
        for (const auto& tab : fTabs) if (here ? InStrip(tab) : MayShow(tab)) tabs.push_back(&tab);
        return tabs;
    }
    std::map<std::string, const Tab*> pins;
    for (const auto& tab : fUnusedPins) pins[tab.pinID] = &tab;
    for (const auto& tab : fTabs) if (!tab.pinID.empty()) pins[tab.pinID] = &tab;
    std::set<const Tab*> listed;
    for (const auto& placed : fPlacedPins)
        if (const auto found = pins.find(placed.id); found != pins.end()) {
            listed.insert(found->second);
            if (here ? InStrip(*found->second) : MayShow(*found->second)) tabs.push_back(found->second);
        }
    for (const auto& tab : fTabs) if (!listed.contains(&tab) && (here ? InStrip(tab) : MayShow(tab))) tabs.push_back(&tab);
    return tabs;
}

// The pins that have no tab, after either changed.
void BrowserWindow::ListUnusedPins()
{
    if (!PinsOn()) return;
    std::set<std::string> used;
    for (const auto& tab : fTabs) if (!tab.pinID.empty()) used.insert(tab.pinID);
    if (used == fUsedPins && !fPinsStale) return;
    // A tab that closed leaves its number behind.
    for (const auto& id : fUsedPins) if (!used.contains(id)) fPinNumbers.erase(id);
    fUsedPins = std::move(used);
    fPinsStale = false;
    fUnusedPins.clear();
    for (const auto& placed : fPlacedPins) {
        const auto& pin = placed.pin;
        if (pin.folder || fUsedPins.contains(placed.id)) continue;
        Tab tab { };
        tab.id = PinNumber(placed.id);
        tab.url = tab.pinTarget = tab.answeredURL = pin.url;
        tab.title = pin.pageTitle.empty() ? DisplayAddress(AddressHost(pin.url)) : pin.pageTitle;
        // A file has no host.
        if (tab.title.empty()) tab.title = DisplayURL(pin.url);
        tab.pinTitle = pin.title;
        tab.pinned = true;
        tab.pinID = placed.id;
        tab.pinFolder = placed.parent.empty() ? 0 : PinNumber(placed.parent);
        tab.space = placed.space;
        tab.deferredURL = LoadableURL(pin.url);
        tab.container = PinContainer(placed.id);
        fUnusedPins.push_back(std::move(tab));
    }
}

// Before anything is done with a tab that the user chose in a list: a pin
// without one gets it, not loaded. False when it is not there afterwards.
bool BrowserWindow::UsePin(int64 id)
{
    if (FindTabByID(id)) return true;
    const auto unused = std::find_if(fUnusedPins.begin(), fUnusedPins.end(), [&](const Tab& tab) { return tab.id == id; });
    if (unused == fUnusedPins.end()) return true;
    if (fClosingWindow) return false;
    const std::string url = unused->url, title = unused->title, pin = unused->pinID;
    const uint32 container = PinContainer(pin);
    int32 index = 0;
    for (const auto& placed : fPlacedPins) {
        if (placed.id == pin) break;
        if (fUsedPins.contains(placed.id)) ++index;
    }
    fRestoredPins.push_back({ index, pin });
    if (IsExtensionPageURL(url)) {
        // The application makes it; it is shown when it is there.
        CreateTab(url, true, nullptr, index);
        return false;
    }
    ++fTabChangeDepth;
    const bool restoring = std::exchange(fRestoringSession, true);
    fRestoringTitle = title;
    CreateTab(url, false, nullptr, index, 0, 0, 0, GoneContainer(container) ? 0 : container);
    // Its question comes when it is shown (HoldPage).
    if (auto* made = FindTabByID(id); made && GoneContainer(container)) made->container = container;
    fRestoringTitle.clear();
    fRestoringSession = restoring;
    --fTabChangeDepth;
    std::erase(fRestoredPins, std::pair(index, pin));
    SaveSession();
    return FindTabByID(id);
}

// For CreateTab: the pin whose tab this is, empty for any other tab.
std::string BrowserWindow::TakeRestoredPin(int32 index, const std::string& extensionPage)
{
    for (auto entry = fRestoredPins.begin(); entry != fRestoredPins.end(); ++entry) {
        const std::string pin = entry->second;
        const auto found = fPins.find(pin);
        if (entry->first != index || (found != fPins.end() && !extensionPage.empty() && found->second.url != extensionPage)) continue;
        // Asked for twice, or gone since: an ordinary tab.
        const bool free = found != fPins.end() && std::none_of(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.pinID == pin; });
        fRestoredPins.erase(entry);
        return free ? pin : std::string();
    }
    return {};
}

// A pinned tab whose pin has a tab here already, or is no pin of the profile:
// an ordinary tab of the space on show.
void BrowserWindow::LeavePin(Tab& tab)
{
    tab.pinned = false;
    tab.pinID.clear();
    tab.pinTarget.clear();
    tab.pinTitle.clear();
    tab.pinFolder = 0;
    tab.space = ActiveSpace().id;
    if (tab.view) fWebKitContext->SetBrowserTabPinned(tab.view, false);
}

uint32 BrowserWindow::PinContainer(const std::string& pin) const
{
    const auto found = fPins.find(pin);
    return found == fPins.end() ? 0 : ContainerOfPin(pin, found->second, fPinsWithoutContainer, [this](const std::string& name) -> uint32_t {
        const uint32 container = ContainerNumberOf(name);
        return GoneContainer(container) ? 0 : container;
    });
}

void BrowserWindow::KeepPinAnswer(const std::string& pin, bool without)
{
    fShared->Change([&](Profile& profile) -> uint32 {
        return (without ? OpenPinWithoutContainer(profile, pin) : ForgetPinAnswer(profile, pin)) ? SharedProfile::kSettingsChanged : 0;
    });
    ReadPins();
    fPinsStale = true;
}

bool BrowserWindow::ReadPins()
{
    return fShared->Read([&](const Profile& profile) {
        if (profile.pins == fPins && profile.pinsWithoutContainer == fPinsWithoutContainer) return false;
        fPins = profile.pins;
        fPinsWithoutContainer = profile.pinsWithoutContainer;
        return true;
    });
}

// The window's pinned tabs as the profile's pins are now: changed here, in
// another window or on another device. always: also when they are the same.
bool BrowserWindow::RefreshPins(bool always)
{
    if (!PinsOn() || fClosingWindow) return false;
    const bool changed = ReadPins();
    auto placed = PlacePins(fPins, fSpaceList);
    if (!changed && !always && placed == fPlacedPins) return false;
    fPlacedPins = std::move(placed);
    fPinsStale = true;

    for (auto& tab : fTabs) {
        if (tab.lostPin.empty() || !fPins.contains(tab.lostPin)) continue;
        const std::string pin = std::exchange(tab.lostPin, "");
        if (tab.pinned || tab.offTheRecord || tab.group || TilingOf(tab.id)
            || std::any_of(fTabs.begin(), fTabs.end(), [&](const Tab& each) { return each.pinID == pin; })) continue;
        tab.pinned = true;
        tab.pinID = pin;
        tab.pinTarget = fPins.at(pin).url;
        if (tab.view) fWebKitContext->SetBrowserTabPinned(tab.view, true);
    }
    std::vector<std::pair<int64_t, std::string>> have;
    // A pin's tab that is off the record stays the pin's; without a pin, one
    // is pinned in this window alone.
    for (const auto& tab : fTabs) if (tab.pinned && (!tab.offTheRecord || !tab.pinID.empty())) have.push_back({ tab.id, tab.pinID });
    const auto plan = PlanPins(fPins, fPlacedPins, have);
    std::vector<int64> closing;
    for (const int64 id : plan.gone) {
        auto* tab = FindTabByID(id);
        const bool here = !tab->pinID.empty();
        if (here && ClosesWithPin({ tab->url == tab->pinTarget, TabOnScreen(id), tab->deferredURL.empty() })) closing.push_back(id);
        const std::string pin = tab->pinID;
        LeavePin(*tab);
        tab->lostPin = pin;
    }
    for (auto& tab : fTabs) {
        const auto found = tab.pinID.empty() ? fPins.end() : fPins.find(tab.pinID);
        if (found == fPins.end()) continue;
        const auto& pin = found->second;
        const auto* place = PlaceOfPin(tab.pinID);
        tab.pinTitle = pin.title;
        tab.space = place->space;
        tab.pinFolder = place->parent.empty() ? 0 : PinNumber(place->parent);
        if (tab.pinTarget == pin.url) continue;
        // An unloaded pin at its old page waits at the new one.
        const bool atOld = tab.url == tab.pinTarget && !tab.deferredURL.empty();
        tab.pinTarget = pin.url;
        if (!atOld) continue;
        tab.sessionState.clear();
        tab.url = tab.answeredURL = pin.url;
        tab.deferredURL = LoadableURL(pin.url);
        fWebKitContext->SetBrowserTabDiscarded(tab.view, true, tab.url.c_str(), tab.title.c_str());
    }
    // The pinned tabs in the pins' order, then this window's own, then the others.
    std::map<int64, size_t> order;
    for (const int64 id : plan.order) order.emplace(id, order.size());
    const auto rank = [&](const Tab& tab) {
        const auto place = order.find(tab.id);
        return std::pair(!tab.pinned, place == order.end() ? order.size() : place->second);
    };
    std::vector<int64> moved;
    if (!plan.same || !std::is_sorted(fTabs.begin(), fTabs.end(), [&](const Tab& a, const Tab& b) { return rank(a) < rank(b); })) {
        std::stable_sort(fTabs.begin(), fTabs.end(), [&](const Tab& a, const Tab& b) { return rank(a) < rank(b); });
        for (const auto& tab : fTabs) if (tab.pinned) moved.push_back(tab.id);
    }
    fPinFolders.clear();
    for (const auto& place : fPlacedPins)
        if (const auto& pin = place.pin; pin.folder) {
            fPinFolders.push_back({ PinNumber(place.id), PinLabel(pin), pin.icon, pin.color });
        }
    ListUnusedPins();
    SyncBrowserWindow(moved);
    for (const int64 id : closing) {
        // Not the user's close: nothing to reopen or undo.
        fForgottenCloses.insert(id);
        fRedoneCloses.insert(id);
        CloseTab(id);
    }
    return true;
}

std::string BrowserWindow::PinWithNumber(int64 number) const
{
    for (const auto& [pin, each] : fPinNumbers) if (number && each == number) return pin;
    return {};
}

const BrowserWindow::Tab* BrowserWindow::FindListedTab(int64 id) const
{
    for (const auto& tab : fTabs) if (tab.id == id) return &tab;
    for (const auto& tab : fUnusedPins) if (tab.id == id) return &tab;
    return nullptr;
}

// A change of the profile's pins, made here, for Undo by that name. The other
// windows follow with kSettingsChanged. False when there was nothing to change.
bool BrowserWindow::ChangePins(const char* what, const std::function<bool(PinMap&, const std::vector<SpaceEntry>&)>& change)
{
    {
        // Tried first: what changes nothing is no step of Undo.
        auto pins = fPins;
        if (!change(pins, fSpaceList) || pins == fPins) return false;
    }
    TabChange noted(*this, what);
    bool changed = false;
    fShared->Change([&](Profile& profile) -> uint32 {
        auto pins = profile.pins;
        if (!change(pins, OrderedSpaces(profile.spaces, profile.spaceContainers)) || pins == profile.pins) return 0;
        if (fPinChange) AddPinChange(*fPinChange, profile.pins, pins);
        profile.pins = std::move(pins);
        changed = true;
        return SharedProfile::kSettingsChanged;
    });
    return changed;
}

// Pin tab and Unpin tab, an extension's too: the profile's pin, and this tab
// as the pin's. The other windows follow (RefreshPins).
void BrowserWindow::PinTab(int64 id, bool pinned, const std::string& space)
{
    auto* tab = FindTabByID(id);
    if (!tab) return;
    // A picture must not create an independent pin, even when selected
    // from the context menu of a background tab.
    if (tab->mirror) {
        fPinShared = pinned;
        fTakeShared = tab->sharedID;
        PublishSharedTabs();
        return;
    }
    // The profile keeps nothing of a tab that is off the record.
    if (pinned && tab->offTheRecord) return;
    if (pinned && GoneContainer(tab->container)) {
        fStatus->SetText("A tab whose container is missing cannot be pinned.");
        return;
    }
    if (pinned) {
        Pin pin;
        pin.url = tab->url;
        // Not the "Loading…" of a tab just made, nor what a page that could
        // not be loaded says: TitlePin has its title.
        if (tab->httpStatus < 400 && ((tab->hasPage && tab->loadError.empty()) || !tab->deferredURL.empty())) pin.pageTitle = tab->title;
        pin.space = space.empty() ? ActiveSpace().id : space;
        if (tab->container) pin.container = ContainerNameOf(tab->container);
        std::string made, target;
        ChangePins("Pin tab", [&](PinMap& pins, const auto& spaces) {
            made = AddPin(pins, spaces, pin);
            // As the profile has it: without a password in the address.
            if (!made.empty()) target = pins.at(made).url;
            return !made.empty();
        });
        if (made.empty()) {
            fStatus->SetText("This page cannot be pinned.");
            return;
        }
        tab->pinned = true;
        tab->group = 0;
        tab->pinID = made;
        tab->pinTarget = target;
        fWebKitContext->SetBrowserTabPinned(tab->view, true);
    } else {
        const std::string pin = tab->pinID;
        LeavePin(*tab);
        ChangePins("Unpin tab", [&](PinMap& pins, const auto& spaces) { return !RemovePin(pins, spaces, pin).empty(); });
    }
    RefreshPins(true);
    NormalizeTabGroups();
    RefreshChrome();
    SaveSession();
    // Pinned, it stays awake.
    UpdateTabFreezing();
}

// The page of a pin's tab is there: its title, when the pin has none.
void BrowserWindow::TitlePinOf(const Tab& tab)
{
    const auto known = tab.pinID.empty() || tab.offTheRecord || !PinsOn() ? fPins.end() : fPins.find(tab.pinID);
    if (known == fPins.end() || !known->second.pageTitle.empty()) return;
    const std::string id = tab.pinID, url = tab.url, title = tab.title;
    fShared->Change([&](Profile& profile) -> uint32 { return TitlePin(profile.pins, id, url, title, tab.httpStatus) ? SharedProfile::kSettingsChanged : 0; });
    ReadPins();
}

// Edit pin: its name and address, in every window.
void BrowserWindow::ChangePin(const std::string& id, const std::string& url, const std::string& title)
{
    ChangePins("Edit pin", [&](PinMap& pins, const auto&) {
        const auto found = pins.find(id);
        if (found == pins.end()) return false;
        // Another page: its title follows when it has loaded.
        if (found->second.url != url) found->second.pageTitle.clear();
        found->second.url = url;
        found->second.title = title;
        NormalizePins(pins);
        return pins.contains(id);
    });
    PinsChangedHere();
}

// Use current page as pin.
void BrowserWindow::PinCurrentPage(int64 id)
{
    const auto* tab = FindTabByID(id);
    if (!tab || tab->pinID.empty()) return;
    const std::string pin = tab->pinID, url = tab->url, title = tab->httpStatus < 400 && tab->loadError.empty() ? tab->title : "";
    ChangePins("Use current page as pin", [&](PinMap& pins, const auto&) {
        const auto found = pins.find(pin);
        if (found == pins.end()) return false;
        found->second.url = url;
        found->second.pageTitle = title;
        NormalizePins(pins);
        return pins.contains(pin);
    });
    PinsChangedHere();
}

// The tab opened in another container is this pin's from now on, and the pin
// opens there; a temporary container is this tab's alone.
void BrowserWindow::PinToContainer(Tab& from, Tab& to)
{
    const std::string pin = from.pinID;
    // Out of a container that this device doesn't have: an answer for it alone.
    const bool answer = GoneContainer(from.container) && !to.container;
    const uint32 container = to.container;
    // (Not one that came back, which the pin says already.)
    const bool kept = !answer && !Containers::Shared().IsTemporary(container)
        && !(GoneContainer(from.container) && PinContainer(pin) == container);
    if (answer || kept) KeepPinAnswer(pin, answer);
    // First, so Undo finds the pin at its old tab.
    if (kept)
        ChangePins("Reopen in container", [&](PinMap& pins, const auto&) {
            const auto found = pins.find(pin);
            if (found == pins.end()) return false;
            found->second.container = container ? ContainerNameOf(container) : "";
            return true;
        });
    LeavePin(from);
    to.pinID = pin;
    to.pinned = true;
    fWebKitContext->SetBrowserTabPinned(to.view, true);
    if (const auto found = fPins.find(pin); found != fPins.end()) to.pinTarget = found->second.url;
    RefreshPins(true);
    SaveSession();
}

void BrowserWindow::PinsChangedHere()
{
    if (!RefreshPins()) return;
    RefreshChrome();
    SaveSession();
}

// Into a folder, a new one (0), or out of the one it is in (-1).
void BrowserWindow::PinIntoFolder(int64 id, int64 folder)
{
    const auto* tab = FindTabByID(id);
    const std::string pin = tab ? tab->pinID : "";
    const std::string target = PinWithNumber(folder);
    if (pin.empty() || (folder > 0 && target.empty())) return;
    ChangePins(folder < 0 ? "Remove from folder" : "Move to folder", [&](PinMap& pins, const auto& spaces) {
        const auto found = pins.find(pin);
        if (found == pins.end()) return false;
        const auto placed = PlacePins(pins, spaces);
        const auto place = std::find_if(placed.begin(), placed.end(), [&](const PlacedPin& each) { return each.id == pin; });
        const std::string space = place->space, parent = place->parent;
        if (folder > 0) {
            const auto into = std::find_if(placed.begin(), placed.end(), [&](const PlacedPin& each) { return each.id == target; });
            return into != placed.end() && MovePin(pins, spaces, pin, into->space, target);
        }
        if (folder < 0) {
            // Beside the folder, one level out.
            const auto out = std::find_if(placed.begin(), placed.end(), [&](const PlacedPin& each) { return each.id == parent; });
            return out != placed.end() && MovePin(pins, spaces, pin, space, out->parent, parent);
        }
        Pin made;
        made.folder = true;
        made.title = "Folder";
        made.space = space;
        made.parent = parent;
        const auto around = AddPin(pins, spaces, made, pin);
        return !around.empty() && MovePin(pins, spaces, pin, space, around);
    });
    PinsChangedHere();
}

// The pin that a closed tab was, or that a tab from another window is, when
// this window has no tab for it; empty: an ordinary tab.
std::string BrowserWindow::PinFor(const ClosedPlace& place) const
{
    std::set<std::string> open;
    for (const auto& tab : fTabs) if (!tab.pinID.empty()) open.insert(tab.pinID);
    return PinOfClosed(fPins, fSpaceList, place, &ContainerNameOf, open);
}

void BrowserWindow::LabelPins(std::vector<StripTab>& labels)
{
    const std::string space = ActiveSpace().id;
    std::string selected;
    // What is unread and how many pages there are, in each folder with those
    // inside it.
    std::map<std::string, size_t> pages;
    std::set<std::string> unread;
    const auto around = [&](const std::string& pin, const auto& each) {
        for (const auto* place = PlaceOfPin(pin); place && !place->parent.empty(); place = PlaceOfPin(place->parent)) each(place->parent);
    };
    for (const auto& placed : fPlacedPins)
        if (!placed.pin.folder) around(placed.id, [&](const std::string& folder) { ++pages[folder]; });
    for (auto& label : labels) {
        const auto* tab = label.pinned ? FindListedTab(label.id) : nullptr;
        if (!tab || tab->pinID.empty()) continue;
        if (label.id == SelectedTabID()) selected = tab->pinID;
        const auto* place = PlaceOfPin(tab->pinID);
        if (!place) continue;
        label.favorite = place->space == kFavorites;
        label.pinRow = !label.favorite;
        label.leftPin = !tab->offTheRecord && LeftPin(tab->pinTarget, tab->url);
        // A favorite in folders in folders is in the tile of the outermost.
        label.pinFolder = 0;
        around(tab->pinID, [&](const std::string& folder) {
            if (label.favorite) label.pinFolder = PinNumber(folder);
            if (label.unread) unread.insert(folder);
        });
    }
    std::vector<PinFolderLabel> tiles;
    for (const auto& placed : fPlacedPins)
        if (const auto& pin = placed.pin; pin.folder && placed.space == kFavorites && placed.parent.empty())
            tiles.push_back({ PinNumber(placed.id), PinLabel(pin), PinFolderSays(pin.title, pages[placed.id]) });
    std::vector<PinRowLabel> rows;
    for (const auto& row : PinRows(fPlacedPins, space, fClosedPins, selected)) {
        const auto& pin = row.pin;
        PinRowLabel label;
        label.id = PinNumber(row.id);
        label.depth = row.depth;
        label.folder = pin.folder;
        if (pin.folder) {
            label.closed = fClosedPins.contains(row.id);
            label.unread = label.closed && unread.contains(row.id);
            label.title = PinLabel(pin);
            label.says = PinFolderSays(pin.title, pages[row.id]);
            if (!pin.icon.empty()) label.icon = MarkIcon(pin.icon);
        } else if (const auto tab = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& each) { return each.pinID == row.id; }); tab != fTabs.end())
            label.id = tab->id;
        rows.push_back(std::move(label));
    }
    fTabStrip->SetPinFolders(std::move(tiles));
    fTabStrip->SetPinRows(std::move(rows));
}

bool BrowserWindow::InPinFolder(const Tab& tab, int64 folder) const
{
    if (!folder) return false;
    if (tab.pinID.empty() || !PinsOn()) return tab.pinFolder == folder;
    const std::string id = PinWithNumber(folder);
    for (const auto* place = PlaceOfPin(tab.pinID); place && !place->parent.empty(); place = PlaceOfPin(place->parent))
        if (place->parent == id) return true;
    return false;
}

// After a tab was closed: the pin to show when the space has no ordinary tab
// left, 0 for none. closed: the pin whose tab it was.
int64 BrowserWindow::PinToSelect(const std::string& closed)
{
    if (!PinsOn()) return 0;
    for (const auto& tab : fTabs)
        if (tab.pinID.empty() && InStrip(tab) && !fBulkClose.pending.contains(tab.id)) return 0;
    ListUnusedPins();
    std::vector<std::string> shown, used;
    std::vector<const Tab*> open;
    for (const auto* tab : ListedTabs(true)) {
        // An extension's page is made by the application, later.
        if (tab->pinID.empty() || (!tab->view && IsExtensionPageURL(tab->url))) continue;
        shown.push_back(tab->pinID);
        if (tab->view) open.push_back(tab);
    }
    std::sort(open.begin(), open.end(), [](const Tab* a, const Tab* b) { return a->selectionOrder > b->selectionOrder; });
    for (const auto* tab : open) used.push_back(tab->pinID);
    const std::string pin = PinAfterClose(shown, used, closed);
    for (const auto* tab : ListedTabs(true)) if (!pin.empty() && tab->pinID == pin) return tab->id;
    return 0;
}

}
#endif
