// Summit for Linux: the commands of spaces, pins, tabs, sound and tiles that
// are the same in both shells (#1354, #1356, #1357, #1367, #1369): for the
// address field, keys, mouse gestures and menus. docs/linux.md.
#include "Browser.h"

#include "Look.h"
#include "PageWatches.h"
#include "Pages.h"
#include "WorldScripts.h"
#include "core/Commands.h"
#include "core/Pins.h"
#include "core/TabHygiene.h"
#include "core/TabTiling.h"

#include <algorithm>

namespace summit::desktop {

namespace {

// 1 to 9 for "space-1" to "space-9", else 0.
int SpaceNumber(std::string_view id)
{
    return id.size() == 7 && id.starts_with("space-") && id.back() >= '1' && id.back() <= '9' ? id.back() - '0' : 0;
}

std::optional<summit::TileSide> PaneSide(std::string_view id)
{
    if (id == "pane-left") return summit::TileSide::Left;
    if (id == "pane-right") return summit::TileSide::Right;
    if (id == "pane-up") return summit::TileSide::Top;
    if (id == "pane-down") return summit::TileSide::Bottom;
    return std::nullopt;
}

std::string Count(size_t count, const char* one, const char* many)
{
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

// Everything that plays stops. A page that plays without an element (Web
// Audio) is asked as the keyboard's Pause key would.
constexpr const char* kPauseScript = R"JS((async () => {
  const playing = Array.from(document.querySelectorAll('video, audio')).filter(e => !e.paused);
  for (const e of playing) e.pause();
  if (!playing.length) try { await navigator.mediaSession.callActionHandler({ action: 'pause' }); } catch (x) {}
})())JS";

} // namespace

const std::vector<std::string_view>& WindowCommands()
{
    static const std::vector<std::string_view> ids { "space-1", "space-2", "space-3", "space-4", "space-5", "space-6", "space-7", "space-8", "space-9",
        "clear-space", "pin-tab", "favorite-tab", "back-to-pin", "return-pins", "close-other-tabs", "close-duplicate-tabs", "sort-tabs-site",
        "sort-tabs-title", "unload-tab", "pane-left", "pane-right", "pane-up", "pane-down", "mute-all-tabs", "pause-all-media", "sidebar-side", "show-archive", "copy-space-links", "export-spaces", "lock-space", "lock-spaces", "watch-page" };
    return ids;
}

bool Window::commandUseful(std::string_view id) const
{
    const auto spaces = fBrowser->spaces();
    if (const int number = SpaceNumber(id))
        return spacesOn() && spaces.size() > 1 && size_t(number) <= spaces.size() && spaces[size_t(number) - 1].id != activeSpace().id;
    if (const auto side = PaneSide(id)) {
        const auto* tiling = shownTiling();
        return tiling && fSelected && summit::TileTowards(*tiling, static_cast<int64_t>(fSelected->fId), *side);
    }
    if (id == "new-space")
        return spacesOn();
    if (id == "move-to-space")
        return spacesOn() && spaces.size() > 1 && fSelected;
    if (id == "copy-space-links" || id == "export-spaces")
        return spacesOn();
    if (id == "watch-page")
        return fSelected && (fBrowser->fPageWatches->canWatch(*fSelected) || fBrowser->fPageWatches->watched(*fSelected));
    if (id == "lock-space")
        return spacesOn() && (spaces.size() > 1);
    if (id == "lock-spaces")
        return spacesOn() && std::any_of(spaces.begin(), spaces.end(), [&](const auto& entry) { return fBrowser->hasLock(entry.id) && fBrowser->mayShowSpace(entry.id); });
    if (id == "clear-space")
        return spacesOn() && !clearableTabs(activeSpace().id).empty();
    if (id == "pin-tab")
        return fSelected && !fSelected->fOtr && fType == "normal";
    if (id == "favorite-tab" || id == "new-pin-folder")
        return pinsOn() && fSelected && (id == "new-pin-folder" || mayPin(*fSelected));
    if (id == "back-to-pin")
        return fSelected && fSelected->leftPin();
    if (id == "return-pins")
        return leftPins(activeSpace().id);
    if (id == "close-other-tabs")
        return fSelected && !tabsBeside(*fSelected, Beside::Both).empty();
    if (id == "sort-tabs-site" || id == "sort-tabs-title")
        return stripTabs().size() > 1;
    if (id == "unload-tab")
        return fSelected && fSelected->fView;
    if (id == "sidebar-side")
        return fBrowser->fProfile.verticalTabs && fWebApp.empty() && fType == "normal";
    return true;
}

// What its row says now.
std::string Window::commandLabel(std::string_view id) const
{
    if (id == "pin-tab" && fSelected && fSelected->fPinned)
        return "Unpin Tab";
    if (id == "favorite-tab" && fSelected) {
        const auto* place = pinsOn() ? fBrowser->placeOfPin(fSelected->fPinID) : nullptr;
        if (place && place->space == summit::kFavorites)
            return "Remove Tab from Favorites";
    }
    if (id == "lock-space" && !fBrowser->hasLock(activeSpace().id))
        return "Lock This Space…";
    if (id == "mute-all-tabs" && fBrowser->allMuted())
        return "Unmute All Tabs";
    if (id == "sidebar-side")
        return fBrowser->sidebarOnRight() ? "Move Sidebar to the Left" : "Move Sidebar to the Right";
    return {};
}

void Window::runWindowCommand(std::string_view id)
{
    const auto say = [this](const std::string& text) {
        if (fDelegate)
            fDelegate->notice(text);
    };
    if (const int number = SpaceNumber(id)) {
        const auto spaces = fBrowser->spaces();
        if (spacesOn() && size_t(number) <= spaces.size())
            selectSpace(std::string(spaces[size_t(number) - 1].id));
        return;
    }
    if (const auto side = PaneSide(id)) {
        const auto* tiling = shownTiling();
        if (Tab* next = tiling && fSelected ? find(static_cast<uint64_t>(summit::TileTowards(*tiling, static_cast<int64_t>(fSelected->fId), *side))) : nullptr)
            select(*next);
        return;
    }
    if (id == "show-archive") {
        fBrowser->fPages->show(*this, summit::kArchivePage);
        return;
    }
    if (id == "copy-space-links") {
        copySpaceLinks(activeSpace().id);
        return;
    }
    if (id == "lock-space") {
        if (spacesOn())
            fBrowser->lockSpace(*this, std::string(activeSpace().id));
        return;
    }
    if (id == "watch-page") {
        if (fSelected && fDelegate && commandUseful(id))
            fDelegate->askPageWatch(*fSelected);
        return;
    }
    if (id == "lock-spaces") {
        fBrowser->lockAllSpaces();
        return;
    }
    if (id == "export-spaces") {
        fBrowser->exportSpacesIn(*this);
        return;
    }
    if (id == "clear-space") {
        if (spacesOn() && !clearSpace(activeSpace().id))
            say("No tab of this space can be closed");
    } else if (id == "close-duplicate-tabs") {
        if (!closeDuplicateTabs())
            say("No tab shows the same page as another");
    } else if (id == "return-pins")
        returnPins(activeSpace().id);
    else if (id == "sort-tabs-site" || id == "sort-tabs-title")
        sortTabs(id == "sort-tabs-site" ? summit::TabSort::Site : summit::TabSort::Title);
    else if (id == "mute-all-tabs") {
        const bool muted = fBrowser->allMuted();
        const size_t count = fBrowser->muteAll();
        say(muted ? "Unmuted " + Count(count, "tab", "tabs") : count ? "Muted " + Count(count, "tab", "tabs") : "There is no tab to mute");
    } else if (id == "pause-all-media") {
        const size_t count = fBrowser->pauseAll();
        say(count ? "Paused " + Count(count, "tab", "tabs") : "Nothing is playing");
    } else if (id == "sidebar-side")
        fBrowser->setSidebarOnRight(!fBrowser->sidebarOnRight());
    if (!fSelected)
        return;
    if (id == "pin-tab") {
        if (commandUseful(id))
            fBrowser->setPinned(*fSelected, !fSelected->fPinned);
    } else if (id == "favorite-tab") {
        if (commandUseful(id)) {
            const auto* place = fBrowser->placeOfPin(fSelected->fPinID);
            pinCommand({ .what = place && place->space == summit::kFavorites ? PinCommand::Do::Unfavorite : PinCommand::Do::Favorite,
                .pin = fSelected->fPinID, .tab = fSelected->fId });
        }
    } else if (id == "back-to-pin")
        backToPin(*fSelected);
    else if (id == "close-other-tabs")
        closeOtherTabs(*fSelected);
    else if (id == "unload-tab") {
        // One on screen stays loaded: the one used before it shows instead.
        const uint64_t gone = fSelected->fId;
        Tab* other = nullptr;
        const auto* tiling = tilingOf(*fSelected);
        for (const auto& tab : fTabs)
            if (tab.get() != fSelected && inSpace(*tab, activeSpace().id) && (!tiling || tilingOf(*tab) != tiling)
                && (!other || tab->fSelectionOrder > other->fSelectionOrder))
                other = tab.get();
        if (!other) {
            say("There is no other tab to show");
            return;
        }
        select(*other);
        fBrowser->unloadByUser({ gone });
    }
}

// ---------------------------------------------------------------- spaces and folders in the address field

bool Window::showPlace(std::string_view place)
{
    if (!place.starts_with("place:") || !spacesOn())
        return false;
    const bool space = place.starts_with("place:space:");
    const std::string id(place.substr(space ? 12 : 13));
    if (space) {
        selectSpace(id);
        return true;
    }
    const auto* folder = fBrowser->placeOfPin(id);
    if (!folder)
        return true;
    if (folder->space != summit::kFavorites && folder->space != activeSpace().id)
        selectSpace(std::string(folder->space));
    // Open, with those around it.
    for (const auto* each = fBrowser->placeOfPin(id); each; each = each->parent.empty() ? nullptr : fBrowser->placeOfPin(each->parent))
        fClosedPins.erase(each->id);
    if (fDelegate) {
        fDelegate->pinsChanged();
        fDelegate->showPinFolder(id);
    }
    fBrowser->saveSoon();
    return true;
}

// ---------------------------------------------------------------- a space's tabs and pins

std::vector<uint64_t> Window::clearableTabs(const std::string& space) const
{
    std::vector<uint64_t> ids;
    for (int64_t id : summit::TabsToClear(hygieneTabs(), space))
        ids.push_back(static_cast<uint64_t>(id));
    return ids;
}

bool Window::clearSpace(const std::string& space)
{
    const auto ids = clearableTabs(space);
    if (ids.empty() || fPrivate)
        return false;
    auto close = [browser = fBrowser, window = fId, ids] {
        for (const auto& open : browser->windows()) {
            if (open->id() != window)
                continue;
            std::vector<summit::CleanedTab> records;
            for (uint64_t id : ids)
                if (const Tab* tab = open->find(id); tab && !tab->fUrl.empty())
                    records.emplace_back(tab->closedURL(), tab->fTitle, tab->fSpace, tab->fContainer, tab->mayRecord());
            browser->fProfile.RecordCleanedTabs(std::move(records), summit::TabUseNow());
            browser->fPages->refresh(summit::kArchivePage);
            open->closeTogether(ids, {}, true);
            browser->saveSoon();
            return;
        }
    };
    if (!fBrowser->askPages(*this, ids, close))
        close();
    return true;
}

bool Window::leftPins(const std::string& space) const
{
    return std::any_of(fTabs.begin(), fTabs.end(), [&](const auto& tab) { return pinOfSpace(*tab, space) && tab->leftPin(); });
}

bool Window::pinOfSpace(const Tab& tab, const std::string& space) const
{
    const auto* place = tab.fPinned && pinsOn() ? fBrowser->placeOfPin(tab.fPinID) : nullptr;
    return place && (place->space == space || place->space == summit::kFavorites);
}

void Window::returnPins(const std::string& space)
{
    for (const auto& tab : fTabs) {
        if (!pinOfSpace(*tab, space) || !tab->leftPin())
            continue;
        if (tab->fView && !tab->unloaded())
            fBrowser->navigate(*tab, tab->fPinTarget);
        else
            unloadPinned(*tab, true);
    }
}

bool Tab::leftPin() const
{
    return fPinned && !fOtr && !fPinTarget.empty() && !fUrl.empty() && summit::LeftPin(fPinTarget, fUrl);
}

// ---------------------------------------------------------------- tiles

bool Window::equalizeTiles(Tab& tab, size_t index, const summit::TileRect& area)
{
    auto* tiling = tilingOf(tab.fId);
    if (!tiling)
        return false;
    const auto splitters = summit::TileSplitters(*tiling, area, summit::kTileGap);
    if (index >= splitters.size() || !summit::EqualizeTiles(*tiling, splitters[index]))
        return false;
    if (fDelegate)
        fDelegate->tilingChanged();
    fBrowser->saveSoon();
    return true;
}

// ---------------------------------------------------------------- all tabs' sound

// Those that Mute All Tabs muted and nobody unmuted since.
bool Browser::allMuted() const
{
    return std::any_of(fMutedAll.begin(), fMutedAll.end(), [this](uint64_t id) {
        const Tab* tab = findTab(id);
        return tab && tab->muted();
    });
}

size_t Browser::muteAll()
{
    size_t count = 0;
    if (allMuted()) {
        for (uint64_t id : std::exchange(fMutedAll, {}))
            if (Tab* tab = findTab(id); tab && tab->muted()) {
                setMuted(*tab, false);
                ++count;
            }
        return count;
    }
    fMutedAll.clear();
    for (const auto& window : windows())
        for (const auto& tab : window->tabs())
            if (tab->view() && !tab->mirror() && !tab->muted()) {
                fMutedAll.push_back(tab->id());
                ++count;
            }
    for (uint64_t id : std::vector(fMutedAll))
        if (Tab* tab = findTab(id))
            setMuted(*tab, true);
    return count;
}

size_t Browser::pauseAll()
{
    size_t count = 0;
    for (const auto& window : windows())
        for (const auto& tab : window->tabs()) {
            const auto plays = look().playing(*tab);
            // (A page on the screen may play something without sound.)
            const bool sounds = tab->playingAudio() || (plays.any && !plays.paused);
            if (!tab->view() || tab->mirror() || tab->crashed() || (!sounds && !window->onScreen(*tab)))
                continue;
            count += sounds;
            webkit_web_view_evaluate_javascript(tab->view(), kPauseScript, -1, HeldWorld("summit-look"), nullptr, nullptr, nullptr, nullptr);
        }
    return count;
}

} // namespace summit::desktop
