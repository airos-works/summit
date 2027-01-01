#include "Browser.h"
#include "OwnPages.h"
#include "DialogLook.h"
#include "Clearing.h"
#include "Containers.h"
#include "Downloads.h"
#include "MainThread.h"
#include "Menu.h"
#include "Palette.h"
#include "Preferences.h"
#include "SinceLastVisit.h"
#include "Sync.h"
#include "TabCards.h"
#include <WebKit/WKArray.h>
#include <WebKit/WKBackForwardListItemRef.h>
#include <WebKit/WKBackForwardListRef.h>
#include <WebKit/WKMutableArray.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKString.h>
#include <WebKit/WKWebsiteDataStoreRef.h>
#include <commctrl.h>
#include <algorithm>
#include <ctime>

namespace summit::win {
namespace {
// engine/windows/site-data.patch.
using Remove = void (*)(WKWebsiteDataStoreRef, bool siteData, bool caches, WKArrayRef kept, void* context, void (*done)(void*));
// engine/windows/site-range.patch.
using FetchSites = void (*)(WKWebsiteDataStoreRef, void* context, void (*done)(void*, WKArrayRef));
using RemoveSites = void (*)(WKWebsiteDataStoreRef, WKArrayRef sites, void* context, void (*done)(void*));
using RemoveCaches = void (*)(WKWebsiteDataStoreRef, double since, void* context, void (*done)(void*));

template<typename Function> Function ofEngine(const char* name)
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKWebsiteDataStoreGetTypeID), &engine);
    return engine ? reinterpret_cast<Function>(GetProcAddress(engine, name)) : nullptr;
}

bool knowsRanges()
{
    static const bool knows = ofEngine<FetchSites>("WKSummitFetchSites") && ofEngine<RemoveSites>("WKSummitRemoveDataOfSites")
        && ofEngine<RemoveCaches>("WKSummitRemoveCachesSince");
    return knows;
}

// Calls done outside the engine's answer, and tells who waits for it to quit.
void* thenDone(std::function<void()> done)
{
    Application::shared->clearBegins();
    return new std::function<void()>(std::move(done));
}

void finished(void* context)
{
    const std::unique_ptr<std::function<void()>> done(static_cast<std::function<void()>*>(context));
    onMain([done = std::move(*done)] {
        // The cache callback can start a site-data clear. Keep quit waiting
        // until that continuation has registered its own outstanding work.
        done();
        if (Application::shared) Application::shared->clearEnds();
    });
}

}

// Calls done when it was called count times itself: once for each store.
std::function<void()> afterAll(size_t count, std::function<void()> done)
{
    return [left = std::make_shared<size_t>(count), done = std::move(done)] {
        if (!--*left) done();
    };
}

bool removeSiteData(const std::vector<WKWebsiteDataStoreRef>& stores, bool siteData, bool caches, const std::set<std::string>& kept, std::function<void()> done)
{
    const auto remove = ofEngine<Remove>("WKSummitRemoveWebsiteData");
    if (!remove || stores.empty()) return false;
    auto sites = adopt(WKMutableArrayCreate());
    for (const auto& site : kept) WKArrayAppendItem(sites.get(), adopt(WKStringCreateWithUTF8CString(site.c_str())).get());
    const auto each = afterAll(stores.size(), std::move(done));
    for (auto* store : stores) remove(store, siteData, caches, sites.get(), thenDone(each), finished);
    return true;
}

bool removeSiteData(bool siteData, bool caches, const std::set<std::string>& kept, std::function<void()> done)
{
    return removeSiteData(Application::shared->storesForClearing(), siteData, caches, kept, std::move(done));
}

std::wstring formsSyncedText()
{
    const auto& sync = Application::shared->sync;
    const auto status = sync ? sync->service().GetStatus() : sync::Status {};
    if (!status.connected) return {};
    // What is synced is not known until it is unlocked.
    if (status.locked) return L"If form values are synced, they are deleted on your other devices too.";
    return status.categories & sync::Forms ? L"Form values are synced: they are deleted on your other devices too." : L"";
}

namespace {
struct RangeQuestion {
    const wchar_t* title;
    const wchar_t* text;
    const wchar_t* button;
    const wchar_t* also; // the box below the ranges, may be null
};
struct RangeAnswer {
    int64_t since;
    bool also;
};

std::optional<RangeAnswer> askRange(HWND owner, const RangeQuestion& question)
{
    // As on the other platforms (ClearRanges in linux/common).
    static constexpr std::pair<const wchar_t*, int64_t> ranges[] = { { L"The last hour", 3600 }, { L"The last 24 hours", 86400 },
        { L"The last 7 days", 7 * 86400 }, { L"The last 4 weeks", 28 * 86400 }, { L"Everything", 0 } };
    constexpr int firstRange = 100;
    std::vector<TASKDIALOG_BUTTON> choices;
    for (const auto& [label, seconds] : ranges) choices.push_back({ firstRange + int(choices.size()), label });
    const TASKDIALOG_BUTTON clear { IDOK, question.button };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = owner;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pButtons = &clear;
    config.cButtons = 1;
    config.nDefaultButton = IDCANCEL;
    config.pszWindowTitle = L"Summit";
    config.pszMainInstruction = question.title;
    config.pszContent = question.text;
    config.pRadioButtons = choices.data();
    config.cRadioButtons = UINT(choices.size());
    config.nDefaultRadioButton = firstRange;
    config.pszVerificationText = question.also;
    int button = 0, range = 0;
    BOOL also = FALSE;
    if (FAILED(showTaskDialog(&config, &button, &range, &also)) || button != IDOK) return std::nullopt;
    const auto seconds = ranges[std::clamp(range - firstRange, 0, int(std::size(ranges)) - 1)].second;
    return RangeAnswer { seconds ? int64_t(std::time(nullptr)) - seconds : 0, also != FALSE };
}
}

std::optional<ClearQuestion> askWhatToClear(HWND owner)
{
    std::wstring text = L"The pages you visited, the tabs you closed and what you typed into forms in this time are forgotten. Bookmarks, site data and downloaded files stay.";
    if (const auto synced = formsSyncedText(); !synced.empty()) text += L"\n\n" + synced;
    const auto answer = askRange(owner, { L"Clear history and form values", text.c_str(),
        L"Clear history", L"Also clear the whole downloads list" });
    if (!answer) return std::nullopt;
    return ClearQuestion { answer->since, answer->also };
}

void Application::askToClearSiteData(HWND owner, bool everything)
{
    if (!store) return;
    std::optional<RangeAnswer> answer;
    if (!knowsRanges()) {
        // An engine from before the ranges.
        if (!everything || askQuestion(owner, L"Clear cookies and site data", L"This signs you out of every site and deletes what sites keep on this computer. It cannot be undone.", L"Clear"))
            answer = RangeAnswer {};
    } else if (everything)
        answer = askRange(owner, { L"Clear cookies and site data",
            L"Deletes what sites keep on this computer, which signs you out of them, and the files in the cache. It cannot be undone.\n\n"
            L"For a time range, sites you already used before stay signed in and keep their data, as do sites you keep signed in. "
            L"\u201cEverything\u201d clears these too.",
            L"Clear", L"Also for sites you already used before" });
    else
        answer = askRange(owner, { L"Clear the cache", L"Files kept from sites in this time are deleted. Pages load them again.", L"Clear cache", nullptr });
    if (!answer) return;

    const int64_t since = answer->since, until = std::time(nullptr);
    auto uses = everything && since ? forgetting::UsesOf(profile.history) : forgetting::SiteUses();
    quitclearing::Pending::Clearing what { .kinds = { "cache" }, .since = since };
    if (everything) what.kinds.insert("cookies");
    if (everything && since && answer->also) what.kinds.insert("used-before");
    for (const auto& [site, use] : uses)
        if (use.last >= since) what.visited.insert(site);
    // Before the engine is asked: a quit or a crash right after this loses nothing.
    const auto note = noteClear(std::move(what));
    const auto done = [everything, note] {
        if (!shared) return;
        shared->clearDone(note);
        if (shared->windows.empty()) return; // Summit quits
        showMessage(preferencesWindow(), everything ? L"Cookies and site data are deleted." : L"The cache is cleared.", L"Summit", MB_ICONINFORMATION);
    };
    if (!since) {
        if (!removeSiteData(everything, true, {}, done)) clearDone(note);
        return;
    }
    clearCachesSince(since, [this, since, until, everything, also = answer->also, uses = std::move(uses), done] {
        if (!shared) return;
        if (everything) clearSitesSince(since, until, also, uses, done);
        else done();
    });
}

void clearCachesSince(int64_t since, std::function<void()> done)
{
    const auto stores = Application::shared->storesForClearing();
    const auto each = afterAll(stores.size(), std::move(done));
    for (auto* store : stores) ofEngine<RemoveCaches>("WKSummitRemoveCachesSince")(store, double(since), thenDone(each), finished);
}

// The cookies and data of a time range go by site (#1007, SiteForgetting.h).
// uses: what the history says; when the cookies were set is added here, and the
// sites that keep something else. One decision for the profile and every
// container.
void Application::clearSitesSince(int64_t since, int64_t until, bool usedBefore, forgetting::SiteUses uses, std::function<void()> done)
{
    using Then = std::function<void(std::vector<std::string>)>;
    clearBegins();
    const auto stores = storesForClearing();
    const auto left = std::make_shared<size_t>(stores.size());
    const auto gathered = std::make_shared<Then>([=, this, uses = std::move(uses)](const std::vector<std::string>& hosts) mutable {
        for (const auto& host : hosts) {
            const auto tab = host.find('\t');
            const auto name = host.substr(0, tab);
            auto site = RegistrableDomain(name);
            if (site.empty()) site = name;
            if (tab == std::string::npos) uses.try_emplace(site);
            else uses[site].At(std::strtoll(host.c_str() + tab + 1, nullptr, 10) / 1000);
        }
        if (--*left) return;
        // First used after the range.
        std::erase_if(uses, [&](const auto& entry) { return !entry.second.unknown && entry.second.first > until; });
        std::set<std::string> kept;
        for (const auto& [site, shields] : profile.siteShields)
            if (shields.keepSignedIn) kept.insert(site);
        const auto sites = forgetting::SitesToClearSince(uses, since, usedBefore, kept);
        bool changed = false;
        for (auto& [permission, origins] : profile.sitePermissions)
            changed |= std::erase_if(origins, [&](const auto& entry) {
                return forgetting::ClearsPermission(sites, entry.first);
            }) > 0;
        if (changed) {
            schedule();
            refreshPreferences();
        }
        if (!sites.empty()) {
            auto names = adopt(WKMutableArrayCreate());
            for (const auto& site : sites) WKArrayAppendItem(names.get(), adopt(WKStringCreateWithUTF8CString(site.c_str())).get());
            // Those of now: a container may have been deleted meanwhile.
            const auto now = storesForClearing();
            const auto each = afterAll(now.size(), done);
            for (auto* store : now) ofEngine<RemoveSites>("WKSummitRemoveDataOfSites")(store, names.get(), thenDone(each), finished);
        }
        clearEnds();
        if (sites.empty()) done();
    });
    for (auto* store : stores) ofEngine<FetchSites>("WKSummitFetchSites")(store, new std::shared_ptr<Then>(gathered), [](void* context, WKArrayRef found) {
        const std::unique_ptr<std::shared_ptr<Then>> then(static_cast<std::shared_ptr<Then>*>(context));
        std::vector<std::string> hosts;
        for (size_t at = 0; at < WKArrayGetSize(found); ++at) hosts.push_back(utf8(string(static_cast<WKStringRef>(WKArrayGetItemAtIndex(found, at)))));
        onMain([then = *then, hosts = std::move(hosts)] {
            if (Application::shared) (*then)(hosts);
        });
    });
}

namespace {
// Whether a page's Back and Forward lead to a page of site.
bool listNames(WKPageRef page, const std::string& site)
{
    const auto list = WKPageGetBackForwardList(page);
    for (int at = -int(WKBackForwardListGetBackListCount(list)); at <= int(WKBackForwardListGetForwardListCount(list)); ++at) {
        const auto item = at ? WKBackForwardListGetItemAtIndex(list, at) : nullptr;
        if (item && (RegistrableDomain(urlString(adopt(WKBackForwardListItemCopyURL(item)).get())) == site
            || RegistrableDomain(urlString(adopt(WKBackForwardListItemCopyOriginalURL(item)).get())) == site)) return true;
    }
    return false;
}
}

void Application::clearTabLists(const std::string& site)
{
    for (const auto& window : windows)
        for (const auto& tab : window->tabs) {
            if (tab->unrecorded()) continue;
            if (!site.empty() && !(tab->page && !tab->failed ? listNames(tab->page, site) : tab->record.sessionState.find(site) != std::string::npos)) continue;
            if (tab->page) {
                // The page that shows stays, as the only entry.
                WKBackForwardListClear(WKPageGetBackForwardList(tab->page));
                tab->sessionChanged = true;
                tab->keepSession();
                tab->changed();
            }
            // Loads its address again.
            if (!tab->page || tab->failed || tab->waitingForExtensions || tab->returning) tab->record.sessionState.clear();
        }
}

bool Application::forgetHistory(int64_t since)
{
    if (pictures) pictures->forget();
    for (auto& window : windows) {
        if (window->palette) window->palette->forgetSearches();
        if (window->privateMode) continue;
        // Undo would bring back tabs with the pages they had.
        window->changes.Clear();
        window->hideToast();
    }
    const std::function<void(Profile&)> clear = [since](Profile& copy) {
        if (since > 0) copy.ForgetVisitsSince(since);
        else copy.ClearHistory();
    };
    clear(profile);
    clearTabLists();
    typedWatch.Clear();
    forgetIcons();
    applyHardened(); // sites are familiar by their visits
    if (sinceLastVisit) sinceLastVisit->forgetSince(since);
    if (privacyReport) privacyReport->forget(since);
    if (!writable) return false;
    if (cleanedPage) cleanedPage->changed();
    if (windows.empty()) writer.Schedule(profile, path);
    else save();
    const auto error = writer.Flush();
    const std::function<void(Profile&)> clearCopy = [clear, since, open = profile.windows](Profile& copy) {
        clear(copy);
        copy.ReplaceTabsUsedSince(since, open);
    };
    if (!error.empty()) scrubWhenSaved.push_back(clearCopy);
    Profile::ScrubBackups(path, clearCopy);
    return error.empty();
}

// What was typed into forms, last used from since on (#1321). Written at once.
void Application::forgetForms(int64_t since)
{
    if (!sync) return;
    sync->forms().Clear(since);
    sync->forms().Flush();
}

void Application::clearLeftOver()
{
    quitNote = std::make_unique<quitclearing::Note>(path.parent_path() / L"clear-on-quit.json");
    const auto left = quitNote->Begin(profile);
    clearUnfinished();
    clearingGivenUp = quitNote->GivenUp() || (pendingClears && !pendingClears->GivenUp().empty());
    if (!left) return;
    if (left->Has("history")) {
        forgetHistory();
        picturesLeftOver = true; // made after the first window
    }
    if (left->Has("forms")) forgetForms();
    if (left->Has("downloads")) downloads->clear();
    clearing = true;
    ++leftOverClears;
    const auto done = [this] {
        quitNote->Cleared(profile);
        leftOverCleared();
    };
    if (!(left->Has("cookies") || left->Has("cache")) || !removeSiteData(left->Has("cookies"), left->Has("cache"), left->kept, done)) done();
}

void Application::leftOverCleared()
{
    if (--leftOverClears <= 0) clearing = false;
}

uint64_t Application::noteClear(quitclearing::Pending::Clearing clearing)
{
    if (!pendingClears || !writable) return 0;
    clearing.until = std::time(nullptr);
    return pendingClears->Started(std::move(clearing));
}

// What the last run was asked to clear and had not done when it ended.
void Application::clearUnfinished()
{
    if (!writable) return;
    pendingClears = std::make_unique<quitclearing::Pending>(path.parent_path() / L"clear-at-start.json");
    const auto left = pendingClears->Left();
    for (const auto& [number, one] : left) {
        const auto done = [this, number] {
            clearDone(number);
            leftOverCleared();
        };
        if (one.forget && !one.sites.empty()) {
            clearing = true;
            leftOverClears += int(one.sites.size());
            auto waiting = std::make_shared<size_t>(one.sites.size());
            for (const auto& site : one.sites) {
                forgetSiteRecords(site);
                forgottenAtStart.push_back(site);
                forgetSiteData(site, [this, number, waiting] {
                    if (!--*waiting) clearDone(number);
                    leftOverCleared();
                });
            }
            continue;
        }
        // Another version's: this one asks for these two of every site only.
        const bool data = one.kinds.contains("cookies"), caches = one.kinds.contains("cache");
        if (one.forget || (!data && !caches) || !one.sites.empty() || (one.since && !knowsRanges())) {
            pendingClears->Finished(number);
            continue;
        }
        clearing = true;
        ++leftOverClears;
        if (one.since) {
            auto uses = data ? forgetting::UsesOf(profile.history) : forgetting::SiteUses();
            for (const auto& site : one.visited) uses[site].At(one.until);
            const auto sites = [this, one, uses = std::move(uses), done] {
                if (one.kinds.contains("cookies")) clearSitesSince(one.since, one.until, one.kinds.contains("used-before"), uses, done);
                else done();
            };
            if (caches) clearCachesSince(one.since, sites);
            else sites();
            continue;
        }
        if (!removeSiteData(data, caches, one.kept, done)) done();
    }
}

void Application::clearEnds()
{
    if (--clearsUnderWay > 0) return;
    if (auto call = std::exchange(cleared, {})) call();
}

void Application::whenCleared(std::function<void()> done)
{
    if (clearsUnderWay <= 0) return done();
    // Set already: the timer of the first runs.
    if (std::exchange(cleared, std::move(done))) return;
    SetTimer(nullptr, 0, 2000, [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        if (!shared) return;
        // The rest stays noted for the next start, whatever is answered now.
        if (shared->cleared) shared->pendingClears.reset();
        if (auto call = std::exchange(shared->cleared, {})) call();
    });
}

void Application::clearAtQuit(std::function<void()> done)
{
    const auto work = quitNote ? quitclearing::WorkOf(profile) : quitclearing::Work {};
    if (work.choices.empty()) return done();
    // What a start has left over is still under way: the next one has it.
    const bool whole = !clearing && (!work.Has("history") || forgetHistory());
    if (work.Has("forms")) forgetForms();
    if (work.Has("downloads")) downloads->clearForQuit();
    // Once: when the engine is done, or after two seconds without it.
    static std::function<void()> finish;
    finish = std::move(done);
    static const auto end = [] {
        if (auto call = std::exchange(finish, {})) call();
    };
    if (!work.Has("cookies") && !work.Has("cache")) {
        if (whole) quitNote->End();
        return end();
    }
    if (!removeSiteData(work.Has("cookies"), work.Has("cache"), work.kept, [this, whole] {
            if (!finish) return;
            if (whole) quitNote->End();
            end();
        })) return end();
    SetTimer(nullptr, 0, 2000, [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        end();
    });
}
}
