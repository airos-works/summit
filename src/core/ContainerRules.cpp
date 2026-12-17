#include "ContainerRules.h"
#include "PrivacyStats.h"
#include "Profile.h"
#include <algorithm>

namespace summit {

std::string ContainerRuleHost(std::string_view input)
{
    return CrossSiteCookieSite(std::string(input));
}

std::string ContainerRuleSite(std::string_view url)
{
    if (!url.starts_with("http://") && !url.starts_with("https://")) return {};
    auto site = RegistrableDomain(url);
    return site.empty() ? std::string() : ContainerRuleHost(site);
}

std::optional<uint32_t> ContainerForHost(const std::vector<ContainerRule>& rules, std::string_view input)
{
    const auto host = ContainerRuleHost(input);
    if (host.empty() || rules.empty()) return std::nullopt;
    // The longest match: the host itself, then each domain it is under.
    std::string_view name = host;
    while (!name.empty()) {
        for (const auto& rule : rules)
            if (rule.container && rule.host == name) return rule.container;
        const auto dot = name.find('.');
        if (dot == std::string_view::npos) break;
        name.remove_prefix(dot + 1);
    }
    return std::nullopt;
}

bool SetContainerRule(std::vector<ContainerRule>& rules, std::string_view input, uint32_t container)
{
    const auto host = ContainerRuleHost(input);
    if (host.empty()) return false;
    auto found = std::find_if(rules.begin(), rules.end(), [&](const ContainerRule& rule) { return rule.host == host; });
    if (!container) {
        if (found == rules.end()) return false;
        rules.erase(found);
        return true;
    }
    if (found != rules.end()) {
        if (found->container == container) return false;
        found->container = container;
        return true;
    }
    rules.push_back({ host, container });
    return true;
}

size_t PruneContainerRules(std::vector<ContainerRule>& rules, const std::set<uint32_t>& existing)
{
    const auto before = rules.size();
    std::erase_if(rules, [&](const ContainerRule& rule) { return !existing.count(rule.container); });
    return before - rules.size();
}

std::vector<std::string> ContainerRuleHosts(const std::vector<ContainerRule>& rules, uint32_t container)
{
    std::vector<std::string> hosts;
    for (const auto& rule : rules)
        if (rule.container == container) hosts.push_back(rule.host);
    std::sort(hosts.begin(), hosts.end());
    return hosts;
}

ContainerRoute RouteContainerNavigation(const std::vector<ContainerRule>& rules, const ContainerNavigation& navigation)
{
    ContainerRoute route;
    if (rules.empty() || navigation.privateTab) return route;
    const std::string_view url = navigation.url;
    if (!url.starts_with("http://") && !url.starts_with("https://")) return route;
    const auto container = ContainerForHost(rules, url);
    // A site without a rule stays in the tab's container, as links from a
    // container's page do; so does one whose rule names that container.
    if (!container || *container == navigation.tabContainer) return route;
    // A tab a rule (or the user's choice of container) opened keeps its
    // loads until the user navigates in it: its first page, redirects and
    // pages that move on by themselves cannot bounce it on.
    if (navigation.routed) return route;
    route.container = *container;
    route.action = navigation.formSubmission ? ContainerRoute::Action::NotMoved : ContainerRoute::Action::Move;
    return route;
}

namespace {
constexpr const char* kAdjectives[] = { "Amber", "Brave", "Calm", "Clever", "Coral", "Daring", "Eager", "Gentle", "Golden", "Happy",
    "Jolly", "Kind", "Lively", "Lucky", "Merry", "Misty", "Nimble", "Quiet", "Rapid", "Silver", "Sunny", "Swift", "Tidy", "Witty" };
constexpr const char* kNouns[] = { "Badger", "Beaver", "Comet", "Falcon", "Fern", "Finch", "Fox", "Heron", "Koala", "Lark", "Lynx",
    "Maple", "Meadow", "Otter", "Panda", "Pebble", "Pine", "Puffin", "Raven", "River", "Robin", "Swan", "Tiger", "Willow" };
constexpr const char* kColors[] = { "blue", "turquoise", "green", "yellow", "orange", "red", "pink", "purple" };
}

std::string TemporaryContainerName(uint32_t random)
{
    constexpr uint32_t adjectives = std::size(kAdjectives), nouns = std::size(kNouns);
    return std::string(kAdjectives[random % adjectives]) + ' ' + kNouns[(random / adjectives) % nouns];
}

std::string TemporaryContainerColor(uint32_t random)
{
    return kColors[random % std::size(kColors)];
}

std::vector<uint32_t> UnusedTemporaryContainers(const std::vector<uint32_t>& temporary, const std::vector<std::set<uint32_t>>& held,
    const std::vector<std::pair<uint32_t, int64_t>>& made, int64_t now, int64_t graceSeconds)
{
    std::vector<uint32_t> unused;
    for (auto container : temporary) {
        if (std::any_of(held.begin(), held.end(), [&](const std::set<uint32_t>& set) { return set.count(container) > 0; })) continue;
        auto when = std::find_if(made.begin(), made.end(), [&](const auto& entry) { return entry.first == container; });
        if (when != made.end() && now - when->second < graceSeconds) continue;
        unused.push_back(container);
    }
    return unused;
}

} // namespace summit
