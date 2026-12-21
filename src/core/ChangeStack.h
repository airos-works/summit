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
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>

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

} // namespace summit
