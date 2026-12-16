#include "core/ListsManifest.h"
#include "SafeBrowsing.h"

#include "Protections.h"

#include "core/LoadError.h"
#include "core/PrivacyStats.h"
#include "core/Address.h"

#include <nlohmann/json.hpp>

#include <glib.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

using nlohmann::json;

namespace summit::desktop {

namespace {

using summit::safebrowsing::Threat;

// As air/OS (#435): hourly, so that a list republished between its stated
// expiries (Phishing Army's 4 hours, malware-filter's 12) is picked up within
// the hour; an unchanged list costs a small conditional request (304).
constexpr int64_t kUpdateInterval = 60 * 60;
constexpr int64_t kRetryInterval = 30 * 60;
// A list with fewer entries is not the real one (a captive portal's page, a
// truncated file): it does not replace the list Summit has.
constexpr size_t kMinimumEntries = 1000;

int64_t Now()
{
    return static_cast<int64_t>(std::time(nullptr));
}

std::filesystem::path ListPath(const std::filesystem::path& directory, const char* name)
{
    return directory / (std::string(name) + ".bin");
}

std::string When(int64_t when)
{
    static const char* const months[] = { "January", "February", "March", "April", "May", "June", "July", "August",
        "September", "October", "November", "December" };
    const time_t time = static_cast<time_t>(when);
    struct tm local { };
    if (!localtime_r(&time, &local))
        return { };
    char text[80];
    std::snprintf(text, sizeof(text), "%d %s %d, %02d:%02d", local.tm_mday, months[local.tm_mon], local.tm_year + 1900, local.tm_hour,
        local.tm_min);
    return text;
}

} // namespace

SafeBrowsing::~SafeBrowsing()
{
    stop();
}

void SafeBrowsing::stop()
{
    {
        std::lock_guard lock(fMutex);
        fStopping = true;
    }
    fWake.notify_all();
    if (fThread.joinable())
        fThread.join();
}

void SafeBrowsing::start(const std::filesystem::path& directory)
{
    std::unique_lock lock(fMutex);
    if (fStarted)
        return;
    fStarted = true;
    fDirectory = directory;
    std::error_code ignored;
    std::filesystem::create_directories(fDirectory, ignored);
    // SUMMIT_SAFE_BROWSING_PHISHING_FEED / _MALWARE_FEED: another list to
    // download (a test server's; http allowed), as on air/OS.
    auto feed = [](Threat threat, const char* name, const char* variable, std::vector<std::string> urls) {
        Feed made { threat, name, std::move(urls) };
        if (const char* custom = g_getenv(variable); custom && *custom) {
            made.urls = { custom };
            made.custom = true;
        }
        return made;
    };
    fFeeds.push_back(feed(Threat::Phishing, "phishing", "SUMMIT_SAFE_BROWSING_PHISHING_FEED",
        { "https://phishing.army/download/phishing_army_blocklist.txt" }));
    fFeeds.push_back(feed(Threat::Malware, "malware", "SUMMIT_SAFE_BROWSING_MALWARE_FEED",
        { "https://malware-filter.gitlab.io/malware-filter/urlhaus-filter-online.txt",
            "https://curbengh.github.io/malware-filter/urlhaus-filter-online.txt" }));
    loadSettings();
    // SUMMIT_SAFE_BROWSING_TEST_URLS: addresses or hosts treated as listed
    // ("malware:" or "phishing:", the default, first; separated by spaces or
    // commas): the warning without visiting a malicious site.
    if (const char* tests = g_getenv("SUMMIT_SAFE_BROWSING_TEST_URLS")) {
        std::string text(tests);
        std::replace(text.begin(), text.end(), ',', ' ');
        std::istringstream words(text);
        for (std::string word; words >> word;) {
            Threat threat = Threat::Phishing;
            for (const char* prefix : { "phishing:", "malware:" }) {
                if (word.starts_with(prefix)) {
                    threat = *summit::safebrowsing::ParseThreat(std::string_view(prefix, std::strlen(prefix) - 1));
                    word.erase(0, std::strlen(prefix));
                }
            }
            if (fDatabase.AddTestEntry(threat, word))
                g_message("Summit: safe browsing test entry (%s): %s", summit::safebrowsing::ThreatName(threat), word.c_str());
        }
    }
    lock.unlock();
    // The lists are a few MB: read on the updater's thread.
    fThread = std::thread([this] { run(); });
}

Threat SafeBrowsing::check(std::string_view url) const
{
    if (!fEnabled || fStopping)
        return Threat::None;
    return fDatabase.Check(url);
}

void SafeBrowsing::setEnabled(bool enabled)
{
    if (fEnabled.exchange(enabled) == enabled)
        return;
    {
        std::lock_guard lock(fMutex);
        saveSettings();
    }
    // Turned on: lists that are old get their update now.
    fWake.notify_all();
}

void SafeBrowsing::updateNow()
{
    {
        std::lock_guard lock(fMutex);
        fUpdateRequested = true;
    }
    fWake.notify_all();
}

SafeBrowsing::Status SafeBrowsing::status() const
{
    Status status;
    status.enabled = fEnabled;
    status.updating = fUpdating;
    status.phishing = fDatabase.Count(Threat::Phishing);
    status.malware = fDatabase.Count(Threat::Malware);
    std::lock_guard lock(fMutex);
    status.lastUpdate = fLastUpdate;
    status.error = fLastError;
    return status;
}

std::string SafeBrowsing::describe(const Status& status)
{
    std::string text;
    if (status.updating)
        text = "Updating the lists…";
    else if (!status.error.empty())
        text = status.lastUpdate ? "Could not update the lists; last updated " + When(status.lastUpdate) + "." : "Could not download the lists.";
    else if (status.lastUpdate)
        text = "Lists updated " + When(status.lastUpdate) + ".";
    else
        text = "The lists have not been downloaded yet.";
    if (status.error.empty() || status.updating)
        text += " " + summit::FormatCount(status.phishing) + " fraudulent sites and " + summit::FormatCount(status.malware) + " malware addresses.";
    else
        text += " " + status.error;
    return text;
}

void SafeBrowsing::loadSettings()
{
    std::ifstream in(fDirectory / "settings.json");
    if (!in)
        return;
    const json settings = json::parse(in, nullptr, false);
    if (!settings.is_object())
        return;
    fEnabled = settings.value("enabled", true);
    fLastUpdate = settings.value("lastUpdate", int64_t(0));
    fLastError = settings.value("lastError", std::string());
    if (const auto feeds = settings.find("feeds"); feeds != settings.end() && feeds->is_object()) {
        for (auto& feed : fFeeds) {
            const auto saved = feeds->find(feed.name);
            // A list from another address (a test feed, or the default after
            // one) is downloaded afresh.
            if (saved == feeds->end() || !saved->is_object() || saved->value("url", std::string()) != feed.urls.front())
                continue;
            feed.etag = saved->value("etag", std::string());
            feed.lastModified = saved->value("lastModified", std::string());
            feed.verifiedDigest = saved->value("verifiedDigest", std::string());
            feed.updated = saved->value("updated", int64_t(0));
        }
    }
}

void SafeBrowsing::saveSettings()
{
    json feeds = json::object();
    for (const auto& feed : fFeeds)
        feeds[feed.name] = { { "url", feed.urls.front() }, { "etag", feed.etag }, { "lastModified", feed.lastModified },
            { "verifiedDigest", feed.verifiedDigest }, { "updated", feed.updated } };
    const json settings = { { "enabled", fEnabled.load() }, { "lastUpdate", fLastUpdate }, { "lastError", fLastError }, { "feeds", feeds } };
    const auto path = fDirectory / "settings.json";
    {
        std::ofstream out(path.string() + ".new", std::ios::trunc);
        out << settings.dump(2) << "\n";
        if (!out)
            return;
    }
    std::error_code ignored;
    std::filesystem::rename(path.string() + ".new", path, ignored);
}

bool SafeBrowsing::updateFeed(Feed& feed, std::string& error)
{
    const auto path = ListPath(fDirectory, feed.name);
    // Without the file, nothing to be conditional on.
    const bool have = std::filesystem::exists(path);
    std::string reasons;
    summit::ListMirror mirror(fDirectory);
    for (const auto& url : feed.urls) {
        std::string failure;
        std::string digest = have && fDatabase.Count(feed.threat) ? feed.verifiedDigest : "";
        summit::ContentBlockerPlatform::Download download;
        if (feed.custom || !mirror.Try(std::string("safe-") + feed.name, download, [&](const auto& address, auto& reason) {
                return DownloadBlockList(address, "", "", false, fStopping, reason);
            }, failure, url, { {}, &digest }))
            download = DownloadBlockList(url, have ? feed.etag : "", have ? feed.lastModified : "", feed.custom, fStopping, failure);
        if (fStopping)
            return false;
        if (failure.empty() && download.status == 304) {
            g_message("Summit: safe browsing %s list unchanged", feed.name);
            return true;
        }
        if (failure.empty() && download.status != 200)
            failure = "HTTP status " + std::to_string(download.status);
        summit::safebrowsing::HashList list;
        if (failure.empty()) {
            list = summit::safebrowsing::HashList(summit::safebrowsing::ParseList(download.body));
            if (list.Size() < (feed.custom ? 1 : kMinimumEntries))
                failure = "only " + std::to_string(list.Size()) + " entries";
        }
        if (failure.empty())
            list.Save(path, failure);
        if (!failure.empty()) {
            reasons += (reasons.empty() ? "" : "; ") + url + ": " + failure;
            continue;
        }
        g_message("Summit: safe browsing %s list updated from %s: %zu entries", feed.name, url.c_str(), list.Size());
        fDatabase.SetList(feed.threat, std::move(list));
        std::lock_guard lock(fMutex);
        // Only the first address's validators mean anything to it.
        feed.etag = url == feed.urls.front() ? download.etag : "";
        feed.lastModified = url == feed.urls.front() ? download.lastModified : "";
        feed.verifiedDigest = std::move(digest);
        feed.updated = Now();
        return true;
    }
    error = std::string("the ") + feed.name + " list could not be downloaded (" + reasons + ")";
    return false;
}

void SafeBrowsing::run()
{
    for (const auto& feed : fFeeds) {
        std::string error;
        if (auto list = summit::safebrowsing::HashList::Load(ListPath(fDirectory, feed.name), error))
            fDatabase.SetList(feed.threat, std::move(*list));
    }
    const bool complete = fDatabase.Count(Threat::Phishing) && fDatabase.Count(Threat::Malware);
    std::unique_lock lock(fMutex);
    // Lists that are missing or old are brought up to date soon, but not
    // while the first windows load.
    int64_t next = !complete ? Now() + 10 : std::max(fLastUpdate + kUpdateInterval, Now() + 60);
    while (!fStopping) {
        fWake.wait_for(lock, std::chrono::seconds(std::clamp<int64_t>(next - Now(), 1, 3600)),
            [&] { return fStopping || fUpdateRequested || (fEnabled && Now() >= next); });
        if (fStopping)
            break;
        if (!fUpdateRequested && (!fEnabled || Now() < next))
            continue;
        fUpdateRequested = false;
        fUpdating = true;
        lock.unlock();
        std::string error;
        bool succeeded = true;
        for (auto& feed : fFeeds) {
            std::string failure;
            if (!updateFeed(feed, failure)) {
                succeeded = false;
                if (!failure.empty())
                    error += (error.empty() ? "" : " ") + failure;
            }
            if (fStopping)
                break;
        }
        lock.lock();
        fUpdating = false;
        if (fStopping)
            break;
        if (succeeded)
            fLastUpdate = Now();
        fLastError = error;
        if (!error.empty())
            g_message("Summit: safe browsing: %s", error.c_str());
        next = Now() + (succeeded ? kUpdateInterval : kRetryInterval);
        saveSettings();
    }
}

std::string SafetyWarningPage(Threat threat, const std::string& url, const std::string& token)
{
    // air/OS's texts (src/ui/BrowserWindowSafeBrowsing.cpp), on its warning red.
    const std::string host = summit::LoadFailureHost(url);
    const bool malware = threat == Threat::Malware;
    const std::string title = malware ? "Dangerous Website Warning" : "Deceptive Website Warning";
    const std::string explanation = malware
        ? host + " is on a list of sites that spread harmful software. Visiting it may install programs that steal your "
                 "information or damage your computer."
        : host + " is on a list of sites that pretend to be someone else, to trick you into giving away your passwords, "
                 "credit card numbers or other personal information.";
    const std::string link = std::string(kSafetyScheme) + ":";
    return "<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width'>"
           "<meta http-equiv=Content-Security-Policy content=\"default-src 'none'; style-src 'unsafe-inline'\">"
           "<title>" + summit::EscapeHTML(title) + "</title><style>"
           "body{font:15px system-ui,sans-serif;margin:0;display:flex;min-height:100vh;align-items:center;justify-content:center;"
           "background:#a21c1c;color:#fff}main{max-width:36em;padding:2em;text-align:center}"
           "h1{font-size:1.7em;font-weight:700;margin:0 0 .6em}p{line-height:1.5}.address{opacity:.85;word-break:break-all}"
           "nav{margin:1.6em 0}a{display:inline-block;font:inherit;padding:.5em 1.3em;margin:.3em;border-radius:6px;color:#fff;"
           "text-decoration:none;border:1px solid #fff9}a.back{background:#fff;color:#a21c1c;font-weight:600}"
           ".note{font-size:.85em;opacity:.8}</style></head><body><main><h1>" + summit::EscapeHTML(title) + "</h1><p>"
           + summit::EscapeHTML(explanation) + "</p><p>Summit recommends that you go back.</p><p class=address>" + summit::EscapeHTML(url)
           + "</p><nav><a class=back href=\"" + link + "back?token=" + token + "\">Go Back</a><a href=\"" + link + "visit?token=" + token
           + "\">Visit This Site Anyway</a></nav><p class=note>Checked against block lists kept on this computer "
             "(Preferences › Privacy › Security).</p></main></body></html>";
}

} // namespace summit::desktop
