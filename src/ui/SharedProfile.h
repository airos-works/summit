#pragma once
#include "core/ContainerHistory.h"
#include "core/FormHistory.h"
#include "core/CloudSync.h"
#include "core/InternalPages.h"
#include "core/Profile.h"
#include "core/SinceLastVisit.h"
#include <Messenger.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace summit {
// The profile all browser windows share: bookmarks, history, settings and the
// saved session. Every window runs on its own thread, so all access goes
// through this object, and changes are announced to the windows with a
// kProfileChanged message ("changes": the bits below, "sender": the window
// that made the change, "icon_url" for kIconChanged).
class SharedProfile {
public:
    enum : uint32 {
        kHistoryChanged = 1 << 0,
        kHistoryCleared = 1 << 1,
        kBookmarksChanged = 1 << 2,
        kSettingsChanged = 1 << 3,
        kIconChanged = 1 << 4,
        // A site's zoom changed: "zoom_key" names it, "private" says whether
        // for private windows (which keep their own, unsaved, zoom levels).
        kZoomChanged = 1 << 5,
        // Site icons were deleted; windows drop the ones they hold.
        kIconsCleared = 1 << 6,
        // An extension's action was put on or taken off the toolbar.
        kExtensionsPinnedChanged = 1 << 7,
        // An extension was installed, removed, turned on or off.
        kExtensionsInstalledChanged = 1 << 8,
        // When Summit last asked GitHub for a new build (Profile::lastUpdateCheck);
        // nothing to show again.
        kUpdateCheckChanged = 1 << 9,
        // Reading List (#156): an item added, removed, read or saved offline.
        kReadingListChanged = 1 << 10,
        // A site's shield choices changed (#319): saved ones, or a private
        // window's for the private session ("site", "private").
        kShieldsChanged = 1 << 11,
        kClosedSessionsChanged = 1 << 12,
        // A command was chosen in the address field (#631); nothing to show.
        kCommandPicksChanged = 1 << 13,
        // Which sites are dark by themselves (#739) was learned.
        kDarkPagesChanged = 1 << 14,
        // A container's own history was cleared, the profile's was not.
        kOwnHistoryCleared = 1 << 15,
    };
    // An extension in the Extensions window, for the cards on store pages.
    struct InstalledExtensionInfo {
        std::string name;
        bool enabled = true;
        bool operator==(const InstalledExtensionInfo& other) const { return name == other.name && enabled == other.enabled; }
    };
    explicit SharedProfile(std::filesystem::path path);
    // Writes what has not been saved yet.
    ~SharedProfile();
    const std::filesystem::path& Path() const { return fPath; }
    // The pages and offline copies the engine loads as files. The network
    // process reads them, and on air/OS it may only use its data store's
    // folder of the profile (restrict_team(), #523, #709).
    std::filesystem::path PagesDirectory() const { return fPath.parent_path() / "WebKit" / "Pages"; }
    std::filesystem::path ReadingListDirectory() const { return fPath.parent_path() / "WebKit" / "ReadingList"; }
    // Why the saved profile could not be read; then the copy that was
    // loaded instead and when it was saved (none: the profile starts
    // afresh), and where the damaged file was put. Without that, or when
    // !Writable(), the file was left untouched.
    const std::string& LoadError() const { return fLoadError; }
    const std::filesystem::path& RestoredFrom() const { return fRestoredFrom; }
    int64_t RestoredTime() const { return fRestoredTime; }
    const std::filesystem::path& DamagedCopy() const { return fDamagedCopy; }
    bool Writable() const { return fWritable; }
    // The windows saved when Summit last quit.
    std::vector<WindowSession> SavedWindows() const;
    void SetSavedWindows(std::vector<WindowSession> windows);
    // Safe Mode (#628), or a start for a web app alone (#978): while kept,
    // the profile is written with the saved windows as they were, not the
    // open windows' sessions.
    void SetKeepSavedWindows(bool keep);
    bool KeepingSavedWindows() const;
    // Temporary containers made again at start (#634): the saved windows'
    // tabs of an old one name its successor (0: none).
    void RemapSavedContainers(const std::map<uint32_t, uint32_t>& containers);
    // The profile's pins (#1030), before the first window opens and once the
    // containers are known. Only with PinsWanted(); it changes the profile for
    // good (Pins.h).
    void LoadPins(const std::function<std::string(uint32_t)>& containerName);
    // For a window that is not one of them (#1030): its pinned tabs are those
    // of the profile's pins. add: those of no pin become new ones.
    void AdoptPins(WindowSession&, const std::function<std::string(uint32_t)>& containerName, bool add);

    // Containers with a history of their own (#1318, core/ContainerHistory.h):
    // what is visited, typed and sent in their tabs. In all of these the
    // container 0, and one without, stand for the profile's.
    // Once the containers are known, before the first window opens; not the
    // temporary ones.
    void OpenContainerHistories(const std::vector<uint32_t>& containers);
    bool HasOwnHistory(uint32_t container) const;
    size_t OwnHistories() const;
    // As Read(), with the records of the container's tabs as well: their
    // history and typedRedirects.
    template<typename Function> auto ReadFor(uint32_t container, Function&& function) const
    {
        std::lock_guard lock(fMutex);
        const auto* own = fContainerHistories ? fContainerHistories->Find(container) : nullptr;
        return function(static_cast<const Profile&>(fProfile), own ? *own : static_cast<const Profile&>(fProfile));
    }
    // Runs function(const std::vector<HistorySource>&) under the lock: the
    // profile's history, then the containers' own.
    template<typename Function> auto ReadHistories(Function&& function) const
    {
        std::lock_guard lock(fMutex);
        return function(static_cast<const std::vector<HistorySource>&>(HistorySources()));
    }
    // As Change(), of the records alone; function returns whether it did
    // anything. Saved with the next session save.
    void ChangeHistory(uint32_t container, const std::function<bool(Profile&)>& function, const BMessenger& sender, bool deferrable = false);
    // Remove from history: the page leaves the copy beside the file too.
    // False when it was not there.
    bool RemovePage(uint32_t container, const std::string& url, const BMessenger& sender);
    // Something was removed that the next save is not to leave in the copy of
    // the file it replaces (Profile::SaveRemoval). Saves soon.
    void SaveRemoval();
    // Runs function(FormHistory&) with the values typed in the container's tabs.
    template<typename Function> auto WithForms(uint32_t container, Function&& function) const
    {
        std::lock_guard lock(fMutex);
        auto* own = fContainerHistories ? fContainerHistories->Forms(container) : nullptr;
        return function(own ? *own : *fForms);
    }
    // Of all of them, or of one.
    size_t FormCount() const;
    void ClearForms(int64_t since, std::optional<uint32_t> container = std::nullopt);
    void FlushForms();
    // The visits from since on (0: all) of one container that has its own.
    void ClearOwnHistory(uint32_t container, int64_t since, const BMessenger& sender);
    // Preferences › Containers: begins empty; ends with its records added to
    // the profile's, or deleted. Why not, or nothing.
    std::string GiveOwnHistory(uint32_t container);
    std::string EndOwnHistory(uint32_t container, bool merge);
    // The container was deleted.
    void ForgetContainerHistory(uint32_t container);
    // What the switch says below it (two lines), the question when it is turned off
    // (empty: nothing to ask), and what deleting the container takes.
    std::string OwnHistoryText(uint32_t container) const;
    std::string EndOwnHistoryText(uint32_t container) const;
    std::string DeleteContainerText(uint32_t container) const;
    // What Clear History takes, for its question: empty without any of them.
    std::string ClearsHistoriesText() const;
    // The histories to choose from when clearing: all, the profile's, each
    // container's. Empty without any of them.
    std::vector<std::pair<std::optional<uint32_t>, std::string>> ClearHistoryChoices() const;

    void AddListener(const BMessenger&);
    void RemoveListener(const BMessenger&);

    // Runs function(const Profile&) under the lock and returns its result.
    template<typename Function> auto Read(Function&& function) const
    {
        std::lock_guard lock(fMutex);
        return function(static_cast<const Profile&>(fProfile));
    }
    // Runs function(Profile&) under the lock. It returns the change bits (0
    // when nothing changed); a change is announced to every window and saved,
    // at once or (saveNow false, for visits) with the next session save.
    // A deferrable change (a history title that follows a page's title) waits
    // for the next other change, or a minute (#218).
    void Change(const std::function<uint32(Profile&)>& function, const BMessenger& sender = BMessenger(),
        bool saveNow = true, bool deferrable = false);
    void IconChanged(const std::string& pageURL, const BMessenger& sender);

    // The zoom remembered for a site (ZoomKey()), 1 when there is none.
    // Private windows see their own changes over the saved ones; theirs are
    // forgotten when the last private window closes (ClearPrivateSession).
    double SiteZoom(const std::string& key, bool privateBrowsing) const;
    void SetSiteZoom(const std::string& key, double zoom, bool privateBrowsing, const BMessenger& sender);
    void ClearPrivateSession();
    // Tor windows' zooms are private ones under keys with this prefix (#462);
    // ClearTorSession() forgets them when the Tor session ends.
    static constexpr const char* kTorZoomPrefix = "tor ";
    void ClearTorSession();
    // A site's shield choices (#319, site as CrossSiteCookieSite() gives it):
    // the saved ones, or in private windows the private session's when it
    // changed them (ChangePrivateShieldChoices).
    SiteShieldChoices ShieldChoices(const std::string& site, bool privateBrowsing) const;
    // Changes the private session's choices for site (made from the saved
    // ones on its first change, or nothing when create is false and it has
    // none) and announces kShieldsChanged; the choices after the change.
    // Nothing is saved: they are forgotten with the private session.
    std::optional<SiteShieldChoices> ChangePrivateShieldChoices(const std::string& site,
        const std::function<void(SiteShieldChoices&)>& change, bool create);
    // Forgets every visited page: the history list, the History page written
    // from it and the icons of sites that are not bookmarked.
    // notifyExtensions: tell extensions (history.onVisitRemoved, through
    // the hook below); false when an extension's own deleteAll reports it.
    // This and the ones below take the containers' own histories too, unless
    // own is false.
    void ClearHistory(const BMessenger& sender, bool notifyExtensions = true, bool own = true);
    // Called when history is cleared or pages leave it (all, or the
    // addresses that went), for extensions' history.onVisitRemoved. Set
    // once at start; called on the clearing thread.
    // Called before (true) and after (false) an import of bookmarks, for
    // extensions' bookmarks.onImportBegan and onImportEnded. Set once at start.
    void SetBookmarkImportHook(std::function<void(bool began)> hook) { fBookmarkImportHook = std::move(hook); }
    void NotifyBookmarkImport(bool began) const { if (fBookmarkImportHook) fBookmarkImportHook(began); }
    void SetHistoryRemovedHook(std::function<void(bool all, const std::vector<std::string>& urls)> hook) { fHistoryRemovedHook = std::move(hook); }
    // Forgets the visits from since on (seconds since the epoch), and the
    // pages visited only then; icons stay.
    void ForgetHistorySince(int64_t since, const BMessenger& sender, bool own = true);
    // Forgets the pages of a site (#328) and its typed form values.
    void ForgetSiteHistory(const std::string& site, const BMessenger& sender);
    // Forget This Site's other records (#426): Profile::ForgetSite(), the
    // site's private zooms, privacy statistics and icons, and the site's
    // history and records in the profile's backup copies (#425).
    void ForgetSite(const std::string& site, const BMessenger& sender);
    // The history of the pages selected (by address): all of it, or the
    // visits since then (seconds since the epoch) (browsingData, #386).
    void ForgetHistoryOf(const std::function<bool(const std::string& url)>& selected, int64_t since, const BMessenger& sender);
    // The hosts of the pages visited from since on.
    std::set<std::string> HostsVisitedSince(int64_t since) const;
    void StartSync(const std::filesystem::path& helper, sync::Stores stores);
    sync::Service* Sync() const { return fSync.get(); }
    uint32 PulseSync();

    // What was typed in forms (#149), in form-history.json beside the
    // profile; it has its own lock and is saved on its own. Not that of
    // containers with their own: WithForms().
    FormHistory& Forms() const { return *fForms; }
    // Beside a choice that clears them (#1321): that sync deletes them on the
    // other devices too. Empty when it does not.
    std::string FormsSyncedText() const;
    // Since Last Visit's remembered pages (hashes of their text, one file
    // a page) in since-last-visit/ beside the profile. Cleared with
    // history, a site's history and Forget This Site, and as site data with
    // the sites' cookies (ForgetSiteData).
    sincelastvisit::Store& SinceLastVisit() const { return *fSinceLastVisit; }

    // Each window publishes its tabs under its own key; windows are saved in
    // key order. A window closed while Summit keeps running is removed.
    // Whether it differs from the window's last one.
    bool SetWindowSession(uint64 key, const WindowSession& session);
    // The open windows (not private ones), as last published.
    std::vector<WindowSession> OpenWindows() const;
    void RemoveWindowSession(uint64 key);
    // The sessions of the windows closed as the last window closed, while
    // Summit kept running (#148), for its windows to open again; they are
    // no longer the profile's until those windows publish theirs.
    std::vector<WindowSession> TakeWindowSessions();
    // The page a new tab opens when an enabled extension overrides it
    // (chrome_url_overrides.newtab); empty for the home page. Not saved.
    void SetNewTabOverride(std::string url)
    {
        std::lock_guard lock(fMutex);
        fNewTabOverride = std::move(url);
    }
    std::string NewTabOverride() const
    {
        std::lock_guard lock(fMutex);
        return fNewTabOverride;
    }
    // What the loaded extensions' manifests take over (#379): bookmarks and
    // history pages, the home page, link handlers. Not saved.
    struct ExtensionOverrides {
        std::string bookmarks, history, homepage;
        // scheme, then (extension name, URL template with %s).
        std::map<std::string, std::pair<std::string, std::string>> protocolHandlers;
    };
    void SetExtensionOverrides(ExtensionOverrides overrides)
    {
        std::lock_guard lock(fMutex);
        fExtensionOverrides = std::move(overrides);
    }
    ExtensionOverrides GetExtensionOverrides() const
    {
        std::lock_guard lock(fMutex);
        return fExtensionOverrides;
    }
    // The loaded extensions' sidebars (View › Sidebar), which the application
    // keeps up to date. Not saved.
    struct ExtensionSidebar {
        std::string identifier, title, url;
        bool operator==(const ExtensionSidebar&) const = default;
    };
    void SetExtensionSidebars(std::vector<ExtensionSidebar> sidebars)
    {
        {
            std::lock_guard lock(fMutex);
            if (sidebars == fExtensionSidebars) return;
            fExtensionSidebars = std::move(sidebars);
        }
        // Windows waiting to open a restored sidebar (#389) learn its page:
        // an extension that finishes loading changes nothing else they watch.
        Announce(kExtensionsInstalledChanged, BMessenger());
    }
    std::vector<ExtensionSidebar> ExtensionSidebars() const
    {
        std::lock_guard lock(fMutex);
        return fExtensionSidebars;
    }
    // What windows show of the loaded extensions beside their actions: the
    // options page (#359) and the address bar keyword (#391). Not saved.
    struct ExtensionUIInfo {
        std::string identifier, name, optionsURL, omniboxKeyword;
        bool optionsInTab = true;
        // The sites it asks for (its toolbar menu's site access, #446).
        std::vector<std::string> origins;
    };
    void SetExtensionUI(std::vector<ExtensionUIInfo> extensions)
    {
        std::lock_guard lock(fMutex);
        fExtensionUI = std::move(extensions);
        std::erase_if(fOmniboxDefaults, [&](const auto& entry) {
            return std::none_of(fExtensionUI.begin(), fExtensionUI.end(), [&](const auto& info) { return info.identifier == entry.first; });
        });
    }
    std::vector<ExtensionUIInfo> ExtensionUI() const
    {
        std::lock_guard lock(fMutex);
        return fExtensionUI;
    }
    // omnibox.setDefaultSuggestion's description (Chrome's markup), per
    // extension. Not saved.
    void SetOmniboxDefault(const std::string& extension, std::string description)
    {
        std::lock_guard lock(fMutex);
        fOmniboxDefaults[extension] = std::move(description);
    }
    std::string OmniboxDefault(const std::string& extension) const
    {
        std::lock_guard lock(fMutex);
        auto found = fOmniboxDefaults.find(extension);
        return found == fOmniboxDefaults.end() ? std::string() : found->second;
    }
    // Loaded extensions that turned the browser's download UI off
    // (downloads.setUiOptions): no panel or status text for new downloads
    // while any has. Not saved; an extension that unloads leaves the set.
    void SetDownloadUIHidden(const std::string& extension, bool hidden)
    {
        std::lock_guard lock(fMutex);
        if (hidden) fDownloadUIHiddenBy.insert(extension);
        else fDownloadUIHiddenBy.erase(extension);
    }
    void KeepDownloadUIHiddenBy(const std::set<std::string>& loaded)
    {
        std::lock_guard lock(fMutex);
        std::erase_if(fDownloadUIHiddenBy, [&](const std::string& extension) { return !loaded.count(extension); });
    }
    bool DownloadUIHidden() const
    {
        std::lock_guard lock(fMutex);
        return !fDownloadUIHiddenBy.empty();
    }
    // The installed extensions by identifier, which the application keeps up
    // to date (a change is announced as kExtensionsInstalledChanged). Not saved.
    void SetInstalledExtensions(std::map<std::string, InstalledExtensionInfo>);
    std::map<std::string, InstalledExtensionInfo> InstalledExtensions() const
    {
        std::lock_guard lock(fMutex);
        return fInstalledExtensions;
    }
    // Counts changes of the profile (any part of it).
    uint64 Revision() const
    {
        std::lock_guard lock(fMutex);
        return fRevision;
    }
    // Writes the profile if anything changed since the last save.
    // Saves now, on the caller's thread.
    bool Save(std::string& error);
    // Saves on the profile's own thread a moment from now, with whatever else
    // changes meanwhile: writing the profile (history, bookmarks, sessions)
    // and waiting for the disk took up to 100 ms on the window thread.
    void SaveSoon();
    // As SaveSoon, for changes that may wait up to 5 s for others (a page's
    // visit, the steps of a zoom). They were written with the windows'
    // session check every 5 s, which no longer runs while nothing happens
    // (#621).
    void SaveLater();
    // Why the last save on the profile's thread failed, or nothing.
    std::string SaveError() const
    {
        std::lock_guard lock(fMutex);
        return fSaveError;
    }

    // Called on the profile's thread (or the containers' histories' own), with the reason when saving failed
    // (once however often it is tried again) and with nothing when it
    // succeeded after that (#837). Set before the first change.
    void OnTrouble(std::function<void(const std::string& error)> trouble) { fTrouble = std::move(trouble); }

private:
    void SaveLoop();
    bool Write(std::string& error);
    std::vector<WindowSession> WindowsToSave() const;
    // With fMutex held.
    std::vector<HistorySource> HistorySources() const;
    void ClearOwn(const std::function<void(Profile&)>& removal, std::optional<uint32_t> container = std::nullopt);
    std::vector<WindowSession> SavedWindowsNow() const;
    // After a clearing has been saved: the same removal in the backup copies
    // of profile.json (#425).
    void ScrubCopies(const std::function<void(Profile&)>& removal);
    // The pages written from history (History, Privacy Report, smart
    // folders, feed previews): they are written again when next opened.
    void RemoveHistoryPages() const;
    void MovePageFiles() const;
    void MoveSessionPages();
    void ClearSavedTabHistory();
    void Announce(uint32 changes, const BMessenger& sender, const std::string& iconURL = std::string(),
        const BMessage* details = nullptr);
    mutable std::mutex fMutex;
    std::mutex fSaveMutex;
    const std::filesystem::path fPath;
    Profile fProfile;
    std::vector<WindowSession> fSavedWindows;
    bool fKeepSavedWindows = false;
    std::string fLoadError;
    std::filesystem::path fRestoredFrom, fDamagedCopy;
    int64_t fRestoredTime = 0;
    std::string fNewTabOverride;
    std::vector<ExtensionSidebar> fExtensionSidebars;
    std::vector<ExtensionUIInfo> fExtensionUI;
    std::map<std::string, std::string> fOmniboxDefaults;
    ExtensionOverrides fExtensionOverrides;
    std::set<std::string> fDownloadUIHiddenBy;
    std::map<std::string, InstalledExtensionInfo> fInstalledExtensions;
    std::map<std::string, double> fPrivateZoom;
    std::map<std::string, SiteShieldChoices> fPrivateShields;
    bool fWritable = true;
    std::unique_ptr<FormHistory> fForms;
    std::unique_ptr<ContainerHistories> fContainerHistories;
    std::unique_ptr<sincelastvisit::Store> fSinceLastVisit;
    std::unique_ptr<sync::Service> fSync;
    uint64 fSyncRevision = 0;
    std::map<uint64, WindowSession> fSessions;
    std::vector<BMessenger> fListeners;
    uint64 fRevision = 1, fSavedRevision = 0;
    // Whether anything but tabs' titles changed since the last save (#218),
    // and when that was.
    bool fUnsavedOtherChanges = false;
    bool fRemoval = false; // SaveRemoval()
    std::chrono::steady_clock::time_point fLastSave;
    std::thread fSaver;
    std::condition_variable fSaveWanted;
    bool fSaveRequested = false, fStopping = false;
    // The request is SaveLater()'s: written at fLazyDeadline, or sooner with
    // a SaveSoon().
    bool fSaveLazily = false;
    std::chrono::steady_clock::time_point fLazyDeadline;
    std::string fSaveError;
    // A save that failed is tried again by itself after 1, 2, 4 ... at most 30
    // seconds, as ProfileWriter does; the next change tries it at once.
    std::chrono::seconds fRetryWait { 0 };
    bool fRetryFolder = false; // the profile's folder was there then
    std::function<void(const std::string&)> fTrouble;
    std::function<void(bool, const std::vector<std::string>&)> fHistoryRemovedHook;
    std::function<void(bool)> fBookmarkImportHook;
};
}
