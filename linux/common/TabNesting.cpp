// Groups of tabs in groups, and folders of pinned tabs (#736): the window's
// side of core's TabGroups.h. docs/tabs-and-links.md, docs/linux.md.
#include "Browser.h"

#include "core/TabOrganizer.h"

#include <algorithm>

namespace summit::desktop {

namespace groups = summit::groups;

namespace {
int64_t gNextPinFolder = 1;
}

std::vector<groups::Group> Window::coreGroups() const
{
    std::vector<groups::Group> core;
    core.reserve(fGroups.size());
    for (const auto& group : fGroups)
        core.push_back({ group.id, group.parent, group.title, group.collapsed });
    return core;
}

bool Window::inGroup(const Tab& tab, int64_t id) const
{
    // Not deeper than kMaxDepth (Repair); a damaged session ends too.
    int64_t at = tab.fGroup;
    for (int depth = 0; id && at && depth <= groups::kMaxDepth; ++depth) {
        if (at == id)
            return true;
        const auto* around = group(at);
        at = around ? around->parent : 0;
    }
    return false;
}

int Window::groupDepth(int64_t id) const
{
    return static_cast<int>(groups::Path(coreGroups(), id).size());
}

int64_t Window::commonGroup(int64_t a, int64_t b) const
{
    if (!a || !b)
        return 0;
    if (a == b)
        return a;
    const auto core = coreGroups();
    const auto first = groups::Path(core, a), second = groups::Path(core, b);
    int64_t common = 0;
    for (size_t i = 0; i < first.size() && i < second.size() && first[i] == second[i]; ++i)
        common = first[i];
    return common;
}

std::string Window::groupTitle(int64_t id) const
{
    const auto title = groups::FullTitle(coreGroups(), id);
    return title.empty() ? std::string("Unnamed group") : title;
}

std::vector<Tab*> Window::tabsInGroup(int64_t id) const
{
    std::vector<Tab*> inside;
    for (const auto& tab : fTabs)
        if (inGroup(*tab, id))
            inside.push_back(tab.get());
    return inside;
}

void Window::regroupMovedTab(Tab& tab)
{
    tab.fGroup = fMovedGroup;
    int64_t at = fMovedGroup;
    for (int depth = 0; at && depth <= groups::kMaxDepth; ++depth) {
        const auto before = std::find_if(fMovedGroups.begin(), fMovedGroups.end(), [at](const TabGroup& each) { return each.id == at; });
        if (before == fMovedGroups.end())
            return;
        if (!group(at))
            fGroups.push_back(*before);
        at = before->parent;
    }
}

void Window::groupMovedTab(Tab& tab, size_t index)
{
    const int64_t before = index ? fTabs[index - 1]->fGroup : 0, after = index + 1 < fTabs.size() ? fTabs[index + 1]->fGroup : 0;
    // Into the middle of a group, whatever group it came from.
    if (const int64_t around = commonGroup(before, after); around && !inGroup(tab, around)) {
        tab.fGroup = around;
        groupsChanged();
        return;
    }
    // Away from the others of its group: into the one around that, if any.
    bool left = false;
    while (const auto* own = group(tab.fGroup)) {
        const int64_t id = own->id;
        if (commonGroup(before, id) == id || commonGroup(after, id) == id
            || std::none_of(fTabs.begin(), fTabs.end(), [&](const auto& other) { return other.get() != &tab && inGroup(*other, id); }))
            break;
        tab.fGroup = own->parent;
        left = true;
    }
    if (left)
        groupsChanged();
}

int64_t Window::newGroupInside(Tab& tab)
{
    const int64_t parent = tab.fGroup;
    return parent && groupDepth(parent) < groups::kMaxDepth ? groupTabs({ &tab }, 0, {}, {}, parent) : 0;
}

bool Window::canPutGroup(int64_t id, int64_t into) const
{
    const auto* moving = group(id);
    return moving && moving->parent != into && groups::CanMove(coreGroups(), id, into);
}

void Window::putGroup(int64_t id, int64_t into)
{
    if (!canPutGroup(id, into))
        return;
    StripChange change(*this, into ? "Move Group" : "Move Group Out");
    // After the last tab of the group it goes into, or of the one it leaves.
    const auto path = groups::Path(coreGroups(), id);
    const int64_t beside = into ? into : path.front();
    std::vector<Tab*> moving, order;
    for (auto& tab : fTabs)
        (inGroup(*tab, id) ? moving : order).push_back(tab.get());
    // Where it is, when nothing else is in that one.
    size_t position = indexOf(*moving.front()).value_or(0);
    const Tab* last = nullptr;
    for (size_t i = 0; i < order.size(); ++i)
        if (inGroup(*order[i], beside)) {
            position = i + 1;
            last = order[i];
        }
    // Groups are in one space, with what is in them (#685).
    if (into && last && spacesOn()) {
        const std::string space = spaceOf(*last).id;
        for (Tab* tab : moving) {
            fStripChanged |= spaceOf(*tab).id != space;
            tab->fSpace = space;
        }
    }
    for (auto& group : fGroups)
        if (group.id == id)
            group.parent = into;
    order.insert(order.begin() + position, moving.begin(), moving.end());
    fGroupsBusy = true;
    applyOrder(order);
    fGroupsBusy = false;
    // The window goes with the selected tab.
    if (fSelected)
        followTabToSpace(*fSelected);
    if (fStripChanged)
        stripChanged();
    groupsChanged();
}

void Window::sendGroup(int64_t id, Window& target, int index)
{
    if (!group(id) || &target == this)
        return;
    StripChange quietHere(*this, {}), quietThere(target, {});
    // The groups as they are now: here they go with their last tab.
    std::vector<TabGroup> taken;
    for (const auto& each : fGroups)
        if (const auto path = groups::Path(coreGroups(), each.id); std::find(path.begin(), path.end(), id) != path.end())
            taken.push_back(each);
    struct Place {
        Tab* tab;
        Tab* next; // the one after it in the group
        int64_t inside;
    };
    std::vector<Place> tabs;
    for (Tab* tab : tabsInGroup(id)) {
        if (!tabs.empty())
            tabs.back().next = tab;
        tabs.push_back({ tab, nullptr, tab->fGroup });
    }
    // The one shown last: taken earlier, this window would show, and load,
    // the others one after the other.
    std::stable_partition(tabs.begin(), tabs.end(), [&](const Place& place) { return place.tab != fSelected; });
    Browser& browser = *fBrowser;
    // This window may close with its last tab: only target's from here.
    target.fGroupsBusy = true;
    bool any = false;
    for (const auto& [tab, next, inside] : tabs)
        if (browser.transferTab(*tab, target, (next ? target.indexOf(*next) : std::nullopt).value_or(target.fTabs.size()))) {
            tab->fGroup = inside;
            any = true;
        }
    if (any)
        for (auto& each : taken) {
            if (each.id == id)
                each.parent = 0;
            target.fGroups.push_back(each);
        }
    target.fGroupsBusy = false;
    if (any)
        target.moveGroup(id, index);
}

void Window::sortGroup(int64_t id, summit::TabSort by)
{
    std::vector<summit::HygieneTab> inside;
    std::vector<groups::Tab> all;
    for (const auto& tab : hygieneTabs())
        if (tab.group == id) {
            inside.push_back(tab);
            // Only these are sorted: as if they were all the tabs there are.
            inside.back().group = 0;
            inside.back().grouped = false;
        }
    for (const auto& tab : fTabs)
        all.push_back({ static_cast<int64_t>(tab->fId), tab->fGroup });
    if (inside.size() < 2)
        return;
    std::vector<Tab*> order;
    for (int64_t tab : groups::SortedInside(all, id, summit::SortedTabs(inside, by)))
        order.push_back(find(static_cast<uint64_t>(tab)));
    StripChange change(*this, "Sort Group");
    fGroupsBusy = true;
    applyOrder(order);
    fGroupsBusy = false;
    groupsChanged();
}

std::map<uint64_t, Window::SidebarRow> Window::sidebarRows() const
{
    std::map<uint64_t, SidebarRow> rows;
    const auto core = coreGroups();
    std::vector<groups::Tab> tabs;
    for (const auto& tab : fTabs)
        if (!tab->fPinned && inStrip(*tab)) {
            tabs.push_back({ static_cast<int64_t>(tab->fId), tab->fGroup });
            rows[tab->fId] = { {}, static_cast<int>(groups::Path(core, tab->fGroup).size()), core.empty() };
        }
    if (core.empty())
        return rows;
    for (const auto& row : groups::Rows(core, tabs, fSelected ? static_cast<int64_t>(fSelected->fId) : 0)) {
        if (!row.header) {
            rows[static_cast<uint64_t>(row.id)].shown = true;
            continue;
        }
        // With the first tab in it, whether that one shows or not.
        if (const auto inside = groups::TabsIn(core, tabs, row.id); !inside.empty())
            rows[static_cast<uint64_t>(inside.front())].headers.push_back(row.id);
    }
    return rows;
}

// ---------------------------------------------------------------- folders of pinned tabs

const Window::PinFolder* Window::pinFolder(int64_t id) const
{
    for (const auto& folder : fPinFolders)
        if (folder.id == id)
            return &folder;
    return nullptr;
}

std::vector<Tab*> Window::tabsInFolder(int64_t id) const
{
    std::vector<Tab*> inside;
    for (const auto& tab : fTabs)
        if (id && tab->fPinned && tab->fPinFolder == id)
            inside.push_back(tab.get());
    return inside;
}

// Whether anything changed.
bool Window::normalizePinFolders()
{
    bool changed = false;
    for (auto& tab : fTabs)
        if (tab->fPinFolder && (!tab->fPinned || !pinFolder(tab->fPinFolder))) {
            tab->fPinFolder = 0;
            changed = true;
        }
    changed |= std::erase_if(fPinFolders, [this](const PinFolder& folder) { return tabsInFolder(folder.id).empty(); }) > 0;
    return changed;
}

void Window::pinFoldersChanged()
{
    normalizePinFolders();
    if (fDelegate)
        fDelegate->tabGroupsChanged();
    fBrowser->tabsChanged();
    fBrowser->saveSoon();
}

int64_t Window::putInFolder(Tab& tab, int64_t id)
{
    if (!tab.fPinned || pinsOn() || &tab.window() != this || (id && !pinFolder(id)))
        return 0;
    if (id && tab.fPinFolder == id)
        return id;
    StripChange change(*this, "Move to Folder");
    if (!id)
        fPinFolders.push_back({ id = gNextPinFolder++, {} });
    tab.fPinFolder = id;
    pinFoldersChanged();
    return id;
}

void Window::takeFromFolder(Tab& tab)
{
    if (!tab.fPinFolder || &tab.window() != this)
        return;
    StripChange change(*this, "Remove from Folder");
    tab.fPinFolder = 0;
    pinFoldersChanged();
}

void Window::namePinFolder(int64_t id, const std::string& typed)
{
    const std::string title = summit::CleanTabName(typed);
    for (auto& folder : fPinFolders)
        if (folder.id == id && folder.title != title) {
            StripChange change(*this, "Name Folder");
            folder.title = title;
            pinFoldersChanged();
            return;
        }
}

void Window::removePinFolder(int64_t id)
{
    if (!pinFolder(id))
        return;
    StripChange change(*this, "Remove Folder");
    for (auto& tab : fTabs)
        if (tab->fPinFolder == id)
            tab->fPinFolder = 0;
    pinFoldersChanged();
}

void Window::sessionPinFolders(summit::WindowSession& session) const
{
    session.pinFolders.clear();
    session.pinFolderOf.clear();
    if (fPinFolders.empty())
        return;
    std::map<int64_t, uint32_t> index;
    for (const auto& folder : fPinFolders) {
        session.pinFolders.push_back({ folder.title, {}, {} });
        index[folder.id] = static_cast<uint32_t>(session.pinFolders.size());
    }
    // In the pins' order, as they are saved.
    for (const auto& tab : fTabs)
        if (tab->fPinned)
            session.pinFolderOf.push_back(index.contains(tab->fPinFolder) ? index[tab->fPinFolder] : 0);
}

void Window::restorePinFolders(const summit::WindowSession& session)
{
    // (Those of the profile's pins are pins themselves, #1030.)
    if (session.pinFolders.empty() || pinsOn())
        return;
    std::vector<int64_t> ids;
    for (const auto& saved : session.pinFolders) {
        ids.push_back(gNextPinFolder++);
        fPinFolders.push_back({ ids.back(), saved.title });
    }
    size_t pin = 0;
    for (auto& tab : fTabs)
        if (tab->fPinned) {
            if (pin < session.pinFolderOf.size() && session.pinFolderOf[pin] && session.pinFolderOf[pin] <= ids.size())
                tab->fPinFolder = ids[session.pinFolderOf[pin] - 1];
            ++pin;
        }
    pinFoldersChanged();
}

// ---------------------------------------------------------------- closed tabs (#818)

summit::ClosedPlace Window::closedPlace(const Tab& tab) const
{
    summit::ClosedPlace place;
    place.pinned = tab.fPinned;
    place.container = tab.fContainer;
    place.space = tab.fSpace;
    if (tab.fPinned) {
        place.pinTarget = tab.fPinTarget;
        place.pinTitle = tab.fPinTitle;
        if (const auto* folder = pinFolder(tab.fPinFolder))
            place.pinFolder = summit::ClosedPlace::Folder { folder->title, {}, {} };
    } else if (tab.fGroup)
        for (int64_t id : summit::groups::Path(coreGroups(), tab.fGroup))
            if (const auto* each = group(id))
                place.groups.push_back({ each->title, each->color });
    return place;
}

void Window::restorePlace(Tab& tab, const summit::ClosedPlace& place, size_t index)
{
    StripChange quiet(*this, {});
    // In its space again (#685); in the one on show when that is not known or
    // gone.
    if (spacesOn() && summit::HasSpace(fBrowser->spaces(), place.space) && tab.fSpace != place.space) {
        tab.fSpace = place.space;
        if (&tab == fSelected && !place.pinned)
            followTabToSpace(tab);
        stripChanged();
    }
    if (place.pinned && pinsOn()) {
        // Its pin's tab again (#1030); an ordinary one when the pin is gone.
        if (const auto pin = pinOfClosed(place); !pin.empty()) {
            fBrowser->markPinned(tab, true, place.pinTarget);
            tab.fPinID = pin;
            refreshPins();
        }
        return;
    }
    if (place.pinned) {
        fBrowser->markPinned(tab, true, place.pinTarget);
        tab.fPinTitle = place.pinTitle;
        move(tab, index);
        if (place.pinFolder) {
            const auto same = std::find_if(fPinFolders.begin(), fPinFolders.end(), [&](const PinFolder& folder) { return folder.title == place.pinFolder->title; });
            if (same != fPinFolders.end())
                putInFolder(tab, same->id);
            else
                namePinFolder(putInFolder(tab, 0), place.pinFolder->title);
        }
        return;
    }
    if (place.groups.empty()) {
        move(tab, index);
        return;
    }
    // Not into a group that is around its place only now.
    fGroupsBusy = true;
    move(tab, index);
    fGroupsBusy = false;
    int64_t inside = 0;
    // A group of the tab's space: joining one of another would take it there.
    auto here = [&](const TabGroup& each) {
        return !spacesOn() || std::any_of(fTabs.begin(), fTabs.end(), [&](const auto& other) {
            return other.get() != &tab && inGroup(*other, each.id) && spaceOf(*other).id == spaceOf(tab).id;
        });
    };
    for (const auto& wanted : place.groups) {
        const auto same = std::find_if(fGroups.begin(), fGroups.end(), [&](const TabGroup& each) {
            return each.parent == inside && each.title == wanted.title && each.color == wanted.color && here(each);
        });
        if (same == fGroups.end()) {
            inside = groupTabs({ &tab }, 0, wanted.title, wanted.color, inside);
            if (!inside)
                break;
            continue;
        }
        inside = same->id;
        // At the group's end; then at its old place, when the group is there.
        groupTabs({ &tab }, inside);
        std::vector<const Tab*> others;
        for (const auto& other : fTabs)
            if (other.get() != &tab)
                others.push_back(other.get());
        if ((index && index <= others.size() && inGroup(*others[index - 1], inside)) || (index < others.size() && inGroup(*others[index], inside))) {
            fGroupsBusy = true;
            move(tab, index);
            fGroupsBusy = false;
            normalizeGroups();
            groupsChanged();
        }
    }
    // Not hidden in a collapsed group.
    if (&tab == fSelected)
        for (int64_t id : summit::groups::Path(coreGroups(), tab.fGroup))
            updateGroup(id, std::nullopt, std::nullopt, false);
}

} // namespace summit::desktop
