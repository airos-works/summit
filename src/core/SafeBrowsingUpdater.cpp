#include "SafeBrowsingUpdater.h"
#include "OwnConnections.h"
#include "PrivacyStats.h"
#include "SafeBrowsingUpdate.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>

using nlohmann::json;

namespace summit::safebrowsing {
namespace {
int64_t Now() { return int64_t(std::time(nullptr)); }
}

void Updater::Start(const std::filesystem::path& directory, Fetch fetch, std::function<void()> changed, UpdaterTimes times)
{
    if (fThread.joinable()) return;
    fDirectory = directory;
    fFetch = fetch;
    fChanged = std::move(changed);
    fTimes = times;
    std::error_code ignored;
    std::filesystem::create_directories(fDirectory, ignored);
    fFeeds = Feeds(true);
    Load();
    // The lists are a few MB: read on the thread.
    fThread = std::thread([this] { Run(); });
}

void Updater::Stop()
{
    {
        std::lock_guard lock(fMutex);
        fStopping = true;
    }
    fWake.notify_all();
    if (fThread.joinable()) fThread.join();
}

Threat Updater::Check(std::string_view url, BrowsingKind kind) const
{
    if (!fEnabled || fStopping) return Threat::None;
    if (!fRead) {
        std::unique_lock lock(fReadMutex);
        fReadDone.wait_for(lock, std::chrono::milliseconds(fTimes.wait), [this] { return fRead || !fThread.joinable(); });
    }
    return fDatabase.Check(url, kind);
}

void Updater::SetEnabled(bool enabled)
{
    if (fEnabled.exchange(enabled) == enabled) return;
    {
        std::lock_guard lock(fMutex);
        Save();
    }
    fWake.notify_all();
}

void Updater::UpdateNow()
{
    {
        std::lock_guard lock(fMutex);
        fRequested = true;
    }
    fWake.notify_all();
}

Updater::Status Updater::Current() const
{
    Status status;
    status.enabled = fEnabled;
    status.updating = fUpdating;
    status.phishing = fDatabase.Count(List::Phishing) + fDatabase.Count(List::PhishingURLs);
    status.malware = fDatabase.Count(List::Malware);
    std::lock_guard lock(fMutex);
    status.lastUpdate = fLastUpdate;
    status.error = fLastError;
    return status;
}

std::string Updater::Describe(const Status& status, const std::string& when)
{
    if (status.updating) return "Updating the lists…";
    if (!status.error.empty())
        return (status.lastUpdate ? "Could not update the lists; last updated " + when + ". " : std::string("Could not download the lists. ")) + status.error;
    if (!status.lastUpdate) return "The lists have not been downloaded yet.";
    return "Lists updated " + when + ". " + FormatCount(status.phishing) + " phishing entries and " + FormatCount(status.malware) + " malware addresses.";
}

void Updater::Load()
{
    std::ifstream in(fDirectory / "settings.json");
    const json settings = in ? json::parse(in, nullptr, false) : json();
    if (!settings.is_object()) return;
    const auto of = [&](const char* key, auto fallback) {
        const auto found = settings.find(key);
        if (found == settings.end()) return fallback;
        try { return found->template get<decltype(fallback)>(); } catch (const json::exception&) { return fallback; }
    };
    fEnabled = of("enabled", true);
    fLastUpdate = of("lastUpdate", int64_t(0));
    fLastError = of("lastError", std::string());
    RestoreFeeds(fFeeds, settings);
}

void Updater::Save()
{
    const json settings = { { "enabled", fEnabled.load() }, { "lastUpdate", fLastUpdate }, { "lastError", fLastError }, { "feeds", SaveFeeds(fFeeds) } };
    const auto path = fDirectory / "settings.json", next = fDirectory / "settings.json.new";
    {
        std::ofstream out(next, std::ios::trunc | std::ios::binary);
        out << settings.dump(2, ' ', false, json::error_handler_t::replace) << "\n";
        if (!out.flush()) return;
    }
    std::error_code ignored;
    std::filesystem::rename(next, path, ignored);
}

void Updater::Run()
{
    for (const auto& feed : fFeeds) {
        std::string error;
        if (auto list = HashList::Load(ListPath(fDirectory, feed), error)) fDatabase.SetList(feed.list, std::move(*list));
    }
    {
        std::lock_guard ready(fReadMutex);
        fRead = true;
    }
    fReadDone.notify_all();
    Changed();
    const bool complete = std::ranges::all_of(fFeeds, [this](const Feed& feed) { return fDatabase.Count(feed.list) != 0; });
    std::unique_lock lock(fMutex);
    int64_t next = complete ? std::max(fLastUpdate + fTimes.interval, Now() + fTimes.first) : Now() + fTimes.missing;
    while (!fStopping) {
        fWake.wait_for(lock, std::chrono::seconds(fEnabled ? std::clamp<int64_t>(next - Now(), 1, 3600) : 3600),
            [&] { return fStopping || fRequested || (fEnabled && Now() >= next); });
        if (fStopping) break;
        // Only Tor windows (#831).
        if (!fRequested && ScheduledConnectionsWait() && Now() >= next) next = Now() + kScheduledConnectionWait;
        if (!fRequested && (!fEnabled || Now() < next)) continue;
        fRequested = false;
        fUpdating = true;
        auto feeds = fFeeds;
        lock.unlock();
        Changed();
        std::string error;
        if (OwnConnectionAllowed("site-warnings")) {
            ListMirror mirror(fDirectory);
            for (auto& feed : feeds) {
                std::string failure;
                if (!UpdateFeed(feed, fDirectory, fDatabase, mirror, fFetch, fStopping, failure) && !failure.empty())
                    error += (error.empty() ? "" : " ") + failure;
                if (fStopping) break;
            }
        } else
            error = OwnConnectionOffText("site-warnings");
        lock.lock();
        fUpdating = false;
        if (fStopping) break;
        fFeeds = std::move(feeds);
        if (error.empty()) fLastUpdate = Now();
        next = Now() + (error.empty() ? fTimes.interval : fTimes.retry);
        fLastError = std::move(error);
        Save();
        lock.unlock();
        Changed();
        lock.lock();
    }
}

WarningText TextFor(Threat threat, const std::string& host)
{
    WarningText text;
    const bool malware = threat == Threat::Malware;
    text.title = malware ? "Dangerous Website Warning" : "Deceptive Website Warning";
    text.explanation = malware
        ? "This address on " + host + " is marked as dangerous. Visiting it may install programs that steal your information or damage your computer."
        : "This page on " + host + " may impersonate a trusted site to trick you into giving away your passwords, credit card numbers or other personal information.";
    text.advice = "Summit recommends that you go back.";
    return text;
}
}
