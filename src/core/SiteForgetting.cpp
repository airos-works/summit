#include "SiteForgetting.h"
#include "PrivacyStats.h"
#include <algorithm>
#include <limits>

namespace summit::forgetting {

std::vector<std::string> ClosedSites::Due(int64_t now)
{
    std::vector<std::string> due;
    for (auto it = fClosed.begin(); it != fClosed.end();) {
        if (now - it->second >= kGraceSeconds) {
            due.push_back(it->first);
            it = fClosed.erase(it);
        } else
            ++it;
    }
    return due;
}

int64_t ClosedSites::NextDue() const
{
    int64_t next = 0;
    for (const auto& [site, closed] : fClosed)
        if (!next || closed + kGraceSeconds < next) next = closed + kGraceSeconds;
    return next;
}

bool Bounces::Record(const std::string& site, int64_t now)
{
    if (site.empty() || fInteracted.count(site)) return false;
    return fWaiting.emplace(site, now).second;
}

void Bounces::Interacted(const std::string& site, int64_t now)
{
    if (site.empty()) return;
    fWaiting.erase(site);
    fInteracted[site] = now;
}

std::vector<std::string> Bounces::Due(int64_t now) const
{
    std::vector<std::pair<int64_t, std::string>> due;
    for (const auto& [site, seen] : fWaiting)
        if (now - seen >= kGraceSeconds) due.emplace_back(seen, site);
    std::sort(due.begin(), due.end());
    std::vector<std::string> sites;
    for (auto& [seen, site] : due) sites.push_back(std::move(site));
    return sites;
}

void Bounces::Expire(int64_t now)
{
    std::erase_if(fInteracted, [&](const auto& entry) { return now - entry.second > kInteractionSeconds; });
    // A site waiting for a week was never forgotten (no data to remove, or
    // the browser was rarely run): no need to keep it.
    std::erase_if(fWaiting, [&](const auto& entry) { return now - entry.second > 7 * 24 * 3600; });
}

nlohmann::json Bounces::ToJSON() const
{
    return { { "waiting", fWaiting }, { "interacted", fInteracted } };
}

Bounces Bounces::FromJSON(const nlohmann::json& value)
{
    Bounces bounces;
    if (!value.is_object()) return bounces;
    for (auto [key, map] : { std::pair { "waiting", &bounces.fWaiting }, std::pair { "interacted", &bounces.fInteracted } }) {
        const auto found = value.find(key);
        if (found == value.end() || !found->is_object() || found->size() > 100000) continue;
        for (const auto& [site, time] : found->items())
            if (time.is_number_integer() && !site.empty()) (*map)[site] = time.get<int64_t>();
    }
    return bounces;
}

uint32_t QuitDataTypes(const std::set<std::string>& choices)
{
    // B_WEBKIT_DATA_* (WebKitEmbedding.h), without the engine's header.
    constexpr uint32_t cookies = 1 << 0, cache = 1 << 1, localStorage = 1 << 2, indexedDB = 1 << 3, serviceWorkers = 1 << 4,
        trackingRecords = 1 << 5;
    uint32_t types = 0;
    if (choices.count("cache")) types |= cache;
    if (choices.count("cookies")) types |= cookies | localStorage | indexedDB | serviceWorkers | trackingRecords;
    // Tracking prevention's records of the sites visited (#424).
    if (choices.count("history")) types |= trackingRecords;
    return types;
}

std::vector<std::string> SitesToClear(const std::vector<std::string>& sitesWithData, const std::set<std::string>& kept)
{
    std::vector<std::string> sites;
    for (const auto& site : sitesWithData) {
        std::string domain = RegistrableDomain(site);
        if (domain.empty()) domain = site;
        if (!kept.count(domain) && !kept.count(site)) sites.push_back(site);
    }
    return sites;
}

} // namespace summit::forgetting
