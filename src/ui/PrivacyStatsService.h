#pragma once
#include "core/PrivacyStats.h"
#include <SupportDefs.h>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace summit {
// The profile's privacy statistics (#342; core/PrivacyStats.h): what the
// protections of normal windows did, which RecordForStatistics()
// (ProtectionEvents.h) gives it from the windows' threads. The file
// (privacy-stats.json in the profile folder) is read when first needed and
// written in the background half a minute after a change, at quit, and at
// once when Clear History removes counts. Every function may be called from
// any thread.
class PrivacyStatsService {
public:
    static PrivacyStatsService& Shared();
    // Stop(), if the application did not.
    ~PrivacyStatsService() { Stop(); }
    // Once, at start, for the profile's file. Until then (and in a run
    // without a profile) nothing is counted.
    void Start(const std::filesystem::path& file);
    // At quit: writes what changed.
    void Stop();

    void RecordBlocked(const std::string& url, const std::string& pageURL, bool tracker, const std::string& type);
    void RecordCookiesRefused();
    void RecordHttpsUpgrade();
    void RecordDangerousBlocked();
    void RecordFingerprinting();
    void RecordParametersStripped(uint32 count);

    // Clear History (SharedProfile): the days from since on (seconds since
    // the epoch), or all of them (since <= 0).
    void ForgetSince(int64 since);
    // Forget This Site (#426).
    void ForgetSite(const std::string& site);

    // The start page's card and the Privacy Report.
    PrivacyStats::Totals Totals();
    PrivacyStats::Report Report(size_t limit);

private:
    PrivacyStatsService() = default;
    // With fMutex held.
    void LoadIfNeeded();
    void Changed();
    void Run();
    // Writes the statistics if they changed (or always); takes fSaveMutex,
    // then fMutex while the text is made.
    void Save(bool always);

    std::mutex fMutex;
    // Held for a whole write, so that an older text never replaces a newer one.
    std::mutex fSaveMutex;
    std::condition_variable fWake;
    std::filesystem::path fFile;
    PrivacyStats fStats;
    bool fStarted = false, fLoaded = false, fDirty = false, fStopping = false;
    std::thread fThread;
};
} // namespace summit
