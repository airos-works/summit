// Summit for Linux: fraudulent and malicious website warnings (#150, #435,
// #483), as air/OS's src/ui/SafeBrowsingService does them. Two free block
// lists (Phishing Army's phishing domains, abuse.ch URLhaus's malware
// addresses as malware-filter republishes them) are downloaded every hour as
// Summit's own requests (Protections' DownloadBlockList: the generic user
// agent, Preferences' proxy, conditional requests) and kept in
// ~/.local/share/summit/safe-browsing; addresses are checked against them on
// this computer (core/SafeBrowsing: hash prefixes of Safe Browsing's
// expressions), so nothing about the pages visited leaves it.
//
// Browser checks every page's and frame's navigation (redirects too) in its
// decide-policy handler, before the request is made, and every download:
// a listed page is replaced by a warning with Go Back and Visit This Site
// Anyway (the host is then allowed until Summit quits), a listed frame or
// download is stopped.
#pragma once

#include "core/SafeBrowsing.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace summit::desktop {

class SafeBrowsing {
public:
    SafeBrowsing() = default;
    ~SafeBrowsing();
    // Stops the updater and waits for it (as Summit quits: a list still being
    // read when exit() ran crashed in OpenSSL's exit handlers). The lists
    // loaded stay in use.
    void stop();

    // Reads the settings and lists kept in directory and starts the updater
    // (its first download waits a while). Once.
    void start(const std::filesystem::path& directory);
    // The list url is on; None when it is on none, checking is off, or the
    // user chose to visit its host anyway. Any thread, a few microseconds.
    summit::safebrowsing::Threat check(std::string_view url) const;
    // "Visit This Site Anyway": url's host is not checked again until Summit quits.
    void allowHost(std::string_view url) { fDatabase.AllowHost(url); }
    bool enabled() const { return fEnabled.load(); }
    void setEnabled(bool);
    // Preferences › Security › Update Now.
    void updateNow();

    struct Status {
        bool enabled = true, updating = false;
        // Seconds since the epoch of the last time every list was up to date (0: never).
        int64_t lastUpdate = 0;
        size_t phishing = 0, malware = 0;
        // Why the last update failed, empty when it did not.
        std::string error;
    };
    Status status() const;
    // "Lists updated 11 Dec 14:02: 152,158 phishing and 3,021 malware addresses."
    static std::string describe(const Status&);

private:
    struct Feed {
        summit::safebrowsing::Threat threat;
        const char* name;
        std::vector<std::string> urls;
        bool custom = false;
        std::string etag {}, lastModified {}, verifiedDigest {};
        int64_t updated = 0;
    };
    void run();
    bool updateFeed(Feed&, std::string& error);
    void loadSettings();
    void saveSettings();

    std::filesystem::path fDirectory;
    summit::safebrowsing::Database fDatabase;
    std::atomic<bool> fEnabled { true }, fStopping { false }, fUpdating { false };
    mutable std::mutex fMutex;
    std::condition_variable fWake;
    bool fUpdateRequested = false, fStarted = false;
    int64_t fLastUpdate = 0;
    std::string fLastError;
    std::vector<Feed> fFeeds;
    std::thread fThread;
};

// The page shown instead of a listed one: the threat's title and explanation
// for url's host, and links to Go Back and Visit This Site Anyway that carry
// token (summit-safety:back?token=…, summit-safety:visit?token=…), which
// Browser takes from the tab showing it only.
std::string SafetyWarningPage(summit::safebrowsing::Threat, const std::string& url, const std::string& token);
constexpr const char* kSafetyScheme = "summit-safety";

} // namespace summit::desktop
