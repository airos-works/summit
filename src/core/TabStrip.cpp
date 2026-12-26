#include "TabStrip.h"

#include <algorithm>
#include <map>
#include <utility>

namespace summit {

const std::vector<GroupColor>& GroupColors()
{
    static const std::vector<GroupColor> colors {
        { "grey", "Gray", 0x5f6368 }, { "blue", "Blue", 0x1a73e8 }, { "red", "Red", 0xd93025 },
        { "yellow", "Yellow", 0xf9ab00 }, { "green", "Green", 0x1e8e3e }, { "pink", "Pink", 0xd01884 },
        { "purple", "Purple", 0xa142f4 }, { "cyan", "Cyan", 0x007b83 }, { "orange", "Orange", 0xfa903e },
    };
    return colors;
}

const GroupColor& FindGroupColor(std::string_view name)
{
    for (const auto& color : GroupColors())
        if (name == color.name) return color;
    return GroupColors().front();
}

int64_t TabStrip::NewGroupID()
{
    static int64_t next = 1;
    return next++;
}

size_t TabStrip::Index(int64_t id) const
{
    return static_cast<size_t>(std::find_if(tabs.begin(), tabs.end(), [&](const Tab& tab) { return tab.id == id; }) - tabs.begin());
}

const TabStrip::Tab* TabStrip::Find(int64_t id) const
{
    const auto index = Index(id);
    return index < tabs.size() ? &tabs[index] : nullptr;
}

const TabStrip::Group* TabStrip::FindGroup(int64_t group) const
{
    for (const auto& item : groups)
        if (item.id == group) return &item;
    return nullptr;
}

size_t TabStrip::PinnedCount() const
{
    return static_cast<size_t>(std::count_if(tabs.begin(), tabs.end(), [](const Tab& tab) { return tab.pinned; }));
}

std::vector<int64_t> TabStrip::Members(int64_t group) const
{
    std::vector<int64_t> ids;
    for (const auto& tab : tabs)
        if (Inside(tab.group, group)) ids.push_back(tab.id);
    return ids;
}

// Whether a group is another or somewhere in it. A damaged session's circle
// ends too.
bool TabStrip::Inside(int64_t at, int64_t group) const
{
    if (!group) return false;
    for (int depth = 0; at && depth <= summit::groups::kMaxDepth; ++depth) {
        if (at == group) return true;
        const auto* around = FindGroup(at);
        at = around ? around->parent : 0;
    }
    return false;
}

// The innermost group both are in.
int64_t TabStrip::Common(int64_t a, int64_t b) const
{
    for (int depth = 0; a && b && depth <= summit::groups::kMaxDepth; ++depth) {
        if (Inside(b, a)) return a;
        const auto* around = FindGroup(a);
        a = around ? around->parent : 0;
    }
    return 0;
}

std::vector<summit::groups::Group> TabStrip::CoreGroups() const
{
    std::vector<summit::groups::Group> list;
    for (const auto& group : groups) list.push_back({ group.id, group.parent, group.title, group.collapsed });
    return list;
}

std::vector<summit::groups::Tab> TabStrip::CoreTabs() const
{
    std::vector<summit::groups::Tab> list;
    for (const auto& tab : tabs)
        if (!tab.pinned) list.push_back({ tab.id, tab.group });
    return list;
}

std::vector<int64_t> TabStrip::Path(int64_t group) const { return summit::groups::Path(CoreGroups(), group); }
std::string TabStrip::FullTitle(int64_t group) const { return summit::groups::FullTitle(CoreGroups(), group); }

bool TabStrip::Hidden(int64_t id) const
{
    const auto* tab = Find(id);
    const auto* group = tab ? FindGroup(tab->group) : nullptr;
    for (int depth = 0; group && depth <= summit::groups::kMaxDepth; ++depth) {
        if (group->collapsed) return true;
        group = FindGroup(group->parent);
    }
    return false;
}

std::vector<summit::groups::Row> TabStrip::Rows(int64_t keep) const
{
    if (!groups.empty()) return summit::groups::Rows(CoreGroups(), CoreTabs(), keep);
    std::vector<summit::groups::Row> rows;
    for (const auto& tab : tabs)
        if (!tab.pinned) rows.push_back({ false, tab.id, 0, 0 });
    return rows;
}

void TabStrip::Insert(int64_t id, size_t index)
{
    index = std::clamp(index, PinnedCount(), tabs.size());
    tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(index), Tab { id });
    Normalize();
}

void TabStrip::Remove(int64_t id)
{
    std::erase_if(tabs, [&](const Tab& tab) { return tab.id == id; });
    Normalize();
}

bool TabStrip::Move(int64_t id, size_t index)
{
    const auto from = Index(id);
    if (from >= tabs.size()) return false;
    const auto pinned = PinnedCount();
    index = std::min(index, tabs.size() - 1);
    index = tabs[from].pinned ? std::min(index, pinned - 1) : std::max(index, pinned);
    if (from == index) return false;
    auto tab = tabs[from];
    tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(from));
    Leave(tab, index);
    tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(index), tab);
    Normalize();
    return true;
}

// Before a tab taken from `tabs` is put at a place: away from its group's
// tabs it leaves the group, before Normalize() could take the tabs between
// for ones put into the group. A group that has only this tab goes along.
void TabStrip::Leave(Tab& tab, size_t index)
{
    const auto path = tab.group ? Path(tab.group) : std::vector<int64_t>();
    for (size_t i = 0; i < path.size(); ++i) {
        if (Members(path[i]).empty()) return;
        if ((index && Inside(tabs[index - 1].group, path[i])) || (index < tabs.size() && Inside(tabs[index].group, path[i]))) continue;
        const auto around = i ? path[i - 1] : 0;
        for (size_t inner = i + 1; inner < path.size(); ++inner) {
            if (!Members(path[inner]).empty()) continue;
            for (auto& group : groups) if (group.id == path[inner]) group.parent = around;
            return;
        }
        tab.group = around;
        return;
    }
}

bool TabStrip::SetPinned(int64_t id, bool pinned)
{
    const auto from = Index(id);
    if (from >= tabs.size() || tabs[from].pinned == pinned) return false;
    auto tab = tabs[from];
    tab.pinned = pinned;
    tab.group = tab.folder = 0;
    tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(from));
    tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(PinnedCount()), tab);
    // Its place may be the start of a group's tabs, never inside one.
    Normalize();
    return true;
}

std::string TabStrip::NextColor() const
{
    const auto& colors = GroupColors();
    for (const auto& color : colors)
        if (std::none_of(groups.begin(), groups.end(), [&](const Group& group) { return group.color == color.name; }))
            return color.name;
    return colors[groups.size() % colors.size()].name;
}

int64_t TabStrip::AddToGroup(const std::vector<int64_t>& ids, int64_t group, const std::string& title, const std::string& color, int64_t parent)
{
    std::vector<Tab> moving, rest;
    for (auto id : ids) {
        const auto* tab = Find(id);
        if (tab && std::none_of(moving.begin(), moving.end(), [&](const Tab& other) { return other.id == id; }))
            moving.push_back(*tab);
    }
    if (moving.empty() || (group && !FindGroup(group))) return 0;
    size_t position = 0;
    bool seen = false;
    for (const auto& tab : tabs) {
        seen |= tab.id == moving.front().id;
        if (std::any_of(moving.begin(), moving.end(), [&](const Tab& other) { return other.id == tab.id; })) continue;
        rest.push_back(tab);
        if (!seen) ++position;
    }
    if (group) {
        // After the group's last tab.
        for (size_t i = 0; i < rest.size(); ++i)
            if (Inside(rest[i].group, group)) position = i + 1;
    } else {
        if (!FindGroup(parent) || int(Path(parent).size()) >= summit::groups::kMaxDepth) parent = 0;
        // Not into the middle of another group: after it.
        while (position && position < rest.size()) {
            const auto among = Common(rest[position - 1].group, rest[position].group);
            if (!among || Inside(parent, among)) break;
            ++position;
        }
        const bool known = std::any_of(GroupColors().begin(), GroupColors().end(), [&](const auto& item) { return color == item.name; });
        group = NewGroupID();
        groups.push_back({ group, title, known ? color : NextColor(), false, parent });
    }
    const auto pinned = static_cast<size_t>(std::count_if(rest.begin(), rest.end(), [](const Tab& tab) { return tab.pinned; }));
    position = std::clamp(position, pinned, rest.size());
    for (auto& tab : moving) tab = { tab.id, false, group };
    rest.insert(rest.begin() + static_cast<std::ptrdiff_t>(position), moving.begin(), moving.end());
    tabs = std::move(rest);
    Normalize();
    return group;
}

bool TabStrip::Ungroup(const std::vector<int64_t>& ids)
{
    bool changed = false;
    for (auto id : ids) {
        const auto from = Index(id);
        if (from >= tabs.size() || !tabs[from].group) continue;
        // To the place after its group, so that the group stays together.
        auto last = from;
        for (size_t i = from; i < tabs.size() && Inside(tabs[i].group, tabs[from].group); ++i) last = i;
        const auto* group = FindGroup(tabs[from].group);
        const Tab tab { id, false, group ? group->parent : 0 };
        tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(from));
        tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(last), tab);
        changed = true;
    }
    if (changed) Normalize();
    return changed;
}

void TabStrip::Dissolve(int64_t id)
{
    const auto* group = FindGroup(id);
    if (!group) return;
    const auto around = group->parent;
    for (auto& tab : tabs) if (tab.group == id) tab.group = around;
    for (auto& other : groups) if (other.parent == id) other.parent = around;
    Normalize();
}

bool TabStrip::MoveGroup(int64_t group, size_t index, int64_t into)
{
    if (!FindGroup(group) || (into && !summit::groups::CanMove(CoreGroups(), group, into))) return false;
    const auto before = *this;
    std::vector<Tab> moving, rest;
    size_t position = 0, last = 0;
    for (size_t i = 0; i < tabs.size(); ++i) {
        if (Inside(tabs[i].group, group)) moving.push_back(tabs[i]);
        else {
            if (i < index) ++position;
            rest.push_back(tabs[i]);
            if (Inside(tabs[i].group, into)) last = rest.size();
        }
    }
    if (moving.empty()) return false;
    const auto pinned = static_cast<size_t>(std::count_if(rest.begin(), rest.end(), [](const Tab& tab) { return tab.pinned; }));
    position = std::clamp(position, pinned, rest.size());
    // Among the tabs of the group it goes into, or after them.
    if (last && !(position && Inside(rest[position - 1].group, into)) && !(position < rest.size() && Inside(rest[position].group, into))) position = last;
    while (position && position < rest.size()) {
        const auto among = Common(rest[position - 1].group, rest[position].group);
        if (!among || Inside(into, among)) break;
        ++position;
    }
    for (auto& item : groups) if (item.id == group) item.parent = into;
    rest.insert(rest.begin() + static_cast<std::ptrdiff_t>(position), moving.begin(), moving.end());
    tabs = std::move(rest);
    Normalize();
    return !(*this == before);
}

bool TabStrip::CanPutGroup(int64_t group, int64_t into) const
{
    const auto* moving = FindGroup(group);
    return moving && moving->parent != into && summit::groups::CanMove(CoreGroups(), group, into);
}

bool TabStrip::PutGroup(int64_t group, int64_t into)
{
    if (!CanPutGroup(group, into)) return false;
    const auto beside = into ? into : Path(group).front();
    // Where it is, when nothing else is in that one.
    size_t index = 0;
    while (index < tabs.size() && !Inside(tabs[index].group, group)) ++index;
    for (size_t i = 0; i < tabs.size(); ++i)
        if (Inside(tabs[i].group, beside) && !Inside(tabs[i].group, group)) index = i + 1;
    return MoveGroup(group, index, into);
}

bool TabStrip::SortGroup(int64_t group, const std::vector<HygieneTab>& all, TabSort by)
{
    std::vector<HygieneTab> own;
    for (const auto& tab : all) {
        const auto* entry = Find(tab.id);
        if (!entry || !group || entry->group != group) continue;
        own.push_back(tab);
        // Only these are sorted: as if they were all the tabs there are.
        own.back().group = 0;
        own.back().grouped = false;
    }
    if (own.size() < 2) return false;
    std::vector<summit::groups::Tab> places;
    for (const auto& tab : tabs) places.push_back({ tab.id, tab.group });
    return SetOrder(summit::groups::SortedInside(places, group, SortedTabs(own, by)));
}

// ---- Folders of pinned tabs ----

const TabStrip::Folder* TabStrip::FindFolder(int64_t id) const
{
    for (const auto& folder : folders)
        if (id && folder.id == id) return &folder;
    return nullptr;
}

std::vector<int64_t> TabStrip::Pins(int64_t folder) const
{
    std::vector<int64_t> ids;
    for (const auto& tab : tabs)
        if (folder && tab.pinned && tab.folder == folder) ids.push_back(tab.id);
    return ids;
}

int64_t TabStrip::PutInFolder(int64_t id, int64_t folder, const std::string& title)
{
    const auto from = Index(id);
    if (from >= tabs.size() || !tabs[from].pinned || (folder && !FindFolder(folder))) return 0;
    if (folder && tabs[from].folder == folder) return folder;
    if (!folder) {
        folder = NewGroupID();
        folders.push_back({ folder, title });
        tabs[from].folder = folder;
    } else {
        auto tab = tabs[from];
        tab.folder = folder;
        tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(from));
        size_t position = 0;
        for (size_t i = 0; i < tabs.size(); ++i) if (tabs[i].folder == folder) position = i + 1;
        tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(position), tab);
    }
    Normalize();
    return folder;
}

ClosedPlace TabStrip::PlaceOf(int64_t id) const
{
    ClosedPlace place;
    const auto* tab = Find(id);
    if (!tab) return place;
    place.pinned = tab->pinned;
    if (const auto* folder = tab->pinned ? FindFolder(tab->folder) : nullptr) place.pinFolder = ClosedPlace::Folder { folder->title, {}, {} };
    if (!tab->pinned && tab->group)
        for (auto id : Path(tab->group))
            if (const auto* group = FindGroup(id)) place.groups.push_back({ group->title, group->color });
    return place;
}

void TabStrip::PutBack(int64_t id, const ClosedPlace& place, size_t index, const std::function<bool(int64_t group)>& here)
{
    if (!Find(id)) return;
    SetPinned(id, place.pinned);
    Move(id, index);
    // To its old place in the group or folder, where that is still in it.
    auto within = [&] {
        const auto there = *Find(id);
        const auto before = *this;
        if (Move(id, index) && *Find(id) != there) *this = before;
    };
    if (place.pinned) {
        if (!place.pinFolder) {
            if (Find(id)->folder) TakeFromFolder(id);
            return;
        }
        const auto same = std::find_if(folders.begin(), folders.end(), [&](const Folder& folder) { return folder.title == place.pinFolder->title; });
        if (same == folders.end()) PutInFolder(id, 0, place.pinFolder->title);
        else if (PutInFolder(id, same->id)) within();
        return;
    }
    // Not in a group that is around its place only now.
    while (Find(id)->group && Ungroup({ id })) { }
    int64_t inside = 0;
    for (const auto& wanted : place.groups) {
        const auto same = std::find_if(groups.begin(), groups.end(), [&](const Group& group) {
            return group.parent == inside && group.title == wanted.title && group.color == wanted.color && (!here || here(group.id));
        });
        inside = AddToGroup({ id }, same == groups.end() ? 0 : same->id, wanted.title, wanted.color, inside);
        if (!inside) return;
    }
    if (inside) within();
}

bool TabStrip::TakeFromFolder(int64_t id)
{
    const auto from = Index(id);
    if (from >= tabs.size() || !tabs[from].folder) return false;
    auto tab = tabs[from];
    size_t position = from;
    for (size_t i = 0; i < tabs.size(); ++i) if (tabs[i].folder == tab.folder) position = i;
    tab.folder = 0;
    tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(from));
    tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(position), tab);
    Normalize();
    return true;
}

bool TabStrip::SetFolderTitle(int64_t id, const std::string& title)
{
    for (auto& folder : folders)
        if (folder.id == id && folder.title != title) return folder.title = title, true;
    return false;
}

void TabStrip::RemoveFolder(int64_t id)
{
    for (auto& tab : tabs) if (tab.folder == id) tab.folder = 0;
    Normalize();
}

bool TabStrip::MoveFolder(int64_t folder, size_t index)
{
    std::vector<Tab> moving, rest;
    size_t position = 0;
    for (size_t i = 0; i < tabs.size(); ++i) {
        if (folder && tabs[i].folder == folder) moving.push_back(tabs[i]);
        else {
            if (i < index) ++position;
            rest.push_back(tabs[i]);
        }
    }
    if (moving.empty()) return false;
    position = std::min(position, static_cast<size_t>(std::count_if(rest.begin(), rest.end(), [](const Tab& tab) { return tab.pinned; })));
    rest.insert(rest.begin() + static_cast<std::ptrdiff_t>(position), moving.begin(), moving.end());
    if (rest == tabs) return false;
    tabs = std::move(rest);
    return true;
}

bool TabStrip::SetOrder(const std::vector<int64_t>& ids)
{
    std::vector<Tab> next;
    for (auto id : ids) {
        const auto* tab = Find(id);
        if (!tab || std::any_of(next.begin(), next.end(), [&](const Tab& other) { return other.id == id; })) return false;
        next.push_back(*tab);
    }
    if (next.size() != tabs.size() || next == tabs) return false;
    tabs = std::move(next);
    Normalize();
    return true;
}

bool TabStrip::SetTitle(int64_t group, const std::string& title)
{
    for (auto& item : groups)
        if (item.id == group && item.title != title) return item.title = title, true;
    return false;
}

bool TabStrip::SetColor(int64_t group, std::string_view color)
{
    for (auto& item : groups)
        if (item.id == group && item.color != color && FindGroupColor(color).name == color) return item.color = color, true;
    return false;
}

bool TabStrip::SetCollapsed(int64_t group, bool collapsed)
{
    for (auto& item : groups)
        if (item.id == group && item.collapsed != collapsed) return item.collapsed = collapsed, true;
    return false;
}

bool TabStrip::Drop(int64_t id, size_t index, int64_t group)
{
    const auto before = *this;
    const auto from = Index(id);
    if (from >= tabs.size()) return false;
    auto tab = tabs[from];
    tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(from));
    if (from < index) --index;
    const auto pinned = PinnedCount();
    index = tab.pinned ? std::min(index, pinned) : std::clamp(index, pinned, tabs.size());
    const bool left = index && index <= tabs.size() && Inside(tabs[index - 1].group, group);
    const bool right = index < tabs.size() && Inside(tabs[index].group, group);
    // A group's only tab, put down where it was, keeps its group.
    const bool alone = group && tab.group == group && index == from && Members(group).empty();
    tab.group = !tab.pinned && (left || right || alone) ? group : 0;
    tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(index), tab);
    Normalize();
    return !(*this == before);
}

bool TabStrip::Normalize()
{
    bool changed = false;
    if (std::any_of(groups.begin(), groups.end(), [](const Group& group) { return group.parent != 0; })) {
        auto repaired = CoreGroups();
        if (summit::groups::Repair(repaired)) {
            for (size_t i = 0; i < groups.size(); ++i) groups[i].parent = repaired[i].parent;
            changed = true;
        }
    }
    for (auto& tab : tabs) {
        if (tab.group && (tab.pinned || !FindGroup(tab.group))) tab.group = 0, changed = true;
        if (tab.folder && (!tab.pinned || !FindFolder(tab.folder))) tab.folder = 0, changed = true;
    }
    if (!folders.empty())
        changed |= std::erase_if(folders, [&](const Folder& folder) { return Pins(folder.id).empty(); }) > 0;
    if (groups.empty()) return changed;
    // A tab put between two tabs of a group (a link opened there) joins it.
    for (size_t i = 1; i + 1 < tabs.size(); ++i) {
        const auto around = tabs[i].pinned ? 0 : Common(tabs[i - 1].group, tabs[i + 1].group);
        if (!around || Inside(tabs[i].group, around)) continue;
        // Not a tab that has its own group with others, unless this one is in it.
        if (tabs[i].group && !Inside(around, tabs[i].group) && Members(tabs[i].group).size() > 1) continue;
        tabs[i].group = around;
        changed = true;
    }
    // A group's tabs stay together: its longest run keeps it, the others go
    // to the group around it. Until nothing goes any more: each step takes
    // something one level up.
    for (bool again = true; again;) {
        again = false;
        for (auto& group : groups) {
            const auto id = group.id, around = group.parent;
            std::vector<bool> in;
            for (const auto& tab : tabs) in.push_back(Inside(tab.group, id));
            size_t bestStart = 0, bestLength = 0;
            for (size_t i = 0; i < tabs.size();) {
                size_t end = i;
                while (end < tabs.size() && in[end]) ++end;
                if (end - i > bestLength) bestStart = i, bestLength = end - i;
                i = end + (end == i);
            }
            auto kept = [&](size_t i) { return i >= bestStart && i < bestStart + bestLength; };
            for (size_t i = 0; i < tabs.size(); ++i) {
                if (!in[i] || kept(i) || !Inside(tabs[i].group, id)) continue;
                // A group inside it that is there as a whole goes as one.
                Group* child = nullptr;
                for (auto& other : groups) if (other.parent == id && Inside(tabs[i].group, other.id)) child = &other;
                bool whole = child != nullptr;
                for (size_t at = 0; whole && at < tabs.size(); ++at) whole = !kept(at) || !Inside(tabs[at].group, child->id);
                (whole ? child->parent : tabs[i].group) = around;
                changed = again = true;
            }
        }
    }
    // One with a tab in it, or in a group inside it, stays.
    changed |= std::erase_if(groups, [&](const Group& group) { return Members(group.id).empty(); }) > 0;
    return changed;
}

TabStrip TabStrip::Merged(const TabStrip& target, const std::vector<int64_t>& gone) const
{
    TabStrip result;
    result.groups = target.groups;
    result.folders = target.folders;
    for (const auto& tab : target.tabs) result.tabs.push_back(tab);
    // A tab opened since stays at its place, in its group where that lasts.
    for (size_t i = 0; i < tabs.size(); ++i) {
        const auto& tab = tabs[i];
        if (target.Find(tab.id) || std::find(gone.begin(), gone.end(), tab.id) != gone.end()) continue;
        for (auto group : Path(tab.group))
            if (!result.FindGroup(group)) result.groups.push_back(*FindGroup(group));
        // A pin from another window with its folder.
        if (tab.folder && !result.FindFolder(tab.folder))
            if (const auto* folder = FindFolder(tab.folder)) result.folders.push_back(*folder);
        const auto pinned = result.PinnedCount();
        auto at = tab.pinned ? std::min(i, pinned) : std::clamp(i, pinned, result.tabs.size());
        // Behind the tabs of a group that are back, not between them: it would
        // belong to the group.
        while (!tab.pinned && at && at < result.tabs.size()) {
            const auto around = result.Common(result.tabs[at - 1].group, result.tabs[at].group);
            if (!around || result.Inside(tab.group, around)) break;
            ++at;
        }
        result.tabs.insert(result.tabs.begin() + static_cast<std::ptrdiff_t>(at), tab);
    }
    result.Normalize();
    return result;
}

void TabStrip::Save(WindowSession& session) const
{
    session.pinned = PinnedCount();
    session.groups.clear();
    session.tabGroups.clear();
    session.pinFolders.clear();
    session.pinFolderOf.clear();
    std::map<int64_t, uint32_t> index;
    for (const auto& group : groups) {
        session.groups.push_back({ group.title, group.color, group.collapsed });
        index[group.id] = static_cast<uint32_t>(session.groups.size());
    }
    for (size_t i = 0; i < groups.size(); ++i)
        if (groups[i].parent) session.groups[i].parent = index[groups[i].parent];
    if (!groups.empty())
        for (const auto& tab : tabs) session.tabGroups.push_back(tab.group ? index[tab.group] : 0);
    for (const auto& folder : folders) {
        session.pinFolders.push_back({ folder.title, {}, {} });
        index[folder.id] = static_cast<uint32_t>(session.pinFolders.size());
    }
    if (!folders.empty())
        for (const auto& tab : tabs) if (tab.pinned) session.pinFolderOf.push_back(tab.folder ? index[tab.folder] : 0);
}

void TabStrip::Load(const WindowSession& session, const std::vector<int64_t>& ids)
{
    tabs.clear();
    groups.clear();
    folders.clear();
    for (const auto& group : session.groups)
        groups.push_back({ NewGroupID(), group.title, FindGroupColor(group.color).name, group.collapsed });
    for (size_t i = 0; i < groups.size(); ++i)
        if (const auto parent = session.groups[i].parent; parent && parent <= groups.size()) groups[i].parent = groups[parent - 1].id;
    for (const auto& folder : session.pinFolders) folders.push_back({ NewGroupID(), folder.title });
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto group = i < session.tabGroups.size() ? session.tabGroups[i] : 0;
        const auto folder = i < session.pinned && i < session.pinFolderOf.size() ? session.pinFolderOf[i] : 0;
        tabs.push_back({ ids[i], i < session.pinned, group && group <= groups.size() ? groups[group - 1].id : 0,
            folder && folder <= folders.size() ? folders[folder - 1].id : 0 });
    }
    Normalize();
}

void HeldTabWidth::Counted(size_t tabs)
{
    if (tabs > fTabs) Release();
    fTabs = tabs;
}

bool HeldTabWidth::Release()
{
    fEnd = 0;
    return std::exchange(fWidth, 0) > 0;
}

double HeldTabWidth::Width(double natural, double labels, size_t tabs) const
{
    if (!fWidth || !tabs) return natural;
    return std::min(natural, fEnd ? std::max(fWidth, (fEnd - labels) / tabs) : fWidth);
}

} // namespace summit
