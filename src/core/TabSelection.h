#pragma once

#include <algorithm>
#include <vector>

namespace summit {

template<typename ID>
ID StepRecentTab(const std::vector<ID>& order, const std::vector<ID>& eligible, ID current, bool reverse)
{
    size_t index = std::find(order.begin(), order.end(), current) - order.begin();
    if (index == order.size()) return {};
    for (size_t i = 0; i < order.size(); ++i) {
        index = (index + (reverse ? order.size() - 1 : 1)) % order.size();
        if (std::find(eligible.begin(), eligible.end(), order[index]) != eligible.end()) return order[index];
    }
    return {};
}

// One Ctrl+Tab gesture. Snapshot IDs on the first step. Only commit the
// selection on release, so passing over a discarded tab never wakes it.
// The caller provides eligible IDs in decreasing order of selection time.
template<typename ID>
class RecentTabCycle {
public:
    bool Active() const { return !fOrder.empty(); }
    // For a list of the tabs while the keys are held: where it stands.
    const std::vector<ID>& Order() const { return fOrder; }
    ID Current() const { return fCurrent; }
    void Cancel() { fOrder.clear(); fCurrent = {}; }

    ID Step(const std::vector<ID>& eligible, bool reverse)
    {
        if (!Active() && !eligible.empty()) {
            fOrder = eligible;
            fCurrent = eligible.front();
        }
        fCurrent = StepRecentTab(fOrder, eligible, fCurrent, reverse);
        if (!fCurrent) Cancel();
        return fCurrent;
    }

    ID Finish(const std::vector<ID>& eligible)
    {
        ID id = fCurrent;
        Cancel();
        return std::find(eligible.begin(), eligible.end(), id) != eligible.end() ? id : ID{};
    }
private:
    std::vector<ID> fOrder;
    ID fCurrent = {};
};

// Change one tab's membership in window order. The result starts with the
// active tab. An empty result means the caller tried to unhighlight all tabs.
template<typename Tab>
std::vector<Tab> UpdateTabHighlight(std::vector<Tab> members, Tab active, Tab target,
    bool highlight, bool activateHighlight, bool keepLast)
{
    auto found = std::find(members.begin(), members.end(), target);
    if (highlight && found == members.end()) {
        members.push_back(target);
        if (activateHighlight)
            active = target;
    } else if (!highlight && found != members.end()) {
        if (members.size() > 1 || !keepLast)
            members.erase(found);
        if (members.empty())
            return members;
        if (active == target)
            active = members.front();
    }
    auto next = std::find(members.begin(), members.end(), active);
    if (next != members.end())
        std::rotate(members.begin(), next, next + 1);
    return members;
}

} // namespace summit
