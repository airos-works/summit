// An extension's blocking rules (declarativeNetRequest) while the engine
// still compiles them (#1213): how long the first page of a start waits, and
// what the window says meanwhile. For every platform's app.
#pragma once
#include <algorithm>
#include <string>
#include <vector>

namespace summit {

// The first page of a start waits no longer than this. A list the engine
// kept from the last run works well before; one it has to compile (after an
// update of Summit, or when the kept one is damaged) can take minutes, and
// only the engine knows which it is.
inline constexpr int kRulesWaitMs = 4000;
// The window says nothing about rules that work sooner.
inline constexpr int kBlockingNoticeAfterMs = 1000;

// Whether an extension with these permissions may bring blocking rules.
inline bool MayHaveBlockingRules(const std::vector<std::string>& permissions)
{
    return std::any_of(permissions.begin(), permissions.end(), [](const std::string& permission) {
        return permission == "declarativeNetRequest" || permission == "declarativeNetRequestWithHostAccess";
    });
}

// For the names of the extensions whose rules do not work yet; empty for none.
inline std::string BlockingSoonText(const std::vector<std::string>& names)
{
    if (names.empty())
        return { };
    if (names.size() > 1)
        return "Blocking by " + std::to_string(names.size()) + " extensions starts in a moment.";
    return "Blocking by " + (names.front().empty() ? std::string("an extension") : names.front()) + " starts in a moment.";
}

} // namespace summit
