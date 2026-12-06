#include "PrivacyStatsService.h"
#include "core/ContentBlockerService.h"
#include "ProtectionEvents.h"
#include <OS.h>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace summit {
namespace {
// How long a change waits before it is written: a busy page reports many
// events a second, and the counts are not worth a write each.
constexpr auto kSaveDelay = std::chrono::seconds(30);
}

PrivacyStatsService& PrivacyStatsService::Shared()
{
    static PrivacyStatsService service;
    return service;
}

void PrivacyStatsService::Start(const std::filesystem::path& file)
{
    std::lock_guard lock(fMutex);
    if (fStarted) return;
    fFile = file;
    fStarted = true;
    fThread = std::thread([this] { Run(); });
}

void PrivacyStatsService::Stop()
{
    {
        std::lock_guard lock(fMutex);
        if (!fStarted || fStopping) return;
        fStopping = true;
    }
    fWake.notify_all();
    if (fThread.joinable()) fThread.join();
    Save(false);
}

void PrivacyStatsService::LoadIfNeeded()
{
    if (fLoaded || !fStarted) return;
    fLoaded = true;
    std::string error;
    // A damaged file is not worth keeping: the counts start again.
    if (!fStats.Load(fFile, error))
        std::fprintf(stderr, "Summit: privacy statistics not read (%s): starting afresh\n", error.c_str());
    if (fStats.Prune(std::time(nullptr))) Changed();
}

void PrivacyStatsService::Changed()
{
    if (fDirty) return;
    fDirty = true;
    fWake.notify_all();
}

void PrivacyStatsService::Run()
{
    rename_thread(find_thread(nullptr), "privacy statistics");
    std::unique_lock lock(fMutex);
    // Read now rather than on the first page's events, off the windows' threads.
    LoadIfNeeded();
    while (!fStopping) {
        fWake.wait(lock, [this] { return fStopping || fDirty; });
        if (fStopping) break;
        fWake.wait_for(lock, kSaveDelay, [this] { return fStopping; });
        if (fStopping) break;
        lock.unlock();
        Save(false);
        lock.lock();
    }
}

void PrivacyStatsService::Save(bool always)
{
    std::lock_guard saving(fSaveMutex);
    std::string text;
    {
        std::lock_guard lock(fMutex);
        if (!fStarted || (!fDirty && !always)) return;
        LoadIfNeeded();
        fStats.Prune(std::time(nullptr));
        text = fStats.ToJSON();
        fDirty = false;
    }
    std::string error;
    if (PrivacyStats::SaveText(fFile, text, error)) return;
    std::fprintf(stderr, "Summit: could not save the privacy statistics: %s\n", error.c_str());
    // Tried again with the next change's write.
    std::lock_guard lock(fMutex);
    fDirty = true;
}

void PrivacyStatsService::RecordBlocked(const std::string& url, const std::string& pageURL, bool tracker, const std::string& type)
{
    std::lock_guard lock(fMutex);
    if (!fStarted || fStopping) return;
    LoadIfNeeded();
    fStats.RecordBlocked(std::time(nullptr), url, pageURL, tracker, type);
    Changed();
}

void PrivacyStatsService::RecordCookiesRefused()
{
    std::lock_guard lock(fMutex);
    if (!fStarted || fStopping) return;
    LoadIfNeeded();
    fStats.RecordCookiesRefused(std::time(nullptr));
    Changed();
}

void PrivacyStatsService::RecordHttpsUpgrade()
{
    std::lock_guard lock(fMutex);
    if (!fStarted || fStopping) return;
    LoadIfNeeded();
    fStats.RecordHttpsUpgrade(std::time(nullptr));
    Changed();
}

void PrivacyStatsService::RecordDangerousBlocked()
{
    std::lock_guard lock(fMutex);
    if (!fStarted || fStopping) return;
    LoadIfNeeded();
    fStats.RecordDangerousBlocked(std::time(nullptr));
    Changed();
}

void PrivacyStatsService::RecordFingerprinting()
{
    std::lock_guard lock(fMutex);
    if (!fStarted || fStopping) return;
    LoadIfNeeded();
    fStats.RecordFingerprinting(std::time(nullptr));
    Changed();
}

void PrivacyStatsService::RecordParametersStripped(uint32 count)
{
    std::lock_guard lock(fMutex);
    if (!fStarted || fStopping || !count) return;
    LoadIfNeeded();
    fStats.RecordParametersStripped(std::time(nullptr), count);
    Changed();
}

void PrivacyStatsService::ForgetSince(int64 since)
{
    {
        std::lock_guard lock(fMutex);
        if (!fStarted) return;
        LoadIfNeeded();
        if (!fStats.ForgetSince(since)) return;
        fDirty = true;
    }
    // At once: what was cleared must not stay on disk for half a minute.
    Save(true);
}

void PrivacyStatsService::ForgetSite(const std::string& site)
{
    {
        std::lock_guard lock(fMutex);
        if (!fStarted) return;
        LoadIfNeeded();
        if (!fStats.ForgetSite(site)) return;
        fDirty = true;
    }
    Save(true);
}

PrivacyStats::Totals PrivacyStatsService::Totals()
{
    std::lock_guard lock(fMutex);
    LoadIfNeeded();
    return fStats.TotalsFor(std::time(nullptr));
}

PrivacyStats::Report PrivacyStatsService::Report(size_t limit)
{
    std::lock_guard lock(fMutex);
    LoadIfNeeded();
    return fStats.MakeReport(std::time(nullptr), limit);
}

void RecordForStatistics(const ProtectionEvent& event)
{
    auto& statistics = PrivacyStatsService::Shared();
    if (event.kind == "blocked" || event.kind == "redirected" || event.kind == "cloaked") {
        // An alias of a tracker's host (#341) counts as that tracker, under
        // the tracker's own name rather than the site's subdomain.
        const bool cloaked = event.kind == "cloaked";
        const auto why = ContentBlockerService::Shared().WhyBlocked(event.url, event.list);
        // A cookie notice's consent platform or an annoyance is neither a
        // tracker nor an ad: the page's panel counts it, the report not.
        if (!cloaked && (why.category == contentblocker::Category::CookieNotices || why.category == contentblocker::Category::Annoyances))
            return;
        const bool tracker = cloaked || why.tracker;
        statistics.RecordBlocked(cloaked && !event.cname.empty() ? event.cname : event.url, event.pageURL, tracker, event.type);
    } else if (event.kind == "cookies") {
        statistics.RecordCookiesRefused();
    } else if (event.kind == "https") {
        statistics.RecordHttpsUpgrade();
    } else if (event.kind == "stripped") {
        // Link tracking protection (#324), once the engine reports it.
        statistics.RecordParametersStripped(1);
    }
}
} // namespace summit
