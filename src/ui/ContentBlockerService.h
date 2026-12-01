#pragma once
#include "core/ContentBlocker.h"
#include <GroupView.h>
#include <Messenger.h>
#include <SupportDefs.h>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

class BButton;
class BColumnListView;
class BLooper;
class BMenuField;
class BMessageRunner;
class BStringView;
class BTextControl;

namespace summit {
// Summit's built-in ad and tracker blocker (#318; the conversion is in
// core/ContentBlocker.h). It keeps the filter lists in the profile's
// ContentBlocker folder (the copies built into Summit until the first
// download), converts them for the level chosen in Preferences › Privacy and
// has the engine compile them into WebKit content rule lists, which every
// page of every window then uses (BWebKitSetContentRuleLists). The compiled
// lists are looked up again at the next start, so blocking starts with the
// first page; the lists are brought up to date in the background as they
// ask (EasyList: every 4 days), and a list that fails to download or to
// compile leaves the last good one in place.
//
// Sites the user turned the blocker off for are the contexts' business
// ("content-blocker" site permissions); the service only shows them.
class ContentBlockerService {
public:
    static ContentBlockerService& Shared();
    // Reads what was compiled before and applies it, then starts the
    // updater. Once, after BWebKitInitialize().
    void Start(const std::filesystem::path& directory, contentblocker::Level);
    // Before the engine goes.
    void Stop();
    void SetLevel(contentblocker::Level);
    contentblocker::Level CurrentLevel() const { return fLevel.load(); }
    // Preferences › Privacy › Update Now.
    void UpdateNow();
    // What Preferences shows (kept here by the application).
    void SetSitesOff(const std::set<std::string>&);
    std::set<std::string> SitesOff() const;

    struct ListStatus {
        std::string name, title, version;
        // "built-in" or "downloaded"
        std::string source;
        int64 updated = 0;
    };
    struct Status {
        contentblocker::Level level = contentblocker::Level::Standard;
        // The engine has lists for this level in use.
        bool active = false;
        // Downloading, converting or compiling.
        std::string activity;
        int64 lastCheck = 0;
        size_t networkRules = 0, hidingRules = 0;
        int64 compiledBytes = 0;
        double convertSeconds = 0, compileSeconds = 0;
        std::string error;
        std::vector<ListStatus> lists;
    };
    Status CurrentStatus() const;
    // The status as JSON, for the debugging server.
    std::string StatusJSON() const;

private:
    struct Source {
        std::string etag, lastModified;
        int64 updated = 0, expires = 0;
    };
    ContentBlockerService() = default;
    void Run();
    // Brings the lists that ask for it up to date; true when one changed.
    bool UpdateLists(bool all);
    // Converts the lists for the current level and has them compiled and
    // applied; false (and fError) when that failed.
    bool Rebuild(std::unique_lock<std::mutex>&);
    // Looks up the lists compiled before (this or an earlier start) and
    // applies them; false when one is missing.
    bool UseCompiled(std::unique_lock<std::mutex>&);
    // The text of a list: the downloaded copy, else the built-in one.
    std::string ListText(const contentblocker::FilterList&, std::string& source) const;
    // Waits for the engine's answer to request; false when it failed.
    bool WaitForEngine(std::unique_lock<std::mutex>&, uint64 request, std::string& error, int64* size = nullptr, double* seconds = nullptr);
    void EngineAnswered(BMessage*);
    void Apply(const std::vector<std::string>& identifiers);
    void LoadSettings();
    void SaveSettings();

    class Replies;
    friend class Replies;
    std::filesystem::path fDirectory;
    std::atomic<contentblocker::Level> fLevel { contentblocker::Level::Standard };
    std::atomic<bool> fStopping { false };
    bool fStarted = false;
    mutable std::mutex fMutex;
    std::condition_variable fWake;
    bool fUpdateRequested = false, fLevelChanged = false;
    BLooper* fReplies = nullptr;
    uint64 fNextRequest = 1;
    // Engine answers by request: error ("" for success), size, seconds.
    struct Answer {
        std::string error;
        int64 size = 0;
        double seconds = 0;
    };
    std::map<uint64, Answer> fAnswers;
    // What the compiled lists were made from (ConversionKey) and of.
    std::string fCompiledKey;
    contentblocker::Level fCompiledLevel = contentblocker::Level::Off;
    std::vector<std::string> fCompiled;
    bool fActive = false;
    std::string fActivity, fError;
    int64 fLastCheck = 0, fCompiledBytes = 0;
    size_t fNetworkRules = 0, fHidingRules = 0;
    double fConvertSeconds = 0, fCompileSeconds = 0;
    std::map<std::string, Source> fSources;
    std::map<std::string, contentblocker::ListInfo> fInfo;
    std::set<std::string> fSitesOff;
    std::thread fThread;
};

// Preferences › Privacy's part for the blocker: the level, what the lists
// are and when they were updated, and the sites it is off for. Changes go to
// owner as kPreferencesChanged ("content_blocking") and
// kSitePermissionChange ("content-blocker": 0 off for the site, -1 on again).
class ContentBlockerPreferences : public BGroupView {
public:
    explicit ContentBlockerPreferences(BMessenger owner);
    ~ContentBlockerPreferences() override;
    void AttachedToWindow() override;
    void DetachedFromWindow() override;
    void MessageReceived(BMessage*) override;

private:
    void ShowStatus();
    void AddSite();
    BMessenger fOwner;
    BMenuField* fLevel = nullptr;
    BStringView* fHint = nullptr;
    BStringView* fStatus = nullptr;
    BStringView* fDetails = nullptr;
    BButton* fUpdate = nullptr;
    BColumnListView* fSites = nullptr;
    BTextControl* fSiteInput = nullptr;
    BButton* fSiteAdd = nullptr;
    BButton* fSiteRemove = nullptr;
    std::vector<std::string> fSiteEntries;
    std::unique_ptr<BMessageRunner> fRefresh;
};
} // namespace summit
