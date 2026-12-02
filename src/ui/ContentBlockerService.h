#pragma once
#include "core/ContentBlocker.h"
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

class BLooper;

namespace summit {
// Summit's built-in ad and tracker blocker (#318; the conversion is in
// core/ContentBlocker.h). It keeps the filter lists in the profile's
// ContentBlocker folder (the copies built into Summit until the first
// download), converts them and has the engine compile them into WebKit
// content rule lists, which every page of every window then uses
// (BWebKitSetContentRuleLists). The compiled lists are looked up again at the
// next start, so blocking starts with the first page; the lists are brought
// up to date in the background as they ask (EasyList: every 4 days), and a
// list that fails to download or to compile leaves the last good one in
// place.
//
// The lists (#320) are those of the catalogue the user has on (the default
// ones unless turned off), lists added by address or from a file, and the
// user's own filters (My filters). They are converted in groups, each its own
// set of compiled lists that the engine turns on and off per site:
// - "summit": ads, privacy, security, regional and custom lists and My
//   filters ("summit-network-N", "summit-hiding", "summit-aggressive",
//   "summit-csp");
// - "summit-cname": Brave's list of first-party trackers hidden behind
//   aliases (#341), which Standard applies to a site's own requests too;
// - "summit-cookies": Hide cookie notices (#337);
// - "summit-annoyances": the other annoyance switches (#337).
//
// Per-site choices (blocking level, sites it is off for) are the contexts'
// business ("content-blocker" site permissions, given by the application from
// the profile); the service only shows the sites it is off for.
class ContentBlockerService {
public:
    static ContentBlockerService& Shared();
    // Reads what was compiled before and applies it, then starts the
    // updater. Once, after BWebKitInitialize(). Nothing is downloaded or
    // compiled on the start's path: the first check waits for the windows
    // of the start (the compiled lists apply meanwhile).
    void Start(const std::filesystem::path& directory, contentblocker::Level);
    // Before the engine goes.
    void Stop();
    void SetLevel(contentblocker::Level);
    contentblocker::Level CurrentLevel() const { return fLevel.load(); }
    // Preferences › Privacy › Update Now: every list (name empty) or one.
    void UpdateNow(const std::string& name = { });
    // What Preferences shows (kept here by the application).
    void SetSitesOff(const std::set<std::string>&);
    std::set<std::string> SitesOff() const;

    // The lists of Preferences › Privacy › Filter lists (#320): the
    // catalogue's, then those the user added, in conversion order.
    struct ListState {
        contentblocker::FilterList list;
        bool enabled = false;
        // "built-in", "downloaded", "file" (added from a file), "none" (not
        // downloaded yet).
        std::string source;
        // When the copy in use was downloaded (0: never), and its version
        // ("! Version:" or "! Last modified:").
        int64 updated = 0;
        std::string version, homepage;
        // Rules of the list that were converted, at the last conversion
        // (0 when off or not converted yet).
        size_t rules = 0;
        // Why the last download failed (the last good copy stays in use).
        std::string error;
    };
    std::vector<ListState> Lists() const;
    // Turns a catalogue list or an added one on or off; the lists are
    // converted again (and an optional list downloaded first).
    void SetListEnabled(const std::string& name, bool enabled);
    // Adds a list by address (downloaded in the background; the answer is
    // the list's name, or empty and error set when the address is not one
    // Summit can fetch) or from a file (copied into the profile; error when
    // it is not a filter list or hosts file).
    std::string AddList(const std::string& url, std::string& error);
    std::string AddListFile(const std::filesystem::path& file, std::string& error);
    // Removes a list the user added (catalogue lists are only turned off).
    void RemoveList(const std::string& name);

    // My filters: the user's own rules, one per line, applied after the lists
    // (and trusted, as uBlock Origin trusts the user's filters when asked).
    std::string MyFilters() const;
    void SetMyFilters(const std::string& text);
    // A rule from Block Element… (#320), added at the end.
    void AddMyFilter(const std::string& rule);
    // The lines of text Summit does not apply and why (WhyNotApplied):
    // (line number from 1, reason).
    static std::vector<std::pair<size_t, std::string>> Problems(const std::string& text);

    // Preferences › Privacy's annoyance switches (#337): "cookie-notices"
    // (on unless turned off), "social", "notices", "chat"; each turns its
    // lists (ListsForSwitch) on or off.
    bool SwitchOn(const std::string& name) const;
    void SetSwitch(const std::string& name, bool on);

    // The regional lists for the system's language that the first start
    // offers (none when the user already answered or none exists), and the
    // answer.
    std::vector<contentblocker::FilterList> RegionalOffer() const;
    void AnswerRegionalOffer(bool accept);

    // Why a request was blocked (#319, #342): the list it most likely came
    // from (a ||host^ rule of it, the host index), else the group the
    // compiled list belongs to.
    struct Why {
        // The list's name and title ("easyprivacy", "EasyPrivacy"); empty
        // when unknown.
        std::string list, title;
        contentblocker::Category category = contentblocker::Category::Custom;
        // Ads or trackers, for the privacy statistics.
        bool tracker = false;
    };
    Why WhyBlocked(const std::string& url, const std::string& identifier) const;
    // The rule of a list that blocks url, for the shield panel's details
    // (reads the list: not on a window's thread for long lists).
    std::string RuleFor(const std::string& list, const std::string& url) const;

    // A text built into the application (resources/content-blocker):
    // "picker" (picker.js), "procedural", "scriptlets", "redirects", or a
    // bundled list by name; empty when missing.
    static std::string BuiltInText(const std::string& name);

    struct Status {
        contentblocker::Level level = contentblocker::Level::Standard;
        // The engine has lists in use.
        bool active = false;
        // Downloading, converting or compiling.
        std::string activity;
        int64 lastCheck = 0;
        size_t networkRules = 0, hidingRules = 0, scriptlets = 0;
        int64 compiledBytes = 0;
        double convertSeconds = 0, compileSeconds = 0;
        std::string error;
    };
    Status CurrentStatus() const;
    // The status as JSON, for the debugging server.
    std::string StatusJSON() const;

private:
    struct Source {
        std::string etag, lastModified;
        int64 updated = 0, expires = 0;
        std::string error;
    };
    // A list the user added.
    struct Custom {
        std::string name, title, url;
        bool enabled = true, file = false;
    };
    // One group's compiled lists.
    struct Compiled {
        std::string key;
        std::vector<std::string> identifiers;
        size_t networkRules = 0, hidingRules = 0, scriptlets = 0;
        int64 bytes = 0;
    };
    ContentBlockerService() = default;
    void Run();
    // Brings the enabled lists that ask for it up to date (all of them, or
    // the one named); true when one changed.
    bool UpdateLists(bool all, const std::string& only);
    // Converts each group whose lists changed and has it compiled; false
    // (and fError) when one failed. Then applies them all.
    bool Rebuild(std::unique_lock<std::mutex>&);
    // The main group (myFilters) sets pageExceptions to its lists' page-wide
    // exceptions; the other groups convert them as one more list of theirs
    // (contentblocker::PageExceptions()).
    bool RebuildGroup(std::unique_lock<std::mutex>&, const std::string& prefix, const std::vector<contentblocker::FilterList>& lists,
        bool myFilters, const contentblocker::Options&, std::string& pageExceptions);
    // Builds the host index (WhyBlocked) and gives the engine the tracker
    // hosts for CNAME uncloaking (#341), from the texts of the lists in use.
    void IndexLists(std::unique_lock<std::mutex>&);
    // Looks up the lists compiled before (this or an earlier start) and
    // applies them; false when one is missing.
    bool UseCompiled(std::unique_lock<std::mutex>&);
    // The text of a list: the downloaded copy, else the built-in one.
    std::string ListText(const contentblocker::FilterList&, std::string& source) const;
    std::vector<contentblocker::FilterList> EnabledLists() const;
    const contentblocker::Resources& Resources();
    // Waits for the engine's answer to request; false when it failed.
    bool WaitForEngine(std::unique_lock<std::mutex>&, uint64 request, std::string& error, int64* size = nullptr, double* seconds = nullptr);
    void EngineAnswered(BMessage*);
    void Apply();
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
    bool fUpdateRequested = false, fListsChanged = false;
    std::string fUpdateOnly;
    BLooper* fReplies = nullptr;
    uint64 fNextRequest = 1;
    struct Answer {
        std::string error;
        int64 size = 0;
        double seconds = 0;
    };
    std::map<uint64, Answer> fAnswers;
    std::map<std::string, Compiled> fCompiled;
    bool fActive = false;
    std::string fActivity, fError;
    int64 fLastCheck = 0;
    double fConvertSeconds = 0, fCompileSeconds = 0;
    std::map<std::string, Source> fSources;
    std::map<std::string, contentblocker::ListInfo> fInfo;
    std::map<std::string, size_t> fListRules;
    // Catalogue lists turned on or off against their default.
    std::map<std::string, bool> fChoices;
    std::vector<Custom> fCustom;
    bool fRegionalAnswered = false;
    std::set<std::string> fSitesOff;
    std::unique_ptr<contentblocker::Resources> fResources;
    // The conversion key of the resources the converter uses.
    std::string fResourcesKey;
    contentblocker::HostIndex fHosts;
    std::string fIndexedKey;
    std::thread fThread;
};

} // namespace summit
