// Privacy statistics (#342): counting, the 30-day window, Clear History's
// ranges, the file, registrable domains and the pages.
#include "core/PrivacyStats.h"
#include "core/Address.h"
#include "TestPosix.h"
#include <filesystem>
#include <iostream>
using namespace summit;
static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << __LINE__ << ": " #x "\n"; } } while (0)

int main()
{
    // Registrable domains.
    CHECK(RegistrableDomain("https://www.google-analytics.com/analytics.js") == "google-analytics.com");
    CHECK(RegistrableDomain("https://region1.google-analytics.com/g/collect?v=2") == "google-analytics.com");
    CHECK(RegistrableDomain("https://user:secret@Ads.Example.COM:8443/x") == "example.com");
    CHECK(RegistrableDomain("https://news.bbc.co.uk/sport") == "bbc.co.uk");
    CHECK(RegistrableDomain("https://www.example.com.au/") == "example.com.au");
    CHECK(RegistrableDomain("https://img.shop.ne.jp/a.png") == "shop.ne.jp");
    CHECK(RegistrableDomain("co.uk") == "co.uk");
    CHECK(RegistrableDomain("https://someone.github.io/page") == "someone.github.io");
    CHECK(RegistrableDomain("https://a.b.d1234.cloudfront.net/pixel.gif") == "d1234.cloudfront.net");
    CHECK(RegistrableDomain("example.org") == "example.org");
    CHECK(RegistrableDomain("http://192.168.1.10:8080/") == "192.168.1.10");
    CHECK(RegistrableDomain("http://[::1]:8080/") == "[::1]");
    CHECK(RegistrableDomain("http://localhost/") == "localhost");
    CHECK(RegistrableDomain("data:image/png;base64,AAAA").empty());
    CHECK(RegistrableDomain("about:blank").empty());
    CHECK(RegistrableDomain("").empty());
    CHECK(RegistrableDomain("https://exa mple.com/").empty());
    // A dot at the end of the name.
    CHECK(RegistrableDomain("https://news.bbc.co.uk./sport") == "bbc.co.uk");
    CHECK(RegistrableDomain("https://www.example.com.:8443/") == "example.com");
    CHECK(RegistrableDomain("a.someone.github.io.") == "someone.github.io");
    CHECK(RegistrableDomain("co.uk.") == "co.uk" && RegistrableDomain("localhost.") == "localhost");
    CHECK(RegistrableDomain("192.168.1.10.") == "192.168.1.10");
    CHECK(RegistrableDomain(".").empty() && RegistrableDomain("..").empty() && RegistrableDomain("a..b.com.").empty());
    CHECK(CrossSiteCookieSite("https://www.example.com./x") == "example.com" && CrossSiteCookieSite("www.") == "www");

    // Estimates and formatting.
    CHECK(EstimatedBytes("script") == 30 * 1024 && EstimatedBytes("image") == 15 * 1024);
    CHECK(EstimatedBytes("media") == 300 * 1024 && EstimatedBytes("child-document") == 60 * 1024);
    CHECK(EstimatedBytes("style-sheet") == 10 * 1024 && EstimatedBytes("font") == 25 * 1024);
    CHECK(EstimatedBytes("ping") == 2 * 1024 && EstimatedBytes("") == 2 * 1024);
    CHECK(FormatCount(0) == "0" && FormatCount(999) == "999" && FormatCount(1234) == "1,234");
    CHECK(FormatCount(1234567) == "1,234,567");
    CHECK(FormatBytes(30 * 1024) == "30 KB");
    CHECK(FormatBytes(3584 * 1024) == "3.5 MB");
    CHECK(FormatBytes(uint64_t(12) * 1024 * 1024) == "12 MB");
    CHECK(FormatBytes(uint64_t(1288490189)) == "1.2 GB");

    // Counting.
    constexpr int64_t day = 86400;
    const int64_t now = 20424 * day + 3600; // 2025-12-02 01:00 UTC
    PrivacyStats stats;
    CHECK(stats.Empty());
    stats.RecordBlocked(now, "https://www.google-analytics.com/analytics.js", "https://news.example.com/a?id=1", true, "script");
    stats.RecordBlocked(now, "https://stats.g.doubleclick.net/x", "https://news.example.com/b", false, "image");
    stats.RecordBlocked(now, "https://ssl.google-analytics.com/collect", "https://shop.test/cart", true, "ping");
    stats.RecordBlocked(now - day, "https://region1.google-analytics.com/g", "https://blog.other.org/", true, "fetch");
    stats.RecordBlocked(now - day, "https://ads.doubleclick.net/ad.js", "https://shop.test/", false, "media");
    stats.RecordCookiesRefused(now, 3);
    stats.RecordHttpsUpgrade(now);
    auto totals = stats.TotalsFor(now);
    CHECK(totals.trackers == 3 && totals.ads == 2 && totals.Blocked() == 5);
    CHECK(totals.bytesSaved == (30 + 15 + 2 + 2 + 300) * 1024);
    CHECK(totals.cookiesRefused == 3 && totals.httpsUpgrades == 1 && totals.parametersStripped == 0);
    CHECK(stats.TotalsFor(now, 1).Blocked() == 3);
    auto trackers = stats.TopTrackers(now, 10);
    CHECK(trackers.size() == 2);
    CHECK(trackers[0].domain == "google-analytics.com" && trackers[0].sites == 3 && trackers[0].trackers == 3);
    CHECK(trackers[1].domain == "doubleclick.net" && trackers[1].sites == 2 && trackers[1].ads == 2);
    CHECK(stats.TopTrackers(now, 1).size() == 1);
    auto sites = stats.TopSites(now, 10);
    CHECK(sites.size() == 3);
    CHECK(sites[0].site == "example.com" && sites[0].trackers == 2 && sites[0].blocked == 2);
    CHECK(sites[1].site == "shop.test" && sites[1].trackers == 2 && sites[1].blocked == 2);
    CHECK(sites[2].site == "other.org" && sites[2].trackers == 1);
    // Only registrable domains are kept: no paths, queries or subdomains.
    const std::string json = stats.ToJSON();
    CHECK(json.find("news.") == std::string::npos && json.find("cart") == std::string::npos
        && json.find("id=1") == std::string::npos && json.find("analytics.js") == std::string::npos);

    // The report and its limit.
    auto report = stats.MakeReport(now, 1);
    CHECK(report.trackers.size() == 1 && report.moreTrackers == 1);
    CHECK(report.sites.size() == 1 && report.moreSites == 2);
    CHECK(report.firstDay == (20424 - 1) * day);

    // The file.
    const auto folder = std::filesystem::temp_directory_path() / ("summit-privacy-stats-" + std::to_string(getpid()));
    std::filesystem::create_directories(folder);
    std::string error;
    CHECK(stats.Save(folder / "privacy-stats.json", error));
    PrivacyStats loaded;
    CHECK(loaded.Load(folder / "privacy-stats.json", error) && error.empty());
    CHECK(loaded.ToJSON() == json);
    CHECK(loaded.TotalsFor(now).bytesSaved == totals.bytesSaved);
    PrivacyStats missing;
    CHECK(missing.Load(folder / "none.json", error) && missing.Empty());
    PrivacyStats damaged;
    CHECK(!damaged.FromJSON("{not json", error) && damaged.Empty());
    // Names Summit could not have written are dropped.
    CHECK(damaged.FromJSON(R"({"version":1,"days":[{"day":20424,"ads":1,"blocked":{"https://x.com/path":{"ads":1,"sites":["a.com"]},
        "x.com":{"ads":1,"sites":["a.com/secret","b.com"]}},"sites":{"Bad Name":{"ads":1}}}]})", error));
    CHECK(damaged.TopTrackers(now, 10).size() == 1 && damaged.TopTrackers(now, 10)[0].sites == 1);
    CHECK(damaged.TopSites(now, 10).size() == 1 && damaged.TopSites(now, 10)[0].site == "b.com");
    // The start page's card is a profile setting, on unless turned off.
    Profile profile;
    CHECK(profile.showPrivacyStats);
    profile.showPrivacyStats = false;
    CHECK(profile.Save(folder / "profile.json", error));
    CHECK(!Profile::Load(folder / "profile.json", error).showPrivacyStats);
    std::filesystem::remove_all(folder);

    // The 30-day window.
    PrivacyStats window;
    window.RecordBlocked(now - 29 * day, "https://t.test/", "https://s.test/", true, "script");
    window.RecordBlocked(now - 30 * day, "https://old.test/", "https://s.test/", true, "script");
    CHECK(window.TotalsFor(now).trackers == 1);
    CHECK(window.TopTrackers(now, 10).size() == 1);
    CHECK(window.Prune(now));
    CHECK(!window.Prune(now));
    CHECK(window.TotalsFor(now + 100 * day).trackers == 0);

    // Clear History's ranges: a range takes every day it touches.
    PrivacyStats clear;
    clear.RecordBlocked(now - 2 * day, "https://a.test/", "https://s.test/", true, "script");
    clear.RecordBlocked(now - day, "https://b.test/", "https://s.test/", true, "script");
    clear.RecordBlocked(now, "https://c.test/", "https://s.test/", false, "script");
    CHECK(clear.ForgetSince(now - 600)); // the last 10 minutes: today
    CHECK(clear.TotalsFor(now).Blocked() == 2 && clear.TotalsFor(now).ads == 0);
    CHECK(!clear.ForgetSince(now - 600));
    CHECK(clear.ForgetSince(now - 7200)); // from 23:00 yesterday
    CHECK(clear.TotalsFor(now).Blocked() == 1);
    CHECK(clear.ForgetSince(0) && clear.Empty());
    CHECK(!clear.ForgetAll());

    // Pages.
    CHECK(ResolveAddress("Summit:Privacy-Report").url == kPrivacyReportPage);
    CHECK(ParsePrivacyPageLink("summit-privacy:hide?token=0a1b") && ParsePrivacyPageLink("summit-privacy:hide?token=0a1b")->action == "hide");
    CHECK(ParsePrivacyPageLink("SUMMIT-PRIVACY:report?token=ff")->action == "report");
    CHECK(!ParsePrivacyPageLink("summit-privacy:hide"));
    CHECK(!ParsePrivacyPageLink("summit-privacy:hide?token=XYZ"));
    CHECK(!ParsePrivacyPageLink("summit-privacy:erase?token=ff"));
    CHECK(!ParsePrivacyPageLink("https://example.com/?token=ff"));
    const std::string card = RenderPrivacyStatsCard(totals, "beef");
    CHECK(card.find("3 trackers") != std::string::npos && card.find("2 ads") != std::string::npos);
    CHECK(card.find("summit-privacy:hide?token=beef") != std::string::npos);
    CHECK(card.find("summit-privacy:report?token=beef") != std::string::npos);
    PrivacyStats::Totals one;
    one.trackers = 1;
    one.ads = 1;
    one.bytesSaved = 2048;
    CHECK(RenderPrivacyStatsCard(one, "beef").find("1 tracker</b> and <b>1 ad</b>") != std::string::npos);
    CHECK(RenderPrivacyStatsCard({}, "beef").find("will show here") != std::string::npos);
    const std::string start = "<main>\n<h1>Hi</h1>\n<!--summit:privacy-stats-->\n<h2>Links</h2></main>";
    const std::string withCard = InsertPrivacyStatsCard(start, "<section>card</section>");
    CHECK(withCard == "<main>\n<h1>Hi</h1>\n<section>card</section>\n<h2>Links</h2></main>");
    CHECK(InsertPrivacyStatsCard("<main><h2>x</h2></main>", "C") == "<main>C<h2>x</h2></main>");
    CHECK(InsertPrivacyStatsCard(start, "") == start);
    const auto icons = [](const std::string& url) {
        return url == "https://shop.test/" ? std::string("data:image/png;base64,AAAA") : std::string();
    };
    const std::string page = RenderPrivacyReportPage(stats.MakeReport(now, 25), now, icons, "beef", true);
    CHECK(page.find("google-analytics.com") != std::string::npos && page.find("on 3 sites") != std::string::npos);
    CHECK(page.find("Sites with the most trackers") != std::string::npos);
    CHECK(page.find("data:image/png;base64,AAAA") != std::string::npos);
    CHECK(page.find("Cross-site cookies refused") != std::string::npos);
    // The parameters row only once there is something to count (#324).
    CHECK(page.find("Tracking parameters removed") == std::string::npos);
    CHECK(page.find("summit-privacy:hide?token=beef") != std::string::npos);
    stats.RecordParametersStripped(now, 2);
    const std::string stripped = RenderPrivacyReportPage(stats.MakeReport(now, 25), now, nullptr, "beef", false);
    CHECK(stripped.find("Tracking parameters removed") != std::string::npos);
    CHECK(stripped.find("summit-privacy:show?token=beef") != std::string::npos);
    CHECK(stripped.find("Counted since 1 December 2025") != std::string::npos);
    const std::string empty = RenderPrivacyReportPage(PrivacyStats().MakeReport(now, 25), now, nullptr, "beef", true);
    CHECK(empty.find("Nothing was blocked") != std::string::npos && empty.find("Most-seen") == std::string::npos);

    std::cout << checks - failures << "/" << checks << " privacy statistics checks passed\n";
    return failures ? 1 : 0;
}
