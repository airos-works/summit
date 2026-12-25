#include "PrivacyStats.h"
#include "Wording.h"
#include "TimeCompat.h"
#include "Address.h"
#include "Profile.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

namespace summit {
namespace {
constexpr int64_t kSecondsPerDay = 86400;
// A day's lists stay bounded however busy it was (the totals still count):
// a crawler-like day must not make the file megabytes long.
constexpr size_t kMaxDomainsPerDay = 5000;
constexpr size_t kMaxSitesPerDay = 5000;
constexpr size_t kMaxSitesPerDomain = 2000;
// Older Summits' files are read; a newer one's too, as far as it is understood.
constexpr int kVersion = 1;

int64_t DayIndex(int64_t seconds)
{
    return seconds >= 0 ? seconds / kSecondsPerDay : (seconds - kSecondsPerDay + 1) / kSecondsPerDay;
}

// Second-level names that countries' registries give out below their
// country domain (example.co.uk, example.com.au, example.ne.jp).
bool CountrySecondLevel(std::string_view label)
{
    static const char* names[] = { "ac", "co", "com", "edu", "go", "gob", "gov", "ltd", "mil", "ne", "net", "nhs", "nom",
        "or", "org", "plc", "sch" };
    return std::any_of(std::begin(names), std::end(names), [&](const char* name) { return label == name; });
}

// Hosting domains whose customers each have their own site below them, as
// the public suffix list has them.
bool HostingSuffix(std::string_view suffix)
{
    static const char* names[] = { "amazonaws.com", "appspot.com", "azureedge.net", "azurewebsites.net", "blogspot.com",
        "cloudfront.net", "firebaseapp.com", "github.io", "gitlab.io", "herokuapp.com", "myshopify.com", "netlify.app",
        "pages.dev", "vercel.app", "web.app", "workers.dev" };
    return std::any_of(std::begin(names), std::end(names), [&](const char* name) { return suffix == name; });
}

uint64_t Count(const nlohmann::json& object, const char* name)
{
    const auto found = object.find(name);
    if (found == object.end()) return 0;
    if (found->is_number_unsigned()) return found->get<uint64_t>();
    if (found->is_number_integer() && found->get<int64_t>() > 0) return uint64_t(found->get<int64_t>());
    return 0;
}

std::string Plural(uint64_t count, const char* one, const char* many)
{
    return FormatCount(count) + " " + (count == 1 ? one : many);
}

std::string DateText(int64_t seconds)
{
    static const char* months[] = { "January", "February", "March", "April", "May", "June", "July",
        "August", "September", "October", "November", "December" };
    const std::time_t time = static_cast<std::time_t>(seconds);
    std::tm day {};
    gmtime_r(&time, &day);
    return std::to_string(day.tm_mday) + " " + months[day.tm_mon % 12] + " " + std::to_string(day.tm_year + 1900);
}

std::string PageLink(const char* action, const std::string& token)
{
    return EscapeHTML(std::string(kPrivacyPageScheme) + ":" + action + "?token=" + BookmarkPageToken(token));
}

// A site's favicon when the browser has one (only data: images, so that the
// page loads nothing), else its first letter.
std::string IconFor(const std::string& name, const IconSource& icons)
{
    const std::string image = icons ? icons("https://" + name + "/") : std::string();
    if (image.rfind("data:image/", 0) == 0 && image.find_first_of("\"'()\\<> ") == std::string::npos)
        return "<span class=\"icon\" style=\"background-image:url(" + image + ")\"></span>";
    char letter = '*';
    for (char c : name) if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) { letter = c; break; }
    if (letter >= 'a' && letter <= 'z') letter = char(letter - 'a' + 'A');
    return std::string("<span class=\"icon letter\">") + letter + "</span>";
}

const char* kReportStyle = R"(<style>
*{box-sizing:border-box}
body{margin:0;color:#243f36;font:14px/1.45 system-ui,sans-serif;background:#f9fbf8}
main{max-width:880px;margin:auto;padding:36px 40px 48px}
h1{font-size:30px;letter-spacing:-.5px;margin:0 0 4px}
.lead{color:#63766b;margin:0 0 22px}
.tiles{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:12px;margin-bottom:26px}
.tile{background:white;border:1px solid #e2e9e1;border-radius:10px;padding:14px 16px}
.tile b{display:block;font-size:24px;font-weight:600;letter-spacing:-.5px;font-variant-numeric:tabular-nums}
.tile span{color:#63766b;font-size:12px}
section{margin-bottom:22px}
h2{font-size:12px;letter-spacing:1.5px;text-transform:uppercase;color:#71877b;margin:0 0 6px;padding:0 10px}
.list{background:white;border:1px solid #e2e9e1;border-radius:10px;overflow:hidden}
.row{display:flex;align-items:center;gap:12px;padding:8px 12px;border-top:1px solid #eef2ed}
.row:first-child{border-top:0}
.icon{flex:none;width:16px;height:16px;background:center/16px 16px no-repeat}
.letter{border-radius:4px;background:#dfeade;color:#456c51;font-size:10px;font-weight:700;display:grid;place-items:center}
.name{flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.tag{flex:none;font-size:11px;color:#71877b;border:1px solid #dfe7de;border-radius:4px;padding:0 5px}
.count{flex:none;min-width:96px;text-align:right;color:#7b897f;font-size:12px;font-variant-numeric:tabular-nums}
.more{color:#7b897f;font-size:12px;padding:6px 12px}
.empty{color:#63766b;padding:28px 12px;text-align:center}
.note{color:#63766b;font-size:12px;border-top:1px solid #e2e9e1;padding-top:14px;margin-top:28px}
.note a{color:#2f6b55}
</style>
)";

const char* kCardStyle = R"(<style>
.privacy-stats{display:flex;align-items:center;gap:16px;margin:0 0 34px;padding:16px 18px;background:var(--card,#fff);border:1px solid var(--line,#d8dfd9);border-radius:10px}
.privacy-stats svg{flex:none;width:30px;height:30px}
.privacy-stats .shield{fill:var(--teal,#326d69)}
.privacy-stats p{margin:0;flex:1;font-size:14px;line-height:1.5}
.privacy-stats b{font-weight:600;color:var(--deep,#285b58)}
.privacy-stats nav{display:flex;gap:16px;font-size:13px;white-space:nowrap}
.privacy-stats nav a{color:var(--deep,#285b58);text-decoration:underline;text-underline-offset:3px;text-decoration-thickness:1px}
.privacy-stats nav a.hide{color:var(--muted,#546667)}
@media(max-width:700px){.privacy-stats{flex-wrap:wrap}}
</style>
)";
}

PrivacyStats::Day& PrivacyStats::DayOf(int64_t now)
{
    return fDays[DayIndex(now)];
}

void PrivacyStats::RecordBlocked(int64_t now, std::string_view requestURL, std::string_view pageURL, bool tracker,
    std::string_view type)
{
    Day& day = DayOf(now);
    ++(tracker ? day.trackers : day.ads);
    day.bytesSaved += EstimatedBytes(type);
    const std::string domain = RegistrableDomain(requestURL), site = RegistrableDomain(pageURL);
    if (!domain.empty()) {
        auto found = day.blocked.find(domain);
        if (found == day.blocked.end() && day.blocked.size() < kMaxDomainsPerDay) found = day.blocked.emplace(domain, Domain {}).first;
        if (found != day.blocked.end()) {
            ++(tracker ? found->second.trackers : found->second.ads);
            if (!site.empty() && found->second.sites.size() < kMaxSitesPerDomain) found->second.sites.insert(site);
        }
    }
    if (!site.empty()) {
        auto found = day.sites.find(site);
        if (found == day.sites.end() && day.sites.size() < kMaxSitesPerDay) found = day.sites.emplace(site, Site {}).first;
        if (found != day.sites.end()) ++(tracker ? found->second.trackers : found->second.ads);
    }
}

void PrivacyStats::RecordCookiesRefused(int64_t now, uint32_t count)
{
    DayOf(now).cookiesRefused += count;
}

void PrivacyStats::RecordParametersStripped(int64_t now, uint32_t count)
{
    DayOf(now).parametersStripped += count;
}

void PrivacyStats::RecordHttpsUpgrade(int64_t now, uint32_t count)
{
    DayOf(now).httpsUpgrades += count;
}

void PrivacyStats::RecordFingerprinting(int64_t now, uint32_t count)
{
    DayOf(now).fingerprinting += count;
}

void PrivacyStats::RecordDangerousBlocked(int64_t now, uint32_t count)
{
    DayOf(now).dangerousBlocked += count;
}

bool PrivacyStats::Prune(int64_t now)
{
    const auto first = fDays.lower_bound(DayIndex(now) - (kDays - 1));
    if (first == fDays.begin()) return false;
    fDays.erase(fDays.begin(), first);
    return true;
}

bool PrivacyStats::ForgetSince(int64_t since)
{
    if (since <= 0) return ForgetAll();
    // A day goes when any of it is from since on: a range is never kept in part.
    const auto first = fDays.lower_bound(DayIndex(since));
    if (first == fDays.end()) return false;
    fDays.erase(first, fDays.end());
    return true;
}

bool PrivacyStats::ForgetSite(const std::string& site)
{
    if (site.empty()) return false;
    bool changed = false;
    for (auto& [index, day] : fDays) {
        changed |= day.sites.erase(site) > 0;
        changed |= day.blocked.erase(site) > 0;
        for (auto& [domain, entry] : day.blocked) changed |= entry.sites.erase(site) > 0;
    }
    return changed;
}

bool PrivacyStats::ForgetAll()
{
    const bool any = !fDays.empty();
    fDays.clear();
    return any;
}

template<typename Function> void PrivacyStats::ForEachDay(int64_t now, int days, Function&& function) const
{
    // Days after today (a clock set back) are counted too.
    for (auto day = fDays.lower_bound(DayIndex(now) - (std::max(days, 1) - 1)); day != fDays.end(); ++day)
        function(day->first, day->second);
}

PrivacyStats::Totals PrivacyStats::TotalsFor(int64_t now, int days) const
{
    Totals totals;
    ForEachDay(now, days, [&](int64_t, const Day& day) {
        totals.trackers += day.trackers;
        totals.ads += day.ads;
        totals.bytesSaved += day.bytesSaved;
        totals.cookiesRefused += day.cookiesRefused;
        totals.parametersStripped += day.parametersStripped;
        totals.httpsUpgrades += day.httpsUpgrades;
        totals.dangerousBlocked += day.dangerousBlocked;
        totals.fingerprinting += day.fingerprinting;
    });
    return totals;
}

std::vector<PrivacyStats::TrackerCount> PrivacyStats::TopTrackers(int64_t now, size_t limit, int days) const
{
    struct Sum {
        uint64_t trackers = 0, ads = 0;
        std::set<std::string> sites;
    };
    std::map<std::string, Sum> sums;
    ForEachDay(now, days, [&](int64_t, const Day& day) {
        for (const auto& [name, domain] : day.blocked) {
            auto& sum = sums[name];
            sum.trackers += domain.trackers;
            sum.ads += domain.ads;
            sum.sites.insert(domain.sites.begin(), domain.sites.end());
        }
    });
    std::vector<TrackerCount> list;
    list.reserve(sums.size());
    for (const auto& [name, sum] : sums) list.push_back({name, sum.trackers, sum.ads, sum.sites.size()});
    std::stable_sort(list.begin(), list.end(), [](const TrackerCount& a, const TrackerCount& b) {
        return a.sites != b.sites ? a.sites > b.sites : a.Blocked() > b.Blocked();
    });
    if (list.size() > limit) list.resize(limit);
    return list;
}

std::vector<PrivacyStats::SiteCount> PrivacyStats::TopSites(int64_t now, size_t limit, int days) const
{
    struct Sum {
        std::set<std::string> trackers;
        uint64_t blocked = 0;
    };
    std::map<std::string, Sum> sums;
    ForEachDay(now, days, [&](int64_t, const Day& day) {
        for (const auto& [name, site] : day.sites) sums[name].blocked += site.trackers + site.ads;
        for (const auto& [name, domain] : day.blocked)
            for (const auto& site : domain.sites) sums[site].trackers.insert(name);
    });
    std::vector<SiteCount> list;
    list.reserve(sums.size());
    for (const auto& [name, sum] : sums) list.push_back({name, sum.trackers.size(), sum.blocked});
    std::stable_sort(list.begin(), list.end(), [](const SiteCount& a, const SiteCount& b) {
        return a.trackers != b.trackers ? a.trackers > b.trackers : a.blocked > b.blocked;
    });
    if (list.size() > limit) list.resize(limit);
    return list;
}

PrivacyStats::Report PrivacyStats::MakeReport(int64_t now, size_t limit) const
{
    Report report;
    report.totals = TotalsFor(now);
    report.trackers = TopTrackers(now, SIZE_MAX);
    report.sites = TopSites(now, SIZE_MAX);
    if (report.trackers.size() > limit) {
        report.moreTrackers = report.trackers.size() - limit;
        report.trackers.resize(limit);
    }
    if (report.sites.size() > limit) {
        report.moreSites = report.sites.size() - limit;
        report.sites.resize(limit);
    }
    if (const auto first = fDays.lower_bound(DayIndex(now) - (kDays - 1)); first != fDays.end())
        report.firstDay = first->first * kSecondsPerDay;
    return report;
}

std::string PrivacyStats::ToJSON() const
{
    auto days = nlohmann::json::array();
    for (const auto& [index, day] : fDays) {
        auto blocked = nlohmann::json::object();
        for (const auto& [name, domain] : day.blocked) {
            nlohmann::json entry = {{"sites", domain.sites}};
            if (domain.trackers) entry["trackers"] = domain.trackers;
            if (domain.ads) entry["ads"] = domain.ads;
            blocked[name] = std::move(entry);
        }
        auto sites = nlohmann::json::object();
        for (const auto& [name, site] : day.sites) {
            auto entry = nlohmann::json::object();
            if (site.trackers) entry["trackers"] = site.trackers;
            if (site.ads) entry["ads"] = site.ads;
            sites[name] = std::move(entry);
        }
        nlohmann::json entry = {{"day", index}, {"trackers", day.trackers}, {"ads", day.ads}, {"bytesSaved", day.bytesSaved},
            {"cookiesRefused", day.cookiesRefused}, {"parametersStripped", day.parametersStripped},
            {"httpsUpgrades", day.httpsUpgrades}, {"dangerousBlocked", day.dangerousBlocked}, {"fingerprinting", day.fingerprinting}, {"blocked", std::move(blocked)}, {"sites", std::move(sites)}};
        days.push_back(std::move(entry));
    }
    nlohmann::json file = {{"version", kVersion}, {"days", std::move(days)}};
    return file.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

bool PrivacyStats::FromJSON(std::string_view text, std::string& error)
{
    fDays.clear();
    const auto file = nlohmann::json::parse(text.begin(), text.end(), nullptr, false);
    if (file.is_discarded() || !file.is_object()) {
        error = "not a privacy statistics file";
        return false;
    }
    const auto days = file.find("days");
    if (days == file.end() || !days->is_array()) {
        error = "no days";
        return false;
    }
    // A name read back must be one Summit could have written.
    const auto usable = [](const std::string& name) { return !name.empty() && RegistrableDomain(name) == name; };
    for (const auto& item : *days) {
        if (!item.is_object()) continue;
        const auto index = item.find("day");
        if (index == item.end() || !index->is_number_integer()) continue;
        Day& day = fDays[index->get<int64_t>()];
        day.trackers = Count(item, "trackers");
        day.ads = Count(item, "ads");
        day.bytesSaved = Count(item, "bytesSaved");
        day.cookiesRefused = Count(item, "cookiesRefused");
        day.parametersStripped = Count(item, "parametersStripped");
        day.httpsUpgrades = Count(item, "httpsUpgrades");
        day.dangerousBlocked = Count(item, "dangerousBlocked");
        day.fingerprinting = Count(item, "fingerprinting");
        if (const auto blocked = item.find("blocked"); blocked != item.end() && blocked->is_object()) {
            for (const auto& [name, entry] : blocked->items()) {
                if (day.blocked.size() >= kMaxDomainsPerDay) break;
                if (!entry.is_object() || !usable(name)) continue;
                Domain domain { Count(entry, "trackers"), Count(entry, "ads"), {} };
                if (const auto sites = entry.find("sites"); sites != entry.end() && sites->is_array())
                    for (const auto& site : *sites)
                        if (site.is_string() && domain.sites.size() < kMaxSitesPerDomain && usable(site.get<std::string>()))
                            domain.sites.insert(site.get<std::string>());
                day.blocked.emplace(name, std::move(domain));
            }
        }
        if (const auto sites = item.find("sites"); sites != item.end() && sites->is_object()) {
            for (const auto& [name, entry] : sites->items()) {
                if (day.sites.size() >= kMaxSitesPerDay) break;
                if (entry.is_object() && usable(name)) day.sites.emplace(name, Site { Count(entry, "trackers"), Count(entry, "ads") });
            }
        }
    }
    return true;
}

bool PrivacyStats::SaveText(const std::filesystem::path& path, const std::string& text, std::string& error)
{
    auto temporary = path;
    temporary += ".tmp";
    std::error_code ignored;
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << text;
        if (!file.flush()) {
            error = "could not write " + temporary.string();
            file.close();
            std::filesystem::remove(temporary, ignored);
            return false;
        }
    }
    std::error_code renamed;
    std::filesystem::rename(temporary, path, renamed);
    if (renamed) {
        error = renamed.message();
        std::filesystem::remove(temporary, ignored);
        return false;
    }
    return true;
}

bool PrivacyStats::Save(const std::filesystem::path& path, std::string& error) const
{
    return SaveText(path, ToJSON(), error);
}

bool PrivacyStats::Load(const std::filesystem::path& path, std::string& error)
{
    fDays.clear();
    std::error_code missing;
    if (!std::filesystem::exists(path, missing)) return true;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "could not open " + path.string();
        return false;
    }
    std::ostringstream text;
    text << file.rdbuf();
    return FromJSON(text.str(), error);
}

std::string RegistrableDomain(std::string_view input)
{
    // Only addresses and bare host names: not data:, about: or javascript:.
    if (input.empty() || (input.find("://") == std::string_view::npos && input.front() != '['
        && input.find(':') != std::string_view::npos))
        return {};
    const std::string host = CrossSiteCookieSite(std::string(input));
    if (host.empty() || host.front() == '[' || host.find_first_not_of("0123456789.") == std::string::npos) return host;
    const size_t last = host.rfind('.');
    if (last == std::string::npos) return host;
    const size_t second = last ? host.rfind('.', last - 1) : std::string::npos;
    if (second == std::string::npos) return host;
    const std::string_view view(host);
    const auto top = view.substr(last + 1), secondLevel = view.substr(second + 1, last - second - 1);
    // Below a two-label suffix, the site is the next label down.
    if (HostingSuffix(view.substr(second + 1)) || (top.size() == 2 && CountrySecondLevel(secondLevel))) {
        if (second == 0) return host;
        const size_t third = host.rfind('.', second - 1);
        return third == std::string::npos ? host : host.substr(third + 1);
    }
    return host.substr(second + 1);
}

uint64_t EstimatedBytes(std::string_view type)
{
    constexpr uint64_t kKB = 1024;
    if (type == "script") return 30 * kKB;
    if (type == "image") return 15 * kKB;
    if (type == "media") return 300 * kKB;
    if (type == "document" || type == "child-document") return 60 * kKB;
    if (type == "style-sheet") return 10 * kKB;
    if (type == "font") return 25 * kKB;
    return 2 * kKB;
}

std::string FormatCount(uint64_t count)
{
    std::string digits = std::to_string(count), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out += ',';
        out += digits[i];
    }
    return out;
}

std::string FormatBytes(uint64_t bytes)
{
    constexpr double kMB = 1024.0 * 1024.0, kGB = kMB * 1024.0;
    char text[32];
    if (bytes < 1024 * 1024) return FormatCount((bytes + 512) / 1024) + " KB";
    if (bytes < kGB) {
        const double megabytes = double(bytes) / kMB;
        if (megabytes >= 10) return FormatCount(uint64_t(megabytes + 0.5)) + " MB";
        std::snprintf(text, sizeof text, "%.1f MB", megabytes);
        return text;
    }
    std::snprintf(text, sizeof text, "%.1f GB", double(bytes) / kGB);
    return text;
}

std::optional<PrivacyPageLink> ParsePrivacyPageLink(std::string_view url)
{
    const std::string prefix = std::string(kPrivacyPageScheme) + ":";
    if (url.size() > 1024 || url.size() < prefix.size()) return std::nullopt;
    for (size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(url[i])) != prefix[i]) return std::nullopt;
    url.remove_prefix(prefix.size());
    PrivacyPageLink link;
    const size_t query = url.find('?');
    link.action = std::string(url.substr(0, query));
    if (link.action != "report" && link.action != "hide" && link.action != "show") return std::nullopt;
    std::string_view rest = query == std::string_view::npos ? std::string_view() : url.substr(query + 1);
    while (!rest.empty()) {
        const size_t end = rest.find('&');
        const auto field = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        if (field.rfind("token=", 0) == 0) link.token = std::string(field.substr(6));
    }
    if (link.token.empty() || link.token != BookmarkPageToken(link.token)) return std::nullopt;
    return link;
}

std::string RenderPrivacyReportPage(const PrivacyStats::Report& report, int64_t now, const IconSource& icons,
    const std::string& token, bool shownOnStartPage)
{
    const auto& totals = report.totals;
    std::string page = "<!doctype html>\n<html lang=\"en\">\n<meta charset=\"utf-8\">\n<title>Privacy Report</title>\n";
    page += kReportStyle;
    page += "<main>\n<h1>Privacy Report</h1>\n<p class=\"lead\">What Summit's protections did in the last "
        + std::to_string(PrivacyStats::kDays) + " days.";
    // Counting started less than the period ago (a new profile, or cleared).
    if (report.firstDay > (DayIndex(now) - (PrivacyStats::kDays - 1)) * kSecondsPerDay)
        page += " Counted since " + DateText(report.firstDay) + ".";
    page += "</p>\n<div class=\"tiles\">\n";
    const auto tile = [&](const std::string& value, const char* label) {
        page += "<div class=\"tile\"><b>" + EscapeHTML(value) + "</b><span>" + label + "</span></div>\n";
    };
    tile(FormatCount(totals.trackers), "Trackers blocked");
    tile(FormatCount(totals.ads), "Ads blocked");
    tile(FormatBytes(totals.bytesSaved), "Data saved (estimate)");
    tile(FormatCount(totals.cookiesRefused), "Cross-site cookies refused");
    // Only once link tracking protection (#324) has removed something.
    if (totals.parametersStripped) tile(FormatCount(totals.parametersStripped), "Tracking parameters removed");
    tile(FormatCount(totals.httpsUpgrades), "Pages upgraded to HTTPS");
    // Only once Safe Browsing has stopped something (#435).
    if (totals.dangerousBlocked) tile(FormatCount(totals.dangerousBlocked), "Dangerous sites and downloads stopped");
    // Scripts that read like fingerprinting (#471), once seen.
    if (totals.fingerprinting) tile(FormatCount(totals.fingerprinting), "Fingerprinting attempts seen");
    page += "</div>\n";
    if (report.trackers.empty() && report.sites.empty())
        page += "<p class=\"empty\">Nothing was blocked in the last " + std::to_string(PrivacyStats::kDays)
            + " days. Trackers and ads Summit blocks will be listed here.</p>\n";
    if (!report.trackers.empty()) {
        page += "<section><h2>Most-seen trackers</h2><div class=\"list\">\n";
        for (const auto& tracker : report.trackers) {
            const char* tag = tracker.trackers && tracker.ads ? "Tracking, ads" : tracker.trackers ? "Tracking" : "Ads";
            page += "<div class=\"row\">" + IconFor(tracker.domain, nullptr) + "<span class=\"name\">" + EscapeHTML(tracker.domain)
                + "</span><span class=\"tag\">" + tag + "</span><span class=\"count\">on " + Plural(tracker.sites, "site", "sites")
                + "</span><span class=\"count\">" + FormatCount(tracker.Blocked()) + " blocked</span></div>\n";
        }
        if (report.moreTrackers) page += "<div class=\"more\">and " + Plural(report.moreTrackers, "other", "others") + "</div>\n";
        page += "</div></section>\n";
    }
    if (!report.sites.empty()) {
        page += "<section><h2>Sites with the most trackers</h2><div class=\"list\">\n";
        for (const auto& site : report.sites) {
            page += "<div class=\"row\">" + IconFor(site.site, icons) + "<span class=\"name\">" + EscapeHTML(site.site)
                + "</span><span class=\"count\">" + Plural(site.trackers, "tracker", "trackers")
                + "</span><span class=\"count\">" + FormatCount(site.blocked) + " blocked</span></div>\n";
        }
        if (report.moreSites) page += "<div class=\"more\">and " + Plural(report.moreSites, "other site", "other sites") + "</div>\n";
        page += "</div></section>\n";
    }
    page += "<p class=\"note\">Summit keeps these counts only in this profile, by site name (never page addresses), and not "
        "for private windows. Clear History removes them for the time range you choose. Trackers and ads are told apart by "
        "the filter list that blocked them; the data saved is estimated from typical sizes of what was blocked.";
    // Without a token (Linux: no start page card), no link to hide or show it.
    if (!token.empty())
        page += " <a href=\"" + PageLink(shownOnStartPage ? "hide" : "show", token) + "\">"
            + (shownOnStartPage ? "Hide from the start page" : "Show on the start page") + "</a>";
    page += "</p>\n";
    page += "</main>\n</html>\n";
    return WithPagePolicy(std::move(page));
}

std::string RenderPrivacyStatsCard(const PrivacyStats::Totals& totals, const std::string& token)
{
    std::string card = "<section class=\"privacy-stats\" aria-label=\"Privacy statistics\">\n";
    card += kCardStyle;
    card += "<svg viewBox=\"0 0 24 24\" aria-hidden=\"true\"><path class=\"shield\" d=\"M12 2 4 5v6.2c0 5 3.4 9.3 8 10.8 "
        "4.6-1.5 8-5.8 8-10.8V5z\"/><path fill=\"none\" stroke=\"#fff\" stroke-width=\"2\" stroke-linecap=\"round\" "
        "stroke-linejoin=\"round\" d=\"m8.5 12.2 2.4 2.4 4.6-4.8\"/></svg>\n<p>";
    if (totals.Blocked()) {
        card += "In the last " + std::to_string(PrivacyStats::kDays) + " days Summit blocked <b>"
            + Plural(totals.trackers, "tracker", "trackers") + "</b> and <b>" + Plural(totals.ads, "ad", "ads")
            + "</b>, saving about <b>" + FormatBytes(totals.bytesSaved) + "</b>.";
    } else {
        card += "Summit blocks trackers and ads as you browse; how many it blocked in the last "
            + std::to_string(PrivacyStats::kDays) + " days will show here.";
    }
    card += "</p>\n<nav><a href=\"" + PageLink("report", token) + "\">Privacy Report</a><a class=\"hide\" href=\""
        + PageLink("hide", token) + "\" title=\"Hide this from the start page (" SUMMIT_SETTINGS " › Privacy shows it again)\">Hide</a></nav>\n";
    card += "</section>\n";
    return card;
}

std::string InsertPrivacyStatsCard(const std::string& startPage, const std::string& card)
{
    if (card.empty()) return startPage;
    constexpr std::string_view marker = "<!--summit:privacy-stats-->";
    if (const size_t at = startPage.find(marker); at != std::string::npos)
        return startPage.substr(0, at) + card + startPage.substr(at + marker.size());
    size_t at = startPage.find("<h2");
    if (at == std::string::npos) {
        at = startPage.find("<main>");
        if (at != std::string::npos) at += 6;
    }
    if (at == std::string::npos) return startPage;
    return startPage.substr(0, at) + card + startPage.substr(at);
}
}
