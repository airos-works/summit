// Commands for tabs, pins, spaces and panes that have no menu item of their
// own, or another one for each tab (#1354, #1356, #1357, #1367, #1369): the
// address field and keys run them (BrowserWindowCommands.cpp). Each is a
// kTabCommand with its id as "action".
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "core/Pins.h"
#include "core/Spaces.h"
#include "core/TabHygiene.h"
#include "core/TabTiling.h"
#include <Application.h>
#include <PopUpMenu.h>
#include <StringView.h>
#include <WebKit/WebKitView.h>
#include <mutex>

namespace summit {
namespace {
void TellAllWindows(const char* action)
{
    BMessage message(kTabCommand);
    message.AddString("action", action);
    for (int32 i = 0; auto* window = be_app->WindowAt(i); ++i)
        if (dynamic_cast<BrowserWindow*>(window)) window->PostMessage(&message);
}

// Each tab that Mute All Tabs muted holds this until it is unmuted or closed.
// While there is one, the command unmutes those tabs.
std::mutex sMutedLock;
std::weak_ptr<int> sMuted;
std::shared_ptr<int> MutedByAll(bool make)
{
    std::lock_guard lock(sMutedLock);
    auto muted = sMuted.lock();
    if (!muted && make) sMuted = muted = std::make_shared<int>(0);
    return muted;
}

constexpr std::pair<std::string_view, TileSide> kPanes[] = {{"pane-left", TileSide::Left}, {"pane-right", TileSide::Right},
    {"pane-up", TileSide::Top}, {"pane-down", TileSide::Bottom}};

// "space-3" is 3, 0 for anything else.
size_t SpaceNumber(std::string_view id)
{
    return id.size() == 7 && id.starts_with("space-") && id[6] >= '1' && id[6] <= '9' ? size_t(id[6] - '0') : 0;
}
}

// Whether the command can do something in this window now.
bool BrowserWindow::TabCommandFits(const std::string& id)
{
    if (id == "mute-all-tabs" || id == "pause-all-media") return true;
    if (id == "close-duplicate-tabs") return !DuplicateTabs(HygieneTabs()).empty();
    if (id == "sort-tabs-site" || id == "sort-tabs-title") return fTabs.size() > 1;
    if (id == "lock-space") return SpacesOn() && !SpaceShut(ActiveSpace().id);
    if (id == "lock-spaces") return !fPrivate && fShutSpaces != fLockableSpaces;
    if (const size_t space = SpaceNumber(id)) return SpacesOn() && space <= fSpaceList.size();
    if (id == "new-space" || id == "export-spaces") return SpacesOn();
    const auto* tab = ActiveTab();
    if (!tab) return false;
    if (id == "close-other-tabs")
        return std::any_of(fTabs.begin(), fTabs.end(), [&](const Tab& other) { return other.id != tab->id && !other.pinned && InStrip(other); });
    if (id == "watch-page") return CanWatchPage(*tab);
    if (id == "unload-tab") return tab->deferredURL.empty() && NeighbourTab(tab->id);
    for (const auto& [pane, side] : kPanes)
        if (id == pane) return !fMobile && ShownTiling() && TileTowards(*ShownTiling(), tab->id, side);
    // A pin keeps its place while its tab is off the record.
    if (id == "pin-tab") return tab->pinned || !tab->offTheRecord || !PinsOn();
    if (id == "back-to-pin") return tab->pinned && !tab->offTheRecord && !tab->pinTarget.empty() && tab->pinTarget != tab->url;
    if (fMobile) return false;
    if (id == "return-pins") return !LeftPins().empty();
    if (id == "new-pin-folder") return PinsOn();
    if (id == "favorite-tab") return PinsOn() && (!tab->offTheRecord || !tab->pinID.empty());
    if (!SpacesOn()) return false;
    if (id == "copy-space-links") return true;
    if (id == "move-to-space") return !tab->pinned || PinsOn();
    if (id == "clear-space") return !TabsToClear(HygieneTabs(), ActiveSpace().id).empty();
    return false;
}

// The tab to show when id leaves the screen: the next one of the strip, else
// the one before it.
int64 BrowserWindow::NeighbourTab(int64 id) const
{
    int64 before = 0;
    bool passed = false;
    for (const auto& tab : fTabs) {
        if (tab.id == id) passed = true;
        else if (!InStrip(tab) || TabOnScreen(tab.id)) continue;
        else if (passed) return tab.id;
        else before = tab.id;
    }
    return before;
}

// The tabs of the shown space's pins, and of the favorites, that are at
// another page than their pin's.
std::vector<int64> BrowserWindow::LeftPins() const
{
    std::vector<int64> ids;
    for (const auto& tab : fTabs)
        if (tab.pinned && !tab.offTheRecord && InStrip(tab) && LeftPin(tab.pinTarget, tab.url)) ids.push_back(tab.id);
    return ids;
}

void BrowserWindow::ReturnPins()
{
    for (const int64 id : LeftPins()) {
        auto* tab = FindTabByID(id);
        const std::string target = tab->pinTarget;
        if (!tab->deferredURL.empty()) {
            // Not loaded: as a pin that was just opened.
            tab->sessionState.clear();
            tab->url = tab->answeredURL = target;
            tab->title = tab->pinTitle.empty() ? DisplayAddress(AddressHost(target)) : tab->pinTitle;
            tab->deferredURL = LoadableURL(target);
            fWebKitContext->SetBrowserTabDiscarded(tab->view, true, tab->url.c_str(), tab->title.c_str());
        } else if (tab->view && PrepareTabNavigation(*tab)) LoadIn(*tab, target);
    }
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::ClearSpace(const std::string& space)
{
    const auto ids = TabsToClear(HygieneTabs(), space);
    if (ids.empty()) fStatus->SetText("This space has no tabs to close.");
    CloseTabsWithUndo(ids, " of this space", true);
}

// A space, or a folder of pins, chosen in the address field.
void BrowserWindow::GoToPlace(const std::string& id, bool folder)
{
    if (!SpacesOn()) return;
    if (!folder) { SelectSpace(id); return; }
    const auto* place = PlaceOfPin(id);
    if (!place) return;
    if (place->space != kFavorites) SelectSpace(place->space);
    // It and the folders around it are opened.
    for (std::string open = id; !open.empty();) {
        fClosedPins.erase(open);
        const auto* around = PlaceOfPin(open);
        open = around ? around->parent : std::string();
    }
    RefreshChrome();
    SaveSession();
    // Favorites, a narrow sidebar and tabs across the top have no rows.
    if (!fTabStrip->ShowPinFolder(PinNumber(id))) ShowGroupPanel(0, PinNumber(id), true);
}

void BrowserWindow::TabCommand(const std::string& id)
{
    if (IsClosing()) return;
    // From the window that has the command to all of them.
    if (id == "mute" || id == "unmute") {
        for (auto& tab : fTabs) {
            if (!tab.view || tab.audioMuted != (id == "unmute") || (id == "unmute" && !tab.mutedByAll)) continue;
            tab.audioMuted = id == "mute";
            tab.mutedByAll = tab.audioMuted ? MutedByAll(true) : nullptr;
            tab.view->SetAudioMuted(tab.audioMuted);
        }
        RefreshChrome();
        UpdateMediaCards();
        return;
    }
    if (id == "pause") {
        for (auto& tab : fTabs)
            if (tab.view && tab.deferredURL.empty() && !tab.processExited) {
                tab.view->SendMediaCommand("pause");
                if (tab.mediaVolume >= 0) ReadMedia(tab);
            }
        return;
    }
    if (!TabCommandFits(id)) {
        fStatus->SetText("That command is not available here");
        return;
    }
    if (id == "mute-all-tabs") {
        const bool undo = bool(MutedByAll(false));
        TellAllWindows(undo ? "unmute" : "mute");
        fStatus->SetText(undo ? "Unmuted the tabs again." : "Muted all tabs.");
    } else if (id == "pause-all-media") {
        TellAllWindows("pause");
        fStatus->SetText("Paused all media.");
    } else if (id == "close-duplicate-tabs" || id == "sort-tabs-site" || id == "sort-tabs-title") {
        BMessage hygiene(kTabHygiene);
        hygiene.AddString("action", id == "close-duplicate-tabs" ? "close-duplicates" : id == "sort-tabs-site" ? "sort-site" : "sort-title");
        PostMessage(&hygiene);
    } else if (id == "close-other-tabs") PostMessage(kCloseOtherTabs);
    else if (id == "unload-tab") {
        const int64 tab = fSelected;
        if (TilingOf(tab)) UntileTab(tab);
        SelectTab(NeighbourTab(tab));
        if (const auto error = DiscardTab(tab); !error.empty()) {
            SelectTab(tab);
            fStatus->SetText(error.c_str());
        }
        RefreshChrome();
        SaveSession();
    } else if (id == "pin-tab") SetTabPinned(fSelected, !ActiveTab()->pinned);
    else if (id == "favorite-tab" || id == "new-pin-folder") {
        const auto* place = PlaceOfPin(PinOrFolder(fSelected));
        BMessage pin(kPinCommand);
        pin.AddString("action", id == "new-pin-folder" ? "make" : place && place->space == kFavorites ? "unfavorite" : "favorite");
        if (id == "favorite-tab") pin.AddInt64("id", fSelected);
        PostMessage(&pin);
    } else if (id == "back-to-pin") PostMessage(kBackToPin);
    else if (id == "return-pins") ReturnPins();
    else if (id == "watch-page") {
        BMessage watch(kPageWatch);
        watch.AddString("action", "ask");
        PageWatchAction(watch);
    }
    else if (id == "new-space") PostMessage(kNewSpace);
    else if (id == "lock-space" || id == "lock-spaces") {
        BMessage lock(kSpaceAction);
        lock.AddString("space", ActiveSpace().id.empty() ? kDefaultSpaceID : ActiveSpace().id.c_str());
        lock.AddString("action", "lock");
        if (id == "lock-space") PostMessage(&lock);
        else LockSpaceNow("");
    } else if (id == "clear-space") ClearSpace(ActiveSpace().id);
    else if (id == "copy-space-links") CopySpaceLinks(ActiveSpace().id);
    else if (id == "export-spaces") ExportSpaces();
    else if (id == "move-to-space") {
        auto* spaces = new BPopUpMenu("spaces", false, false);
        FillMoveToSpaceMenu(spaces, fSelected);
        spaces->SetTargetForItems(this);
        spaces->SetAsyncAutoDestruct(true);
        BRect at = fTabStrip->TabFrame(fSelected);
        if (!at.IsValid()) at = fTabStrip->Bounds();
        spaces->Go(fTabStrip->ConvertToScreen(at.LeftBottom()), true, true, true);
    } else if (const size_t space = SpaceNumber(id)) SelectSpace(fSpaceList[space - 1].id);
    else for (const auto& [pane, side] : kPanes)
        if (id == pane) SelectTab(TileTowards(*ShownTiling(), fSelected, side));
}
}
#endif
