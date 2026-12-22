#include "TabStrip.h"

#include <algorithm>
#include <map>

namespace summit {

const std::vector<GroupColor>& GroupColors()
{
    static const std::vector<GroupColor> colors {
        { "grey", "Grey", 0x5f6368 }, { "blue", "Blue", 0x1a73e8 }, { "red", "Red", 0xd93025 },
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
        if (group && tab.group == group) ids.push_back(tab.id);
    return ids;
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
    // Away from its group's tabs it leaves the group, before Normalize()
    // could take the tabs between for ones put into the group.
    const bool beside = (index && tabs[index - 1].group == tab.group) || (index < tabs.size() && tabs[index].group == tab.group);
    if (tab.group && !beside && !Members(tab.group).empty()) tab.group = 0;
    tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(index), tab);
    Normalize();
    return true;
}

bool TabStrip::SetPinned(int64_t id, bool pinned)
{
    const auto from = Index(id);
    if (from >= tabs.size() || tabs[from].pinned == pinned) return false;
    auto tab = tabs[from];
    tab.pinned = pinned;
    tab.group = 0;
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

int64_t TabStrip::AddToGroup(const std::vector<int64_t>& ids, int64_t group, const std::string& title, const std::string& color)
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
            if (rest[i].group == group) position = i + 1;
    } else {
        // Not into the middle of another group: after it.
        while (position && position < rest.size() && rest[position - 1].group && rest[position - 1].group == rest[position].group)
            ++position;
        const bool known = std::any_of(GroupColors().begin(), GroupColors().end(), [&](const auto& item) { return color == item.name; });
        group = NewGroupID();
        groups.push_back({ group, title, known ? color : NextColor(), false });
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
        for (size_t i = from; i < tabs.size() && tabs[i].group == tabs[from].group; ++i) last = i;
        const Tab tab { id };
        tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(from));
        tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(last), tab);
        changed = true;
    }
    if (changed) Normalize();
    return changed;
}

void TabStrip::Dissolve(int64_t group)
{
    for (auto& tab : tabs)
        if (tab.group == group) tab.group = 0;
    Normalize();
}

bool TabStrip::MoveGroup(int64_t group, size_t index)
{
    std::vector<Tab> moving, rest;
    size_t position = 0;
    for (size_t i = 0; i < tabs.size(); ++i) {
        if (group && tabs[i].group == group) moving.push_back(tabs[i]);
        else {
            if (i < index) ++position;
            rest.push_back(tabs[i]);
        }
    }
    if (moving.empty()) return false;
    const auto pinned = static_cast<size_t>(std::count_if(rest.begin(), rest.end(), [](const Tab& tab) { return tab.pinned; }));
    position = std::max(position, pinned);
    while (position && position < rest.size() && rest[position - 1].group && rest[position - 1].group == rest[position].group)
        ++position;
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
    const bool left = index && index <= tabs.size() && group && tabs[index - 1].group == group;
    const bool right = index < tabs.size() && group && tabs[index].group == group;
    tab.group = !tab.pinned && (left || right) ? group : 0;
    tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(index), tab);
    Normalize();
    return !(*this == before);
}

bool TabStrip::Normalize()
{
    bool changed = false;
    auto clear = [&](Tab& tab) {
        if (!tab.group) return;
        tab.group = 0;
        changed = true;
    };
    for (auto& tab : tabs)
        if (tab.pinned || !FindGroup(tab.group)) clear(tab);
    // A tab put between two tabs of a group (a link opened there) joins it.
    for (size_t i = 1; i + 1 < tabs.size(); ++i) {
        if (tabs[i].pinned || !tabs[i - 1].group || tabs[i - 1].group != tabs[i + 1].group || tabs[i].group == tabs[i - 1].group) continue;
        // Not a tab that has its own group with others.
        if (tabs[i].group && Members(tabs[i].group).size() > 1) continue;
        tabs[i].group = tabs[i - 1].group;
        changed = true;
    }
    // A group's tabs stay together: its longest run keeps it.
    for (const auto& group : groups) {
        size_t bestStart = 0, bestLength = 0;
        for (size_t i = 0; i < tabs.size();) {
            size_t end = i;
            while (end < tabs.size() && tabs[end].group == group.id) ++end;
            if (end - i > bestLength) bestStart = i, bestLength = end - i;
            i = end + (end == i);
        }
        for (size_t i = 0; i < tabs.size(); ++i)
            if (tabs[i].group == group.id && (i < bestStart || i >= bestStart + bestLength)) clear(tabs[i]);
    }
    changed |= std::erase_if(groups, [&](const Group& group) {
        return std::none_of(tabs.begin(), tabs.end(), [&](const Tab& tab) { return tab.group == group.id; });
    }) > 0;
    return changed;
}

TabStrip TabStrip::Merged(const TabStrip& target, const std::vector<int64_t>& gone) const
{
    TabStrip result;
    result.groups = target.groups;
    for (const auto& tab : target.tabs) result.tabs.push_back(tab);
    // A tab opened since stays at its place, in its group where that lasts.
    for (size_t i = 0; i < tabs.size(); ++i) {
        const auto& tab = tabs[i];
        if (target.Find(tab.id) || std::find(gone.begin(), gone.end(), tab.id) != gone.end()) continue;
        if (tab.group && !result.FindGroup(tab.group))
            if (const auto* group = FindGroup(tab.group)) result.groups.push_back(*group);
        const auto pinned = result.PinnedCount();
        const auto at = tab.pinned ? std::min(i, pinned) : std::clamp(i, pinned, result.tabs.size());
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
    std::map<int64_t, uint32_t> index;
    for (const auto& group : groups) {
        session.groups.push_back({ group.title, group.color, group.collapsed });
        index[group.id] = static_cast<uint32_t>(session.groups.size());
    }
    if (groups.empty()) return;
    for (const auto& tab : tabs) session.tabGroups.push_back(tab.group ? index[tab.group] : 0);
}

void TabStrip::Load(const WindowSession& session, const std::vector<int64_t>& ids)
{
    tabs.clear();
    groups.clear();
    for (const auto& group : session.groups)
        groups.push_back({ NewGroupID(), group.title, FindGroupColor(group.color).name, group.collapsed });
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto group = i < session.tabGroups.size() ? session.tabGroups[i] : 0;
        tabs.push_back({ ids[i], i < session.pinned, group && group <= groups.size() ? groups[group - 1].id : 0 });
    }
    Normalize();
}

} // namespace summit
