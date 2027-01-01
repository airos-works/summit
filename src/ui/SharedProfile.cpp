#include "SharedProfile.h"
#include "Containers.h"
#include "PrivacyStatsService.h"
#include "StallTrace.h"
#include "Messages.h"
#include "core/Address.h"
#include "core/ContentBlockerService.h"
#include "core/Favicon.h"
#include "core/Zoom.h"
#include <limits>
#include <set>
#include <Message.h>
#include <algorithm>
#include <charconv>
#include <cstdio>

namespace summit {
// The same windows, tabs and addresses: at most the tabs' titles differ.
static bool SameSessionButTitles(const WindowSession& a, const WindowSession& b)
{
    if (a.pinFolders != b.pinFolders || a.pinFolderOf != b.pinFolderOf) return false;
    if (a.selected != b.selected || a.tabs.size() != b.tabs.size() || a.containers != b.containers
        || a.pinned != b.pinned || a.pinTargets != b.pinTargets || a.pinTitles != b.pinTitles || a.pinIDs != b.pinIDs || a.closedPins != b.closedPins || a.groups != b.groups || a.tabGroups != b.tabGroups || a.tilings != b.tilings
        || a.hiddenTabs != b.hiddenTabs || a.tabValues != b.tabValues || a.windowValues != b.windowValues || a.sidebar != b.sidebar
        || a.tabSpaces != b.tabSpaces || a.space != b.space || a.compact != b.compact || a.focus != b.focus
        || a.maximized != b.maximized || !std::equal(std::begin(a.frame), std::end(a.frame), std::begin(b.frame))) return false;
    // A tab's back/forward list (#627) is a change like its address.
    for (size_t i = 0; i < a.tabs.size(); ++i)
        if (a.tabs[i].url != b.tabs[i].url || a.tabs[i].sessionState != b.tabs[i].sessionState
            || a.tabs[i].tabName != b.tabs[i].tabName || a.tabs[i].tabIcon != b.tabs[i].tabIcon || a.tabs[i].byForgetting != b.tabs[i].byForgetting) return false;
    return true;
}

static bool SameSession(const WindowSession& a, const WindowSession& b)
{
    if (a.pinFolders != b.pinFolders || a.pinFolderOf != b.pinFolderOf) return false;
    if (a.selected != b.selected || a.tabs.size() != b.tabs.size() || a.containers != b.containers
        || a.pinned != b.pinned || a.pinTargets != b.pinTargets || a.pinTitles != b.pinTitles || a.pinIDs != b.pinIDs || a.closedPins != b.closedPins || a.groups != b.groups || a.tabGroups != b.tabGroups || a.tilings != b.tilings
        || a.hiddenTabs != b.hiddenTabs || a.tabValues != b.tabValues || a.windowValues != b.windowValues || a.sidebar != b.sidebar
        || a.tabSpaces != b.tabSpaces || a.space != b.space || a.compact != b.compact || a.focus != b.focus
        || a.maximized != b.maximized || !std::equal(std::begin(a.frame), std::end(a.frame), std::begin(b.frame))) return false;
    for (size_t i = 0; i < a.tabs.size(); ++i)
        if (a.tabs[i].url != b.tabs[i].url || a.tabs[i].title != b.tabs[i].title || a.tabs[i].sessionState != b.tabs[i].sessionState
            || a.tabs[i].tabName != b.tabs[i].tabName || a.tabs[i].tabIcon != b.tabs[i].tabIcon || a.tabs[i].byForgetting != b.tabs[i].byForgetting)
            return false;
    return a.lastUsed == b.lastUsed;
}

SharedProfile::SharedProfile(std::filesystem::path path) : fPath(std::move(path))
{
    // A damaged profile is moved aside and its newest readable copy used
    // (#93); only a newer Summit's profile is left alone, and not written.
    auto load = Profile::LoadOrRestore(fPath);
    fProfile = std::move(load.profile);
    fLoadError = std::move(load.error);
    fRestoredFrom = std::move(load.restoredFrom);
    fRestoredTime = load.restoredTime;
    fDamagedCopy = std::move(load.damagedCopy);
    fWritable = load.writable;
    // What was restored is written back with the first save.
    if (!fLoadError.empty() && fWritable) { ++fRevision; fUnsavedOtherChanges = true; }
    fSavedWindows = std::move(fProfile.windows);
    fProfile.windows.clear();
    MoveSessionPages();
    if (fWritable) MovePageFiles();
    // Its records are not read either, so none is written over them.
    else fProfile.sinceLastVisit.enabled = false;
    fForms = std::make_unique<FormHistory>(fPath.parent_path() / "form-history.json", fWritable);
    fSinceLastVisit = std::make_unique<sincelastvisit::Store>(fPath.parent_path() / "since-last-visit");
    // The tracked pages are read at once (the page menus ask whether a page
    // is tracked); those not visited for longer than the setting, at most
    // kMaxPages, go a while after start, so start-up does not wait for it.
    if (fWritable) {
        const int keepDays = fProfile.sinceLastVisit.keepDays;
        const bool enabled = fProfile.sinceLastVisit.enabled;
        // Those of containers that are gone go at once. Read before the engine
        // opens the list.
        auto containers = sincelastvisit::ReadContainerList(fPath.parent_path() / "WebKit" / "Containers" / "containers.json");
        if (containers && fProfile.ForgetContainers([&](uint32_t id) { return containers->Gone(id); })) { ++fRevision; fUnsavedOtherChanges = true; }
        // And their HSTS files, before the network process reads them (older
        // versions had them in the profile folder).
        if (containers)
            for (const auto& folder : { fPath.parent_path(), fPath.parent_path() / "WebKit" / "Network" }) {
                std::error_code error;
                std::vector<std::filesystem::path> gone;
                for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
                    constexpr std::string_view kStart = "hsts-container-";
                    const auto name = it->path().filename().string();
                    uint32_t id = 0;
                    if (!name.starts_with(kStart)) continue;
                    const auto [after, bad] = std::from_chars(name.data() + kStart.size(), name.data() + name.size(), id);
                    if (bad == std::errc() && std::string_view(after).starts_with(".txt") && containers->Gone(id)) gone.push_back(it->path());
                }
                for (const auto& path : gone) std::filesystem::remove(path, error);
            }
        std::thread([store = fSinceLastVisit.get(), keepDays, enabled, containers = std::move(containers)] {
            store->Load();
            if (containers) store->ForgetGoneContainers(*containers);
            std::this_thread::sleep_for(std::chrono::seconds(20));
            if (enabled) store->Prune(sincelastvisit::Now(), keepDays);
            else store->ForgetAll();
        }).detach();
    }
}

SharedProfile::~SharedProfile()
{
    {
        std::lock_guard lock(fMutex);
        fStopping = true;
    }
    fSaveWanted.notify_all();
    if (fSaver.joinable()) fSaver.join();
    std::string error;
    if (!Save(error)) std::fprintf(stderr, "Summit: could not save the profile: %s\n", error.c_str());
}

void SharedProfile::StartSync(const std::filesystem::path& helper, sync::Stores stores)
{
    // Asked within Pulse(), where PulseSync() holds fMutex. The sessions hold
    // ordinary windows only, without the pages that leave no record. A
    // container's own history stays here, and so do its open tabs (#1318).
    stores.openTabs = [this] {
        std::vector<sync::SyncedTab> tabs;
        for (const auto& [key, session] : fSessions)
            for (size_t i = 0; i < session.tabs.size(); ++i) {
                if (fContainerHistories && i < session.containers.size() && fContainerHistories->Has(session.containers[i])) continue;
                // One that is missing: nobody said that it opens without (MissingContainerText).
                if (i < session.containers.size() && session.containers[i] && !Containers::Shared().Context(session.containers[i])) continue;
                // Its site has not answered yet and can still ask for no record.
                if (session.tabs[i].title.empty() && session.tabs[i].sessionState.empty() && session.tabs[i].url.starts_with("https://")) continue;
                tabs.push_back({session.tabs[i].url,
                    // A page still on its way has no title of its own yet.
                    session.tabs[i].title == "Loading…" ? "" : session.tabs[i].title, i < session.lastUsed.size() ? session.lastUsed[i] : 0});
            }
        return tabs;
    };
    if (fWritable && fLoadError.empty())
        fSync = std::make_unique<sync::Service>(fPath.parent_path(), helper, std::move(stores));
}

uint32 SharedProfile::PulseSync()
{
    if (!fSync || !fSync->NeedsPulse()) return 0;
    uint32 bits = 0;
    Change([&](Profile& live) -> uint32 {
        bits = fSync->Pulse(live);
        if (!bits) return 0;
        uint32 changed = 0;
        if (bits & sync::Bookmarks) changed |= kBookmarksChanged;
        if (bits & sync::History) changed |= kHistoryChanged;
        if (bits & sync::ReadingList) changed |= kReadingListChanged;
        if (bits & (sync::Preferences | sync::Forms | sync::kSaveOnly)) changed |= kSettingsChanged;
        if (bits & sync::Preferences) changed |= kShieldsChanged;
        // Change increments the revision before releasing the profile
        // lock. Only the writer that actually saved it can acknowledge it.
        if (changed) fSyncRevision = fRevision + 1;
        return changed;
    });
    return bits;
}

void SharedProfile::SaveSoon()
{
    {
        std::lock_guard lock(fMutex);
        if (fStopping || !fWritable || fRevision == fSavedRevision) return;
        fSaveRequested = true;
        fSaveLazily = false;
        if (!fSaver.joinable()) fSaver = std::thread([this] { SaveLoop(); });
    }
    fSaveWanted.notify_all();
}

void SharedProfile::SaveLater()
{
    {
        std::lock_guard lock(fMutex);
        if (fStopping || !fWritable || fRevision == fSavedRevision || fSaveRequested) return;
        fSaveRequested = true;
        fSaveLazily = true;
        fLazyDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        if (!fSaver.joinable()) fSaver = std::thread([this] { SaveLoop(); });
    }
    fSaveWanted.notify_all();
}

void SharedProfile::SaveLoop()
{
    rename_thread(find_thread(nullptr), "profile saver");
    std::unique_lock lock(fMutex);
    while (true) {
        const auto woken = [this] { return fSaveRequested || fStopping; };
        bool again = false;
        if (fRetryWait.count()) again = !fSaveWanted.wait_for(lock, fRetryWait, woken);
        else fSaveWanted.wait(lock, woken);
        if (fStopping) return;
        if (fSaveLazily) {
            fSaveWanted.wait_until(lock, fLazyDeadline, [this] { return fStopping || !fSaveLazily; });
            if (fStopping) return;
            fSaveLazily = false;
        }
        // A page load changes history twice or more within a moment, and a
        // window's session with it: one write takes them all.
        if (!again) fSaveWanted.wait_for(lock, std::chrono::milliseconds(250), [this] { return fStopping; });
        if (fStopping) return;
        // Only tabs' titles changed since the last save: written a minute
        // after it, or sooner with any other change (quitting saves all).
        if (!fUnsavedOtherChanges && !again) {
            fSaveWanted.wait_until(lock, fLastSave + std::chrono::seconds(60), [this] { return fStopping || fUnsavedOtherChanges; });
            if (fStopping) return;
        }
        fSaveRequested = false;
        const auto pending = fSyncRevision;
        lock.unlock();
        std::string error;
        // A profile deleted since then does not come back.
        std::error_code ignored;
        const auto folder = [&] { return std::filesystem::exists(fPath.parent_path(), ignored); };
        const bool gone = again && fRetryFolder && !folder();
        const bool ok = !gone && Write(error);
        if (!ok && !gone && error.empty()) error = "unknown error";
        fRetryFolder = !ok && folder();
        lock.lock();
        fSaveError = error;
        const bool told = fRetryWait.count();
        fRetryWait = ok || gone ? std::chrono::seconds(0) : std::min(std::chrono::seconds(30), std::max(std::chrono::seconds(1), fRetryWait * 2));
        if (pending && pending == fSyncRevision) {
            fSyncRevision = 0;
            fSync->Saved(ok && fSavedRevision >= pending);
        }
        if (ok == told && !gone) {
            if (!ok) std::fprintf(stderr, "Summit: could not save the profile: %s\n", error.c_str());
            lock.unlock();
            if (fTrouble) fTrouble(error);
            lock.lock();
        }
    }
}

std::vector<WindowSession> SharedProfile::SavedWindows() const
{
    std::lock_guard lock(fMutex);
    return fSavedWindows;
}

void SharedProfile::SetSavedWindows(std::vector<WindowSession> windows)
{
    std::lock_guard lock(fMutex);
    fSavedWindows = std::move(windows);
}

void SharedProfile::SetKeepSavedWindows(bool keep)
{
    std::lock_guard lock(fMutex);
    if (fKeepSavedWindows == keep) return;
    fKeepSavedWindows = keep;
    ++fRevision;
    fUnsavedOtherChanges = true;
}

bool SharedProfile::KeepingSavedWindows() const
{
    std::lock_guard lock(fMutex);
    return fKeepSavedWindows;
}

void SharedProfile::LoadPins(const std::function<std::string(uint32_t)>& containerName)
{
    if (!PinsWanted()) return;
    std::lock_guard lock(fMutex);
    fProfile.windows = std::move(fSavedWindows);
    // The windows that open write it.
    if (summit::LoadPins(fProfile, containerName)) ++fRevision;
    fSavedWindows = std::exchange(fProfile.windows, {});
}

void SharedProfile::AdoptPins(WindowSession& window, const std::function<std::string(uint32_t)>& containerName, bool add)
{
    if (!PinsWanted()) return;
    Change([&](Profile& profile) -> uint32 {
        const bool added = summit::AdoptPins(profile.pins, OrderedSpaces(profile.spaces, profile.spaceContainers), window, containerName, add);
        LeaveUnusedPins(window, profile.pins);
        return added ? kSettingsChanged : 0;
    });
}

void SharedProfile::RemapSavedContainers(const std::map<uint32_t, uint32_t>& containers)
{
    std::lock_guard lock(fMutex);
    for (auto& window : fSavedWindows)
        for (auto& container : window.containers)
            if (auto found = containers.find(container); found != containers.end()) container = found->second;
}

void SharedProfile::AddListener(const BMessenger& listener)
{
    std::lock_guard lock(fMutex);
    fListeners.push_back(listener);
}

void SharedProfile::RemoveListener(const BMessenger& listener)
{
    std::lock_guard lock(fMutex);
    std::erase(fListeners, listener);
}

void SharedProfile::Change(const std::function<uint32(Profile&)>& function, const BMessenger& sender, bool saveNow, bool deferrable)
{
    uint32 changes;
    {
        std::lock_guard lock(fMutex);
        changes = function(fProfile);
        if (changes) {
            ++fRevision;
            if (!deferrable) fUnsavedOtherChanges = true;
        }
    }
    if (!changes) return;
    if (saveNow) SaveSoon();
    else SaveLater();
    Announce(changes, sender);
}

void SharedProfile::IconChanged(const std::string& pageURL, const BMessenger& sender)
{
    Announce(kIconChanged, sender, pageURL);
}

double SharedProfile::SiteZoom(const std::string& key, bool privateBrowsing) const
{
    if (key.empty()) return 1;
    std::lock_guard lock(fMutex);
    // Private windows use only the zooms chosen in them (#463): a saved
    // level would tell a site the private session is the profile's.
    if (privateBrowsing) {
        auto found = fPrivateZoom.find(key);
        return found == fPrivateZoom.end() ? 1 : found->second;
    }
    auto found = fProfile.siteZoom.find(key);
    return found == fProfile.siteZoom.end() ? 1 : found->second;
}

void SharedProfile::SetSiteZoom(const std::string& key, double zoom, bool privateBrowsing, const BMessenger& sender)
{
    if (key.empty()) return;
    {
        std::lock_guard lock(fMutex);
        if (privateBrowsing) fPrivateZoom[key] = zoom;
        else {
            auto& zooms = fProfile.siteZoom;
            if (IsDefaultZoom(zoom)) zooms.erase(key);
            else if (zooms.size() < 5000 || zooms.contains(key)) zooms[key] = zoom;
            // Saved a few seconds later: a wheel turns through many steps.
            ++fRevision;
            fUnsavedOtherChanges = true;
        }
    }
    if (!privateBrowsing) SaveLater();
    BMessage details;
    details.AddString("zoom_key", key.c_str());
    details.AddBool("private", privateBrowsing);
    Announce(kZoomChanged, sender, std::string(), &details);
}

void SharedProfile::ClearTorSession()
{
    std::lock_guard lock(fMutex);
    std::erase_if(fPrivateZoom, [](const auto& entry) { return entry.first.starts_with(kTorZoomPrefix); });
}

void SharedProfile::ClearPrivateSession()
{
    std::lock_guard lock(fMutex);
    fPrivateZoom.clear();
    fPrivateShields.clear();
}

SiteShieldChoices SharedProfile::ShieldChoices(const std::string& site, bool privateBrowsing) const
{
    std::lock_guard lock(fMutex);
    // Private windows start from the defaults (#463): a protection turned
    // down for a site in normal windows stays on in private ones.
    if (privateBrowsing) {
        auto found = fPrivateShields.find(site);
        return found == fPrivateShields.end() ? SiteShieldChoices() : found->second;
    }
    return fProfile.ShieldChoices(site);
}

std::optional<SiteShieldChoices> SharedProfile::ChangePrivateShieldChoices(const std::string& site,
    const std::function<void(SiteShieldChoices&)>& change, bool create)
{
    if (site.empty()) return std::nullopt;
    SiteShieldChoices choices;
    {
        std::lock_guard lock(fMutex);
        auto found = fPrivateShields.find(site);
        if (found == fPrivateShields.end()) {
            if (!create) return std::nullopt;
            found = fPrivateShields.emplace(site, SiteShieldChoices()).first;
        }
        change(found->second);
        choices = found->second;
    }
    BMessage details;
    details.AddString("site", site.c_str());
    details.AddBool("private", true);
    Announce(kShieldsChanged, BMessenger(), std::string(), &details);
    return choices;
}

// The addresses of history pages, to tell which a forgetting removed.
static std::set<std::string> HistoryURLs(const Profile& profile)
{
    std::set<std::string> urls;
    for (const auto& page : profile.history) urls.insert(page.url);
    return urls;
}

static std::vector<std::string> RemovedURLs(const std::set<std::string>& before, const Profile& profile)
{
    std::vector<std::string> removed;
    const auto after = HistoryURLs(profile);
    for (const auto& url : before)
        if (!after.contains(url)) removed.push_back(url);
    return removed;
}

// With fMutex held. Save() and the backup scrub can both run before
// the windows receive kHistoryCleared. Forget their cached lists now.
static void ClearTabHistory(WindowSession& window)
{
    for (auto& tab : window.tabs) tab.sessionState.clear();
}

void SharedProfile::ClearSavedTabHistory()
{
    for (auto& window : fSavedWindows) ClearTabHistory(window);
    for (auto& [key, window] : fSessions) ClearTabHistory(window);
}

void SharedProfile::ClearHistory(const BMessenger& sender, bool notifyExtensions, bool own)
{
    // The privacy statistics (#342) say which sites were visited: they go
    // with the history, before the windows hear of it.
    PrivacyStatsService::Shared().ForgetSince(0);
    std::set<std::string> keep;
    {
        std::lock_guard lock(fMutex);
        fProfile.ClearHistory();
        if (own) ClearOwn([](Profile& records) { records.ClearHistory(); });
        const auto keepIcon = [&](const std::string& url) {
            const auto key = FaviconKey(url);
            keep.insert(key);
            keep.insert(key.rfind("www.", 0) == 0 ? key.substr(4) : "www." + key);
        };
        for (const auto& bookmark : fProfile.bookmarks.Pages()) keepIcon(bookmark.url);
        for (const auto& source : HistorySources())
            for (const auto& page : *source.history) keepIcon(page.url);
        ClearSavedTabHistory();
        ++fRevision;
        fUnsavedOtherChanges = true;
    }
    std::string error;
    Save(error);
    ScrubCopies([open = SavedWindowsNow()](Profile& profile) {
        profile.ClearHistory();
        profile.ReplaceTabsUsedSince(0, open);
    });
    const auto directory = fPath.parent_path();
    std::error_code ignored;
    fSinceLastVisit->ForgetAll();
    // The History page and the Privacy Report are rewritten whenever they
    // are opened; until then they would still list what was just cleared.
    RemoveHistoryPages();
    for (auto entry = std::filesystem::directory_iterator(directory / "Favicons", ignored);
        !ignored && entry != std::filesystem::directory_iterator(); entry.increment(ignored)) {
        const auto name = entry->path().filename().string();
        if (name.size() > 4 && name.ends_with(".png") && !keep.contains(name.substr(0, name.size() - 4)))
            std::filesystem::remove(entry->path(), ignored);
    }
    BMessage details;
    details.AddInt64("history_since", 0);
    Announce(kHistoryChanged | kHistoryCleared | kIconsCleared, sender, std::string(), &details);
    if (notifyExtensions && fHistoryRemovedHook) fHistoryRemovedHook(true, {});
}

void SharedProfile::ForgetHistorySince(int64_t since, const BMessenger& sender, bool own)
{
    PrivacyStatsService::Shared().ForgetSince(since);
    std::vector<std::string> removed;
    {
        std::lock_guard lock(fMutex);
        const auto before = HistoryURLs(fProfile);
        fProfile.ForgetVisitsSince(since);
        if (own) ClearOwn([since](Profile& records) { records.ForgetVisitsSince(since); });
        removed = RemovedURLs(before, fProfile);
        ClearSavedTabHistory();
        ++fRevision;
        fUnsavedOtherChanges = true;
    }
    if (!removed.empty() && fHistoryRemovedHook) fHistoryRemovedHook(false, removed);
    std::string error;
    Save(error);
    fSinceLastVisit->ForgetVisitedBetween(since * 1000, std::numeric_limits<int64_t>::max());
    ScrubCopies([since, open = SavedWindowsNow()](Profile& profile) {
        profile.ForgetVisitsSince(since);
        profile.ReplaceTabsUsedSince(since, open);
    });
    RemoveHistoryPages();
    BMessage details;
    details.AddInt64("history_since", since);
    Announce(kHistoryChanged | kHistoryCleared, sender, std::string(), &details);
}

std::string SharedProfile::FormsSyncedText() const
{
    const auto status = fSync ? fSync->GetStatus() : sync::Status();
    if (!status.connected) return {};
    // What is synced is not known until it is unlocked.
    if (status.locked) return "If form values are synced, they are deleted on your other devices too.";
    return status.categories & sync::Forms ? "Form values are synced: they are deleted on your other devices too." : "";
}

void SharedProfile::ForgetSiteHistory(const std::string& site, const BMessenger& sender)
{
    fForms->ForgetSites({ site });
    fSinceLastVisit->ForgetSite(site);
    std::vector<std::string> removed;
    {
        std::lock_guard lock(fMutex);
        const auto before = HistoryURLs(fProfile);
        fProfile.ForgetSiteHistory(site);
        for (auto& window : fSavedWindows) MarkForgotten(window, site);
        for (auto& [key, window] : fSessions) MarkForgotten(window, site);
        if (fContainerHistories) fContainerHistories->ForgetSite(site);
        removed = RemovedURLs(before, fProfile);
        ClearSavedTabHistory();
        ++fRevision;
        fUnsavedOtherChanges = true;
    }
    if (!removed.empty() && fHistoryRemovedHook) fHistoryRemovedHook(false, removed);
    std::string error;
    Save(error);
    ScrubCopies([site](Profile& profile) { profile.ForgetSiteHistory(site); });
    RemoveHistoryPages();
    Announce(kHistoryChanged | kHistoryCleared, sender);
}

void SharedProfile::ForgetSite(const std::string& site, const BMessenger& sender)
{
    if (site.empty()) return;
    PrivacyStatsService::Shared().ForgetSite(site);
    fSinceLastVisit->ForgetSite(site);
    // "Always for this site" of its embeds, and a visit despite the blocked
    // page warning (#636).
    ContentBlockerService::Shared().ForgetSite(site);
    {
        std::lock_guard lock(fMutex);
        std::erase_if(fPrivateZoom, [&](const auto& entry) { return RegistrableDomain(entry.first) == site; });
        if (fProfile.ForgetSite(site)) {
            ++fRevision;
            fUnsavedOtherChanges = true;
            // Its container rules went too (#635).
            Containers::Shared().SetRules(fProfile.containerRules);
        }
    }
    std::string error;
    Save(error);
    ScrubCopies([site](Profile& profile) {
        profile.ForgetSiteHistory(site);
        profile.ForgetSite(site);
        std::erase_if(profile.trustedCertificates, [&](const auto& certificate) { return RegistrableDomain(certificate.host) == site; });
    });
    // Its icons (named by host, FaviconKey()).
    std::error_code ignored;
    for (auto entry = std::filesystem::directory_iterator(fPath.parent_path() / "Favicons", ignored);
        !ignored && entry != std::filesystem::directory_iterator(); entry.increment(ignored)) {
        const auto name = entry->path().filename().string();
        if (name.size() > 4 && name.ends_with(".png") && RegistrableDomain(name.substr(0, name.size() - 4)) == site)
            std::filesystem::remove(entry->path(), ignored);
    }
    RemoveHistoryPages();
    Announce(kSettingsChanged | kShieldsChanged | kIconsCleared, sender);
}

void SharedProfile::ScrubCopies(const std::function<void(Profile&)>& removal)
{
    // Of a profile file that could not be read these are the good copies.
    if (!fWritable) return;
    std::lock_guard saving(fSaveMutex);
    Profile::ScrubBackups(fPath, [&](Profile& profile) {
        removal(profile);
        for (auto& window : profile.windows) ClearTabHistory(window);
    });
}

// Back/forward lists of that time have the pages where they were then.
void SharedProfile::MoveSessionPages()
{
    const auto old = fPath.parent_path() / "Pages";
    std::vector<std::pair<std::string, std::string>> moved;
    for (const char* name : { "start.html", "history.html", "bookmarks.html", "reading-list.html", "privacy-report.html", "feeds.html" })
        moved.emplace_back(FileURL((old / name).string()), FileURL((PagesDirectory() / name).string()));
    auto move = [&](std::vector<PageRecord>& tabs) {
        for (auto& tab : tabs)
            for (const auto& [from, to] : moved)
                if (!tab.sessionState.empty()) MoveSessionAddress(tab.sessionState, from, to);
    };
    for (auto& window : fSavedWindows) move(window.tabs);
    for (auto& closed : fProfile.closedSessions) move(closed.tabs);
}

// Summit before 22 December 2026 kept these in the profile folder itself.
// The offline copies move; the pages are written again for each load.
void SharedProfile::MovePageFiles() const
{
    std::error_code error;
    const auto pages = fPath.parent_path() / "Pages", copies = fPath.parent_path() / "ReadingList";
    if (std::filesystem::is_directory(pages, error)) std::filesystem::remove_all(pages, error);
    if (!std::filesystem::is_directory(copies, error)) return;
    std::filesystem::create_directories(ReadingListDirectory(), error);
    for (auto entry = std::filesystem::directory_iterator(copies, error);
        !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
        std::error_code ignored;
        const auto target = ReadingListDirectory() / entry->path().filename();
        if (!std::filesystem::exists(target, ignored)) std::filesystem::rename(entry->path(), target, ignored);
    }
    std::filesystem::remove(copies, error); // Only when empty.
}

void SharedProfile::RemoveHistoryPages() const
{
    const auto pages = PagesDirectory();
    std::error_code ignored;
    for (auto entry = std::filesystem::directory_iterator(pages, ignored);
        !ignored && entry != std::filesystem::directory_iterator(); entry.increment(ignored)) {
        const auto name = entry->path().filename().string();
        if (name == "history.html" || name == "privacy-report.html" || name.starts_with("bookmarks-query-")
            || (name.starts_with("feed-") && name.ends_with(".html")))
            std::filesystem::remove(entry->path(), ignored);
    }
}

void SharedProfile::ForgetHistoryOf(const std::function<bool(const std::string& url)>& selected, int64_t since, const BMessenger& sender)
{
    std::vector<std::string> removed;
    const auto removal = [selected, since](Profile& profile) {
        if (since <= 0) {
            std::erase_if(profile.history, [&](const PageRecord& page) { return selected(page.url); });
            profile.ForgetClosedPages([&](const PageRecord& page, int64_t) { return selected(page.url); });
        }
        else {
            std::vector<std::string> removed;
            profile.ForgetVisitsBetween(since * 1000000, std::numeric_limits<int64_t>::max(), removed, selected);
        }
    };
    const bool own = OwnHistories();
    {
        std::lock_guard lock(fMutex);
        ClearOwn(removal);
        if (since > 0) {
            if (!fProfile.ForgetVisitsBetween(since * 1000000, std::numeric_limits<int64_t>::max(), removed, selected) && !own) return;
        } else {
            std::erase_if(fProfile.history, [&](const PageRecord& page) {
                if (!selected(page.url)) return false;
                removed.push_back(page.url);
                return true;
            });
            auto closedPages = fProfile.ForgetClosedPages([&](const PageRecord& page, int64_t) { return selected(page.url); });
            if (removed.empty() && !closedPages && !own) return;
        }
        ClearSavedTabHistory();
        ++fRevision;
        fUnsavedOtherChanges = true;
    }
    fSinceLastVisit->ForgetMatching([&](const std::string& key, int64_t lastVisit) {
        return (since <= 0 || lastVisit >= since * 1000) && selected(key);
    });
    std::string error;
    Save(error);
    ScrubCopies(removal);
    RemoveHistoryPages();
    Announce(kHistoryChanged | kHistoryCleared, sender);
    if (!removed.empty() && fHistoryRemovedHook) fHistoryRemovedHook(false, removed);
}

std::set<std::string> SharedProfile::HostsVisitedSince(int64_t since) const
{
    std::set<std::string> hosts;
    std::lock_guard lock(fMutex);
    for (const auto& source : HistorySources())
        for (const auto& page : *source.history) {
            bool visited = page.visited >= since;
            for (int64_t time : page.earlier) visited = visited || time >= since;
            if (!visited) continue;
            const auto host = FaviconHost(page.url);
            if (!host.empty()) hosts.insert(host);
        }
    return hosts;
}

void SharedProfile::Announce(uint32 changes, const BMessenger& sender, const std::string& iconURL, const BMessage* details)
{
    std::vector<BMessenger> listeners;
    {
        std::lock_guard lock(fMutex);
        std::erase_if(fListeners, [](const BMessenger& listener) { return !listener.IsValid(); });
        listeners = fListeners;
    }
    BMessage message(details ? *details : BMessage());
    message.what = kProfileChanged;
    message.AddUInt32("changes", changes);
    message.AddMessenger("sender", sender);
    if (!iconURL.empty()) message.AddString("icon_url", iconURL.c_str());
    for (const auto& listener : listeners) listener.SendMessage(&message, static_cast<BHandler*>(nullptr), 0);
}

void SharedProfile::SetInstalledExtensions(std::map<std::string, InstalledExtensionInfo> extensions)
{
    {
        std::lock_guard lock(fMutex);
        if (extensions == fInstalledExtensions) return;
        fInstalledExtensions = std::move(extensions);
    }
    Announce(kExtensionsInstalledChanged, BMessenger());
}

bool SharedProfile::SetWindowSession(uint64 key, const WindowSession& session)
{
    std::lock_guard lock(fMutex);
    auto found = fSessions.find(key);
    if (found != fSessions.end() && SameSession(found->second, session)) return false;
    // A tab whose title keeps changing (unread counts, a clock, a ticker) had
    // the whole profile, history and all, written every 5 s (#218). Only
    // titles changing waits for the next other change, or a minute.
    const bool titlesOnly = found != fSessions.end() && SameSessionButTitles(found->second, session);
    fSessions[key] = session;
    ++fRevision;
    if (!titlesOnly) fUnsavedOtherChanges = true;
    return true;
}

std::vector<WindowSession> SharedProfile::OpenWindows() const
{
    std::lock_guard lock(fMutex);
    std::vector<WindowSession> windows;
    for (const auto& [key, session] : fSessions) windows.push_back(session);
    return windows;
}

void SharedProfile::RemoveWindowSession(uint64 key)
{
    std::lock_guard lock(fMutex);
    if (fSessions.erase(key)) { ++fRevision; fUnsavedOtherChanges = true; }
}

std::vector<WindowSession> SharedProfile::TakeWindowSessions()
{
    std::lock_guard lock(fMutex);
    std::vector<WindowSession> sessions;
    for (auto& [key, session] : fSessions)
        if (!session.tabs.empty()) sessions.push_back(std::move(session));
    if (!fSessions.empty()) { fSessions.clear(); ++fRevision; fUnsavedOtherChanges = true; }
    return sessions;
}

bool SharedProfile::Save(std::string& error)
{
    const bool saved = Write(error);
    // The profile's thread goes on trying, and tells of it.
    if (!saved) SaveSoon();
    // So does the one of the containers' own histories.
    if (!fContainerHistories) return saved;
    const auto own = fContainerHistories->Flush();
    if (saved) error = own;
    return saved && own.empty();
}

std::vector<WindowSession> SharedProfile::SavedWindowsNow() const
{
    std::lock_guard lock(fMutex);
    return WindowsToSave();
}

// With fMutex held.
std::vector<WindowSession> SharedProfile::WindowsToSave() const
{
    if (fKeepSavedWindows) return fSavedWindows;
    std::vector<WindowSession> windows;
    for (const auto& [key, session] : fSessions)
        if (!session.tabs.empty()) windows.push_back(session);
    return windows;
}

bool SharedProfile::Write(std::string& error)
{
    summit::StallScope scope("profile save", 'save');
    error.clear();
    std::lock_guard saving(fSaveMutex);
    Profile snapshot;
    uint64 revision;
    bool removal;
    {
        std::lock_guard lock(fMutex);
        if (!fWritable || fRevision == fSavedRevision) return true;
        snapshot = fProfile;
        snapshot.windows = WindowsToSave();
        revision = fRevision;
        removal = std::exchange(fRemoval, false);
    }
#if SUMMIT_MODERN_WEBKIT
    // A tab for every pin, for older versions.
    if (PinsWanted() && snapshot.pinsKept)
        WindowsForSaving(snapshot.windows, snapshot.pins, OrderedSpaces(snapshot.spaces, snapshot.spaceContainers), &ContainerNumberOf);
#endif
    const bool saved = removal ? snapshot.SaveRemoval(fPath, error) : snapshot.Save(fPath, error);
    std::lock_guard lock(fMutex);
    if (!saved) {
        fRemoval |= removal;
        return false;
    }
    fSavedRevision = std::max(fSavedRevision, revision);
    fLastSave = std::chrono::steady_clock::now();
    // Changes made while it was written are still to be written.
    if (fRevision == fSavedRevision) fUnsavedOtherChanges = false;
    return true;
}
}
