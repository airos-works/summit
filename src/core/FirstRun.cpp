#include "FirstRun.h"
#include "OwnConnections.h"
#include <algorithm>

namespace summit::firstrun {
namespace {
const std::vector<Level> kLevels {
    {"standard", "Standard",
        "Blocks trackers and ads from other sites, hides cookie notices and adds noise to fingerprinting. Recommended."},
    {"aggressive", "Strict", "Also blocks a site's own trackers and hides more. A few sites may not work until you lower it for them."},
    {"off", "Off", "No blocking and no fingerprinting protection. Pages load everything they ask for."},
};
const std::vector<PasswordManager> kManagers {
    {"1password", "1Password", "https://chromewebstore.google.com/detail/aeblfdkhhhdcdjpifhhbdiojplfjncoa"},
    {"bitwarden", "Bitwarden", "https://chromewebstore.google.com/detail/nngceckbapebfimnlniiiahkandclblb"},
};
}

Choices Recommended(const Profile& profile)
{
    Choices choices;
    choices.ownConnections = profile.services.enabled;
    choices.ownConnectionsOff = profile.services.off;
    choices.searchEngine = profile.searchEngine;
    choices.contentBlocking = profile.contentBlocking;
    choices.fingerprintingProtection = profile.fingerprintingProtection;
    choices.passwords = profile.savePasswords ? "summit" : "none";
    return choices;
}

bool Apply(Profile& profile, const Choices& choices)
{
    bool changed = !profile.setupDone;
    profile.setupDone = true;
    auto set = [&](auto& field, const auto& value) {
        if (field == value) return;
        field = value;
        changed = true;
    };
    set(profile.services.enabled, choices.ownConnections);
    std::set<std::string> off;
    for (const auto& id : choices.ownConnectionsOff)
        if (const auto* connection = FindOwnConnection(id); connection && connection->switchable) off.insert(id);
    set(profile.services.off, off);
    // Every connection there is was shown: none waits for an answer.
    set(profile.services.acceptedSchema, std::max(profile.services.acceptedSchema, kOwnConnectionsSchema));
    if (!choices.searchEngine.empty() && choices.searchEngine != profile.searchEngine)
        changed = profile.ChooseSearchEngine(choices.searchEngine) || changed;
    if (std::any_of(kLevels.begin(), kLevels.end(), [&](const Level& level) { return level.id == choices.contentBlocking; }))
        set(profile.contentBlocking, choices.contentBlocking);
    set(profile.fingerprintingProtection, choices.fingerprintingProtection);
    set(profile.savePasswords, choices.passwords == "summit");
    return changed;
}

const std::vector<Level>& Levels()
{
    return kLevels;
}

std::string_view EngineBlurb(std::string_view id)
{
    if (id == "duckduckgo") return "Keeps no search history and shows the same results to everyone; ads by keyword only.";
    if (id == "google") return "The largest index; searches are kept with your Google account when you are signed in.";
    if (id == "bing") return "Microsoft's index; searches are kept with your Microsoft account when you are signed in.";
    return {};
}

std::vector<std::string> EngineOrder(const std::vector<std::string>& available)
{
    std::vector<std::string> order;
    for (std::string_view first : { "duckduckgo" })
        if (std::find(available.begin(), available.end(), first) != available.end()) order.emplace_back(first);
    for (const auto& id : available)
        if (std::find(order.begin(), order.end(), id) == order.end()) order.push_back(id);
    return order;
}

const std::vector<PasswordManager>& PasswordManagers()
{
    return kManagers;
}

std::string SkipReason(const Profile& profile, const Start& start)
{
    if (profile.setupDone) return "done";
    if (start.noFirstRun) return "--no-first-run";
    if (start.automation) return "automation";
    if (start.mcp || profile.mcpEnabled) return "mcp";
    if (start.privateOnly) return "private";
    return {};
}
}
