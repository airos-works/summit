#include "FrequentSites.h"

#include "HistoryVisits.h"
#include "SiteDefaults.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace summit {

std::vector<FrequentSite> FrequentSites(const std::vector<PageRecord>& history, int64_t now, size_t limit)
{
    constexpr double kDay = 24 * 3600, kDays = 30, kHalfLife = 7;
    struct Site {
        double score = 0, best = 0;
        int visits = 0;
        const PageRecord* page = nullptr;
        const PageRecord* front = nullptr;
    };
    std::map<std::string, Site> sites;
    for (const auto& page : history) {
        double score = 0;
        int visits = 0;
        for (const int64_t time : HistoryVisitTimes(page)) {
            const double age = std::max(0.0, (double(now) - double(time) / 1e6) / kDay);
            if (age > kDays) continue;
            score += std::exp2(-age / kHalfLife);
            ++visits;
        }
        if (!visits) continue;
        auto host = MuteSiteName(page.url);
        if (host.empty()) continue;
        // "https://host/", with nothing after it.
        const auto start = page.url.find("//") + 2;
        const auto slash = page.url.find_first_of("/?#", start);
        const bool front = slash == std::string::npos || (page.url[slash] == '/' && slash + 1 == page.url.size());
        auto& site = sites[std::move(host)];
        site.score += score;
        site.visits += visits;
        if (score > site.best) {
            site.best = score;
            site.page = &page;
        }
        if (front && (!site.front || page.visited > site.front->visited)) site.front = &page;
    }
    std::vector<std::pair<double, FrequentSite>> ranked;
    for (const auto& [host, site] : sites) {
        if (site.visits < 2) continue;
        const auto& page = site.front ? *site.front : *site.page;
        ranked.push_back({site.score, {host, site.front && !page.title.empty() ? page.title : host, page.url}});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<FrequentSite> result;
    for (auto& [score, site] : ranked) {
        if (result.size() >= limit) break;
        result.push_back(std::move(site));
    }
    return result;
}

} // namespace summit
