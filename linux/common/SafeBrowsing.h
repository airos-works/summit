// Summit for Linux: fraudulent and malicious website warnings (#150, #435,
// #483), as air/OS's src/ui/SafeBrowsingService does them. Three block
// lists (Phishing Army's domains, malware-filter's phishing addresses and
// URLhaus malware addresses) are downloaded every hour as
// Summit's own requests (Protections' DownloadBlockList: the generic user
// agent, Preferences' proxy, conditional requests) and kept in
// ~/.local/share/summit/safe-browsing; addresses are checked against them on
// this computer (core/SafeBrowsing: hash prefixes of Safe Browsing's
// expressions), so nothing about the pages visited leaves it.
//
// Browser checks every page's and frame's navigation (redirects too) in its
// decide-policy handler, before the request is made, and every download:
// a listed page is replaced by a warning with Go Back and Visit This Site
// Anyway (the address is then allowed until Summit quits), a listed frame or
// download is stopped.
#pragma once

#include "core/ContentBlockerService.h"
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

namespace summit { class ListMirror; }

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
    // user chose to visit it anyway. Any thread, a few microseconds.
    summit::safebrowsing::Threat check(std::string_view url, summit::BrowsingKind) const;
    // "Visit This Site Anyway": that address is not checked again in windows of
    // the kind, until Summit quits or the last private or Tor window closes.
    void allowURL(std::string_view url, summit::BrowsingKind kind) { fDatabase.AllowURL(url, kind); }
    void windowsClosed(summit::BrowsingKind kind) { fDatabase.WindowsClosed(kind); }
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
    using Feed = safebrowsing::Feed;
    void run();
    bool updateFeed(Feed&, ListMirror&, std::string& error);
    void loadSettings();
    void saveSettings();

    std::filesystem::path fDirectory;
    summit::safebrowsing::Database fDatabase;
    std::atomic<bool> fEnabled { true }, fStopping { false }, fUpdating { false };
    // The lists on disk are in memory.
    std::atomic<bool> fRead { false };
    mutable std::mutex fReadMutex;
    mutable std::condition_variable fReadDone;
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
// The same page for one the filter lists block whole (#636).
std::string BlockedPageWarningPage(const summit::ContentBlockerService::PageBlock&, const std::string& url, const std::string& token,
    bool unrecorded);
constexpr const char* kSafetyScheme = "summit-safety";
// The document address of every page with such links, whatever address the tab
// shows: these pages belong to no website.
constexpr const char* kSafetyPage = "summit-safety:page";

} // namespace summit::desktop
