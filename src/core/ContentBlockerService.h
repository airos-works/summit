#pragma once
#include "BrowsingKind.h"
#include "core/ContentBlocker.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace summit {

// What ContentBlockerService needs from the platform it runs on: the
// engine's content rule list store (air/OS: BWebKitCompileContentRuleList
// and the others in WebKitView.h, src/ui/ContentBlockerPlatformHaiku.cpp;
// Android: the WPE engine's webkit_summit_content_blocker_* functions,
// android/app/src/main/cpp/ContentBlockerJni.cpp), the texts built into the
// application, the system's languages and downloads.
class ContentBlockerPlatform {
public:
    virtual ~ContentBlockerPlatform() = default;
    // Whether the engine has Summit's content blocker; Start() does nothing
    // without it.
    virtual bool Supported() const = 0;
    virtual bool UsesSystemWebKit() const { return false; }
    // Asynchronous, each answered with ContentBlockerService::EngineAnswered
    // (request), from any thread. sourcePath: the list's JSON.
    virtual void Compile(const std::string& store, const std::string& identifier, const std::string& sourcePath, uint64_t request) = 0;
    virtual void LookUp(const std::string& store, const std::string& identifier, uint64_t request) = 0;
    virtual void Remove(const std::string& store, const std::string& identifier) = 0;
    // The compiled lists every page uses.
    virtual void SetActive(const std::vector<std::string>& identifiers) = 0;
    // CNAME uncloaking (#341): whether the engine checks requests' canonical
    // names, and the hosts it checks them against.
    virtual bool UncloaksTrackers() const { return false; }
    virtual void SetCloakedTrackerHosts(const std::vector<std::string>&) { }
    // Whether the hosts are looked for in the lists only once the first
    // page's load started (PageLoadStarted): the libsoup ports (#484), where
    // finding them (about 70 ms on a desktop, more on a phone) stays out of
    // the start's way.
    virtual bool TrackerHostsAfterFirstLoad() const { return false; }
    // The first page wants to load and the hosts are on their way: its
    // requests to other hosts may wait for them, for a moment (#865). On the
    // thread that calls PageLoadStarted.
    virtual void TrackerHostsFollow() { }
    // A text built into the application (resources/content-blocker):
    // "picker", "procedural", "scriptlets", "redirects", "generic", or a
    // bundled list by name; empty when missing. Any thread.
    virtual std::string BuiltInText(const std::string& name) = 0;
    // The system's preferred languages ("de", "pt_BR"), first the first.
    virtual std::vector<std::string> Languages() = 0;
    // The profile's folder for compiled lists. With another name than before,
    // the old ones are not used and are removed after the start.
    virtual std::string StoreName() const { return "Store"; }
    // Lists compiled ahead of the first start (Windows: Setup, #599; the
    // others: the packages, #747), as a ContentBlocker folder (settings.json
    // and Store/); a new profile starts with copies of them. Empty when there
    // are none. Asked on the service's thread, for a new profile and for one
    // none of whose compiled lists can be used (after an update).
    virtual std::filesystem::path PreparedLists() const { return { }; }
    // Puts them in the profile's store and says what is in them
    // (settings.json's text). Android, whose lists are in the APK, writes
    // them there itself.
    virtual bool InstallPrepared(const std::filesystem::path& store, std::string& settings);
    // The prepared lists and the profile are the same user's, usually on one
    // disk: link the files instead of copying them (Windows, #797: 44 MB held
    // up a new profile's first page). Where that fails they are copied.
    virtual bool LinkPrepared() const { return false; }
    // The lists were converted or indexed, which takes hundreds of megabytes
    // with every list on, and that is free again: gives it back to the system
    // where the C library keeps it (#979). The service's thread.
    virtual void ReturnFreeMemory() { }
    // How many bytes of lists' text this device can prepare at one time (one
    // group's lists, #1000). Lists that do not fit are left out; the ones
    // that are on from the start and the user's own filters never are.
    // 0: no limit.
    virtual uint64_t LargestListText() const { return 0; }
    // Whether the last run may have ended because of what it did itself (out
    // of memory, a crash). False when the system knows another reason, such
    // as the user closing Summit.
    virtual bool MayHaveFailed() const { return true; }
    // Removes what an earlier compile cut short left outside the store (the
    // service's thread, once, some time after the start).
    virtual void RemoveLeftovers() { }
    struct Download {
        long status = 0;
        std::string body, etag, lastModified;
    };
    // A list or patch, without cookies; etag and lastModified make it
    // conditional (304). error says why it failed.
    virtual Download Fetch(const std::string& url, const std::string& etag, const std::string& lastModified, bool plainHTTP,
        const std::atomic<bool>& stopping, std::string& error) = 0;
};

// Summit's built-in ad and tracker blocker (#318; the conversion is in
// core/ContentBlocker.h). It keeps the filter lists in the profile's
// ContentBlocker folder (the copies built into Summit until the first
// download), converts them and has the engine compile them into WebKit
// content rule lists, which every page of every window then uses
// (ContentBlockerPlatform::SetActive). Shared by air/OS and Android. The compiled lists are looked up again at the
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
    // Once, before anything else (BuiltInText() needs it too).
    void SetPlatform(std::unique_ptr<ContentBlockerPlatform>);
    // Reads what was compiled before and applies it, then starts the
    // updater. Once, after the engine started. Nothing is downloaded or
    // compiled on the start's path: the first check waits for the windows
    // of the start (the compiled lists apply meanwhile).
    void Start(const std::filesystem::path& directory, contentblocker::Level);
    // Before the engine goes.
    void Stop();
    // Compiling lists ahead (#599, #747): once Stop() returned, leaves in
    // directory only what PreparedLists() needs: the groups' keys, the files'
    // hashes and the compiled lists, without the copy of their JSON the
    // engine keeps in each file and does not read. False: nothing usable there.
    static bool FinishPrepared(const std::filesystem::path& directory);
    // Whether the start's lists are in use (looked up, copied from
    // PreparedLists() or compiled) or none are wanted; true when the service
    // is not started. An application may hold its pages' first requests until
    // then (Windows, #599), so that no page loads unprotected. Any thread.
    bool ListsReady() const { return fListsReady.load(); }
    // A page's main-frame load started (any thread; no lock is taken).
    void PageLoadStarted();
    void SetLevel(contentblocker::Level);
    contentblocker::Level CurrentLevel() const { return fLevel.load(); }
    // Whether private or Tor sessions exist (#559). They block at least at
    // Standard whatever the level (#463), so at Off the lists are looked up
    // or compiled when the first one opens and are in use while any is
    // open; the application gives normal sessions "*" = 0 (Off), which
    // leaves every list off for their pages. Nothing changes at Standard
    // and Aggressive. The first private page may load unblocked while the
    // lists are made, as the first page after a start does.
    void SetPrivateSessions(bool open);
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
        int64_t updated = 0;
        std::string version, homepage;
        // Rules of the list that were converted, at the last conversion
        // (0 when off or not converted yet).
        size_t rules = 0;
        // Why the last download failed (the last good copy stays in use).
        std::string error;
        // Why an enabled list is not in use (#1000); empty when it is.
        std::string leftOut;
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
    // A rule from Block Element… (#320). True once the file has been saved.
    bool AddMyFilter(const std::string& rule);
    // The lines of text Summit does not apply and why (WhyNotApplied):
    // (line number from 1, reason).
    static std::vector<std::pair<size_t, std::string>> Problems(const std::string& text);

    // Preferences › Privacy's annoyance switches (#337): "cookie-notices"
    // (on unless turned off), "social", "notices", "chat"; each turns its
    // lists (ListsForSwitch) on or off.
    bool SwitchOn(const std::string& name) const;
    void SetSwitch(const std::string& name, bool on);
    // Click to load (#469; switch "embeds"): the sites (registrable domains)
    // whose embedded players and posts load without a click ("Always for
    // this site"), kept in settings.json ("embedSites"). Changing them
    // converts the annoyance lists again.
    std::vector<std::string> EmbedSites() const;
    bool EmbedsAllowed(const std::string& site) const;
    void SetEmbedsAllowed(const std::string& site, bool allowed);
    // A placeholder's Load: lets the frame address load on site until
    // Summit quits (not saved). False when the address cannot be one.
    bool AllowEmbedFrame(const std::string& site, const std::string& address);
    // Waits (up to timeout) until the engine has the embed rules changed so
    // far; true when it has.
    bool WaitForEmbedRules(std::chrono::milliseconds timeout);

    // Web fonts (#639): every site's default ("allow", "third-party", "all")
    // and the sites (registrable domains) with a choice of their own, from
    // the profile. A change converts the annoyance group again (the
    // generated list summit-fonts, contentblocker::FontRules), which is on
    // only while some fonts are blocked. Applied from each page's next load.
    void SetWebFonts(const std::string& global, const std::map<std::string, std::string>& sites);

    // The regional lists for the system's language that the first start
    // offers (none when the user already answered or none exists), and the
    // answer.
    std::vector<contentblocker::FilterList> RegionalOffer() const;
    void AnswerRegionalOffer(bool accept);

    // Pages the lists block whole (#636; contentblocker::DocumentBlocks,
    // mostly uBlock's Badware risks): the list that stops a page or frame at
    // url before it is requested, and its title; empty when none does. Not
    // when the user chose to visit the site anyway (SetPageAllowed), its
    // blocker is off (SetPageSitesOff), or the lists are not in use for the
    // page: kind says whose page it is, or nothing when that is
    // not known (air/OS's engine check: the lists apply when any session
    // uses them, ordinary windows' choices count, and the window lets a page
    // through for a session that does not use them, PassPageBriefly). Any thread; a few microseconds.
    struct PageBlock {
        std::string list, title;
        // A security list's (Badware risks, the malware and phishing URL
        // lists): the page is dangerous, not only an advertiser's.
        bool dangerous = false;
        bool empty() const { return list.empty(); }
    };
    PageBlock PageBlockedBy(const std::string& url, std::optional<BrowsingKind> kind) const;
    // A PageBlock's list and title for a list's name.
    PageBlock PageBlockOf(const std::string& list) const;
    // The warning's Visit This Site Anyway: the site's (CrossSiteCookieSite)
    // pages are not stopped again, as long as the profile keeps it
    // (settings.json, "pagesAllowed") for an ordinary window, until the last
    // window of the kind closes (WindowsClosed) for a private or a Tor one.
    // allowed false forgets it, whatever the kind (the shield panel's Forget).
    void SetPageAllowed(const std::string& url, BrowsingKind, bool allowed = true);
    void WindowsClosed(BrowsingKind);
    // Forget This Site: the choices settings.json keeps for a registrable
    // domain and its hosts (pagesAllowed, embedSites).
    void ForgetSite(const std::string& site);
    // Lets the pages of url's site load without the page check for a short
    // while: the window's answer for a tab whose blocker is off for the
    // page. A while, not one address: the load goes on through redirects
    // and HTTPS-First's upgrade and fallback, each checked again.
    void PassPageBriefly(const std::string& url);
    // The sites (registrable domains) whose pages are not checked: their
    // blocker is off or their shields are down (normal sessions' choices).
    void SetPageSitesOff(std::set<std::string> sites);
    // What the warning says about a page stopped for block (#636).
    static std::string PageBlockExplanation(const PageBlock& block, const std::string& host);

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
        int64_t lastCheck = 0;
        size_t networkRules = 0, hidingRules = 0, scriptlets = 0;
        int64_t compiledBytes = 0;
        double convertSeconds = 0, compileSeconds = 0;
        std::string error;
    };
    Status CurrentStatus() const;
    // The status as JSON, for the debugging server.
    std::string StatusJSON() const;

    // The engine's answer to a Compile or LookUp (platforms call it); error
    // empty when it succeeded.
    void EngineAnswered(uint64_t request, const std::string& error, int64_t size, double seconds);

private:
    struct Source {
        std::string etag, lastModified;
        int64_t updated = 0, expires = 0;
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
        int64_t bytes = 0;
    };
    ContentBlockerService() = default;
    void Run();
    // Brings the enabled lists that ask for it up to date (all of them, or
    // the one named); true when one changed.
    bool UpdateLists(bool all, const std::set<std::string>& only);
    // On a warm start, check the keys while reading the lists for the
    // index. Defer actual conversion and compilation if any key changed.
    using ListTexts = std::map<std::string, std::string>;
    void CompileOwnFirst(std::unique_lock<std::mutex>&);
    void DropOwnFirst();
    bool Rebuild(std::unique_lock<std::mutex>&, ListTexts* checkOnly = nullptr);
    // The main group (myFilters) sets pageExceptions to its lists' page-wide
    // exceptions; the other groups convert them as one more list of theirs
    // (contentblocker::PageExceptions()).
    bool RebuildGroup(std::unique_lock<std::mutex>&, const std::string& prefix, const std::vector<contentblocker::FilterList>& lists,
        bool myFilters, const contentblocker::Options&, std::string& pageExceptions, ListTexts* checked);
    // Builds the host index (WhyBlocked) and gives the engine the tracker
    // hosts for CNAME uncloaking (#341), from the texts of the lists in use.
    void IndexLists(std::unique_lock<std::mutex>&, const std::vector<contentblocker::FilterList>&, ListTexts* keep = nullptr, bool sentTrackerHosts = false);
    // Deferred on WPE until the first page. Only Main and Cname are needed.
    void SendDeferredTrackerHosts(std::unique_lock<std::mutex>&);
    void SendTrackerHosts(std::unique_lock<std::mutex>&, const std::vector<std::string_view>&, ListTexts& discard);
    // Looks up the lists compiled before (this or an earlier start) and
    // applies them; false when one is missing.
    bool UseCompiled(std::unique_lock<std::mutex>&);
    std::filesystem::path Store() const;
    // Copies the platform's PreparedLists() into a profile without compiled
    // lists; false when there are none.
    bool UsePrepared(std::unique_lock<std::mutex>&);
    // Whether one of them is damaged; its group's key is cleared then.
    bool PreparedDamaged(std::unique_lock<std::mutex>&);
    // The text of a list: the downloaded copy, else the built-in one.
    std::string ListText(const contentblocker::FilterList&) const;
    std::vector<contentblocker::FilterList> EnabledLists() const;
    // Without those that are left out. fMutex held.
    std::vector<contentblocker::FilterList> UsedLists() const;
    // The most bytes of lists' text to prepare for a group: the platform's
    // limit, or a lower one after an attempt that ended Summit; 0: no limit.
    // fMutex held.
    uint64_t LargestText(const std::string& prefix) const;
    const contentblocker::Resources& Resources();
    // Waits for the engine's answer to request; false when it failed.
    bool WaitForEngine(std::unique_lock<std::mutex>&, uint64_t request, std::string& error, int64_t* size = nullptr, double* seconds = nullptr);
    // Whether pages use the lists: the level is not Off, or private or Tor
    // sessions exist (SetPrivateSessions).
    bool ListsWanted() const;
    // Whether the user blocks web fonts anywhere (#639). fMutex held.
    bool FontsBlocked() const;
    void Apply();
    void LoadSettings();
    void SaveSettings();
    // Forgets what was learnt when one of these is turned on again: the user
    // asks for another try. fMutex held.
    void TryAgain(const std::string& name);

    std::unique_ptr<ContentBlockerPlatform> fPlatform;
    std::filesystem::path fDirectory;
    std::atomic<contentblocker::Level> fLevel { contentblocker::Level::Standard };
    std::atomic<bool> fPrivateSessions { false };
    std::atomic<bool> fStopping { false };
    std::atomic<bool> fListsReady { true };
    bool fNewProfile = false;
    // CNAME uncloaking's hosts wait for the first page load (#484).
    std::atomic<bool> fPageLoadStarted { false };
    bool fTrackerHostsPending = false;
    bool fStarted = false;
    mutable std::mutex fMutex;
    std::condition_variable fWake;
    bool fUpdateRequested = false, fListsChanged = false;
    // The lists asked for by name since the last round; every list with fUpdateAll.
    std::set<std::string> fUpdateOnly;
    bool fUpdateAll = false;
    uint64_t fNextRequest = 1;
    struct Answer {
        std::string error;
        int64_t size = 0;
        double seconds = 0;
    };
    std::map<uint64_t, Answer> fAnswers;
    std::map<std::string, Compiled> fCompiled;
    // Preparing the lists can need more memory than there is, and the system
    // then ends Summit (#970, #1000). The group being prepared is therefore
    // saved before; found at a start, it is what must not be tried again.
    struct Attempt {
        std::string group, key;
        uint64_t bytes = 0;
        bool optional = false; // with lists that could be left out
    };
    std::optional<Attempt> fAttempt;
    // The group whose preparation the last run did not end: its new lists may
    // be there in part.
    std::string fBrokenOff;
    // By group: bytes of text not to reach again, and the key of lists that
    // could not be prepared though there was nothing to leave out.
    std::map<std::string, uint64_t> fTextLimits;
    std::map<std::string, std::string> fFailedKeys;
    // Lists that are on from the start get a second try: Summit may have been
    // ended for another reason.
    std::map<std::string, std::string> fTriedKeys;
    enum class LeftOut { Device, Attempt };
    std::map<std::string, LeftOut> fLeftOut;
    // A new profile's prepared lists that are still to be compared with their
    // hashes.
    struct Prepared {
        std::string group, key, identifier, hash;
    };
    std::vector<Prepared> fPrepared;
    bool fActive = false;
    std::string fActivity, fError;
    int64_t fLastCheck = 0;
    bool fSettingsUnreadable = false; // they are there: not written over
    double fConvertSeconds = 0, fCompileSeconds = 0;
    std::map<std::string, Source> fSources;
    std::map<std::string, contentblocker::ListInfo> fInfo;
    std::map<std::string, size_t> fListRules;
    // Catalogue lists turned on or off against their default.
    std::map<std::string, bool> fChoices;
    std::vector<Custom> fCustom;
    std::set<std::string> fEmbedSites;
    std::string fWebFonts = "allow";
    std::map<std::string, std::string> fFontSites;
    std::set<std::pair<std::string, std::string>> fEmbedFrames;
    // Embed rule changes asked for, and those converted and applied.
    uint64_t fEmbedChanges = 0, fEmbedApplied = 0;
    bool fRegionalAnswered = false;
    std::set<std::string> fSitesOff;
    std::once_flag fResourcesOnce;
    std::unique_ptr<contentblocker::Resources> fResources;
    // The conversion key of the resources the converter uses.
    std::string fResourcesKey;
    contentblocker::HostIndex fHosts;
    std::string fIndexedKey;
    // The page check's state (#636), behind its own lock: the engine asks
    // on its main thread for every navigation. Taken after fMutex when both
    // are.
    mutable std::mutex fPageMutex;
    std::shared_ptr<const contentblocker::DocumentBlocks> fPages;
    std::set<std::string> fPagesAllowed, fPageSitesOff;
    PerBrowsingKind<std::set<std::string>> fPagesAllowedHere; // private and Tor windows'
    std::map<std::string, std::chrono::steady_clock::time_point> fPagesPassed;
    std::thread fThread;
};

} // namespace summit
