#pragma once

#include <algorithm>
#include <vector>

namespace summit {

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
