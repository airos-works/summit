#pragma once
// A profile's ordinary windows have one strip and one live page per tab
// (#1037). A view keeps its own selection. Native page transfers and
// pictures stay with the front end, on its UI thread.
#include "BrowsingKind.h"
#include "TabStrip.h"

#include <map>
#include <set>
#include <utility>

namespace summit {

class SharedTabs {
public:
    using ID = int64_t;
    struct Transfer {
        ID tab, from, to;
        bool operator==(const Transfer&) const = default;
    };
    struct View {
        ID selected = 0;
        uint64_t lastUsed = 0;
    };

    const TabStrip& Strip() const { return fStrip; }
    uint64_t Revision() const { return fRevision; }
    bool Contains(ID window) const { return fViews.contains(window); }
    ID Owner(ID tab) const
    {
        auto it = fOwners.find(tab);
        return it == fOwners.end() ? 0 : it->second;
    }
    ID Selected(ID window) const
    {
        auto it = fViews.find(window);
        return it == fViews.end() ? 0 : it->second.selected;
    }
    bool NeedsPicture(ID window, ID tab) const
    {
        return tab && Selected(window) == tab && Owner(tab) != window;
    }

    // Window, group and tab IDs are process-wide. Add windows in order of
    // last use. The pinned prefix stays ahead of all ordinary tabs.
    bool Join(ID window, BrowsingKind kind, const TabStrip& local, ID selected)
    {
        if (!window || kind != BrowsingKind::Ordinary || Contains(window)) return false;
        std::set<ID> incoming;
        for (auto& tab : local.tabs)
            if (!tab.id || Owner(tab.id) || !incoming.insert(tab.id).second) return false;
        if (selected && !incoming.contains(selected) && !Owner(selected)) return false;
        auto at = fStrip.PinnedCount();
        auto count = local.PinnedCount();
        fStrip.tabs.insert(fStrip.tabs.begin() + at, local.tabs.begin(), local.tabs.begin() + count);
        fStrip.tabs.insert(fStrip.tabs.end(), local.tabs.begin() + count, local.tabs.end());
        fStrip.groups.insert(fStrip.groups.end(), local.groups.begin(), local.groups.end());
        fStrip.folders.insert(fStrip.folders.end(), local.folders.begin(), local.folders.end());
        for (auto id : incoming) fOwners.emplace(id, window);
        fViews.emplace(window, View { selected, ++fTurn });
        ++fRevision;
        return true;
    }

    // A late change from an older view cannot drop a new tab or resurrect
    // a closed one. Closures are explicit, never inferred from a missing row.
    bool Publish(ID window, uint64_t revision, TabStrip next)
    {
        if (!Contains(window) || revision != fRevision) return false;
        std::set<ID> seen;
        for (auto& tab : next.tabs)
            if (!tab.id || !seen.insert(tab.id).second) return false;
        for (auto& tab : fStrip.tabs)
            if (!seen.contains(tab.id)) return false;
        if (next.tabs == fStrip.tabs && next.groups == fStrip.groups && next.folders == fStrip.folders)
            return true;
        for (auto id : seen) fOwners.try_emplace(id, window);
        fStrip = std::move(next);
        ++fRevision;
        return true;
    }
    bool Select(ID window, ID tab)
    {
        if (!Contains(window) || (tab && !Owner(tab))) return false;
        fViews.at(window) = { tab, ++fTurn };
        return true;
    }
    // Commit only after the receiving window has the native page. A
    // superseded transfer or one that failed leaves the owner unchanged.
    bool Adopt(Transfer move)
    {
        if (!Contains(move.to) || !Contains(move.from) || Owner(move.tab) != move.from || move.from == move.to) return false;
        fOwners.at(move.tab) = move.to;
        ++fRevision;
        return true;
    }
    bool Close(ID window, ID tab)
    {
        if (!Contains(window) || !Owner(tab)) return false;
        auto index = fStrip.Index(tab);
        fStrip.Remove(tab);
        fOwners.erase(tab);
        for (auto& [id, view] : fViews) {
            if (view.selected == tab)
                view.selected = fStrip.tabs.empty() ? 0 : fStrip.tabs[std::min(index, fStrip.tabs.size() - 1)].id;
        }
        ++fRevision;
        return true;
    }
    // Before closing a window, move every page it owns. Prefer a window
    // already looking at that page, then the most recently used one.
    std::vector<Transfer> BeforeClose(ID window) const
    {
        std::vector<Transfer> result;
        if (!Contains(window) || fViews.size() <= 1) return result;
        for (auto& row : fStrip.tabs) {
            if (Owner(row.id) != window) continue;
            ID target = 0;
            std::pair<bool, uint64_t> best {};
            for (auto& [other, view] : fViews) {
                if (other == window) continue;
                std::pair rank { view.selected == row.id, view.lastUsed };
                if (rank > best) { best = rank; target = other; }
            }
            result.push_back({ row.id, window, target });
        }
        return result;
    }
    bool Leave(ID window)
    {
        if (!Contains(window)) return false;
        if (fViews.size() == 1) {
            fStrip = {};
            fOwners.clear();
        } else {
            for (auto& [id, owner] : fOwners)
                if (owner == window) return false;
        }
        fViews.erase(window);
        ++fRevision;
        return true;
    }

private:
    TabStrip fStrip;
    std::map<ID, View> fViews;
    std::map<ID, ID> fOwners;
    uint64_t fRevision = 0, fTurn = 0;
};
}
