#include "SinceLastVisit.h"
#include "Script.h"
#include "DialogLook.h"
#include "PageWatches.h"

#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKScriptMessageRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>
#include <future>
#include <limits>
#include <thread>

namespace summit::win {

WinSinceLastVisit::WinSinceLastVisit(Application& application, std::optional<sincelastvisit::ContainerList> containers)
    : app(application)
    , store(std::make_shared<sincelastvisit::Store>(app.path.parent_path() / L"since-last-visit"))
{
    // The tracked pages are read at once (the menus ask whether a page is
    // tracked); those not visited for longer than the setting go a while
    // after start.
    // Those of containers that are gone go at once.
    std::promise<void> done;
    loaded = done.get_future().share();
    std::thread([store = store, done = std::move(done), containers = std::move(containers), enabled = app.profile.sinceLastVisit.enabled,
                    days = app.profile.sinceLastVisit.keepDays]() mutable {
        store->Load();
        if (containers) store->ForgetGoneContainers(*containers);
        done.set_value();
        std::this_thread::sleep_for(std::chrono::seconds(20));
        if (enabled) store->Prune(sincelastvisit::Now(), days);
        else store->ForgetAll();
    }).detach();
}

void WinSinceLastVisit::install(WKUserContentControllerRef controller, Install add)
{
    if (!controller || !add) return;
    // Installed while the feature is off too: the script asks first and
    // does nothing more then, so turning it on needs no new window.
    auto script = adopt(WKStringCreateWithUTF8CString(sincelastvisit::PageScript()));
    auto name = adopt(WKStringCreateWithUTF8CString(sincelastvisit::kHandlerName));
    add(controller, name.get(), script.get(), message, this);
}

void WinSinceLastVisit::message(WKScriptMessageRef message, WKCompletionListenerRef listener, const void* context)
{
    auto& self = *static_cast<WinSinceLastVisit*>(const_cast<void*>(context));
    auto respond = [&](const std::string& text) {
        if (listener) WKCompletionListenerComplete(listener, adopt(WKStringCreateWithUTF8CString(text.c_str())).get());
    };
    auto frame = WKScriptMessageGetFrameInfo(message);
    auto page = frame && WKFrameInfoGetIsMainFrame(frame) ? WKFrameInfoGetPage(frame) : nullptr;
    auto body = WKScriptMessageGetBody(message);
    if (!page || !body || WKGetTypeID(body) != WKStringGetTypeID()) return respond("{}");
    // Only regular windows' pages get the script; a page that is not in one
    // (any more) is answered as unrecorded.
    bool recorded = false;
    std::string partition;
    for (const auto& window : self.app.windows)
        for (const auto& tab : window->tabs)
            if (tab->page == page && !tab->unrecorded()) {
                recorded = true;
                partition = sincelastvisit::ContainerPartition(tab->container);
            }
    const auto url = urlString(adopt(WKPageCopyCommittedURL(page)).get());
    // A file of a few kilobytes, read and written here: the completion
    // listener is the UI thread's.
    auto outcome = sincelastvisit::Handle(*self.store, self.app.profile.sinceLastVisit, url,
        utf8(string(static_cast<WKStringRef>(body))), sincelastvisit::Now(), !recorded, partition);
    respond(outcome.reply);
}

namespace {
bool Recorded(Application& app, WKPageRef page)
{
    for (const auto& window : app.windows)
        for (const auto& tab : window->tabs)
            if (tab->page == page && !tab->unrecorded()) return true;
    return false;
}

void Tell(Tab& tab, const wchar_t* text)
{
    tab.status = text;
    tab.window.noticeChanged(tab);
}
} // namespace

std::optional<bool> WinSinceLastVisit::tracks(const Tab& tab) const
{
    if (!tab.page || !sincelastvisit::CanTrack(app.profile.sinceLastVisit, tab.record.url, !Recorded(app, tab.page))) return std::nullopt;
    // A stat of nothing: the store has the tracked pages in memory.
    return sincelastvisit::IsTracked(*store, tab.record.url, sincelastvisit::ContainerPartition(tab.container));
}

void WinSinceLastVisit::pageItem(HMENU menu, Tab& tab)
{
    const auto tracked = tracks(tab);
    if (!tracked) return;
    if (*tracked)
        AppendMenuW(menu, MF_STRING, SinceLastVisitUntrack, L"Stop &tracking changes");
    else
        AppendMenuW(menu, MF_STRING, SinceLastVisitTrack, L"&Track changes");
    if (app.pageWatches && app.pageWatches->can(tab))
        AppendMenuW(menu, MF_STRING | (app.pageWatches->watched(tab) ? MF_CHECKED : 0), WatchPage, L"&Notify me when this page changes…");
}

void WinSinceLastVisit::track(Tab& tab)
{
    if (!tab.page || !sincelastvisit::CanTrack(app.profile.sinceLastVisit, tab.record.url, !Recorded(app, tab.page))) return;
    // The page's blocks as they are now, read in a world of Summit's own.
    askWorld(tab, wide(sincelastvisit::kWorldName).c_str(), sincelastvisit::TrackScript(), [this, url = tab.record.url](Tab& tab, std::optional<std::string> text) {
        // Another page since: not the one the person chose to track.
        if (!text || tab.record.url != url) {
            Tell(tab, L"Summit could not read this page to track its changes.");
            return;
        }
        const bool tracked = sincelastvisit::TrackPage(*store, app.profile.sinceLastVisit, url, *text, sincelastvisit::Now(), false, sincelastvisit::ContainerPartition(tab.container));
        Tell(tab, tracked ? L"Tracking changes on this page: the next visit shows what changed."
                          : L"Summit could not track this page’s changes.");
    });
}

void WinSinceLastVisit::untrack(Tab& tab)
{
    sincelastvisit::UntrackPage(*store, tab.record.url, sincelastvisit::ContainerPartition(tab.container));
    Tell(tab, L"Stopped tracking changes on this page.");
}

void WinSinceLastVisit::forgetAll()
{
    std::thread([store = store] { store->ForgetAll(); }).detach();
}

void WinSinceLastVisit::forgetSince(int64_t since)
{
    if (since <= 0) return forgetAll();
    std::thread([store = store, since] { store->ForgetVisitedBetween(since * 1000, std::numeric_limits<int64_t>::max()); }).detach();
}

void WinSinceLastVisit::forgetSite(const std::string& site)
{
    std::thread([store = store, site] { store->ForgetSite(site); }).detach();
}

void WinSinceLastVisit::prune(int days)
{
    std::thread([store = store, days] { store->Prune(sincelastvisit::Now(), days); }).detach();
}

void WinSinceLastVisit::forgetContainer(uint32_t container)
{
    std::thread([store = store, loaded = loaded, container] {
        loaded.wait();
        store->ForgetContainer(container);
    }).detach();
}

void WinSinceLastVisit::menu(HMENU settings, bool enabled)
{
    const auto& preferences = app.profile.sinceLastVisit;
    auto add = [](HMENU menu, unsigned id, const std::wstring& text, bool on = true, bool checked = false) {
        AppendMenuW(menu, MF_STRING | (on ? 0 : MF_GRAYED) | (checked ? MF_CHECKED : 0), id, text.c_str());
    };
    auto root = CreatePopupMenu();
    AppendMenuW(settings, MF_POPUP, reinterpret_cast<UINT_PTR>(root), L"Since &Last Visit");
    add(root, SinceLastVisitToggle, L"Offer Track Changes in the page menu", enabled, preferences.enabled);
    auto styles = CreatePopupMenu();
    for (size_t i = 0; i < std::size(sincelastvisit::kStyles); ++i)
        add(styles, SinceLastVisitStyle + unsigned(i), wide(sincelastvisit::kStyles[i].label), true,
            preferences.style == sincelastvisit::kStyles[i].id);
    AppendMenuW(root, MF_POPUP | (preferences.enabled ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(styles), L"Show changes");
    auto keeps = CreatePopupMenu();
    for (size_t i = 0; i < std::size(SinceLastVisitPreferences::kKeepChoices); ++i)
        add(keeps, SinceLastVisitKeep + unsigned(i), wide(sincelastvisit::KeepLabel(SinceLastVisitPreferences::kKeepChoices[i])), true,
            preferences.keepDays == SinceLastVisitPreferences::kKeepChoices[i]);
    AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(keeps), L"Stop tracking pages not visited for");
    // The tracked pages (a few small files' headers): choosing one stops
    // tracking it.
    pages.clear();
    for (const auto& page : store->Pages()) {
        if (pages.size() >= SinceLastVisitPageLimit) break;
        pages.push_back(page.key);
    }
    auto tracked = CreatePopupMenu();
    if (pages.empty()) add(tracked, 0, L"None (right-click a page and choose Track changes)", false);
    for (size_t i = 0; i < pages.size(); ++i) {
        auto name = wide(std::string(sincelastvisit::KeyPage(pages[i])));
        if (name.size() > 80) name = name.substr(0, 77) + L"…";
        for (size_t pos = 0; (pos = name.find(L'&', pos)) != name.npos; pos += 2) name.insert(pos, 1, L'&');
        add(tracked, SinceLastVisitPage + unsigned(i), L"Stop tracking " + name);
    }
    AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(tracked), L"Tracked pages");
    AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
    add(root, SinceLastVisitStopAll, L"Stop tracking all pages", enabled && !pages.empty());
}

std::vector<std::string> WinSinceLastVisit::tracked() const
{
    std::vector<std::string> keys;
    for (const auto& page : store->Pages()) keys.push_back(page.key);
    return keys;
}

bool WinSinceLastVisit::command(unsigned id, Tab* current)
{
    auto& preferences = app.profile.sinceLastVisit;
    if (id == SinceLastVisitTrack || id == SinceLastVisitUntrack) {
        if (current && id == SinceLastVisitTrack) track(*current);
        else if (current) untrack(*current);
        return true;
    }
    if (id == SinceLastVisitToggle) preferences.enabled = !preferences.enabled;
    else if (id >= SinceLastVisitStyle && id - SinceLastVisitStyle < std::size(sincelastvisit::kStyles))
        preferences.style = sincelastvisit::kStyles[id - SinceLastVisitStyle].id;
    else if (id >= SinceLastVisitKeep && id - SinceLastVisitKeep < std::size(SinceLastVisitPreferences::kKeepChoices)) {
        preferences.keepDays = SinceLastVisitPreferences::kKeepChoices[id - SinceLastVisitKeep];
        if (preferences.keepDays > 0) prune(preferences.keepDays);
    } else if (id >= SinceLastVisitPage && id - SinceLastVisitPage < pages.size()) {
        store->Untrack(pages[id - SinceLastVisitPage]);
        return true;
    } else if (id == SinceLastVisitStopAll) {
        HWND owner = GetForegroundWindow();
        if (showMessage(owner, L"Stop tracking changes on every page? What Summit kept of them is forgotten.",
                L"Summit", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION, L"&Stop tracking", L"Cancel") == IDYES)
            forgetAll();
        return true;
    } else
        return false;
    app.schedule();
    return true;
}

}
