#pragma once
#include "core/SafeBrowsing.h"
#include <GroupView.h>
#include <SupportDefs.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

class BButton;
class BCheckBox;
class BMessageRunner;
class BStringView;

namespace summit {
class ListMirror;

// A GET of a block list without cookies, conditional on the copy kept
// (If-None-Match / If-Modified-Since; status 304: unchanged): Safe
// Browsing's lists and the content blocker's filter lists (#318). error says
// why there was no answer; plainHTTP allows http:// (a test server's list).
struct BlockListDownload {
    long status = 0;
    std::string body, etag, lastModified;
};
BlockListDownload DownloadBlockList(const std::string& url, const std::string& etag, const std::string& lastModified,
    bool plainHTTP, const std::atomic<bool>& stopping, std::string& error);

// Fraudulent and malicious website warnings (#150, #435). Summit checks
// pages, frames and downloads locally against Phishing Army's domains,
// malware-filter's phishing URLs and the URLhaus malware list. The updater
// checks hourly and keeps hashes in the profile's SafeBrowsing folder.
// Engines with BWebKitSetNavigationCheck ask before a request is made.
// With older engines the window stops a listed page when it starts loading.
class SafeBrowsingService {
public:
    static SafeBrowsingService& Shared();
    // Reads the settings and lists kept in directory, puts the check in front
    // of the engine's navigations and starts the updater. Once. The CRLSet
    // is kept in revocationsDirectory (default: directory), a folder the network
    // process can read.
    void Start(const std::filesystem::path& directory, const std::filesystem::path& revocationsDirectory = {});
    // Before the engine goes: no more checks, the updater stops.
    void Stop();
    // The list url is on, None when it is on none, checking is off, or the
    // user chose to visit it anyway. Any thread, a few microseconds.
    safebrowsing::Threat Check(std::string_view url, BrowsingKind) const;
    // The same for the engine's check, which does not know whose page it is: a
    // window whose choice lets the page through passes it briefly.
    safebrowsing::Threat Listed(std::string_view url) const;
    // "Visit This Site Anyway": that address is not checked again in windows of
    // the kind, until Summit quits or the last private or Tor window closes.
    void AllowURL(std::string_view url, BrowsingKind);
    void WindowsClosed(BrowsingKind);
    // The window's answer for one address that the engine stopped: for a few seconds.
    void PassBriefly(const std::string& url);
    // Before the first page of a start: until the lists kept from last time
    // are in memory, this long at most. False: they are not.
    bool WaitForLists(std::chrono::milliseconds longest);
    bool Enabled() const { return fEnabled.load(); }
    void SetEnabled(bool);
    // Preferences › Security › Update Now.
    void UpdateNow();
    // Whether the engine checks navigations itself.
    static bool EngineChecks();
    struct Status {
        bool enabled = true, updating = false;
        // Seconds since the epoch of the last time every list was up to date (0: never).
        int64 lastUpdate = 0;
        size_t phishing = 0, malware = 0;
        // Why the last update failed, empty when it did not.
        std::string error;
    };
    Status CurrentStatus() const;
private:
    using Feed = safebrowsing::Feed;
    SafeBrowsingService() = default;
    void Run();
    // Brings one list up to date; false (and error) when it could not.
    bool UpdateFeed(Feed&, ListMirror&, std::string& error);
    void LoadSettings();
    void SaveSettings();
    std::filesystem::path fDirectory, fRevocations;
    safebrowsing::Database fDatabase;
    std::atomic<bool> fEnabled { true };
    std::atomic<bool> fStopping { false };
    std::atomic<bool> fUpdating { false };
    mutable std::mutex fMutex;
    std::condition_variable fWake, fRead;
    std::atomic<bool> fListsRead { false };
    bool fUpdateRequested = false;
    int64 fLastUpdate = 0;
    std::string fLastError;
    std::vector<Feed> fFeeds;
    std::thread fThread;
    bool fStarted = false;
    mutable std::mutex fPassedMutex;
    std::map<std::string, std::chrono::steady_clock::time_point> fPassed; // PassBriefly's
};

// Preferences › Security: the setting, when the lists were last brought up to
// date and Update Now.
class SecurityPreferences : public BGroupView {
public:
    SecurityPreferences();
    ~SecurityPreferences() override;
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;
private:
    void ShowStatus();
    BCheckBox* fEnabled;
    BStringView* fStatus;
    BStringView* fCounts;
    BButton* fUpdate;
    std::unique_ptr<BMessageRunner> fRefresh;
};
}
