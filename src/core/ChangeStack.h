#pragma once
// Undo and Redo of changes to a window's tabs (#724): closing, moving,
// pinning, grouping, renaming and tidying. The front end takes a State (its
// own snapshot of the tab strip: which tabs in which order, groups, names,
// and for closed tabs what Reopen Closed Tab keeps) before each change and
// hands it here; Undo gives the state to go back to.
//
// Rules (docs/tabs-and-links.md):
// - 50 changes per window, in memory only; private and Tor windows keep
//   theirs until they close and never write any.
// - Changes made within 100 ms of each other are one (a drag that moves a
//   tab and leaves a group, closing several tabs).
// - Undo and Redo are for the tab strip only when no text field, in the
//   page or in the window, has the focus; then the keys are the field's.
// - Opening, selecting and loading a page are not changes. A tab opened
//   since stays where it is; a tab closed since is skipped.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace summit {

template<typename State>
class ChangeStack {
public:
    static constexpr size_t kLimit = 50;
    static constexpr int64_t kJoinMillis = 100;

    // before: the strip as it was, now: a monotonic time in ms, what: for
    // the menu ("Close Tab", "Tidy Tabs").
    void Changed(State before, std::string what, int64_t now)
    {
        fRedo.clear();
        if (!fUndo.empty() && fOpen && now - fLast <= kJoinMillis) {
            fLast = now; // still the same change: keep its first state
            return;
        }
        fUndo.push_back({ std::move(before), std::move(what) });
        if (fUndo.size() > kLimit) fUndo.pop_front();
        fLast = now;
        fOpen = true;
    }
    // The state to go back to; current is kept for Redo.
    std::optional<State> Undo(State current) { return Step(fUndo, fRedo, std::move(current)); }
    std::optional<State> Redo(State current) { return Step(fRedo, fUndo, std::move(current)); }
    bool CanUndo() const { return !fUndo.empty(); }
    bool CanRedo() const { return !fRedo.empty(); }
    // "Close Tab" for "Undo Close Tab"; empty when there is nothing.
    std::string UndoName() const { return fUndo.empty() ? std::string() : fUndo.back().what; }
    std::string RedoName() const { return fRedo.empty() ? std::string() : fRedo.back().what; }
    size_t Size() const { return fUndo.size(); }
    // Undo brought these tabs back: Redo of the same change, which the next
    // Redo() is, closes them again (State::gone).
    template<typename IDs>
    void MarkReturned(const IDs& ids)
    {
        if (!fRedo.empty()) fRedo.back().state.gone.assign(ids.begin(), ids.end());
    }
    // The state the next Undo() gives, or null.
    const State* NextUndo() const { return fUndo.empty() ? nullptr : &fUndo.back().state; }
    // The state the next Redo() gives, or null.
    const State* NextRedo() const { return fRedo.empty() ? nullptr : &fRedo.back().state; }
    // Forget This Site, Clear History, turning the feature off.
    void Clear() { fUndo.clear(); fRedo.clear(); fOpen = false; }

private:
    struct Entry {
        State state;
        std::string what;
    };
    std::optional<State> Step(std::deque<Entry>& from, std::deque<Entry>& to, State current)
    {
        if (from.empty()) return std::nullopt;
        fOpen = false;
        auto entry = std::move(from.back());
        from.pop_back();
        to.push_back({ std::move(current), entry.what });
        if (to.size() > kLimit) to.pop_front();
        return std::move(entry.state);
    }
    std::deque<Entry> fUndo, fRedo;
    int64_t fLast = 0;
    bool fOpen = false;
};

// The order of a strip that goes back to saved: the tabs saved names, in its
// order, as far as they are open (now lists the open ones, reopened ones
// too); a tab opened since keeps its place after its left neighbour.
template<typename Id>
std::vector<Id> OrderAfterUndo(const std::vector<Id>& now, const std::vector<Id>& saved)
{
    auto has = [](const std::vector<Id>& list, const Id& id) { return std::find(list.begin(), list.end(), id) != list.end(); };
    std::vector<Id> order;
    for (const auto& id : saved) if (has(now, id) && !has(order, id)) order.push_back(id);
    for (size_t i = 0; i < now.size(); ++i) {
        if (has(order, now[i])) continue;
        // now[i - 1] is in order already: saved, or put there before.
        order.insert(i ? std::next(std::find(order.begin(), order.end(), now[i - 1])) : order.begin(), now[i]);
    }
    return order;
}

// Then: a tab that saved does not name goes behind the tabs of a group that is
// back, not between them, where it would belong to the group. group(id): the
// tab's outermost group, or 0.
template<typename Id, typename GroupOf>
void KeepGroupsWhole(std::vector<Id>& order, const std::vector<Id>& saved, GroupOf group)
{
    std::vector<Id> whole, waiting;
    for (size_t i = 0; i < order.size(); ++i) {
        const auto around = whole.empty() ? 0 : group(whole.back());
        const bool between = around && std::any_of(order.begin() + std::ptrdiff_t(i), order.end(), [&](const Id& id) { return group(id) == around; });
        if (between && group(order[i]) != around && std::find(saved.begin(), saved.end(), order[i]) == saved.end()) {
            waiting.push_back(order[i]);
            continue;
        }
        if (!between) {
            whole.insert(whole.end(), waiting.begin(), waiting.end());
            waiting.clear();
        }
        whole.push_back(order[i]);
    }
    whole.insert(whole.end(), waiting.begin(), waiting.end());
    order = std::move(whole);
}

} // namespace summit
