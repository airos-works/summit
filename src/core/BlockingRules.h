// An extension's blocking rules (declarativeNetRequest) after a start, until
// they work (#1072, #1213): how long pages wait, and what the window says
// meanwhile. For every platform's app.
#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace summit {

// Pages wait this long for the rules of an extension that has loaded. A list
// the engine kept from the last run works well before; one it has to compile
// (after an update of Summit, or when the kept one is damaged) can take
// minutes. This is for an engine that does not say which of the two it is.
inline constexpr int kRulesWaitMs = 4000;
// The same for a list the engine says it kept.
inline constexpr int kKeptRulesWaitMs = 10000;
// And in all, from when the extensions began to load.
inline constexpr int kExtensionRulesLimitMs = 30000;

// The time since an extension has loaded, for RulesProgress::sinceLoadedMs. The
// application hears on its main thread that the rules work, so the time in which
// that thread was blocked, as in a start with many tabs, does not count.
class RulesClock {
public:
    // The application looks at least twice a second.
    static constexpr int64_t kLongestTurnMs = 500;
    explicit RulesClock(int64_t nowMs) : fLast(nowMs) { }
    int64_t Look(int64_t nowMs)
    {
        fCounted += std::clamp<int64_t>(nowMs - fLast, 0, kLongestTurnMs);
        fLast = nowMs;
        return fCounted;
    }

private:
    int64_t fLast, fCounted = 0;
};

// Where an installed, enabled extension with blocking rules stands.
struct RulesProgress {
    int64_t sinceStartMs = 0; // since the extensions began to load
    std::optional<int64_t> sinceLoadedMs; // since this one has loaded (RulesClock); nothing while it is loading
    bool inForce = false;
    std::optional<bool> compiling; // nothing: the engine does not say; false means kept once it has loaded
};

// Whether pages wait for it (#1314). A slow start takes the time from no rule:
// its time counts from when the extension has loaded, whenever the page comes.
inline bool PagesWaitForRules(const RulesProgress& rules)
{
    // A list can work, or be found to need compiling, while the extension still loads.
    if (rules.inForce || rules.compiling.value_or(false) || rules.sinceStartMs >= kExtensionRulesLimitMs)
        return false;
    if (!rules.sinceLoadedMs)
        return true;
    return *rules.sinceLoadedMs < (rules.compiling ? kKeptRulesWaitMs : kRulesWaitMs);
}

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
