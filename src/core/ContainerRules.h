#pragma once
// Containers the browser manages itself (#634, #635): website rules that keep
// a site in a container, temporary containers, and the container new tabs
// open in. The containers themselves are the engine's (Firefox's
// contextualIdentities: BWebKitContext::GetContainers, CreateContainer, ...);
// these are the rules every front end shares.
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

// "Always open this site in": a host name (covering its subdomains) and the
// container its pages open in.
struct ContainerRule {
    std::string host;
    uint32_t container = 0;
    // The container's name as last seen here (ResolveContainerRules()). A
    // synced rule names its container by it, as identifiers are a device's
    // own (#683). With container 0 the rule came from another device and
    // waits for a container of that name; it does nothing until then.
    std::string name;
    bool operator==(const ContainerRule&) const = default;
};
// The host a rule takes from what the user typed or a page's address
// ("https://www.Example.com/x" -> "example.com"); empty when unusable.
std::string ContainerRuleHost(std::string_view input);
// The host "Always Open This Site in" remembers for a page: its registrable
// domain, so that www., m. and the other subdomains go along.
std::string ContainerRuleSite(std::string_view url);
// The container for host: the rule of the longest host it is, or is under
// ("mail.example.com" matches "example.com" and, before it,
// "mail.example.com"). None when no rule matches.
std::optional<uint32_t> ContainerForHost(const std::vector<ContainerRule>&, std::string_view host);
// Sets host's rule (container != 0) or removes it (0). False when nothing
// changed or the host is not usable.
bool SetContainerRule(std::vector<ContainerRule>&, std::string_view host, uint32_t container);
// A container that lasts (not a temporary one): its identifier and name.
struct NamedContainer {
    uint32_t id = 0;
    std::string name;
};
// Gives every rule its container's present name, and a waiting rule the
// (first) container of the name it waits for. Front ends call it with their
// containers when these or the rules changed. True when a rule changed.
bool ResolveContainerRules(std::vector<ContainerRule>&, const std::vector<NamedContainer>&);
// What a sync brought (merged: hosts and names, no identifiers) as this
// device's rules: a rule that did not change keeps its container and its
// place, another gets the container a local rule knows by that name, or
// waits. Local rules without a name yet are kept.
std::vector<ContainerRule> MergeContainerRules(const std::vector<ContainerRule>& local, const std::vector<ContainerRule>& merged);
// The waiting rules' hosts, sorted, by the name they wait for.
std::map<std::string, std::vector<std::string>> WaitingContainerRules(const std::vector<ContainerRule>&);
constexpr size_t kMaxContainerNameLength = 1024;
// Removes the rules of containers that are gone; how many went. Waiting
// rules stay.
size_t PruneContainerRules(std::vector<ContainerRule>&, const std::set<uint32_t>& existing);
// The hosts that open in container, sorted.
std::vector<std::string> ContainerRuleHosts(const std::vector<ContainerRule>&, uint32_t container);

// A top-level navigation as the browser sees it before its request is made.
struct ContainerNavigation {
    std::string url;
    // The tab's container (0: none).
    uint32_t tabContainer = 0;
    // A server redirect of the navigation.
    bool redirect = false;
    // A form submission (POST or GET): never moved, its data would be lost
    // or sent again without the user knowing.
    bool formSubmission = false;
    // The user started it: typed, a bookmark, another application, a click
    // or key press. A page moving on by itself is not.
    bool userStarted = false;
    // The front end's move-once state says it stays: the tab was opened by
    // a rule (or in a container the user chose for it), and this is its
    // first load, a redirect or the page moving on by itself, before the
    // user started a navigation in it. So two rules that send a site back
    // and forth (redirects, scripts) move a navigation once.
    bool routed = false;
    // Private, Tor and off-the-record tabs have no containers.
    bool privateTab = false;
};
// What a rule does with a navigation.
struct ContainerRoute {
    enum class Action { Stay, Move, NotMoved };
    // Stay: no rule names another container. Move: open url in a new tab of
    // container instead. NotMoved: a rule names container but the
    // navigation is a form submission; the browser says so and offers to
    // open the address there (as a new GET).
    Action action = Action::Stay;
    uint32_t container = 0;
};
ContainerRoute RouteContainerNavigation(const std::vector<ContainerRule>&, const ContainerNavigation&);

// A random two-word name for a temporary container ("Amber Otter"), Firefox's
// colour names for it (never "toolbar", the grey of no container) and its
// icon. index chooses: the caller passes random numbers.
std::string TemporaryContainerName(uint32_t random);
std::string TemporaryContainerColor(uint32_t random);
constexpr const char* kTemporaryContainerIcon = "circle";

// Preferences › Containers › New tabs open in (#634): kNewTabsNoContainer,
// kNewTabsTemporary, or a container's identifier.
constexpr int64_t kNewTabsNoContainer = 0;
constexpr int64_t kNewTabsTemporary = -1;

// The temporary containers no tab and no closed tab holds any more: held is
// every holder's set (open tabs and Reopen Closed Tab entries of every
// window). A container made less than graceSeconds ago is kept (its first
// tab may still be on its way).
std::vector<uint32_t> UnusedTemporaryContainers(const std::vector<uint32_t>& temporary, const std::vector<std::set<uint32_t>>& held,
    const std::vector<std::pair<uint32_t, int64_t>>& made, int64_t now, int64_t graceSeconds);

} // namespace summit
