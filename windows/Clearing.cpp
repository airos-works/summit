#include "Browser.h"
#include "OwnPages.h"
#include "DialogLook.h"
#include "Clearing.h"
#include "Downloads.h"
#include "MainThread.h"
#include "Palette.h"
#include "SinceLastVisit.h"
#include "Sync.h"
#include "TabCards.h"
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
Remove remover()
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKWebsiteDataStoreGetTypeID), &engine);
    return engine ? reinterpret_cast<Remove>(GetProcAddress(engine, "WKSummitRemoveWebsiteData")) : nullptr;
}
}

bool removeSiteData(bool siteData, bool caches, const std::set<std::string>& kept, std::function<void()> done)
{
    const auto remove = remover();
    if (!remove) return false;
    auto sites = adopt(WKMutableArrayCreate());
    for (const auto& site : kept) WKArrayAppendItem(sites.get(), adopt(WKStringCreateWithUTF8CString(site.c_str())).get());
    Application::shared->clearBegins();
    remove(Application::shared->dataStore(false), siteData, caches, sites.get(), new std::function<void()>(std::move(done)), [](void* context) {
        const std::unique_ptr<std::function<void()>> done(static_cast<std::function<void()>*>(context));
        // Not from inside the engine's answer.
        onMain([done = std::move(*done)] {
            if (Application::shared) Application::shared->clearEnds();
            done();
        });
    });
    return true;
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

std::optional<ClearQuestion> askWhatToClear(HWND owner)
{
    // As on the other platforms (ClearRanges in linux/common).
    static constexpr std::pair<const wchar_t*, int64_t> ranges[] = { { L"The last hour", 3600 }, { L"The last 24 hours", 86400 },
        { L"The last 7 days", 7 * 86400 }, { L"The last 4 weeks", 28 * 86400 }, { L"Everything", 0 } };
    constexpr int firstRange = 100;
    std::vector<TASKDIALOG_BUTTON> choices;
    for (const auto& [label, seconds] : ranges) choices.push_back({ firstRange + int(choices.size()), label });
    const TASKDIALOG_BUTTON clear { IDOK, L"Clear history" };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = owner;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pButtons = &clear;
    config.cButtons = 1;
    config.nDefaultButton = IDCANCEL;
    config.pszWindowTitle = L"Summit";
    config.pszMainInstruction = L"Clear history and form values";
    std::wstring text = L"The pages you visited, the tabs you closed and what you typed into forms in this time are forgotten. Bookmarks, site data and downloaded files stay.";
    if (const auto synced = formsSyncedText(); !synced.empty()) text += L"\n\n" + synced;
    config.pszContent = text.c_str();
    config.pRadioButtons = choices.data();
    config.cRadioButtons = UINT(choices.size());
    config.nDefaultRadioButton = firstRange;
    config.pszVerificationText = L"Also clear the whole downloads list";
    int button = 0, range = 0;
    BOOL downloads = FALSE;
    if (FAILED(showTaskDialog(&config, &button, &range, &downloads)) || button != IDOK) return std::nullopt;
    const auto seconds = ranges[std::clamp(range - firstRange, 0, int(std::size(ranges)) - 1)].second;
    return ClearQuestion { seconds ? int64_t(std::time(nullptr)) - seconds : 0, downloads != FALSE };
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
    if (sinceLastVisit) sinceLastVisit->forgetSince(since);
    if (privacyReport) privacyReport->forget(since);
    if (!writable) return false;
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
        if (one.forget || (!data && !caches) || one.since || !one.sites.empty()) {
            pendingClears->Finished(number);
            continue;
        }
        clearing = true;
        ++leftOverClears;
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
