#pragma once
#include "InternalPages.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
// Privacy statistics (#342), as Brave's new-tab page and Safari's and
// Vivaldi's Privacy Report show them: what Summit's protections did in the
// last 30 days. Kept in the profile (privacy-stats.json) and nowhere else,
// only for normal windows, and only by registrable domain (RegistrableDomain):
// never a page's or a request's full address. Counts are kept per day (UTC),
// so that Clear History can remove a time range: a range removes every day it
// touches. Shared with Android: no Haiku APIs.
//
// Not thread safe: the application's PrivacyStatsService guards one.
class PrivacyStats {
public:
    static constexpr int kDays = 30;

    // One request the content blocker stopped (blocked, answered with a
    // stand-in, or stopped as an alias of a tracker's host), counted as a
    // tracker or as an ad, of a request type as the engine names it
    // ("script", "image"...; EstimatedBytes). requestURL's registrable domain
    // is the tracker's (for an alias, the tracker's own host, the CNAME), and
    // pageURL's the site it was seen on.
    void RecordBlocked(int64_t now, std::string_view requestURL, std::string_view pageURL, bool tracker, std::string_view type);
    // A cross-site request whose cookies were withheld (cross-site tracking
    // prevention, as Safari's ITP).
    void RecordCookiesRefused(int64_t now, uint32_t count = 1);
    // Tracking parameters removed from an address (#324).
    void RecordParametersStripped(int64_t now, uint32_t count = 1);
    // A page's address upgraded to HTTPS (HTTPS-First, HTTPS-only sites).
    void RecordHttpsUpgrade(int64_t now, uint32_t count = 1);
    // A page, frame or download Safe Browsing stopped (#435).
    void RecordDangerousBlocked(int64_t now, uint32_t count = 1);
    // A script site that read three or more fingerprinting surfaces on a
    // page (#471, the shield's access ledger).
    void RecordFingerprinting(int64_t now, uint32_t count = 1);

    // Drops the days before the last kDays (as of now); true when any went.
    bool Prune(int64_t now);
    // Clear History for a time range: forgets every day that has a moment
    // from since (seconds since the epoch) on; since <= 0 forgets all. True
    // when anything went.
    bool ForgetSince(int64_t since);
    bool ForgetAll();
    // Forget This Site (#426): the site's rows, and the site in the lists of
    // sites each tracker was blocked on. The day totals stay (they name no
    // site). True when anything went.
    bool ForgetSite(const std::string& site);
    bool Empty() const { return fDays.empty(); }

    struct Totals {
        uint64_t trackers = 0, ads = 0, bytesSaved = 0;
        uint64_t cookiesRefused = 0, parametersStripped = 0, httpsUpgrades = 0, dangerousBlocked = 0, fingerprinting = 0;
        uint64_t Blocked() const { return trackers + ads; }
    };
    // The sums of the last days days, today (UTC) included.
    Totals TotalsFor(int64_t now, int days = kDays) const;

    // A tracker's (or ad server's) registrable domain, and on how many sites
    // it was blocked.
    struct TrackerCount {
        std::string domain;
        uint64_t trackers = 0, ads = 0;
        size_t sites = 0;
        uint64_t Blocked() const { return trackers + ads; }
    };
    // Seen on the most sites first, then blocked most often; at most limit.
    std::vector<TrackerCount> TopTrackers(int64_t now, size_t limit, int days = kDays) const;
    // A site, how many trackers (registrable domains) were blocked on it and
    // how many of its requests.
    struct SiteCount {
        std::string site;
        size_t trackers = 0;
        uint64_t blocked = 0;
    };
    // The most trackers first, then the most requests blocked; at most limit.
    std::vector<SiteCount> TopSites(int64_t now, size_t limit, int days = kDays) const;

    // What the Privacy Report shows.
    struct Report {
        Totals totals;
        std::vector<TrackerCount> trackers;
        std::vector<SiteCount> sites;
        // How many trackers and sites there are beyond those listed.
        size_t moreTrackers = 0, moreSites = 0;
        // The first day of the period that has counts (seconds since the
        // epoch, the day's start in UTC); 0 when none has.
        int64_t firstDay = 0;
    };
    Report MakeReport(int64_t now, size_t limit) const;

    // The file's text (see docs/browser-privacy.md for its format).
    std::string ToJSON() const;
    // From a file's text; false (and error) when it is not one: what could
    // be read stays.
    bool FromJSON(std::string_view text, std::string& error);
    // Writes a new file, then renames it over path.
    bool Save(const std::filesystem::path& path, std::string& error) const;
    static bool SaveText(const std::filesystem::path& path, const std::string& text, std::string& error);
    // A missing file is no error: the statistics start empty.
    bool Load(const std::filesystem::path& path, std::string& error);

private:
    struct Domain {
        uint64_t trackers = 0, ads = 0;
        std::set<std::string> sites;
    };
    struct Site {
        uint64_t trackers = 0, ads = 0;
    };
    struct Day {
        uint64_t trackers = 0, ads = 0, bytesSaved = 0;
        uint64_t cookiesRefused = 0, parametersStripped = 0, httpsUpgrades = 0, dangerousBlocked = 0, fingerprinting = 0;
        std::map<std::string, Domain> blocked;
        std::map<std::string, Site> sites;
    };
    Day& DayOf(int64_t now);
    // The days counted for the last days days.
    template<typename Function> void ForEachDay(int64_t now, int days, Function&&) const;
    // Days since the epoch (UTC).
    std::map<int64_t, Day> fDays;
};

// The registrable domain ("eTLD+1") of a URL or host name: "www.google-analytics.com"
// and "region1.google-analytics.com" are "google-analytics.com",
// "news.bbc.co.uk" is "bbc.co.uk", "user.github.io" stays itself. Summit has
// no public suffix list on the application's side: this knows the common
// two-label suffixes (second-level names of country domains such as co.uk,
// com.au, ne.jp, and hosting suffixes such as github.io, cloudfront.net).
// IP addresses are kept whole. A dot at the end of the name is left out.
// Empty when there is no usable host.
std::string RegistrableDomain(std::string_view urlOrHost);

// The estimated size of a blocked request's response, by the engine's type
// name: script 30 KB, image 15 KB, media 300 KB, document and
// child-document 60 KB, style-sheet 10 KB, font 25 KB, anything else (fetch,
// ping, websocket, other) 2 KB. Rough medians of third-party resources;
// blocked responses' real sizes are never known.
uint64_t EstimatedBytes(std::string_view type);
// "1,234".
std::string FormatCount(uint64_t);
// "850 KB", "12 MB", "3.4 MB", "1.2 GB".
std::string FormatBytes(uint64_t);

// The Privacy Report, a built-in page like History (InternalPages.h), and
// its links: summit-privacy:ACTION?token=TOKEN, which the browser takes only
// from its own pages ("report" from the start page; "hide" and "show" switch
// the start page's card).
constexpr const char* kPrivacyReportPage = "summit:privacy-report";
constexpr const char* kPrivacyPageScheme = "summit-privacy";
struct PrivacyPageLink {
    std::string action; // report, hide or show
    std::string token;
};
std::optional<PrivacyPageLink> ParsePrivacyPageLink(std::string_view url);
// icons gives the sites' favicons (may be empty). shownOnStartPage chooses
// the link at the end (hide from or show on the start page); an empty token
// leaves it out.
std::string RenderPrivacyReportPage(const PrivacyStats::Report&, int64_t now, const IconSource& icons,
    const std::string& token, bool shownOnStartPage);
// The start page's card: "In the last 30 days Summit blocked N trackers and M
// ads, saving about X", with links to the report and to hide the card.
std::string RenderPrivacyStatsCard(const PrivacyStats::Totals&, const std::string& token);
// The start page with the card where it has <!--summit:privacy-stats-->
// (else before its first <h2>, else at the start of <main>).
std::string InsertPrivacyStatsCard(const std::string& startPage, const std::string& card);
}
