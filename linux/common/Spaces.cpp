// Summit for Linux: spaces (#629, #685), as air/OS's
// (src/ui/BrowserWindowSpaces.cpp): the profile keeps the list
// (core/Spaces.h), a window shows one space at a time and its strip the
// tabs of that space. Tabs of the other spaces stay open in the background
// as any tab that is not selected does. The interfaces show the strip
// (Window::inStrip) and the marks when WindowDelegate::spacesChanged says.
// docs/spaces.md.
#include "Browser.h"
#include "core/SpaceLock.h"

#include <algorithm>

namespace summit::desktop {

// ---------------------------------------------------------------- the window

bool Window::spacesOn() const
{
    return !fPrivate && fWebApp.empty() && fType == "normal";
}

const summit::SpaceEntry& Window::activeSpace() const
{
    return summit::ResolveSpace(fBrowser->spaces(), fSpace);
}

const summit::SpaceEntry& Window::spaceOf(const Tab& tab) const
{
    return summit::ResolveSpace(fBrowser->spaces(), tab.fSpace);
}

bool Window::inSpace(const Tab& tab, const std::string& space) const
{
    // The profile's pins say their space themselves (#1030).
    if (tab.fPinned && !tab.fPinID.empty() && pinsOn())
        return tab.fSpace == summit::kFavorites || summit::ResolveSpace(fBrowser->spaces(), tab.fSpace).id == space;
    return summit::TabInSpace(fBrowser->spaces(), space, tab.fSpace, tab.fPinned, tab.fContainer);
}

bool Window::inStrip(const Tab& tab) const
{
    return &tab == fSelected || !spacesOn() || fBrowser->spaces().size() < 2 || inSpace(tab, activeSpace().id);
}

std::vector<Tab*> Window::stripTabs() const
{
    std::vector<Tab*> strip;
    for (const auto& tab : fTabs)
        if (inStrip(*tab))
            strip.push_back(tab.get());
    return strip;
}

size_t Window::indexForStrip(size_t stripIndex, const Tab* moving) const
{
    // fTabs without the moving tab, as move() counts.
    size_t shown = 0, index = 0;
    for (const auto& tab : fTabs) {
        if (tab.get() == moving)
            continue;
        if (inStrip(*tab)) {
            if (shown == stripIndex)
                return index;
            ++shown;
        }
        ++index;
    }
    return index;
}

void Window::selectBeside(int direction)
{
    const auto strip = listedTabs(true);
    const auto at = std::find_if(strip.begin(), strip.end(), [&](const auto& listed) { return listed.tab == fSelected; });
    if (strip.size() < 2 || at == strip.end())
        return;
    const size_t index = at - strip.begin();
    if (Tab* tab = listedTab(strip[(index + (direction < 0 ? strip.size() - 1 : 1)) % strip.size()].id))
        select(*tab);
}

void Window::selectNumber(int number)
{
    // 9 is the last tab, as other browsers do.
    const auto strip = listedTabs(true);
    const size_t at = number >= 9 ? strip.size() : static_cast<size_t>(std::max(number, 0));
    if (Tab* tab = at >= 1 && at <= strip.size() ? listedTab(strip[at - 1].id) : nullptr)
        select(*tab);
}

Tab* Window::tabAfterClose(size_t index) const
{
    // The next tab in the strip, else the one before; then any (its space
    // is shown).
    if (fTabs.empty())
        return nullptr;
    index = std::min(index, fTabs.size());
    for (size_t i = index; i < fTabs.size(); ++i)
        if (inStrip(*fTabs[i]))
            return fTabs[i].get();
    for (size_t i = index; i-- > 0;)
        if (inStrip(*fTabs[i]))
            return fTabs[i].get();
    for (const auto& tab : fTabs)
        if (fBrowser->mayShow(*tab))
            return tab.get();
    return fTabs[std::min(index, fTabs.size() - 1)].get();
}

uint32_t Window::spaceContainer() const
{
    if (!spacesOn())
        return 0;
    // A container that is gone: none.
    const uint32_t container = activeSpace().container;
    return container && fBrowser->findContainer(container) ? container : 0;
}

void Window::followTabToSpace(const Tab& tab)
{
    if (!spacesOn() || fBrowser->spaces().size() < 2 || inSpace(tab, activeSpace().id))
        return;
    std::string target = spaceOf(tab).id;
    // A pinned tab: the first space with its container.
    if (tab.fPinned && (tab.fPinID.empty() || !pinsOn()))
        for (const auto& entry : fBrowser->spaces())
            if (inSpace(tab, entry.id)) {
                target = entry.id;
                break;
            }
    if (target == activeSpace().id)
        return;
    fSpace = target;
    fStripChanged = true;
}

void Window::stripChanged()
{
    fStripChanged = false;
    if (fDelegate)
        fDelegate->spacesChanged();
}

void Window::selectSpace(const std::string& id)
{
    if (!spacesOn() || fClosing)
        return;
    const auto& entry = summit::ResolveSpace(fBrowser->spaces(), id);
    if (entry.id == activeSpace().id)
        return;
    if (!fBrowser->mayShowSpace(entry.id)) {
        fBrowser->withSpaceOpen(*this, entry.id, [space = entry.id](Window& window) { window.selectSpace(space); });
        return;
    }
    fSpace = entry.id;
    fStripChanged = true;
    // Its tab selected last, before the pinned tabs it shares.
    Tab* best = nullptr;
    // (The space's own pins are not shared.)
    auto shared = [this](const Tab& tab) { return tab.fPinned && (tab.fPinID.empty() || !pinsOn() || tab.fSpace == summit::kFavorites); };
    for (const auto& tab : fTabs) {
        if (!inSpace(*tab, fSpace))
            continue;
        if (!best || (shared(*best) && !shared(*tab))
            || (shared(*best) == shared(*tab) && tab->fSelectionOrder > best->fSelectionOrder))
            best = tab.get();
    }
    if (best)
        select(*best);
    else {
        // An empty space starts with a new tab in its container.
        stripChanged();
        newTab({}, true, nullptr, 0, spaceContainer());
    }
    if (fStripChanged)
        stripChanged();
    fitPinTabs();
    fBrowser->tabsChanged();
    fBrowser->saveSoon();
}

void Window::switchSpace(int direction)
{
    if (!spacesOn())
        return;
    // Locked ones are passed over.
    auto spaces = fBrowser->spaces();
    std::erase_if(spaces, [this](const auto& entry) { return !fBrowser->mayShowSpace(entry.id); });
    if (spaces.size() > 1)
        selectSpace(summit::NeighbourSpace(spaces, activeSpace().id, direction));
}

bool Window::swipeSpaces(double dx, double dy, bool fingers)
{
    if (!spacesOn() || fBrowser->spaces().size() < 2)
        return false;
    if (const int direction = fSwipe.Moved(dx, dy, fingers, g_get_monotonic_time() / 1000))
        switchSpace(direction);
    return fSwipe.Sideways();
}

void Window::moveTabToSpace(Tab& tab, const std::string& space)
{
    if (spacesOn() && &tab.window() == this && !tab.fPinID.empty() && pinsOn()) {
        pinCommand({ .what = PinCommand::Do::Space, .pin = tab.fPinID, .space = summit::ResolveSpace(fBrowser->spaces(), space).id });
        return;
    }
    if (!spacesOn() || &tab.window() != this || tab.fPinned)
        return;
    const std::string target = summit::ResolveSpace(fBrowser->spaces(), space).id;
    if (spaceOf(tab).id == target)
        return;
    StripChange change(*this, "Move Tab to Space");
    // A tile shows with its tiling, and a group's tabs are in one space: it
    // leaves both.
    if (tilingOf(tab))
        untile(tab);
    if (tab.fGroup)
        ungroupTabs({ &tab }, true);
    tab.fSpace = target;
    fStripChanged = true;
    if (&tab == fSelected) {
        // The window stays in its space: the next tab there.
        Tab* next = nullptr;
        const size_t index = indexOf(tab).value_or(0);
        for (size_t i = index + 1; i < fTabs.size() && !next; ++i)
            if (inSpace(*fTabs[i], activeSpace().id))
                next = fTabs[i].get();
        for (size_t i = index; i-- > 0 && !next;)
            if (inSpace(*fTabs[i], activeSpace().id))
                next = fTabs[i].get();
        if (next)
            select(*next);
        else if (fBrowser->mayShowSpace(target))
            selectSpace(target);
        else
            newTab({}, true, nullptr, 0, spaceContainer());
    }
    if (fStripChanged)
        stripChanged();
    fBrowser->tabsChanged();
    fBrowser->saveSoon();
}

void Window::beginTabDrag(const Tab* tab)
{
    fMovedKey = 0;
    fDragged.clear();
    if (tab)
        for (const Tab* each : clickedTabs(*tab))
            fDragged.push_back(each->fId);
}

// Those of a drag that are not in the space.
std::vector<Tab*> Window::tabsForSpace(const Tab* dragged, const std::string& space) const
{
    std::vector<Tab*> tabs;
    if (!dragged || &dragged->window() != this)
        return tabs;
    const bool several = std::find(fDragged.begin(), fDragged.end(), dragged->fId) != fDragged.end();
    for (const auto& tab : fTabs)
        if ((tab.get() == dragged || (several && std::find(fDragged.begin(), fDragged.end(), tab->fId) != fDragged.end()))
            && !tab->fPinned && spaceOf(*tab).id != space)
            tabs.push_back(tab.get());
    return tabs;
}

bool Window::dropsOnSpace(const std::string& pin, const Tab* tab, const std::string& space) const
{
    if (!spacesOn())
        return false;
    const auto* place = pin.empty() ? nullptr : fBrowser->placeOfPin(pin);
    if (place)
        return place->space != space && canPlacePin(pin, space, {});
    return !tabsForSpace(tab, space).empty();
}

void Window::dropOnSpace(const std::string& pin, const Tab* tab, const std::string& space, const Tab* before)
{
    if (!dropsOnSpace(pin, tab, space))
        return;
    const std::string name = summit::ResolveSpace(fBrowser->spaces(), space).space.name;
    if (!pin.empty()) {
        const auto& moved = fBrowser->profile().pins.at(pin);
        const std::string what = (moved.folder ? "the folder “" : "“") + summit::PinLabel(moved) + "”";
        if (pinCommand({ .what = PinCommand::Do::Space, .pin = pin, .space = space }))
            offerUndoChange("Moved " + what + " to " + name);
        return;
    }
    // KDE's strip moved it on its way out: back first, so that one Undo is enough.
    if (fMovedKey == tab->fStripKey && fMoveSerial == fChangeSerial) {
        const auto shown = activeSpace().id;
        undoTabs();
        if (activeSpace().id != shown)
            selectSpace(shown);
    }
    fMovedKey = 0;
    const auto tabs = tabsForSpace(tab, space);
    {
        StripChange change(*this, tabs.size() == 1 ? "Move Tab to Space" : "Move Tabs to Space");
        for (Tab* each : tabs) {
            moveTabToSpace(*each, space);
            if (const auto place = before ? indexOf(*before) : std::nullopt)
                move(*each, *place - (*indexOf(*each) < *place));
        }
    }
    offerUndoChange("Moved " + (tabs.size() == 1 ? std::string("1 tab") : std::to_string(tabs.size()) + " tabs") + " to " + name);
}

bool Window::newSpace(const std::string& name, const std::string& icon, Tab* moving)
{
    if (!spacesOn())
        return false;
    // A colour no space has yet, and the container of the tab the window
    // shows (as Zen's).
    std::string color;
    const auto& spaces = fBrowser->spaces();
    for (const char* candidate : { "blue", "green", "purple", "orange", "red", "cyan", "pink", "yellow", "grey" })
        if (std::none_of(spaces.begin(), spaces.end(), [&](const auto& entry) { return entry.space.color == candidate; })) {
            color = candidate;
            break;
        }
    const uint32_t container = fSelected && !fBrowser->isTemporaryContainer(fSelected->fContainer) ? fSelected->fContainer : 0;
    auto& profile = fBrowser->profile();
    const std::string created = summit::AddSpace(profile.spaces, name, color, icon);
    if (created.empty())
        return false;
    if (container)
        profile.spaceContainers[created] = container;
    fBrowser->refreshSpaces();
    if (moving)
        moveTabToSpace(*moving, created);
    else
        selectSpace(created);
    return true;
}

void Window::restoreSpaces(const summit::WindowSession& saved)
{
    if (!spacesOn())
        return;
    const auto& spaces = fBrowser->spaces();
    for (size_t i = 0; i < fTabs.size(); ++i)
        fTabs[i]->fSpace = summit::ResolveSpace(spaces, i < saved.tabSpaces.size() ? saved.tabSpaces[i] : std::string()).id;
    fSpace = summit::ResolveSpace(spaces, saved.space).id;
    // Every start is locked: it shows another space then.
    if (!fBrowser->mayShowSpace(fSpace))
        for (const auto& entry : spaces)
            if (fBrowser->mayShowSpace(entry.id)) {
                fSpace = entry.id;
                break;
            }
    fClosedPins.insert(saved.closedPins.begin(), saved.closedPins.end());
    stripChanged();
}

void Window::sessionSpaces(summit::WindowSession& session) const
{
    for (const auto& tab : fTabs)
        session.tabSpaces.push_back(tab->fSpace);
    session.space = fSpace;
    // Nothing to keep until there are spaces.
    if (fSpace.empty() && std::all_of(fTabs.begin(), fTabs.end(), [](const auto& tab) { return tab->fSpace.empty(); }))
        session.tabSpaces.clear();
}

// ---------------------------------------------------------------- the profile's list

const std::vector<summit::SpaceEntry>& Browser::spaces() const
{
    // Never empty: a profile without spaces has the default one.
    if (fSpaces.empty())
        fSpaces = summit::OrderedSpaces(fProfile.spaces, fProfile.spaceContainers);
    return fSpaces;
}

void Browser::refreshSpaces()
{
    auto list = summit::OrderedSpaces(fProfile.spaces, fProfile.spaceContainers);
    const auto& before = spaces();
    if (std::equal(list.begin(), list.end(), before.begin(), before.end(), [](const auto& a, const auto& b) {
            return a.id == b.id && a.space == b.space && a.container == b.container;
        }))
        return;
    fSpaces = std::move(list);
    // The tabs of the unsaved default space are in Home once it is a real
    // one; those of a deleted space (here or on another device) are the
    // first space's.
    for (const auto& window : fWindows) {
        for (const auto& tab : window->fTabs)
            if (tab->fSpace != summit::kFavorites)
                tab->fSpace = summit::SpaceAfterChange(fSpaces, tab->fSpace);
        window->fSpace = summit::SpaceAfterChange(fSpaces, window->fSpace);
        window->stripChanged();
        window->scheduleCleanUp(); // the space's own time (#1361)
    }
    pinsChanged(); // they are in the spaces
    tabsChanged();
    saveSoon();
}

bool Browser::editSpace(const std::string& id, const std::function<bool(const std::string& id)>& edit)
{
    // The default space becomes a real one when it is changed.
    const std::string key = id.empty() ? std::string(summit::kDefaultSpaceID) : id;
    const auto before = fProfile.spaces;
    if (fProfile.spaces.empty() && key == summit::kDefaultSpaceID)
        fProfile.spaces[key] = summit::Space { summit::kDefaultSpaceName, "", "", 0 };
    if (!fProfile.spaces.contains(key) || !edit(key)) {
        fProfile.spaces = before;
        return false;
    }
    refreshSpaces();
    return true;
}

bool Browser::renameSpace(const std::string& id, const std::string& name, const std::string& icon)
{
    return editSpace(id, [&](const std::string& key) {
        const bool renamed = summit::RenameSpace(fProfile.spaces, key, name);
        return summit::SetSpaceIcon(fProfile.spaces, key, icon) || renamed;
    });
}

bool Browser::setSpaceHours(const std::string& id, int hours)
{
    return editSpace(id, [&](const std::string& key) { return summit::SetSpaceHours(fProfile.spaces, key, hours); });
}

bool Browser::setSpaceColor(const std::string& id, const std::string& color)
{
    return editSpace(id, [&](const std::string& key) { return summit::SetSpaceColor(fProfile.spaces, key, color); });
}

bool Browser::setSpaceTheme(const std::string& id, const summit::SpaceTheme& theme)
{
    return editSpace(id, [&](const std::string& key) { return summit::SetSpaceTheme(fProfile.spaces, key, theme); });
}

bool Browser::setSpaceContainer(const std::string& id, uint32_t container)
{
    return editSpace(id, [&](const std::string& key) {
        const auto current = fProfile.spaceContainers.find(key);
        if ((current == fProfile.spaceContainers.end() ? 0 : current->second) == container)
            return false;
        if (container)
            fProfile.spaceContainers[key] = container;
        else
            fProfile.spaceContainers.erase(key);
        return true;
    });
}

bool Browser::moveSpace(const std::string& id, int direction)
{
    return editSpace(id, [&](const std::string& key) { return summit::MoveSpace(fProfile.spaces, key, direction); });
}

bool Browser::removeSpace(const std::string& id)
{
    return editSpace(id, [&](const std::string& key) {
        return summit::RemoveSpace(fProfile.spaces, fProfile.spaceContainers, key);
    });
}

void Browser::deleteSpace(Window& window, const std::string& id)
{
    const auto entry = summit::ResolveSpace(spaces(), id);
    if (entry.id != id)
        return;
    if (!mayShowSpace(id))
        return withSpaceOpen(window, id, [this, id](Window& window) { deleteSpace(window, id); });
    const bool lock = hasLock(id);
    std::vector<uint64_t> tabs;
    for (const auto& each : fWindows)
        for (const auto& tab : each->fTabs)
            if (tab->fSpace == id)
                tabs.push_back(tab->fId);
    if (!removeSpace(id))
        return;
    // (Else its tabs would stay hidden.)
    if (lock && spacelock::RemoveLock(fProfile, id))
        locksChanged();
    if (!window.delegate())
        return;
    window.delegate()->offerUndo("Deleted the space “" + entry.space.name + "”", [this, entry, tabs, lock] {
        // Its tabs are where the deletion put them, unless they were moved.
        const std::string first = spaces().front().id;
        if (!summit::RestoreSpace(fProfile.spaces, fProfile.spaceContainers, entry))
            return;
        if (containerGone(entry.container))
            fProfile.spaceContainers.erase(entry.id);
        if (lock && spacelock::AddLock(fProfile, entry.id)) {
            spacelock::Unlock(fProfile, entry.id, std::time(nullptr));
            scheduleSpaceLock();
        }
        refreshSpaces();
        for (const auto& each : fWindows) {
            for (const auto& tab : each->fTabs)
                if (tab->fSpace == first && std::find(tabs.begin(), tabs.end(), tab->fId) != tabs.end())
                    tab->fSpace = entry.id;
            if (each->fSelected)
                each->followTabToSpace(*each->fSelected);
            each->stripChanged();
        }
        tabsChanged();
        saveSoon();
    });
}

} // namespace summit::desktop
