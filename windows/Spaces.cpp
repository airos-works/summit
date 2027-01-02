#include "Browser.h"
#include "Containers.h"
#include "LiveFolders.h"
#include "MainThread.h"
#include "Preferences.h"
#include "core/Pins.h"
#include "core/SpaceLock.h"
#include <algorithm>
#include <tuple>
#include <utility>

// Spaces (#629, #1033): the profile keeps the list (core/Spaces.h), a window
// shows one at a time and its strip the tabs of that one. The tabs of the
// others stay in Window::tabs and in the strip's order, as any tab that is not
// selected: what goes by the strip asks inStrip(). docs/spaces.md.
namespace summit::win {

// ---- The window ----

bool Window::spacesOn() const { return !privateMode && !compact; }

const SpaceEntry& Window::activeSpace() const { return ResolveSpace(app.spaces(), space); }

// The container of its new tabs; 0 for none, or one that is gone.
uint32_t Window::spaceContainer() const
{
    return spacesOn() && app.containers ? app.containers->known(activeSpace().container) : 0;
}

// Of a pinned tab it says nothing: ask inSpace().
const SpaceEntry& Window::spaceOf(const Tab& item) const { return ResolveSpace(app.spaces(), item.space); }

bool Window::inSpace(const Tab& item, const std::string& id) const
{
    const auto* entry = strip.Find(item.id);
    const bool pinned = entry && entry->pinned;
    // A pin of the profile says where it is; others show in every space.
    if (pinned && !item.pin.empty())
        if (const auto* place = app.pinSpace(item.pin)) return *place == kFavorites || *place == id;
    return TabInSpace(app.spaces(), id, item.space, pinned, item.container);
}

bool Window::inStrip(const Tab& item) const
{
    return &item == tab() || !spacesOn() || (!item.lockedAway() && (app.spaces().size() < 2 || inSpace(item, activeSpace().id)));
}

std::vector<Tab*> Window::stripTabs() const
{
    std::vector<Tab*> shown;
    for (const auto& item : tabs) if (inStrip(*item)) shown.push_back(item.get());
    return shown;
}

// The tabs of a group or a folder that the strip shows: a folder can hold
// pins of several spaces.
std::vector<int64_t> Window::shownMembers(int64_t id) const
{
    if (id == -morePins) return pinsBehind;
    if (pinFolderAt(-id)) {
        std::vector<int64_t> pages;
        for (const auto& row : pinsInFolder(pinAt(-id))) pages.push_back(row.key);
        return pages;
    }
    auto ids = strip.FindGroup(id) ? strip.Members(id) : strip.Pins(id);
    std::erase_if(ids, [this](int64_t member) { const auto* item = findTab(member); return !item || !inStrip(*item); });
    return ids;
}

std::wstring Window::spaceWords(const Tab& item) const
{
    return inStrip(item) ? std::wstring() : wide(DisplayText(spaceOf(item).space.name, 60));
}

// The space of the selected tab is the one on show.
void Window::followSpace()
{
    const auto* shown = tab();
    if (!shown || !spacesOn() || app.spaces().size() < 2 || inSpace(*shown, activeSpace().id)) return;
    auto next = spaceOf(*shown).id;
    if (const auto* entry = strip.Find(shown->id); entry && entry->pinned)
        for (const auto& each : app.spaces())
            if (inSpace(*shown, each.id)) {
                next = each.id;
                break;
            }
    if (next == activeSpace().id) return;
    space = next;
    stripScroll = 0;
    revealSelected = true;
    closePanel();
    // A live folder can belong to a space.
    if (!app.profile.liveFolders.empty()) onMain([] { if (auto* app = Application::shared; app && app->live) app->live->tell(); });
    tidyPins();
    if (!privateMode) app.schedule();
}

// A group is in one space, its first tab's, and so are the tabs of a split
// view: those that are not leave it. True when one did.
bool Window::alignSpaces()
{
    if (!spacesOn() || app.spaces().size() < 2) return false;
    for (const auto& group : strip.groups) {
        if (group.parent) continue;
        const Tab* first = nullptr;
        for (auto id : strip.Members(group.id)) {
            auto* member = findTab(id);
            if (!member) continue;
            if (!first) first = member;
            else if (spaceOf(*member).id != spaceOf(*first).id) member->space = first->space;
        }
    }
    std::vector<int64_t> leaving;
    for (const auto& tiling : tilings) {
        const Tab* first = nullptr;
        for (auto id : tiling.Tabs()) {
            const auto* pane = findTab(id);
            const auto* entry = strip.Find(id);
            if (!pane || !entry || entry->pinned) continue;
            if (!first) first = pane;
            else if (spaceOf(*pane).id != spaceOf(*first).id) leaving.push_back(id);
        }
    }
    for (auto id : leaving) dropTile(id);
    return !leaving.empty();
}

// Before a tab is put beside another in a split view: into that one's space,
// and so out of a group of its own.
void Window::joinSpace(Tab& item, const Tab& anchor)
{
    if (!spacesOn() || strip.Find(item.id)->pinned) return;
    const auto target = strip.Find(anchor.id)->pinned ? activeSpace().id : spaceOf(anchor).id;
    if (spaceOf(item).id == target) return;
    while (strip.Find(item.id)->group && strip.Ungroup({ item.id })) { }
    item.space = target;
}

void Window::selectSpace(const std::string& id)
{
    if (!spacesOn() || closing) return;
    const auto next = ResolveSpace(app.spaces(), id).id;
    if (next == activeSpace().id) return;
    if (!spacelock::MayShow(app.profile, next)) return unlockSpace(next, [next](Window& window) { window.selectSpace(next); });
    space = next;
    stripScroll = 0;
    closePanel();
    if (!app.profile.liveFolders.empty()) onMain([] { if (auto* app = Application::shared; app && app->live) app->live->tell(); });
    tidyPins();
    // Its tab used last, before the pinned ones that it shares.
    const Tab* best = nullptr;
    const auto rank = [this](const Tab& item) { return std::tuple(!strip.Find(item.id)->pinned, item.turn, item.lastUsed); };
    for (const auto& item : tabs)
        if (inSpace(*item, next) && !item->lockedAway() && (!best || rank(*item) > rank(*best))) best = item.get();
    if (best) selectTab(best->id);
    else open({}, true, nullptr, nullptr, spaceContainer()); // An empty one starts with a new tab.
    announce(L"Space " + wide(DisplayText(activeSpace().space.name, 60)));
}

void Window::switchSpace(int by)
{
    if (!spacesOn()) return;
    // Past those that are locked.
    std::vector<SpaceEntry> open;
    for (const auto& entry : app.spaces()) if (spacelock::MayShow(app.profile, entry.id)) open.push_back(entry);
    if (open.size() > 1) selectSpace(NeighbourSpace(open, activeSpace().id, by));
}

// ---- The profile's list ----

// Never empty: a profile without spaces has one that is not saved.
const std::vector<SpaceEntry>& Application::spaces() const
{
    if (spaceList.empty()) spaceList = OrderedSpaces(profile.spaces, profile.spaceContainers);
    return spaceList;
}

// A rule for links names a space, so that it means the same on every device.
const SpaceEntry* Application::spaceNamed(std::string_view name) const
{
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
    const auto found = std::ranges::find_if(spaces(), [&](const auto& entry) { return std::ranges::equal(entry.space.name, name, {}, lower, lower); });
    return name.empty() || found == spaces().end() ? nullptr : &*found;
}

// The space a pin of the profile is shown in, or kFavorites; null when the
// profile has no such pin.
const std::string* Application::pinSpace(const std::string& id) const
{
    if (!pinSpaces) {
        pinSpaces.emplace();
        for (const auto& pin : placedPins()) pinSpaces->emplace(pin.id, pin.space);
    }
    const auto found = pinSpaces->find(id);
    return found == pinSpaces->end() ? nullptr : &found->second;
}

// After the list, or the pins, changed: here, by Sync or by an import.
void Application::refreshSpaces()
{
    const auto before = spaces();
    const auto pinsBefore = std::exchange(pinSpaces, std::nullopt);
    spaceList.clear();
    placed.reset();
    const auto& now = spaces();
    const bool same = std::ranges::equal(before, now, [](const auto& a, const auto& b) { return a.id == b.id && a.space == b.space && a.container == b.container; });
    if (same) {
        if (!pinsBefore) return pinsChanged(); // no window has asked about a pin
        pinSpace({});
        if (*pinsBefore == *pinSpaces) return pinsChanged();
    }
    for (const auto& window : windows) {
        if (!window->spacesOn() || window->closing) continue;
        // What belongs to a locked space that is gone stays hidden.
        for (const auto& tab : window->tabs) if (!spacelock::HasLock(profile, tab->space)) tab->space = SpaceAfterChange(now, tab->space);
        window->space = SpaceAfterChange(now, window->space);
        if (!spacelock::MayShow(profile, window->activeSpace().id)) onMain([] { if (Application::shared) Application::shared->spacesLocked(); });
        window->follow();
    }
    if (!same) refreshPreferences();
    pinsChanged();
}
}
