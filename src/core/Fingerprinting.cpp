#include "core/Fingerprinting.h"

#include "core/Profile.h"

#include <algorithm>
#include <cctype>

namespace summit::fingerprinting {

static bool IsSite(const std::string& site)
{
    if (site.empty() || site.size() > 253 || site.find('.') == std::string::npos) return false;
    if (site.front() == '.' || site.back() == '.' || site.find("..") != std::string::npos) return false;
    return std::all_of(site.begin(), site.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '.'; });
}

std::vector<std::string> ParseScriptSites(std::string_view text)
{
    std::vector<std::string> sites;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(start, end - start);
        if (auto comment = line.find('#'); comment != std::string_view::npos) line = line.substr(0, comment);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.remove_prefix(1);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.remove_suffix(1);
        std::string site(line);
        std::transform(site.begin(), site.end(), site.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (IsSite(site) && std::find(sites.begin(), sites.end(), site) == sites.end()) sites.push_back(std::move(site));
        start = end + 1;
    }
    return sites;
}

static int32_t EngineValue(const SiteShieldChoices& choices)
{
    for (const auto& [policy, value] : ShieldSitePolicies(choices))
        if (policy == "fingerprinting") return value;
    return -1;
}

std::vector<std::pair<std::string, int32_t>> SitePolicies(const Profile& profile)
{
    std::vector<std::pair<std::string, int32_t>> policies {{"*", profile.fingerprintingProtection ? 1 : 0}};
    for (const auto& site : profile.ShieldSites())
        if (EngineValue(profile.ShieldChoices(site)) == 0) policies.emplace_back(site, 0);
    return policies;
}

std::pair<std::string, int32_t> SetSiteOff(Profile& profile, const std::string& url, bool off)
{
    // Only http(s) pages are protected.
    const bool web = url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
    const std::string site = web ? CrossSiteCookieSite(url) : std::string();
    if (site.empty()) return {};
    auto choices = profile.ShieldChoices(site);
    ApplyShieldChange(choices, "fingerprinting", off ? 0 : -1);
    profile.SetShieldChoices(site, choices);
    return {site, EngineValue(choices)};
}

} // namespace summit::fingerprinting
