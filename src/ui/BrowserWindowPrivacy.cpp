// Privacy statistics (#342): the start page's card ("In the last 30 days
// Summit blocked…") and the Privacy Report, a built-in page like History
// (summit:privacy-report). The counts are PrivacyStatsService's; this writes
// the pages into the profile's Pages folder and takes their summit-privacy:
// links, which carry this run's secret.
#include "BrowserWindow.h"
#include "FaviconCache.h"
#include "PrivacyStatsService.h"
#include "SharedProfile.h"
#include "core/Address.h"
#include "core/PrivacyStats.h"
#include "core/PrivacyTest.h"
#include <OS.h>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <strings.h>

namespace summit {
namespace {
// How many trackers and sites the report lists.
constexpr size_t kReportRows = 25;

// What the pages' links must carry, as the Bookmarks page's do: random, made
// once per run and shared by every window (they all write the same pages).
const std::string& PrivacyPageSecret()
{
    static std::once_flag once;
    static std::string secret;
    std::call_once(once, [] {
        uint8 bytes[16];
        std::ifstream random("/dev/urandom", std::ios::binary);
        if (!random.read(reinterpret_cast<char*>(bytes), sizeof bytes))
            for (auto& byte : bytes) byte = uint8(std::rand() ^ system_time());
        for (uint8 byte : bytes) {
            secret += "0123456789abcdef"[byte >> 4];
            secret += "0123456789abcdef"[byte & 15];
        }
    });
    return secret;
}

int HexValue(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// The built-in start page (resources/start.html, which main.cpp gives as a
// file: address), read once: it does not change while Summit runs.
const std::string& StartPageTemplate(const std::string& startURL)
{
    static std::once_flag once;
    static std::string text;
    std::call_once(once, [&] {
        constexpr std::string_view scheme = "file://";
        if (startURL.rfind(scheme, 0) != 0) return;
        std::string path;
        for (size_t i = scheme.size(); i < startURL.size(); ++i) {
            if (startURL[i] == '%' && i + 2 < startURL.size() && HexValue(startURL[i + 1]) >= 0 && HexValue(startURL[i + 2]) >= 0) {
                path += char(HexValue(startURL[i + 1]) * 16 + HexValue(startURL[i + 2]));
                i += 2;
            } else path += startURL[i];
        }
        std::ifstream file(path, std::ios::binary);
        std::ostringstream contents;
        if (file && contents << file.rdbuf()) text = contents.str();
    });
    return text;
}

// A new file renamed over the page. Windows write the same pages from their
// own threads, so each has its own temporary name.
bool WritePage(const std::filesystem::path& path, const std::string& html)
{
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    const auto temporary = path.string() + "." + std::to_string(find_thread(nullptr)) + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << html;
        if (!file.flush()) error = std::make_error_code(std::errc::io_error);
    }
    if (!error && std::rename(temporary.c_str(), path.c_str()) == 0) return true;
    std::remove(temporary.c_str());
    return false;
}
}

std::filesystem::path BrowserWindow::GeneratedStartPagePath() const
{
    return fShared->Path().parent_path() / "Pages" / "start.html";
}

std::string BrowserWindow::StartPageURL()
{
    const std::string& start = StartPageTemplate(fStartURL);
    if (start.empty()) return fStartURL;
    // Written even without the card, so that the start page's address stays
    // the same when the card is hidden or shown (a reload shows the change).
    const bool show = fShared->Read([](const Profile& profile) { return profile.showPrivacyStats; });
    const std::string card = show ? RenderPrivacyStatsCard(PrivacyStatsService::Shared().Totals(), PrivacyPageSecret())
        : std::string();
    const auto path = GeneratedStartPagePath();
    // The built-in start page has no script of its own (#438).
    return WritePage(path, WithPagePolicy(InsertPrivacyStatsCard(start, card))) ? FileURL(path.string()) : fStartURL;
}

// The privacy self-test (#473): a run of the test server with this window's
// settings; its first page, or a page saying why there is none.
std::string BrowserWindow::PrivacyTestURL()
{
    privacytest::Settings settings;
    fShared->Read([&settings](const Profile& profile) {
        settings.gpc = profile.network.gpc;
        settings.partition = profile.network.partition;
        settings.preventCrossSiteTracking = profile.preventCrossSiteTracking;
        settings.removeTrackingParameters = profile.removeTrackingParameters;
        settings.fingerprinting = profile.fingerprintingProtection && !profile.fingerprintingOff.contains("127.0.0.1")
            && !profile.fingerprintingOff.contains("localhost");
        settings.webrtcPolicy = profile.network.proxy.Manual() ? "disable_non_proxied_udp" : profile.webrtcIPPolicy;
    });
    settings.privateWindow = fPrivate;
    settings.bundledLiberation = true;
    std::string error;
    // Tor windows reach no server on this computer (tor refuses it).
    const std::string url = fTor ? std::string() : privacytest::Service::Shared().Start(settings, &error);
    if (!url.empty()) return url;
    const auto path = fShared->Path().parent_path() / "Pages" / "privacy-test.html";
    const std::string why = fTor ? "The privacy test cannot run in a Tor window: its test server is on this computer, which Tor "
        "does not connect to. Run it in a normal or private window."
        : "The privacy test's server could not start: " + error;
    std::string text;
    for (char c : why) text += c == '<' ? std::string("&lt;") : c == '&' ? std::string("&amp;") : std::string(1, c);
    return WritePage(path, WithPagePolicy("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Privacy test</title></head>"
        "<body style=\"font:15px sans-serif;margin:3em auto;max-width:40em\"><h1>Privacy test</h1><p>" + text + "</p></body></html>"))
        ? FileURL(path.string()) : std::string("about:blank");
}

std::string BrowserWindow::PrivacyReportPageHTML()
{
    const bool shown = fShared->Read([](const Profile& profile) { return profile.showPrivacyStats; });
    return RenderPrivacyReportPage(PrivacyStatsService::Shared().Report(kReportRows), std::time(nullptr),
        [this](const std::string& page) { return fFavicons->DataURL(page); }, PrivacyPageSecret(), shown);
}

void BrowserWindow::PrepareGeneratedPageReload(const Tab& tab)
{
    // A reload shows the counts of now, not those the page was written with.
    if (tab.url == kPrivacyReportPage) WriteInternalPage(tab.url);
    else if (tab.url == "summit:home" && !fPrivate) StartPageURL();
}

bool BrowserWindow::PrivacyPageRequest(Tab& tab, const std::string& source, const std::string& url)
{
    const std::string scheme = std::string(kPrivacyPageScheme) + ":";
    if (url.size() < scheme.size() || strncasecmp(url.c_str(), scheme.c_str(), scheme.size()) != 0) return false;
    // Only the start page's and the report's own links, which carry this
    // run's secret.
    const auto link = ParsePrivacyPageLink(url);
    const std::string from = StoredURL(BString(source.c_str()));
    if (!link || link->token != PrivacyPageSecret() || tab.url != from || (from != "summit:home" && from != kPrivacyReportPage))
        return true;
    if (link->action == "report") {
        ShowInternalPage(kPrivacyReportPage);
        return true;
    }
    // Hide or show the start page's card, as Preferences › Privacy does.
    const bool show = link->action == "show";
    fShared->Change([&](Profile& profile) -> uint32 {
        if (profile.showPrivacyStats == show) return 0;
        profile.showPrivacyStats = show;
        return SharedProfile::kSettingsChanged;
    }, BMessenger(this));
#if SUMMIT_MODERN_WEBKIT
    if (!PrepareTabNavigation(tab)) return true;
#endif
    if (from == kPrivacyReportPage) RefreshInternalPage(tab, true);
    else if (!fPrivate) {
        StartPageURL();
        tab.view->Reload();
    }
    return true;
}
} // namespace summit
