#pragma once
#include "TabStrip.h"
#include "TabOrganizer.h"
#include "TabTiling.h"
#include <algorithm>
#include <map>
#include <set>

namespace summit {
// Live window state. The front end owns the pages and supplies stable,
// nonzero tab IDs. Session indices are assigned only after privacy filtering
// and ordering the pins, so no saved group or pane can refer to a skipped tab.
class WindowTabs {
public:
    TabStrip strip;
    std::vector<TabTiling> tilings;

    TabTiling* TilingOf(int64_t tab)
    {
        for (auto& item : tilings) if (item.Contains(tab)) return &item;
        return nullptr;
    }

    void Untile(int64_t tab, bool all = false)
    {
        std::erase_if(tilings, [&](TabTiling& item) {
            if (!item.Contains(tab)) return false;
            if (all) return true;
            RemoveTile(item, tab);
            return item.Count() < 2;
        });
    }

    // As in BrowserWindowTiling, do not pull a pin into ordinary tabs
    // or move a tab out of its group just to make a split strip entry.
    void KeepTilesTogether()
    {
        for (const auto& item : tilings) {
            const auto first = std::find_if(strip.tabs.begin(), strip.tabs.end(), [&](auto& tab) { return item.Contains(tab.id); });
            if (first == strip.tabs.end()) continue;
            std::vector<TabStrip::Tab> peers;
            for (auto id : item.Tabs()) {
                const auto* tab = strip.Find(id);
                if (tab && tab->pinned == first->pinned && tab->group == first->group) peers.push_back(*tab);
            }
            if (peers.size() < 2) continue;
            const auto at = first - strip.tabs.begin();
            std::erase_if(strip.tabs, [&](auto& tab) { return std::find(peers.begin(), peers.end(), tab) != peers.end(); });
            strip.tabs.insert(strip.tabs.begin() + at, peers.begin(), peers.end());
        }
    }

    // Build on a copy. A failed drop leaves both layouts intact.
    bool Join(int64_t tab, int64_t anchor, std::optional<TileSide> side = {})
    {
        if (tab == anchor || !strip.Find(tab) || !strip.Find(anchor)) return false;
        auto* base = TilingOf(anchor);
        TabTiling result = base ? *base : TabTiling {};
        if (result.Contains(tab)) {
            if (!side) {
                if (!SwapTiles(*base, tab, anchor)) return false;
                KeepTilesTogether();
                return true;
            }
            RemoveTile(result, tab);
        }
        if (!(side ? AddTile(result, tab, anchor, *side) : JoinTiles(result, tab, anchor))) return false;
        Untile(tab);
        Untile(anchor, true);
        tilings.push_back(std::move(result));
        KeepTilesTogether();
        return true;
    }

    bool Tile(const std::vector<int64_t>& ids, TileArrangement arrangement)
    {
        if (ids.size() < 2 || ids.size() > kMaxTiles || !TileArrangementFits(arrangement, ids.size())) return false;
        std::set<int64_t> seen;
        for (auto id : ids) if (!strip.Find(id) || !seen.insert(id).second) return false;
        if (auto* existing = TilingOf(ids.front()); existing && existing->Tabs() == ids) {
            SetTileArrangement(*existing, arrangement);
            return true;
        }
        TabTiling item;
        item.lines = { ids };
        SetTileArrangement(item, arrangement);
        for (auto id : ids) Untile(id);
        tilings.push_back(std::move(item));
        KeepTilesTogether();
        return true;
    }

    // A single page leaves its group. A merge carries just the groups and
    // folders containing transferred tabs. A tiling belongs to its window.
    // The caller checks browsing modes and resolves duplicate pin targets.
    bool TransferTo(WindowTabs& target, const std::vector<int64_t>& ids,
        const std::vector<int64_t>& unpin, bool keepGroups)
    {
        if (&target == this || ids.empty()) return false;
        const std::set<int64_t> moving(ids.begin(), ids.end());
        if (moving.size() != ids.size()) return false;
        for (const auto& tab : target.strip.tabs) if (moving.contains(tab.id)) return false;
        TabStrip incoming = strip;
        std::erase_if(incoming.tabs, [&](const auto& tab) { return !moving.contains(tab.id); });
        if (incoming.tabs.size() != ids.size()) return false;
        const std::set<int64_t> duplicates(unpin.begin(), unpin.end());
        for (auto& tab : incoming.tabs) {
            if (duplicates.contains(tab.id)) tab.pinned = false;
            if (!keepGroups) tab.group = tab.folder = 0;
        }
        incoming.Normalize();
        // Parts of a group can remain in the old window. Never give the two
        // halves a shared identity if they meet in a later merge.
        std::map<int64_t, int64_t> mapped { { 0, 0 } };
        for (auto& group : incoming.groups) mapped[group.id] = TabStrip::NewGroupID();
        for (auto& folder : incoming.folders) mapped[folder.id] = TabStrip::NewGroupID();
        auto& out = target.strip;
        for (auto group : incoming.groups) {
            group.id = mapped.at(group.id);
            group.parent = mapped.at(group.parent);
            out.groups.push_back(std::move(group));
        }
        for (auto folder : incoming.folders) {
            folder.id = mapped.at(folder.id);
            out.folders.push_back(std::move(folder));
        }
        for (auto tab : incoming.tabs) {
            tab.group = mapped.at(tab.group);
            tab.folder = mapped.at(tab.folder);
            out.tabs.push_back(tab);
        }
        std::stable_partition(out.tabs.begin(), out.tabs.end(), [](const auto& tab) { return tab.pinned; });
        out.Normalize();
        for (auto id : ids) Untile(id);
        std::erase_if(strip.tabs, [&](const auto& tab) { return moving.contains(tab.id); });
        strip.Normalize();
        return true;
    }

    // Only the front end knows which pages are busy and in this space.
    bool Tidy(std::vector<TidyTab> candidates)
    {
        std::vector<std::string> colors;
        for (const auto& group : strip.groups) colors.push_back(group.color);
        for (auto& item : candidates) {
            auto* tab = strip.Find(item.id);
            if (!tab) return false;
            item.group = tab->group;
            item.fixed = item.fixed || tab->pinned || TilingOf(item.id);
        }
        auto plan = PlanTidy(candidates, colors);
        for (const auto& target : plan) strip.AddToGroup(target.tabs, target.id, target.name, target.color);
        return !plan.empty();
    }

    // Undo an arrangement without closing pages opened since or fabricating
    // a page for a tab that has already closed. Pins are owned by the profile.
    void RestoreArrangement(WindowTabs target)
    {
        for (const auto& tab : target.strip.tabs) {
            if (!strip.Find(tab.id)) target.Untile(tab.id);
        }
        std::erase_if(target.strip.tabs, [&](const auto& tab) { return !strip.Find(tab.id); });
        for (auto& tab : target.strip.tabs) tab.pinned = strip.Find(tab.id)->pinned;
        std::stable_partition(target.strip.tabs.begin(), target.strip.tabs.end(), [](const auto& tab) { return tab.pinned; });
        strip = strip.Merged(target.strip);
        tilings = std::move(target.tilings);
    }

    // The caller passes the final saved order, omitting private, blank,
    // authorization and otherwise unrestorable pages. Prune empty group
    // names as well, including private names in a mixed window.
    void Save(WindowSession& window, const std::vector<int64_t>& order) const
    {
        std::map<int64_t, uint32_t> index;
        TabStrip kept;
        kept.groups = strip.groups;
        for (auto id : order) {
            index[id] = static_cast<uint32_t>(kept.tabs.size());
            auto* tab = strip.Find(id);
            kept.tabs.push_back({ id, kept.tabs.size() < window.pinned, tab ? tab->group : 0 });
        }
        kept.Normalize();
        kept.Save(window);
        window.tilings.clear();
        for (auto item : tilings) {
            for (auto id : item.Tabs()) if (!index.contains(id)) RemoveTile(item, id);
            if (item.Count() < 2) continue;
            auto& saved = window.tilings.emplace_back();
            for (const auto& line : item.lines) {
                auto& tiles = saved.lines.emplace_back();
                for (auto id : line) tiles.push_back(index.at(id));
            }
            saved.columns = item.columns;
            saved.arrangement = TileArrangementName(item.arrangement);
            saved.lineShares = item.lineShares;
            saved.tileShares = item.tileShares;
            if (index.contains(item.leader) && index.contains(item.follower)) {
                saved.leader = static_cast<int32_t>(index.at(item.leader));
                saved.follower = static_cast<int32_t>(index.at(item.follower));
            }
        }
    }

    void Load(const WindowSession& window, const std::vector<int64_t>& ids)
    {
        strip.Load(window, ids);
        tilings.clear();
        auto idOf = [&](size_t index) { return index < ids.size() ? ids[index] : int64_t(0); };
        for (const auto& saved : window.tilings) {
            TabTiling item;
            size_t expected = 0;
            std::optional<std::string> space;
            for (const auto& line : saved.lines) {
                if (item.lines.size() == kMaxTileLine) break;
                auto& row = item.lines.emplace_back();
                for (auto index : line) {
                    ++expected;
                    const auto id = idOf(index);
                    if (!id || TilingOf(id) || item.Contains(id) || row.size() == kMaxTileLine) continue;
                    const auto current = index < window.tabSpaces.size() ? window.tabSpaces[index] : std::string();
                    if (!space) space = current;
                    if (current == *space) row.push_back(id);
                }
            }
            if (item.Count() < 2) continue;
            item.columns = saved.columns;
            item.arrangement = TileArrangement::Custom;
            if (item.Count() == expected) {
                item.lineShares = saved.lineShares;
                item.tileShares = saved.tileShares;
                item.arrangement = ParseTileArrangement(saved.arrangement).value_or(TileArrangement::Custom);
            }
            item.leader = idOf(static_cast<size_t>(saved.leader));
            item.follower = idOf(static_cast<size_t>(saved.follower));
            NormalizeTiling(item);
            tilings.push_back(std::move(item));
        }
        KeepTilesTogether();
    }
};
}
