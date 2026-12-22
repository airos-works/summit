#include "TabGroups.h"

#include <algorithm>
#include <functional>
#include <set>

namespace summit::groups {

const Group* Find(const std::vector<Group>& groups, int64_t id)
{
    if (!id) return nullptr;
    for (const auto& group : groups) if (group.id == id) return &group;
    return nullptr;
}

std::vector<int64_t> Path(const std::vector<Group>& groups, int64_t id)
{
    std::vector<int64_t> path;
    for (const auto* group = Find(groups, id); group && std::find(path.begin(), path.end(), group->id) == path.end(); group = Find(groups, group->parent))
        path.push_back(group->id);
    std::reverse(path.begin(), path.end());
    return path;
}

std::string FullTitle(const std::vector<Group>& groups, int64_t id)
{
    std::string title;
    for (auto step : Path(groups, id)) {
        const auto& part = Find(groups, step)->title;
        if (part.empty()) continue;
        if (!title.empty()) title += " / ";
        title += part;
    }
    return title;
}

namespace {
// How many levels a group takes, itself included.
int Height(const std::vector<Group>& groups, int64_t id, int limit = kMaxDepth + 1)
{
    int height = 1;
    if (limit <= 1) return height;
    for (const auto& group : groups)
        if (group.parent == id && group.id != id) height = std::max(height, 1 + Height(groups, group.id, limit - 1));
    return height;
}
}

bool CanMove(const std::vector<Group>& groups, int64_t group, int64_t parent)
{
    if (!Find(groups, group)) return false;
    if (!parent) return true;
    const auto path = Path(groups, parent);
    if (path.empty() || std::find(path.begin(), path.end(), group) != path.end()) return false;
    return int(path.size()) + Height(groups, group) <= kMaxDepth;
}

bool Repair(std::vector<Group>& groups)
{
    bool changed = false;
    for (auto& group : groups) {
        if (!group.parent) continue;
        std::set<int64_t> seen { group.id };
        int depth = 1;
        bool good = true;
        for (auto parent = group.parent; parent; ++depth) {
            const auto* found = Find(groups, parent);
            if (!found || !seen.insert(parent).second || depth >= kMaxDepth) { good = false; break; }
            parent = found->parent;
        }
        if (!good) { group.parent = 0; changed = true; }
    }
    return changed;
}

void Remove(std::vector<Group>& groups, std::vector<Tab>& tabs, int64_t id)
{
    const auto* group = Find(groups, id);
    if (!group) return;
    const auto parent = group->parent;
    for (auto& tab : tabs) if (tab.group == id) tab.group = parent;
    for (auto& other : groups) if (other.parent == id) other.parent = parent;
    std::erase_if(groups, [&](const Group& other) { return other.id == id; });
}

std::vector<int64_t> TabsIn(const std::vector<Group>& groups, const std::vector<Tab>& tabs, int64_t group)
{
    std::vector<int64_t> inside;
    for (const auto& tab : tabs) {
        const auto path = Path(groups, tab.group);
        if (std::find(path.begin(), path.end(), group) != path.end()) inside.push_back(tab.id);
    }
    return inside;
}

std::vector<int64_t> Arranged(const std::vector<Group>& groups, const std::vector<Tab>& tabs)
{
    std::vector<int64_t> order;
    std::vector<std::vector<int64_t>> paths;
    for (const auto& tab : tabs) paths.push_back(Path(groups, tab.group));
    std::set<size_t> done;
    // Everything under one group at one depth, in the order of appearance.
    const std::function<void(int64_t, size_t)> place = [&](int64_t inside, size_t depth) {
        for (size_t i = 0; i < tabs.size(); ++i) {
            if (done.contains(i)) continue;
            const auto& path = paths[i];
            if (depth && (path.size() < depth || path[depth - 1] != inside)) continue;
            if (path.size() > depth) place(path[depth], depth + 1);
            else { done.insert(i); order.push_back(tabs[i].id); }
        }
    };
    place(0, 0);
    return order;
}

std::vector<Row> Rows(const std::vector<Group>& groups, const std::vector<Tab>& tabs, int64_t keep)
{
    std::vector<Row> rows;
    std::vector<int64_t> open;
    for (const auto& tab : tabs) {
        const auto path = Path(groups, tab.group);
        size_t same = 0;
        while (same < path.size() && same < open.size() && path[same] == open[same]) ++same;
        bool hidden = false;
        for (size_t depth = 0; depth < path.size(); ++depth) {
            if (depth >= same && !hidden) rows.push_back({ true, path[depth], int(depth), TabsIn(groups, tabs, path[depth]).size() });
            hidden |= Find(groups, path[depth])->collapsed;
        }
        open = path;
        if (!hidden || (keep && tab.id == keep)) rows.push_back({ false, tab.id, int(path.size()), 0 });
    }
    return rows;
}

std::vector<int64_t> SortedInside(const std::vector<Tab>& tabs, int64_t group, const std::vector<int64_t>& wanted)
{
    std::vector<int64_t> order, sorted;
    for (auto id : wanted)
        if (std::any_of(tabs.begin(), tabs.end(), [&](const Tab& tab) { return tab.id == id && tab.group == group; })
            && std::find(sorted.begin(), sorted.end(), id) == sorted.end()) sorted.push_back(id);
    // Tabs the wanted order forgot keep their place after the others.
    for (const auto& tab : tabs)
        if (tab.group == group && std::find(sorted.begin(), sorted.end(), tab.id) == sorted.end()) sorted.push_back(tab.id);
    size_t next = 0;
    for (const auto& tab : tabs) order.push_back(tab.group == group ? sorted[next++] : tab.id);
    return order;
}

std::vector<Tile> Tiles(const std::vector<uint32_t>& pinFolder, size_t folders)
{
    std::vector<Tile> tiles;
    for (uint32_t pin = 0; pin < pinFolder.size(); ++pin) {
        const uint32_t folder = pinFolder[pin] <= folders ? pinFolder[pin] : 0;
        const auto found = folder ? std::find_if(tiles.begin(), tiles.end(), [&](const Tile& tile) { return tile.folder == folder; }) : tiles.end();
        if (found != tiles.end()) found->pins.push_back(pin);
        else tiles.push_back({ folder, { pin } });
    }
    return tiles;
}

} // namespace summit::groups
