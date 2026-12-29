#if SUMMIT_MODERN_WEBKIT
#include "LinkRouter.h"

#include "Containers.h"
#include "LinkPrivacyService.h"
#include "Profiles.h"
#include <Application.h>
#include <Roster.h>
#include <algorithm>
#include <mutex>
#include <strings.h>
#include <unistd.h>

namespace summit {
namespace {
std::mutex sLock;
std::shared_ptr<const routing::Rules> sRules = std::make_shared<routing::Rules>();
std::vector<SpaceEntry> sSpaces;

bool SameName(const std::string& one, const std::string& other)
{
    return !strcasecmp(one.c_str(), other.c_str());
}
}

void SetLinkRules(routing::Rules rules, std::vector<SpaceEntry> spaces)
{
    auto fresh = std::make_shared<const routing::Rules>(std::move(rules));
    std::lock_guard lock(sLock);
    sRules = std::move(fresh);
    sSpaces = std::move(spaces);
}

std::shared_ptr<const routing::Rules> LinkRules()
{
    std::lock_guard lock(sLock);
    return sRules;
}

std::string WithoutRedirector(const std::string& url)
{
    if (auto rules = LinkPrivacyService::Shared().Rules())
        if (auto next = rules->Debounce(url, false)) return *next;
    return url;
}

std::optional<LinkPlace> PlaceOfLink(const std::string& url, const std::string& source, bool external)
{
    const auto rules = LinkRules();
    if (rules->rules.empty() && (!external || rules->fallback.target == routing::Target::Default)) return std::nullopt;
    const auto decision = routing::Route(*rules, { WithoutRedirector(url), source, external });
    // "As usual" with a place named is a tab there.
    const bool named = !decision.profile.empty() || !decision.container.empty() || !decision.space.empty();
    if (decision.target == routing::Target::Default && !named) return std::nullopt;
    LinkPlace place;
    place.target = decision.target == routing::Target::Default ? routing::Target::Tab : decision.target;
    if (!decision.profile.empty()) {
        const auto profiles = KnownProfiles();
        const auto found = std::find_if(profiles.entries.begin(), profiles.entries.end(), [&](const auto& entry) { return SameName(entry.name, decision.profile); });
        // A link meant for a private window never opens in an ordinary one.
        if (found == profiles.entries.end() && place.target == routing::Target::PrivateWindow) return place;
        if (found == profiles.entries.end()) return std::nullopt;
        if (found->id != CurrentProfileID()) {
            // Its containers and spaces are its own Summit's business.
            place.profile = found->id;
            return place;
        }
    }
    if (place.target != routing::Target::PrivateWindow && !decision.container.empty()) {
        for (const auto& container : Containers::Shared().List())
            if (!container.temporary && SameName(container.name, decision.container)) { place.container = container.id; break; }
        if (!place.container) return std::nullopt;
    }
    if (!decision.space.empty() && (place.target == routing::Target::Tab || place.target == routing::Target::Window)) {
        std::lock_guard lock(sLock);
        const auto found = std::find_if(sSpaces.begin(), sSpaces.end(), [&](const auto& entry) { return SameName(entry.space.name, decision.space); });
        if (found == sSpaces.end()) return std::nullopt;
        place.space = found->id;
    }
    return place;
}

bool RoutesPageLink(const char* url, const char* page)
{
    return url && page && PlaceOfLink(url, {}, false).has_value();
}

std::string StartingApplication()
{
    app_info info;
    if (be_roster->GetRunningAppInfo(getppid(), &info) != B_OK || !*info.signature) return {};
    std::string signature = info.signature;
    std::transform(signature.begin(), signature.end(), signature.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    app_info own;
    if (be_app && be_app->GetAppInfo(&own) == B_OK && !strcasecmp(own.signature, info.signature)) return {};
    return signature;
}

} // namespace summit
#endif
