// An extension's blocking rules (declarativeNetRequest) after a start, until
// they work (#1072, #1213): how long pages wait, and what the window says
// meanwhile. For every platform's app.
#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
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

// The time since an extension has loaded, for RulesProgress::sinceLoadedMs, or
// since a page waits for the blocker's own lists. The application hears on its
// main thread that the rules work, so the time in which that thread was blocked,
// as in a start with many tabs, does not count.
class RulesClock {
public:
    // The application looks at least twice a second.
    static constexpr int64_t kLongestTurnMs = 500;
    // longestTurnMs: for one that looks more often.
    explicit RulesClock(int64_t nowMs, int64_t longestTurnMs = kLongestTurnMs) : fLast(nowMs), fLongestTurn(std::max<int64_t>(0, longestTurnMs)) { }
    int64_t Look(int64_t nowMs)
    {
        fCounted += std::clamp<int64_t>(nowMs - fLast, 0, fLongestTurn);
        fLast = nowMs;
        return fCounted;
    }

private:
    int64_t fLast, fLongestTurn, fCounted = 0;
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

// A list kept from the last run works within this time. After it, or when the
// engine says that it has none, the list is being prepared, which can take minutes.
inline constexpr int kBlockingPreparingAfterMs = 10000;

// Why an extension does not block yet. A window with several of them names the
// ones of the first kind here that there is.
enum class BlockingDelay {
    Preparing,
    NotStarted, // it has not loaded, and pages no longer wait for it
    Soon,
};

inline BlockingDelay BlockingDelayOf(const RulesProgress& rules)
{
    if (rules.compiling.value_or(false) || rules.sinceLoadedMs.value_or(0) >= kBlockingPreparingAfterMs)
        return BlockingDelay::Preparing;
    return !rules.sinceLoadedMs && rules.sinceStartMs >= kExtensionRulesLimitMs ? BlockingDelay::NotStarted : BlockingDelay::Soon;
}

// For the names of the extensions whose rules do not work yet; empty for none.
inline std::string BlockingSoonText(const std::vector<std::string>& names, BlockingDelay delay = BlockingDelay::Soon)
{
    if (names.empty())
        return { };
    const bool several = names.size() > 1;
    const std::string name = several ? std::to_string(names.size()) + " extensions" : names.front();
    if (delay == BlockingDelay::Soon)
        return "Blocking by " + (name.empty() ? std::string("an extension") : name) + " starts in a moment.";
    return (name.empty() ? std::string("An extension") : name)
        + (delay == BlockingDelay::Preparing ? several ? " are preparing their rules." : " is preparing its rules."
            : several ? " haven't started yet." : " hasn't started yet.")
        + (several ? " Until then, pages load without their blocking." : " Until then, pages load without its blocking.");
}

// For the names of the extensions that have changed their rules while the new
// ones are not ready: until then the old ones apply. Empty for none.
inline std::string BlockingChangeText(const std::vector<std::string>& names)
{
    if (names.empty())
        return { };
    if (names.size() > 1)
        return "A change in " + std::to_string(names.size()) + " extensions' blocking takes effect in a moment.";
    return "A change in " + (names.front().empty() ? std::string("an extension") : names.front()) + "'s blocking takes effect in a moment.";
}

// Why the newest rules of an extension are not in force (#1276). The engine
// says it ("rulesFailed" of its answer to "rulesInForce", or
// extensionRulesFailureHaiku() where the app calls it itself). A failed
// load ends the wait even if none of the rules could be installed.
//
// It also decides when it tries again, as only it knows the rules: those that
// are refused for themselves (RefusedForGood()) only when they change, or for
// another engine, if the app has said which it has at the start ("rulesVersion":
// a text that differs with every package); all others at the next start or change.
enum class RulesFault { None, TooLarge, TooMany, Invalid, Storage, Dynamic, Other };

inline RulesFault ParseRulesFault(std::string_view reason)
{
    return reason.empty() ? RulesFault::None : reason == "too-large" ? RulesFault::TooLarge : reason == "too-many" ? RulesFault::TooMany
        : reason == "invalid" ? RulesFault::Invalid : reason == "storage" ? RulesFault::Storage : reason == "dynamic" ? RulesFault::Dynamic : RulesFault::Other;
}

// Another start of the same Summit doesn't help.
inline bool RefusedForGood(RulesFault fault)
{
    return fault == RulesFault::TooLarge || fault == RulesFault::TooMany || fault == RulesFault::Invalid;
}

struct BlockingFault {
    std::string name; // the extension's
    RulesFault fault = RulesFault::None;
    bool earlierRulesApply = false;
    bool operator==(const BlockingFault&) const = default;
};

// Whether something blocks, and why not all: for the extension's row.
inline std::string BlockingFaultReason(const BlockingFault& of)
{
    if (of.fault == RulesFault::None)
        return { };
    std::string text = of.earlierRulesApply ? "Blocks with its earlier rules only: " : "Its blocking does not work: ";
    switch (of.fault) {
    case RulesFault::TooLarge:
    case RulesFault::TooMany:
        return text + "it has more rules than Summit can use. Turn off some of its lists.";
    case RulesFault::Invalid:
        return text + "Summit does not understand its rules.";
    case RulesFault::Dynamic:
        return of.earlierRulesApply ? "Some rules are active, but Summit couldn't read the extension's saved rules."
                                    : "Summit couldn't read the extension's saved blocking rules.";
    case RulesFault::Storage:
        return text + "its rules could not be saved. Check that the disk has room, then start Summit again.";
    default:
        return text + "its rules could not be prepared. Start Summit again to try once more.";
    }
}

// The popup can be waiting for a rule update even after the first list
// starts blocking. Only show the message for that popup's extension.
inline bool ShowPreparingRules(bool compiling, bool changing, bool failed)
{
    return !failed && (compiling || changing);
}

inline constexpr char kPreparingRules[] = "Preparing blocking rules…";

// The window's notice; empty for none.
inline std::string BlockingFaultText(const std::vector<BlockingFault>& faults)
{
    if (faults.empty())
        return { };
    if (faults.size() > 1)
        return "Blocking by " + std::to_string(faults.size()) + " extensions does not work as it should. Extensions says why.";
    const auto& of = faults.front();
    std::string text = BlockingFaultReason(of);
    if (text.empty())
        return { };
    const std::string name = of.name.empty() ? std::string("an extension") : of.name;
    if (of.fault == RulesFault::Dynamic)
        return name + " — " + text;
    if (of.earlierRulesApply)
        return "Blocking by " + name + " uses its earlier rules only" + text.substr(text.find(':'));
    return "Blocking by " + name + " does not work" + text.substr(text.find(':'));
}

} // namespace summit
