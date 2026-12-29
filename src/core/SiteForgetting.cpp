#include "SiteForgetting.h"
#include "HistoryVisits.h"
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
    if (site.empty() || InteractedWith(site)) return false;
    return fWaiting.emplace(site, now).second;
}

bool Bounces::InteractedWith(const std::string& site) const { return fInteracted.count(RegistrableDomain(site)) > 0; }

void Bounces::Interacted(const std::string& site, int64_t now)
{
    const auto domain = RegistrableDomain(site);
    if (domain.empty()) return;
    std::erase_if(fWaiting, [&](const auto& entry) { return RegistrableDomain(entry.first) == domain; });
    auto& latest = fInteracted[domain];
    latest = std::max(latest, now);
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

void Bounces::Remove(const std::string& site)
{
    const auto domain = RegistrableDomain(site);
    std::erase_if(fWaiting, [&](const auto& entry) { return RegistrableDomain(entry.first) == domain; });
    fInteracted.erase(domain);
}

void Bounces::ClearSince(int64_t since, const std::set<std::string>& withData, int64_t usedAt)
{
    std::set<std::string> used;
    for (const auto& site : withData)
        if (InteractedWith(site)) used.insert(RegistrableDomain(site));
    ClearSince(since);
    for (const auto& site : used) fInteracted.emplace(site, usedAt);
}
void Bounces::ClearSince(int64_t since)
{
    const auto recorded = [since](const auto& entry) { return entry.second >= since; };
    std::erase_if(fWaiting, recorded);
    std::erase_if(fInteracted, recorded);
}

std::vector<std::string> Bounces::DueUnused(int64_t now, const std::set<std::string>& used)
{
    auto due = Due(now);
    if (due.empty()) return due;
    std::set<std::string> domains;
    for (const auto& host : used) domains.insert(RegistrableDomain(host));
    std::erase_if(due, [&](const auto& site) {
        if (!domains.count(RegistrableDomain(site))) return false;
        Interacted(site, now);
        return true;
    });
    return due;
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
    std::map<std::string, int64_t> interacted;
    for (const auto& [host, time] : bounces.fInteracted) {
        const auto domain = RegistrableDomain(host);
        if (domain.empty()) continue;
        auto& latest = interacted[domain];
        latest = std::max(latest, time);
    }
    bounces.fInteracted = std::move(interacted);
    std::erase_if(bounces.fWaiting, [&](const auto& entry) { return bounces.InteractedWith(entry.first); });
    return bounces;
}

void Bounces::HostsToSites(const std::set<std::string>& visited)
{
    std::map<std::string, int64_t> waiting;
    for (const auto& [host, time] : fWaiting) {
        const auto site = RegistrableDomain(host);
        if (site.empty() || (site != host && visited.count(site))) continue;
        const auto [entry, added] = waiting.emplace(site, time);
        if (!added) entry->second = std::min(entry->second, time);
    }
    fWaiting = std::move(waiting);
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

void SiteUse::At(int64_t time)
{
    if (time <= 0) {
        unknown = true;
        return;
    }
    first = first ? std::min(first, time) : time;
    last = std::max(last, time);
}

SiteUses UsesOf(const std::vector<PageRecord>& history)
{
    SiteUses uses;
    AddUsesOf(uses, history);
    return uses;
}

void AddUsesOf(SiteUses& uses, const std::vector<PageRecord>& history)
{
    for (const auto& page : history) {
        const auto site = RegistrableDomain(page.url);
        if (site.empty()) continue;
        auto& use = uses[site];
        const auto times = HistoryVisitTimes(page);
        for (const auto time : times) use.At(time / 1000000);
        // Saved before visits were timed; or visited so often that not every
        // visit's time was kept.
        if (times.empty() || (times.size() >= kRecentHistoryVisits && HistoryVisitCount(page) > int(times.size()))) use.At(0);
    }
}

std::vector<std::string> SitesToClearSince(const SiteUses& uses, int64_t since, bool usedBeforeToo, const std::set<std::string>& kept)
{
    std::set<std::string> stay;
    for (const auto& host : kept) {
        const auto site = RegistrableDomain(host);
        stay.insert(site.empty() ? host : site);
    }
    std::vector<std::string> sites;
    for (const auto& [site, use] : uses) {
        if (site.empty() || stay.contains(site)) continue;
        const bool firstWithin = !use.unknown && use.first >= since && use.first > 0;
        const bool nothingKnown = !use.unknown && !use.last;
        if (firstWithin || (usedBeforeToo && (use.last >= since || nothingKnown))) sites.push_back(site);
    }
    return sites;
}

bool ClearsPermission(const std::vector<std::string>& sites, std::string_view origin)
{
    const auto space = origin.find(' ');
    auto selected = [&](std::string_view part) {
        return !part.empty() && std::binary_search(sites.begin(), sites.end(), RegistrableDomain(part));
    };
    return selected(origin.substr(0, space)) || (space != std::string_view::npos && selected(origin.substr(space + 1)));
}

} // namespace summit::forgetting
