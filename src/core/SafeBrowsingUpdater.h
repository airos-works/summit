#pragma once
#include "ContentBlockerService.h"
#include "SafeBrowsing.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace summit { class ListMirror; }

// The lists of fraudulent and malicious sites (#150, #435, #483), kept in a
// folder of the profile and brought up to date every hour, and the question
// whether an address is on one. An address is looked up on this computer only.
// Windows uses it (#901); air/OS (src/ui/SafeBrowsingService) and Linux
// (linux/common/SafeBrowsing) have their own of the same behaviour.
namespace summit::safebrowsing {
// In seconds. The first download waits for the first windows.
struct UpdaterTimes {
    int64_t missing = 10, first = 60, interval = 3600, retry = 1800;
    int64_t wait = 500; // a page for the lists on disk, in milliseconds
};

class Updater {
public:
    using Fetch = ContentBlockerPlatform::Download (*)(const std::string& url, const std::string& etag, const std::string& lastModified,
        bool plainHTTP, const std::atomic<bool>& stopping, std::string& error);
    struct Status {
        bool enabled = true, updating = false;
        int64_t lastUpdate = 0; // when every list was up to date, seconds since the epoch; 0: never
        size_t phishing = 0, malware = 0;
        std::string error; // why the last update failed
    };

    ~Updater() { Stop(); }
    // Once. `changed`, from any thread: there is a new Status.
    void Start(const std::filesystem::path& directory, Fetch, std::function<void()> changed = {}, UpdaterTimes = {});
    // Waits for the thread. The lists that are loaded stay in use.
    void Stop();

    // None when it is off, when the address is on no list, or allowed. The
    // first pages of a start wait a moment for the lists on disk.
    Threat Check(std::string_view url, BrowsingKind) const;
    // In windows of that kind; private and Tor windows' until the last one closes.
    void AllowURL(std::string_view url, BrowsingKind kind) { fDatabase.AllowURL(url, kind); }
    void WindowsClosed(BrowsingKind kind) { fDatabase.WindowsClosed(kind); }
    // For tests: never open a real malicious site to see the warning.
    bool AddTestEntry(Threat threat, std::string_view url) { return fDatabase.AddTestEntry(threat, url); }
    bool Enabled() const { return fEnabled; }
    void SetEnabled(bool);
    void UpdateNow();
    Status Current() const;
    // `when`: lastUpdate as this platform writes a time.
    static std::string Describe(const Status&, const std::string& when);

private:
    void Run();
    void Load();
    void Save(); // with fMutex
    void Changed() const { if (fChanged) fChanged(); }

    std::filesystem::path fDirectory;
    Fetch fFetch = nullptr;
    std::function<void()> fChanged;
    UpdaterTimes fTimes;
    Database fDatabase;
    std::vector<Feed> fFeeds;
    std::atomic<bool> fEnabled { true }, fStopping { false }, fUpdating { false }, fRead { false };
    mutable std::mutex fMutex, fReadMutex;
    std::condition_variable fWake;
    mutable std::condition_variable fReadDone;
    bool fRequested = false;
    int64_t fLastUpdate = 0;
    std::string fLastError;
    std::thread fThread;
};

// What the page in place of a listed one says.
struct WarningText {
    std::string title, explanation, advice;
};
WarningText TextFor(Threat, const std::string& host);
}
