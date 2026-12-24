#include "core/LogText.h"
#include "core/SafeBrowsingUpdate.h"
#include "core/OwnConnections.h"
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

int64_t Now()
{
    return static_cast<int64_t>(std::time(nullptr));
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
    fFeeds = safebrowsing::Feeds(true);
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
                g_message("Summit: safe browsing test entry (%s): %s", log::Plain(summit::safebrowsing::ThreatName(threat)), log::Private(word));
        }
    }
    lock.unlock();
    // The lists are a few MB: read on the updater's thread.
    fThread = std::thread([this] { run(); });
}

Threat SafeBrowsing::check(std::string_view url, summit::BrowsingKind kind) const
{
    if (!fEnabled || fStopping)
        return Threat::None;
    // The first pages of a start: the lists on disk are still being read. A
    // page is not contacted before they were asked, within reason.
    if (!fRead) {
        const auto since = std::chrono::steady_clock::now();
        std::unique_lock lock(fReadMutex);
        const bool read = fReadDone.wait_for(lock, std::chrono::milliseconds(500), [this] { return fRead || !fThread.joinable(); });
        const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since).count();
        if (!read || waited >= 20)
            g_message("Summit: safe browsing: a page waited %lld ms for the lists%s", static_cast<long long>(waited), read ? "" : ", which are not read yet");
    }
    return fDatabase.Check(url, kind);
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
    status.phishing = fDatabase.Count(safebrowsing::List::Phishing) + fDatabase.Count(safebrowsing::List::PhishingURLs);
    status.malware = fDatabase.Count(safebrowsing::List::Malware);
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
        text += " " + summit::FormatCount(status.phishing) + " phishing entries and " + summit::FormatCount(status.malware) + " malware addresses.";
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
    safebrowsing::RestoreFeeds(fFeeds, settings);
}

void SafeBrowsing::saveSettings()
{
    const auto feeds = safebrowsing::SaveFeeds(fFeeds);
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

bool SafeBrowsing::updateFeed(Feed& feed, ListMirror& mirror, std::string& error)
{
    auto next = feed;
    auto source = safebrowsing::UpdateFeed(next, fDirectory, fDatabase, mirror, DownloadBlockList, fStopping, error);
    if (!source) return false;
    if (source->empty()) {
        g_message("Summit: safe browsing %s list unchanged", log::Plain(feed.name));
        return true;
    }
    g_message("Summit: safe browsing %s list updated from %s: %zu entries",
        log::Plain(feed.name), log::Plain(source->c_str()), fDatabase.Count(feed.list));
    std::lock_guard lock(fMutex);
    feed = std::move(next);
    return true;
}

void SafeBrowsing::run()
{
    for (const auto& feed : fFeeds) {
        std::string error;
        if (auto list = summit::safebrowsing::HashList::Load(safebrowsing::ListPath(fDirectory, feed), error))
            fDatabase.SetList(feed.list, std::move(*list));
    }
    {
        std::lock_guard ready(fReadMutex);
        fRead = true;
    }
    fReadDone.notify_all();
    const bool complete = std::all_of(fFeeds.begin(), fFeeds.end(), [this](const Feed& feed) {
        return fDatabase.Count(feed.list) != 0;
    });
    std::unique_lock lock(fMutex);
    // Lists that are missing or old are brought up to date soon, but not
    // while the first windows load.
    int64_t next = !complete ? Now() + 10 : std::max(fLastUpdate + kUpdateInterval, Now() + 60);
    int64_t certificates = revocations::NextCheck(fDirectory, Now());
    while (!fStopping) {
        const auto wake = fEnabled ? std::min<int64_t>(next, certificates) : certificates;
        fWake.wait_for(lock, std::chrono::seconds(std::clamp<int64_t>(wake - Now(), 1, 3600)), [&] {
            return fStopping || fUpdateRequested || (fEnabled && Now() >= next) || Now() >= certificates;
        });
        if (fStopping) break;
        // Only Tor windows (#831).
        if (summit::ScheduledConnectionsWait()) {
            const auto later = Now() + summit::kScheduledConnectionWait;
            if (next <= Now()) next = later;
            if (certificates <= Now()) certificates = later;
        }
        const bool warnings = fUpdateRequested || (fEnabled && Now() >= next);
        if (!warnings && Now() < certificates) continue;
        fUpdateRequested = false;
        fUpdating = warnings;
        lock.unlock();
        ListMirror mirror(fDirectory);
        if (Now() >= certificates) {
            std::string failure;
            certificates = safebrowsing::UpdateRevocations(fDirectory, mirror, DownloadBlockList, fStopping, failure);
            if (!failure.empty() && !fStopping)
                g_message("Summit: certificate revocations: %s", log::Plain(failure));
        }
        if (!warnings || fStopping) {
            lock.lock();
            fUpdating = false;
            continue;
        }
        std::string error;
        bool succeeded = true;
        // Summit's own connections (#625): said in the lists' status line.
        if (!summit::OwnConnectionAllowed("site-warnings")) {
            succeeded = false;
            error = summit::OwnConnectionOffText("site-warnings");
        } else
        for (auto& feed : fFeeds) {
            std::string failure;
            if (!updateFeed(feed, mirror, failure)) {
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
            g_message("Summit: safe browsing: %s", log::Plain(error));
        next = Now() + (succeeded ? kUpdateInterval : kRetryInterval);
        saveSettings();
    }
}

namespace {
std::string WarningPage(const std::string& title, const std::string& explanation, const std::string& advice, const std::string& note,
    const std::string& url, const std::string& token)
{
    const std::string link = std::string(kSafetyScheme) + ":";
    return "<!DOCTYPE html><html data-summit-page><head><meta charset=utf-8><meta name=viewport content='width=device-width'>"
           "<meta http-equiv=Content-Security-Policy content=\"default-src 'none'; style-src 'unsafe-inline'\">"
           "<title>" + summit::EscapeHTML(title) + "</title><style>"
           "body{font:15px system-ui,sans-serif;margin:0;display:flex;min-height:100vh;align-items:center;justify-content:center;"
           "background:#a21c1c;color:#fff}main{max-width:36em;padding:2em;text-align:center}"
           "h1{font-size:1.7em;font-weight:700;margin:0 0 .6em}p{line-height:1.5}.address{opacity:.85;word-break:break-all}"
           "nav{margin:1.6em 0}a{display:inline-block;font:inherit;padding:.5em 1.3em;margin:.3em;border-radius:6px;color:#fff;"
           "text-decoration:none;border:1px solid #fff9}a.back{background:#fff;color:#a21c1c;font-weight:600}"
           ".note{font-size:.85em;opacity:.8}</style></head><body><main><h1>" + summit::EscapeHTML(title) + "</h1><p>"
           + summit::EscapeHTML(explanation) + "</p><p>" + summit::EscapeHTML(advice) + "</p><p class=address>" + summit::EscapeHTML(url)
           + "</p><nav><a class=back href=\"" + link + "back?token=" + token + "\">Go Back</a><a href=\"" + link + "visit?token=" + token
           + "\">Visit This Site Anyway</a></nav><p class=note>" + summit::EscapeHTML(note) + "</p></main></body></html>";
}
}

std::string SafetyWarningPage(Threat threat, const std::string& url, const std::string& token)
{
    // air/OS's texts (src/ui/BrowserWindowSafeBrowsing.cpp), on its warning red.
    const std::string host = summit::LoadFailureHost(url);
    const bool malware = threat == Threat::Malware;
    const std::string title = malware ? "Dangerous Website Warning" : "Deceptive Website Warning";
    const std::string explanation = malware
        ? "This address on " + host + " is marked as dangerous. Visiting it may install programs that steal your "
                 "information or damage your computer."
        : "This page on " + host + " may impersonate a trusted site to trick you into giving away your passwords, "
                 "credit card numbers or other personal information.";
    return WarningPage(title, explanation, "Summit recommends that you go back.",
        "Checked against block lists kept on this computer (Preferences › Privacy › Security).", url, token);
}

std::string BlockedPageWarningPage(const summit::ContentBlockerService::PageBlock& block, const std::string& url, const std::string& token,
    bool unrecorded)
{
    // air/OS's texts (Describe in src/ui/BrowserWindowSafeBrowsing.cpp).
    const std::string host = summit::LoadFailureHost(url);
    return WarningPage(block.dangerous ? "Dangerous Website Warning" : "Blocked Page Warning",
        summit::ContentBlockerService::PageBlockExplanation(block, host),
        std::string("Summit recommends that you go back. If you visit it anyway, Summit will not stop this site's pages again")
            + (unrecorded ? " until your private windows close." : "."),
        "Checked against the filter lists of Preferences › Privacy, kept on this computer.", url, token);
}

} // namespace summit::desktop
