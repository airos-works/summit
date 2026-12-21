#pragma once
// Link routing (#715): rules that decide where a link opens, and addresses
// rewritten before they load. Kept in the profile (Profile::linkRouting,
// synced: containers, spaces and profiles are named, not numbered, so a rule
// means the same on every device; a name this device lacks makes the rule
// fall through to the usual place). docs/tabs-and-links.md.
//
// How a front end uses it:
//  - Links from other applications: Route(rules, { url, sourceApp, true }).
//  - Links followed in a page to ANOTHER site (main frame, by the person,
//    not redirects, forms or scripts' windows with an opener):
//    Route(rules, { url, "", false }); only rules with pages = true count.
//  - Decision::target says where; Default means as if there were no rules.
//  - Rewrite() is applied to every main-frame address before it loads
//    (typed, followed, from other applications), once per navigation.
//  - Private and Tor windows: links followed there are never routed out of
//    them; rewriting still applies.
//  - Unwrap known redirectors (LinkPrivacy) before asking.
#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::routing {

// An http(s) address read strictly. Anything a browser and a rule could read
// differently is refused (nullopt), so it matches no rule: user names,
// backslashes, control characters, spaces, percent signs in the host,
// numeric hosts that are not plain dotted IPv4, empty labels, odd ports.
struct StrictAddress {
    std::string scheme, host; // lower case; the host as the engine serializes it (punycode)
    int port = 0;             // 0: the scheme's own
    std::string path;         // with the query, without the fragment
    std::string fragment;
};
std::optional<StrictAddress> ReadAddress(std::string_view url);

enum class Match { Any, Site, Pattern, Contains };
const char* MatchName(Match); // "any", "site", "pattern", "contains"
enum class Target { Default, Tab, Window, PrivateWindow, SmallWindow };
const char* TargetName(Target); // "default", "tab", "window", "private", "small"

struct Rule {
    bool enabled = true;
    // The application the link comes from: its signature, desktop entry or
    // package name, without case; empty for any. Only where the system says.
    std::string source;
    Match match = Match::Site;
    // Site: a host, its subdomains count too. Pattern: host/path with "*"
    // ("*.example.com/docs/*"). Contains: text in the address without its
    // scheme.
    std::string text;
    // Also for links followed in pages, not only from other applications.
    bool pages = false;
    Target target = Target::Tab;
    // Where in a tab or window: at most one profile, and a container or
    // space by name in it.
    std::string profile, container, space;
    bool operator==(const Rule&) const = default;
};
// "old.reddit.com" for "www.reddit.com": the host changes, the rest stays.
struct HostRewrite {
    bool enabled = true;
    std::string from, to;
    bool operator==(const HostRewrite&) const = default;
};
struct Rules {
    std::vector<Rule> rules; // the first that matches decides
    // Where links from other applications go that no rule catches.
    Rule fallback = { true, {}, Match::Any, {}, false, Target::Default, {}, {}, {} };
    std::vector<HostRewrite> rewrites;
    bool operator==(const Rules&) const = default;
    bool Empty() const { return rules.empty() && rewrites.empty() && fallback.target == Target::Default; }
};
constexpr size_t kMaxRules = 100, kMaxRewrites = 100, kMaxText = 2048;

// Why a rule cannot be saved, in words for its editor; empty when it can.
std::string Problem(const Rule&);
std::string Problem(const HostRewrite&);
// The rule as it is kept: trimmed, hosts lower case without "www.".
Rule Cleaned(Rule);
HostRewrite Cleaned(HostRewrite);

struct Link {
    std::string url;
    std::string source;
    bool external = true;
};
struct Decision {
    Target target = Target::Default;
    std::string profile, container, space;
    // Which rule: its index, -1 for the fallback, -2 for none.
    int rule = -2;
};
bool Matches(const Rule&, const Link&);
Decision Route(const Rules&, const Link&);
// The address to load instead, or nullopt. Never twice in a row: a result
// another rewrite would change is left as it is.
std::optional<std::string> Rewrite(const Rules&, std::string_view url);
// For Test a Link: "Rule 2 (example.com): container Work" and so on.
std::string Explain(const Rules&, const Link&);

nlohmann::json ToJson(const Rules&);
// Unusable rules are dropped, unknown fields ignored.
Rules FromJson(const nlohmann::json&);

} // namespace summit::routing
