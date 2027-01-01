#include "SinceLastVisit.h"
#include "DialogLook.h"
#include "Browser.h"
#include "Bookmarks.h"
#include "OwnPages.h"
#include "Clearing.h"
#include "SiteQuestions.h"
#include "CrashNotes.h"
#include "FilterLists.h"
#include "PageSource.h"
#include "Share.h"
#include "BusyTabs.h"
#include "Mcp.h"
#include "Preferences.h"
#include "PageKeys.h"
#include "PageTools.h"
#include "PictureInPicture.h"
#include "MediaPanel.h"
#include "GroupPanel.h"
#include "DownloadPanel.h"
#include "TabCards.h"
#include "Palette.h"
#include "core/SpaceLock.h"
#include "core/OwnConnections.h"
#include "core/Shortcuts.h"
#include "Containers.h"
#include "Extensions.h"
#include "ExtensionSidebar.h"
#include "ExtensionCommands.h"
#include "LiveFolders.h"
#include "Sync.h"
#include "Translation.h"
#include "Menu.h"
#include "core/UserAgent.h"
#include <utility>
#include "core/Zoom.h"
#include <commctrl.h>
#include "FileDialogs.h"
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>
#include <wtsapi32.h>
#include "ReplaceBar.h"
#include "ResponsiveDesign.h"
#include "PageCaptures.h"
#include "Passwords.h"
#include "SignIn.h"
#include "core/PageAddress.h"
#include "MainThread.h"
#include "PageWatches.h"
#include <WebKit/WKFindOptions.h>
#include <WebKit/WKInspector.h>

namespace summit::win {
static constexpr UINT_PTR fullscreenHintTimer = 1;

// The DPI suggestion can be larger than the destination work area. Keep
// the title bar, window buttons and the bottom of the page reachable.
static RECT fitFrame(RECT frame, bool fullscreen)
{
    MONITORINFO info { sizeof(info) };
    if (!GetMonitorInfoW(MonitorFromRect(&frame, MONITOR_DEFAULTTONEAREST), &info))
        return frame;
    if (fullscreen) return info.rcMonitor;
    // Retain a window deliberately spread across several screens.
    if (GetSystemMetrics(SM_CMONITORS) > 1) {
        auto visible = [](LONG x, LONG y) {
            POINT point { x, y };
            MONITORINFO monitor { sizeof(monitor) };
            return GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONULL), &monitor)
                && PtInRect(&monitor.rcWork, point);
        };
        if (visible(frame.left, frame.top) && visible(frame.right - 1, frame.top)
            && visible(frame.left, frame.bottom - 1) && visible(frame.right - 1, frame.bottom - 1))
            return frame;
    }
    const auto& area = info.rcWork;
    LONG width = std::min(frame.right - frame.left, area.right - area.left);
    LONG height = std::min(frame.bottom - frame.top, area.bottom - area.top);
    LONG x = std::clamp(frame.left, area.left, area.right - width);
    LONG y = std::clamp(frame.top, area.top, area.bottom - height);
    return { x, y, x + width, y + height };
}

static void fitWindow(HWND hwnd, bool fullscreen = false)
{
    if (IsIconic(hwnd) || (!fullscreen && IsZoomed(hwnd))) return;
    RECT current;
    if (!GetWindowRect(hwnd, &current)) return;
    RECT frame = fitFrame(current, fullscreen);
    if (!EqualRect(&current, &frame))
        SetWindowPos(hwnd, nullptr, frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top,
            SWP_NOZORDER | SWP_NOACTIVATE);
}

Window::Window(Application& owner, bool priv, bool torMode, bool compact)
    : app(owner), privateMode(priv || torMode), tor(torMode), compact(compact)
{
}

Window::~Window()
{
    for (HGDIOBJ item : { HGDIOBJ(font), HGDIOBJ(smallFont), HGDIOBJ(boldFont), HGDIOBJ(largeFont), HGDIOBJ(icons), HGDIOBJ(tinyFont), HGDIOBJ(tinyIcons), HGDIOBJ(field) })
        if (item) DeleteObject(item);
    for (auto icon : { appIcon, appSmallIcon }) if (icon) DestroyIcon(icon);
}

bool Window::create(const WindowSession* session)
{
    dpi = GetDpiForSystem();
    const auto size = [this] {
        SIZE first { std::min<LONG>(px(1260), GetSystemMetrics(SM_CXSCREEN) * 9 / 10), std::min<LONG>(px(860), GetSystemMetrics(SM_CYSCREEN) * 9 / 10) };
        return compact && webApp.empty() ? SIZE { std::min<LONG>(px(520), first.cx), std::min<LONG>(px(720), first.cy) } : first;
    };
    const auto first = size();
    if (!CreateWindowExW(0, windowClass, L"Summit", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            CW_USEDEFAULT, 0, first.cx, first.cy, nullptr, nullptr, GetModuleHandleW(nullptr), this)) return false;
    // The system's scale is the one Summit started with. The window's own
    // differs after a change of the scale, or on another screen.
    if (const auto real = size(); real.cx != first.cx || real.cy != first.cy)
        SetWindowPos(hwnd, nullptr, 0, 0, real.cx, real.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    // Check the saved coordinates before converting and subtracting LONGs.
    if (session && session->HasFrame() && std::ranges::all_of(session->frame,
            [](double value) { return value > LONG_MIN / 2 && value < LONG_MAX / 2; })) {
        // session() saves workspace coordinates. Let Windows account for
        // a taskbar at the top or left when restoring the frame.
        RECT rect { long(session->frame[0]), long(session->frame[1]), long(session->frame[2]), long(session->frame[3]) };
        WINDOWPLACEMENT saved { sizeof(saved) };
        if (rect.right - rect.left >= px(490) && rect.bottom - rect.top >= px(260)
            && GetWindowPlacement(hwnd, &saved)) {
            saved.showCmd = SW_HIDE;
            saved.rcNormalPosition = rect;
            SetWindowPlacement(hwnd, &saved);
        }
    } else if (!compact && !tor) {
        // As large as the ordinary window used last. Not a Tor window: its size
        // would tell sites something of the others.
        for (HWND other = GetTopWindow(nullptr); other; other = GetWindow(other, GW_HWNDNEXT)) {
            const auto like = std::ranges::find_if(app.windows, [&](const auto& each) { return each->hwnd == other; });
            WINDOWPLACEMENT placed { sizeof(placed) };
            if (like == app.windows.end() || like->get() == this || (*like)->privateMode || (*like)->compact || (*like)->closing) continue;
            if ((*like)->fullscreen) placed = (*like)->placement;
            else if (!GetWindowPlacement(other, &placed)) break;
            const auto& normal = placed.rcNormalPosition;
            SetWindowPos(hwnd, nullptr, 0, 0, normal.right - normal.left, normal.bottom - normal.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            break;
        }
    }
    fitWindow(hwnd);
    if (compact && ((app.profile.smallWindowsAbove && webApp.empty()) || app.frontIsAbove())) setAbove(true);
    if (!webApp.empty()) {
        app.webApps->dress(*this);
        ShowWindow(address, SW_HIDE);
    }
    if (tor) {
        // Tor windows open with a page area rounded to 200 x 100 CSS pixels,
        // as Tor Browser's new windows, so the size says less about the screen.
        RECT frame {}, client {}, work {};
        GetWindowRect(hwnd, &frame);
        GetClientRect(hwnd, &client);
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        double scale = dpi / 96.;
        const int above = px(vertical() ? 50 : 88);
        int extraWidth = (frame.right - frame.left) - client.right + sideWidth();
        int extraHeight = (frame.bottom - frame.top) - client.bottom + above;
        auto size = summit::tor::RoundedContentSize(
            { int((client.right - sideWidth()) / scale), int((client.bottom - above) / scale) },
            { int((work.right - work.left - extraWidth) / scale), int((work.bottom - work.top - extraHeight) / scale) });
        SetWindowPos(hwnd, nullptr, 0, 0, int(size.width * scale) + extraWidth, int(size.height * scale) + extraHeight,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    std::optional<WindowSession> adopted;
    if (session) closedPins.insert(session->closedPins.begin(), session->closedPins.end());
    if (session && pinsOn()) {
        // Pinned tabs of another browser's window become the profile's.
        if (session->pinned && (session->pinIDs.size() < session->pinned || std::ranges::count(session->pinIDs, std::string()))) {
            adopted = *session;
            if (AdoptPins(app.profile.pins, app.spaces(), *adopted, {}, true)) onMain([] { if (Application::shared) Application::shared->pinsChanged(); });
            LeaveUnusedPins(*adopted, app.profile.pins);
            app.placed.reset();
            app.pinSpaces.reset();
            session = &*adopted;
        }
    }
    if (session) {
        // The space it showed, else the one of its selected tab.
        const auto spaceAt = [&](size_t i) {
            const auto& place = session->tabs[i].closedPlace;
            return place ? place->space : i < session->tabSpaces.size() ? session->tabSpaces[i] : std::string();
        };
        const auto& list = app.spaces();
        std::string shown;
        if (HasSpace(list, session->space)) shown = session->space;
        else if (session->selected < session->tabs.size() && HasSpace(list, spaceAt(session->selected))) shown = spaceAt(session->selected);
        else shown = SpaceAfterChange(list, session->space);
        std::vector<int64_t> ids;
        for (size_t i = 0; i < session->tabs.size(); ++i) {
            auto& added = tabs.emplace_back(std::make_unique<Tab>(*this, session->tabs[i]));
            if (std::exchange(added->record.byForgetting, false)) added->quiet.Begin();
            if (spacesOn()) {
                // One that came to the session just now, or was closed in a
                // space that is gone: into the one on show.
                const bool known = i < session->tabSpaces.size() && !added->record.closedPlace;
                added->space = known ? spacelock::HasLock(app.profile, spaceAt(i)) ? spaceAt(i) : SpaceAfterChange(list, spaceAt(i)) : HasSpace(list, spaceAt(i)) ? spaceAt(i) : shown;
                if (i < session->pinned && i < session->pinIDs.size()) added->pin = session->pinIDs[i];
            }
            added->pinTarget = session->PinTarget(i);
            added->pinTitle = session->PinTitle(i);
            if (i < session->lastUsed.size() && session->lastUsed[i] > 0) added->lastUsed = session->lastUsed[i];
            // Without a last use and a title (session()): its site had not answered.
            if ((i < session->lastUsed.size() && session->lastUsed[i] > 0) || !added->record.title.empty() || added->record.closedPlace)
                added->answeredURL = added->record.url;
            if (!privateMode) {
                const auto& place = added->record.closedPlace;
                const auto id = place ? place->container : i < session->containers.size() ? session->containers[i] : 0;
                // Kept where there are no containers: its page does not come with other cookies (withoutContainer).
                // Also where it is missing from the list (containerMissing).
                added->container = id;
                // (An older version opened a pin without its container.)
                if (app.containers) added->container = app.containers->ofPinTab(*added);
                if (app.containers && !app.containers->find(id) && !added->containerMissing()) added->container = 0;
                // A page that comes back is not moved by a site's rule.
                added->placed = place || !added->record.sessionState.empty();
            }
            ids.push_back(added->id);
        }
        strip.Load(*session, ids);
        restoreTilings(session->tilings);
        if (tilings.empty()) follow();
        else tilingsChanged();
        // The tab selected until now was only the first.
        if (spacesOn()) space = shown;
    }
    if (tabs.empty()) {
        tabs.push_back(std::make_unique<Tab>(*this, PageRecord {}));
        tabs.front()->space = newTabSpace();
        strip.Insert(tabs.front()->id, 0);
    }
    auto start = session ? std::min(session->selected, tabs.size() - 1) : 0;
    if (spacesOn() && !spacelock::MayShow(app.profile, activeSpace().id)) space = app.openSpace();
    if (tabs[start]->lockedAway() || !inSpace(*tabs[start], activeSpace().id)) {
        // Each start begins locked (#1377): another space, without its page loaded.
        const auto other = std::ranges::find_if(tabs, [&](const auto& item) { return !item->lockedAway() && inSpace(*item, activeSpace().id); });
        start = size_t(other - tabs.begin());
        if (other == tabs.end()) {
            tabs.push_back(std::make_unique<Tab>(*this, PageRecord {}));
            tabs.back()->space = activeSpace().id;
            strip.Insert(tabs.back()->id, start);
        }
    }
    if (app.profile.tabPreferences.shareAcrossWindows && !privateMode && !tor && !compact && webApp.empty()) {
        active = start;
        app.share(*this, !session);
        select(active);
    } else select(start);
    ShowWindow(hwnd, session && session->maximized && !compact ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    if (!tab()->page || tab()->failed) focusAddress();
    else tab()->focus();
    if (session && app.extensions) app.extensions->sidebars().restore(*this, session->sidebar);
    return true;
}

WindowSession Window::session() const
{
    WindowSession result;
    strip.Save(result);
    result.tilings = sessionTilings();
    for (const auto& item : tabs) {
        auto* owner = item->mirror ? app.findTab(item->id) : item.get();
        if (owner) owner->keepSession();
        auto value = owner && (!item->mirror || !owner->unrecorded()) ? owner->record : PageRecord {};
        if (item->offTheRecord || (!privateMode && item->unrecorded())) value = {};
        // A pin that went off the record is at its own page again.
        if (value.url.empty() && !item->pin.empty() && pinsOn()) value.url = item->pinTarget;
        if (value.url.empty()) value.url = "summit:home";
        // create() reads these as: its site has not answered.
        const bool waits = owner && !owner->unrecorded() && owner->answeredPage().url != owner->record.url;
        if (waits) value.title.clear();
        value.byForgetting = owner && !owner->unrecorded() && owner->quiet.Quiet();
        result.tabs.push_back(std::move(value));
        result.lastUsed.push_back(waits ? 0 : item->lastUsed);
        result.containers.push_back(item->container);
        if (result.pinTargets.size() < result.pinned) {
            result.pinTargets.push_back(item->unrecorded() && !privateMode ? std::string() : item->pinTarget);
            result.pinTitles.push_back(item->pinTitle);
            result.pinIDs.push_back(item->pin);
        }
        if (spacesOn()) result.tabSpaces.push_back(item->space);
    }
    if (spacesOn()) result.space = activeSpace().id;
    // Nothing to keep until there are spaces.
    if (std::ranges::all_of(result.tabSpaces, [](const auto& each) { return each.empty(); })) result.tabSpaces.clear();
    result.selected = active;
    result.compact = compactMode;
    result.focus = focusMode;
    for (const auto& id : closedPins) if (app.profile.pins.contains(id)) result.closedPins.push_back(id);
    if (app.extensions) result.sidebar = app.extensions->sidebars().session(*this);
    WINDOWPLACEMENT position { sizeof(position) };
    if (GetWindowPlacement(hwnd, &position)) {
        const auto& kept = fullscreen ? placement : position;
        const auto& frame = kept.rcNormalPosition;
        // A minimized window knows what it goes back to.
        result.maximized = kept.showCmd == SW_SHOWMAXIMIZED || (kept.showCmd == SW_SHOWMINIMIZED && kept.flags & WPF_RESTORETOMAXIMIZED);
        result.frame[0] = float(frame.left);
        result.frame[1] = float(frame.top);
        result.frame[2] = float(frame.right);
        result.frame[3] = float(frame.bottom);
    }
    return result;
}

void Window::insertTab(std::unique_ptr<Tab> created, Tab* opener)
{
    // A link in the preview opens beside the page the preview is over.
    if (opener && !strip.Find(opener->id)) opener = findTab(preview.source);
    // In the space it was closed in or the opener's, else in the one on show.
    created->space = newTabSpace();
    if (spacesOn()) {
        if (const auto& place = created->record.closedPlace; place && !place->pinned && HasSpace(app.spaces(), place->space)) created->space = place->space;
        else if (opener && !strip.Find(opener->id)->pinned) created->space = spaceOf(*opener).id;
    }
    size_t index = tabs.size();
    int64_t group = 0;
    if (opener) {
        // After the opener and the tabs it opened before, in its group.
        index = strip.Index(opener->id) + 1;
        group = strip.Find(opener->id)->group;
        while (index < tabs.size() && tabs[index]->opener == opener->id && (tabs[index]->space == created->space || strip.Find(tabs[index]->id)->pinned)) ++index;
    } else if (tab()) {
        using Place = Profile::TabPreferences::Place;
        const auto place = app.profile.tabPreferences.NewTabPlace();
        // In the group of the tab on show, at that end of it (#1372).
        const auto* entry = app.profile.tabPreferences.newTabsInGroup && spaceOf(*tab()).id == ResolveSpace(app.spaces(), created->space).id ? strip.Find(tab()->id) : nullptr;
        if (entry && !entry->pinned && (group = entry->group))
            index = place == Place::Next ? active + 1 : strip.Index(place == Place::Top ? strip.Members(group).front() : strip.Members(group).back()) + (place == Place::End);
        else if (place == Place::Next) index = active + 1;
        else if (place == Place::Top) index = 0; // below the pins
    }
    // Not between the tabs of a split view.
    while (index > 0 && index < tabs.size() && tilingOf(tabs[index]->id) && tilingOf(tabs[index]->id) == tilingOf(tabs[index - 1]->id)) ++index;
    auto* added = created.get();
    if (opener) {
        added->opener = opener->id;
        openerReturn.Opened(added->id, opener->id);
    }
    index = std::max(index, strip.PinnedCount());
    strip.Insert(added->id, index);
    if (group) strip.Drop(added->id, index, group);
    index = strip.Index(added->id);
    if (index <= active && !tabs.empty()) ++active;
    tabs.insert(tabs.begin() + std::ptrdiff_t(index), std::move(created));
    app.publish(*this);
}

Tab* Window::open(PageRecord data, bool activate, WKPageConfigurationRef config, Tab* opener, std::optional<uint32_t> container)
{
    const bool back = !!data.closedPlace;
    if (!container) container = back ? data.closedPlace->container : opener ? opener->container : 0;
    if (privateMode) container = 0;
    if (compact && !tabs.empty()) {
        if (auto& home = tabHome(); &home != this) {
            auto* opened = home.open(std::move(data), activate, config, opener, container);
            if (activate) {
                if (IsIconic(home.hwnd)) ShowWindow(home.hwnd, SW_RESTORE);
                SetForegroundWindow(home.hwnd);
            }
            return opened;
        }
    }
    auto created = std::make_unique<Tab>(*this, std::move(data));
    auto* added = created.get();
    if (*container) {
        added->container = *container;
        if (app.containers && !app.containers->find(*container) && !added->containerMissing()) added->container = 0;
    }
    added->placed = back;
    // A closed tab, or a copy of another.
    if (added->record.closedPlace) added->answeredURL = added->record.url;
    else if (opener && !added->record.sessionState.empty()) added->answeredURL = opener->answeredURL;
    insertTab(std::move(created), opener);
    if (opener) added->joinVisit(*opener, added->record.url, config);
    if (config) added->create(config);
    if (activate && hwnd && !IsWindowEnabled(hwnd)) {
        waitingTab = added->id;
        activate = false;
    }
    if (activate) selectTab(added->id);
    else {
        // A link opened behind its page loads now, as in other browsers.
        if (opener && !config) added->load();
        layout();
        invalidate();
        if (tabsAway() && !added->lockedAway()) showToast(L"Opened in the background: " + wide(DisplayText(added->record.title.empty() ? added->record.url : added->record.title, 80)));
    }
    dropBlank();
    if (!privateMode) app.schedule();
    return added;
}

void Window::showTab(int64_t id)
{
    if (hwnd && !IsWindowEnabled(hwnd) && tab() && tab()->id != id) waitingTab = id;
    else selectTab(id);
}

void Window::questionOver()
{
    if (!waitingTab) return;
    // Another question may follow at once, and the answer goes first.
    onMain([id = id] {
        if (!Application::shared) return;
        for (const auto& window : Application::shared->windows)
            if (window->id == id && !window->closing && IsWindowEnabled(window->hwnd))
                if (const auto wanted = std::exchange(window->waitingTab, 0); window->listed(wanted).key) return window->selectTab(wanted);
    });
}

void Window::select(size_t index)
{
    if (index >= tabs.size()) return;
    if (tabs[index]->lockedAway()) {
        const auto* pin = app.placeOfPin(tabs[index]->pin);
        const auto to = pin ? pin->space : tabs[index]->space;
        return showToast(L"That tab is in the space “" + wide(DisplayText(ResolveSpace(app.spaces(), to).space.name, 60)) + L"”, which is locked.", L"Unlock", [this, key = tabs[index]->id, to] {
            unlockSpace(to, [key](Window& window) { window.selectTab(key); });
        });
    }
    dismiss();
    if (tab() && index != active) {
        finishSwipe(false);
        // Not of the first tab when the session comes back: nobody was on it.
        if (tab()->turn) tab()->lastUsed = TabUseNow();
        // Before the other page shows, and not for a pane that stays beside it.
        if (const auto* tiling = tilingOf(tab()->id); !drag.key && !minimized && (!tiling || tiling != tilingOf(tabs[index]->id))) app.tools->left(*tab());
        if (fullscreenTab) toggleFullscreen();
        closeFind();
    }
    hideSearchButton();
    showBars();
    if (preview.frame && tabs[index]->id != preview.source) closePreview();
    active = index;
    if (app.sharedTabs.Contains(id)) {
        app.sharedTabs.Select(id, tab()->id);
        if (tab()->mirror && !app.sharingTabs) app.takePage(*this, tab()->id);
    }
    followSpace();
    editing = false;
    palette->leaveSite();
    tab()->lastUsed = TabUseNow();
    static uint64_t turns = 0;
    tab()->turn = ++turns;
    closeCard();
    if (tab()->selections.size() < 100) tab()->selections.push_back(TabUseNow());
    openerReturn.Selected(tab()->id);
    focusKey = leftKey = 0;
    revealSelected = true;
    layout();
    auto* selected = tab();
    // Restored and unopened background tabs own just a PageRecord until selected.
    if (selected->unloaded()) selected->load();
    if (const auto* shown = shownTiling())
        for (auto id : shown->Tabs())
            if (auto* tile = findTab(id)) {
                tile->lastUsed = TabUseNow();
                if (tile->unloaded()) tile->load();
            }
    // Looking at the page again brings its video back, unless the person put
    // it in the window: then the tab says where it is.
    if (!drag.key) app.tools->shown(*selected);
    showPages();
    if (app.extensions) app.extensions->changed(*this);
    // Hiding the other page can give the address field the focus: it still has
    // that page's address then.
    editing = false;
    chrome();
    if (!selected->page || selected->failed) focusAddress();
    else selected->focus();
    invalidate();
    // A page that loaded behind is looked at for its language now.
    if (app.translation && !selected->loading) app.translation->loaded(*selected);
    accessChanged(selected->id);
    if (app.signIns) onMain([] {
        for (const auto& window : Application::shared->windows)
            if (window->hwnd == GetForegroundWindow()) return Application::shared->signIns->show(*window);
    });
    showSiteQuestions();
    scheduleCleanUp();
    if (!privateMode) app.schedule();
}

void Window::close(Tab* target)
{
    auto it = std::ranges::find_if(tabs, [target](auto& item) { return item.get() == target; });
    if (it == tabs.end()) return;
    if (fullscreenTab == target) toggleFullscreen();
    if (tabs.size() == 1 && !pinAfterClose(*target)) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return;
    }
    const auto id = target->id;
    changing("Close tab", { id });
    remove({ id });
}

void Window::navigate(std::string url)
{
    dismiss();
    closeFind();
    if (url == kArchivePage && privateMode) return showToast(L"Recently cleaned tabs are in ordinary windows.");
    if (url == "summit:history") { showHistory(); return; }
    if (url.starts_with("summit:") && url != "summit:home" && !BookmarkPages::is(url) && !pagesource::is(url)) {
        showMessage(hwnd, L"This Summit page is unavailable on Windows.", L"Summit", MB_ICONINFORMATION);
        return;
    }
    if (tab()) tab()->downloadInput.reset(); // a typed address counts as input
    editing = false;
    siteShown = {};
    showSite();
    palette->leaveSite();
    app.typedWatch.Closed(tab()->id);
    tab()->quiet.Starts(true);
    tab()->navigate(std::move(url));
    if (tab()->child) tab()->focus();
    chrome();
    if (!privateMode) app.schedule();
}

summit::Address Window::resolve(const std::string& text) const
{
    auto address = ResolveAddress(text, [this](std::string_view word) {
        return app.profile.bookmarks.ResolveKeyword(word).has_value();
    });
    if (!address.search) return address;
    const auto terms = address.terms.empty() ? Trim(text) : address.terms;
    // Tor windows search with DuckDuckGo's onion service.
    if (tor) address.url = summit::tor::kTorSearchPrefix + PercentEncode(terms);
    else if (unrecorded()) address.url = SearchURL(terms, true);
    return address;
}

void Window::focusAddress()
{
    // An app's window has no field.
    if (!webApp.empty()) {
        if (tab() && tab()->child) tab()->focus();
        return;
    }
    if (fullscreen) toggleFullscreen();
    needBars();
    editing = true;
    SetFocus(address);
    SendMessageW(address, EM_SETSEL, 0, -1);
}

void Window::fillAddress(const std::wstring& value)
{
    filling = true;
    SetWindowTextW(address, value.c_str());
    filling = false;
}

void Window::showSite()
{
    RECT box {};
    GetClientRect(address, &box);
    std::pair now { windowText(address), int(box.right) };
    if (editing || now == siteShown) return;
    siteShown = std::move(now);
    const auto& text = siteShown.first;
    {
        const auto dc = GetDC(address);
        const Painter painter { dc };
        const auto margins = SendMessageW(address, EM_GETMARGINS, 0, 0);
        const int room = box.right - LOWORD(margins) - HIWORD(margins) - px(2);
        auto drawn = room > 0 ? wide(AddressForRoom(utf8(text), [&](std::string_view part) { return painter.width(font, wide(std::string(part))) <= room; })) : text;
        ReleaseDC(address, dc);
        siteDrawn = drawn == text ? std::wstring() : std::move(drawn);
        InvalidateRect(address, nullptr, TRUE);
    }
    const auto to = [&](size_t place) {
        SendMessageW(address, EM_SETSEL, place, place);
        SendMessageW(address, EM_SCROLLCARET, 0, 0);
    };
    to(0);
    const auto bytes = utf8(text);
    const auto end = wide(bytes.substr(0, AddressHostEnd(bytes))).size();
    if (!end) return;
    // The last letter of the name.
    const auto place = SendMessageW(address, EM_POSFROMCHAR, end - 1, 0);
    if (place == -1 || short(LOWORD(place)) + px(9) > box.right) to(end);
}

void Window::dismiss()
{
    if (palette) palette->hide();
}

void Window::leaveAddress()
{
    palette->hide();
    palette->leaveSite();
    editing = false;
    chrome();
    if (tab() && tab()->child) tab()->focus();
    else SetFocus(hwnd);
}

void Window::showFind(bool on)
{
    if (on && !tab()->page) return;
    if (on) needBars();
    else showBars();
    hideSearchButton();
    if (on) showReplace(false);
    finding = on;
    if (on && fullscreen) toggleFullscreen();
    ShowWindow(find, on ? SW_SHOW : SW_HIDE);
    layout();
    if (on) {
        SetFocus(find);
        SendMessageW(find, EM_SETSEL, 0, -1);
    } else if (tab()->page) {
        WKPageHideFindUI(tab()->page);
        tab()->focus();
    }
    invalidate();
}

void Window::closeFind()
{
    if (finding) showFind(false);
    showReplace(false);
}

void Window::findText(bool backwards)
{
    if (!tab()->page) return;
    auto text = windowText(find);
    if (text.empty()) { WKPageHideFindUI(tab()->page); return; }
    auto flags = kWKFindOptionsCaseInsensitive | kWKFindOptionsWrapAround
        | kWKFindOptionsShowFindIndicator | kWKFindOptionsShowHighlight;
    if (backwards) flags |= kWKFindOptionsBackwards;
    WKPageFindString(tab()->page, wkString(text).get(), flags, 1000);
}

void Window::hideFullscreenHint()
{
    if (!fullscreenHint) return;
    KillTimer(hwnd, fullscreenHintTimer);
    DestroyWindow(fullscreenHint);
    fullscreenHint = nullptr;
}

bool Window::pageFullscreen(Tab& requester, bool enter)
{
    if (app.pip && app.pip->fullscreen(requester, enter)) return true;
    if (!enter) {
        if (&requester == fullscreenTab) {
            fullscreenTab = nullptr;
            if (!closing && fullscreen) toggleFullscreen();
        }
        return true;
    }
    if (closing || minimized || tab() != &requester || GetForegroundWindow() != hwnd) return false;
    closeFind();
    if (!fullscreen) toggleFullscreen();
    fullscreenTab = &requester;
    hideFullscreenHint();
    auto host = wide(AddressHost(requester.record.url));
    auto label = (host.empty() || host.size() > 54 ? L"Full screen" : host) + L"   •   Press Esc to exit full screen";
    RECT rect {};
    GetWindowRect(hwnd, &rect);
    int width = std::min<int>(px(710), rect.right - rect.left);
    fullscreenHint = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", label.c_str(),
        WS_POPUP | WS_BORDER | SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX,
        (rect.left + rect.right - width) / 2, rect.top + px(24), width, px(42), hwnd, nullptr, nullptr, nullptr);
    if (fullscreenHint) {
        SendMessageW(fullscreenHint, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        ShowWindow(fullscreenHint, SW_SHOWNOACTIVATE);
        SetTimer(hwnd, fullscreenHintTimer, 3800, nullptr);
    }
    return true;
}

void Window::toggleFullscreen()
{
    if (fullscreenTab) {
        auto page = fullscreenTab->page;
        fullscreenTab = nullptr;
        if (page) WKPageRequestExitFullScreen(page);
    }
    hideFullscreenHint();
    showBars();
    hideSearchButton();
    fullscreen = !fullscreen;
    if (fullscreen) {
        dismiss();
        GetWindowPlacement(hwnd, &placement);
        MONITORINFO monitor { sizeof(monitor) };
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
        const auto& r = monitor.rcMonitor;
        SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
        if (tab()->child) tab()->focus();
    } else {
        SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hwnd, &placement);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        fitWindow(hwnd);
    }
    ShowWindow(address, fullscreen || !webApp.empty() ? SW_HIDE : SW_SHOW);
    ShowWindow(find, finding && !fullscreen ? SW_SHOW : SW_HIDE);
    layout();
    invalidate();
}
void Window::command(unsigned id)
{
    if (!tab() || closing) return;
    auto page = tab()->page;
    auto& profile = app.profile;
    hideSearchButton();
    // What opens at the bars, or shows there, brings them back.
    if (lift && (id == Star || id == Menu || id == TabList || id == HistoryMenu || id == ExtensionMenu || id == TorMenu || id == TranslateMenu)) needBars();
    if (compact)
        switch (id) {
        // For the tabs of the browser window.
        case UndoClose: case TabList: case VerticalTabs: case SidebarCollapse: case SidebarSide: case TidyTabs:
        case SortBySite: case SortByTitle: case MergeWindows: case UndoTabs: case RedoTabs: case NewLiveFolder:
            if (auto& home = tabHome(); &home != this) {
                SetForegroundWindow(home.hwnd);
                home.command(id);
            }
            return;
        // It has no strip for these.
        case PinTab: case GroupTab: case MoveTabBack: case MoveTabForward: case SplitView: case RenameTab: case TabIcon:
        case CloseDuplicateTabs: case UnloadOtherTabs: case NextTab: case PreviousTab: case OpenInSmallWindow: return;
        case TabToNewWindow: id = OpenInMainWindow; break;
        case FocusStrip:
            if (tab()->child) tab()->focus();
            else focusAddress();
            return;
        }
    switch (id) {
    case Back:
        if (tab()->coversPage()) {
            const bool instead = GetFocus() == address && windowText(address) == addressShown;
            tab()->leaveWarning();
            if (instead && tab()->child && !tab()->failed) tab()->focus();
        } else if (page && WKPageCanGoBack(page)) {
            tab()->loadStart = LoadStart::Person;
            tab()->quiet.Starts(true);
            WKPageGoBack(page);
        }
        break;
    case Forward:
        if (page && WKPageCanGoForward(page)) {
            tab()->loadStart = LoadStart::Person;
            tab()->quiet.Starts(true);
            WKPageGoForward(page);
        }
        break;
    case StopLoading: tab()->stop(); break;
    case RefreshFromOrigin:
    case Reload:
        // Ctrl+R on the Tor page after tor failed tries again.
        if (tor && app.tor && app.tor->state().phase == "failed" && (!page || tab()->failed)) {
            app.startTor();
            if (tab()->failed) navigate(tab()->record.url);
        } else {
            // Failed: the field has the keyboard in the page's place.
            const bool instead = tab()->failed && GetFocus() == address && windowText(address) == addressShown;
            tab()->reload(id == RefreshFromOrigin);
            if (instead && tab()->child && !tab()->failed) tab()->focus();
        }
        break;
    case Home: navigate(profile.homeURL); break;
    case Star:
        if (page && !tab()->failed) {
            if (!profile.RemoveBookmark(tab()->record.url)) profile.AddBookmark(tab()->savedPage(), false);
            app.bookmarksChanged();
        }
        break;
    case ShowBookmarks: showBookmarks(); break;
    case AddReading: app.readingList->add(*this, tab()->record.url, tab()->record.title); break;
    case ShowReading: BookmarkPages::show(*this, kReadingListPage); break;
    case ShowFeeds: BookmarkPages::show(*this, kFeedsPage); break;
    case FeedButton:
        if (const auto place = std::ranges::find(buttons, unsigned(FeedButton), &Button::id); place != buttons.end()) app.feeds->press(*this, place->rect);
        break;
    case ShowPrivacyReport: BookmarkPages::show(*this, kPrivacyReportPage); break;
    case RunSetup: app.runSetup(*this); break;
    case EditBookmark:
        if (const auto* node = profile.bookmarks.FindURL(tab()->record.url)) editBookmark(*this, node->id);
        break;
    case BookmarkTabs: bookmarkTabs(*this); break;
    case NewBookmarkFolder: makeBookmarkFolder(*this); break;
    case BookmarksBar: app.showBookmarksBar(!profile.showBookmarksBar); break;
    case BarMore: openBarEntry(id, false); break;
    case NewTab: open({}, true, nullptr, nullptr, app.containers && !privateMode ? app.containers->forNewTab(*this) : 0); break;
    case CloseTab: closeByUser(tab()); break;
    case UndoClose:
        // Just closed: back to its place, group and split view.
        if (changes.CanUndo() && (changes.UndoName() == "Close tab" || changes.UndoName() == "Close group")) undoTabs(false);
        else if (!privateMode) {
            if (auto closed = app.closedID().empty() ? std::nullopt : profile.TakeClosedSession(app.closedID())) reopenSession(std::move(*closed));
        }
        break;
    case NewWindow: app.open(false); break;
    case PrivateWindow: app.open(true); break;
    case TorWindow: app.open(true, nullptr, true); break;
    case TorMenu: if (tor) menu(TorMenu); break;
    case TorNewCircuits: if (tor) app.newTorCircuits(); break;
    case TorEndSession:
        for (auto& window : app.windows)
            if (window->tor && !window->closing) PostMessageW(window->hwnd, WM_CLOSE, 1, 0);
        break;
    case NextTab: step(1); break;
    case PreviousTab: step(-1); break;
    case NewSpace: newSpace(); break;
    case LockSpace: lockSpace(activeSpace().id); break;
    case CopySpaceLinks: copySpaceLinks(activeSpace().id); break;
    case ExportSpaces: exportSpaces(); break;
    case WatchPage:
        // The menu's or the page's own message ends first.
        if (app.pageWatches) onMain([key = tab()->id] {
            for (const auto& window : Application::shared->windows)
                if (auto* item = window->findTab(key); item && !window->closing) return Application::shared->pageWatches->edit(*item);
        });
        break;
    case LockSpaces:
        if (profile.spaceLocks.spaces.empty()) showToast(L"No space has a lock. Lock this space… in the menu of a space gives it one.");
        else app.lockSpaces();
        break;
    case NextSpace: switchSpace(1); break;
    case PreviousSpace: switchSpace(-1); break;
    case DuplicateTab: if (!tab()->record.url.empty()) duplicate(*tab()); break;
    case OffTheRecordMark:
        if (const auto place = std::ranges::find(buttons, unsigned(OffTheRecordMark), &Button::id); place != buttons.end()) {
            POINT point { place->rect.left, place->rect.bottom };
            ClientToScreen(hwnd, &point);
            offTheRecordMenu(point);
        }
        break;
    case GoOffTheRecord: if (tab()->canGoOffTheRecord()) tab()->visitOffTheRecord(tab()->record.url); break;
    case EndOffTheRecord: tab()->endVisit(); break;
    case PinTab: pin(*tab(), !strip.Find(tab()->id)->pinned); break;
    case MuteTab: mute(*tab(), !tab()->muted); break;
    case GroupTab: group(*tab()); break;
    case MoveTabBack: moveBy(*tab(), -1); break;
    case MoveTabForward: moveBy(*tab(), 1); break;
    case CloseDuplicateTabs: closeDuplicates(); break;
    case SortBySite: sort(TabSort::Site); break;
    case SortByTitle: sort(TabSort::Title); break;
    case UnloadOtherTabs: unloadOthers(*tab()); break;
    case MediaMenu: toggleMedia(); break;
    case VerticalTabs: setVertical(!profile.verticalTabs); break;
    case SidebarSide: setSideOnRight(profile.sidebarSide != "right"); break;
    case SidebarCollapse:
        profile.verticalTabsCollapsed = !profile.verticalTabsCollapsed;
        for (auto& window : app.windows) {
            window->revealSelected = true;
            window->layout();
            window->invalidate();
        }
        app.schedule();
        break;
    case ToastAction: {
        auto action = std::move(toastAction);
        hideToast();
        if (action) action();
        break;
    }
    case DismissToast: hideToast(); break;
    case RemoteControl: showPreferences("developer"); break;
    case StopAgent: if (app.mcp) app.mcp->stop(*tab()); break;
    case FocusStrip: focusChrome(true, tab()->id); break;
    case AddressBar: focusAddress(); break;
    case OpenFile: {
        wchar_t path[32768] {};
        OPENFILENAMEW panel { sizeof(panel) };
        panel.hwndOwner = hwnd;
        panel.lpstrFilter = L"Web pages\0*.html;*.htm;*.mhtml;*.mht;*.svg;*.xhtml;*.xml\0All files\0*.*\0";
        panel.lpstrFile = path;
        panel.nMaxFile = std::size(path);
        panel.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST;
        if (const auto files = chooseFiles(panel, Choose::Open, privateMode); !files.empty()) navigate(fileURL(files.front()));
        break;
    }
    case SavePage: savePage(); break;
    case ViewSource: viewSource(); break;
    case PrintPage: print(); break;
    case SavePDF: savePDF(); break;
    case ZoomReset:
    case ZoomIn:
    case ZoomOut:
        if (page) {
            // Also what two fingers zoomed (#906).
            if (id == ZoomReset && WKPageGetScaleFactor(page) != 1) WKPageSetScaleFactor(page, 1, WKPointMake(0, 0));
            tab()->setZoom(id == ZoomReset ? 1. : NextZoomLevel(tab()->zoom, id == ZoomIn ? 1 : -1));
            auto key = ZoomKey(tab()->record.url);
            if (!unrecorded() && !key.empty()) {
                if (IsDefaultZoom(tab()->zoom)) profile.siteZoom.erase(key);
                else profile.siteZoom[key] = tab()->zoom;
                app.schedule();
            }
        }
        break;
    case Find: showFind(true); break;
    case FindNext:
    case FindPrev:
        if (!finding) showFind(true);
        // The last text, or the one Use selection for find took.
        findText(id == FindPrev);
        break;
    case EndFind: showFind(false); break;
    case Fullscreen: toggleFullscreen(); break;
    case TabList:
    case Menu: menu(id); break;
    case BookmarksMenu: showBookmarks(); break;
    case HistoryMenu: showHistory(); break;
    case ExtensionMenu:
    case ManageExtensions:
        if (!privateMode && app.extensions) {
            if (id == ExtensionMenu) app.extensions->menu(*this);
            else app.extensions->manage(*this);
        }
        break;
    case CloseExtensionPanel:
        if (app.extensions) app.extensions->sidebars().toggle(*this, app.extensions->sidebars().session(*this));
        break;
    case Downloads: toggleDownloads(); break;
    case ClearHistory:
        if (const auto chosen = askWhatToClear(hwnd)) {
            const bool saved = app.forgetHistory(chosen->since, chosen->container);
            app.forgetForms(chosen->since, chosen->container);
            app.bookmarkPages->reload(kPrivacyReportPage);
            if (chosen->downloads) app.downloads->clear();
            app.tools->changed();
            for (auto& window : app.windows) window->dismiss();
            if (!saved)
                showMessage(hwnd, L"Summit could not save the cleared history to disk.", L"Summit", MB_ICONWARNING);
        }
        break;
    case BlockOff: case BlockStandard: case BlockAggressive:
        profile.contentBlocking = id == BlockOff ? "off" : id == BlockAggressive ? "aggressive" : "standard";
        app.setBlocker();
        app.schedule();
        if (page) tab()->reloadByItself();
        break;
    case CloudSync:
        if (!privateMode && app.sync) app.sync->settings(hwnd);
        break;
    case SavedSignIns:
        if (!privateMode && app.sync) showSignIns(hwnd, app);
        break;
    case RestoreSession: profile.restoreSession = !profile.restoreSession; app.schedule(); break;
    case AutoUpdate: profile.checkForUpdates = !profile.checkForUpdates; app.schedule(); break;
    case OwnConnections: showOwnConnections(*this); break;
    case CheckUpdates:
        if (OwnConnectionAllowed("updates")) update(hwnd, false);
        else showMessage(hwnd, wide(OwnConnectionOffText("updates")).c_str(), L"Summit", MB_ICONINFORMATION);
        break;
    case DefaultBrowser: ShellExecuteW(hwnd, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOW); break;
    case Inspect: if (page) WKInspectorShow(WKPageGetInspector(page)); break;
    case About:
        if (showMessage(hwnd, L"Summit for Windows  " SUMMIT_WVERSION L"  •  x64\nWebKit  •  "
                + wide(SUMMIT_COMMIT).substr(0, 12) + L"\n\nsummitbrowser.works", L"About Summit", MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONINFORMATION,
                L"Check for &updates", L"Close") == IDOK) command(CheckUpdates);
        break;
    case MinimizeFrame: PostMessageW(hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0); break;
    case ZoomFrame: PostMessageW(hwnd, WM_SYSCOMMAND, IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0); break;
    case CloseFrame:
    case Exit: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
    case StopCapture:
        if (tab()) tab()->stopCapture();
        break;
    case ForgetCapture:
        if (tab()) tab()->forgetCaptureChoice();
        break;
    case DismissNotice:
        if (!std::exchange(tab()->status, {}).empty()) {
            layout();
            invalidate();
            break;
        }
        if (!app.unprotected.empty() && !std::exchange(app.unprotectedClosed, true)) {
            for (auto& window : app.windows)
                if (auto* shown = window->tab()) window->noticeChanged(*shown);
            break;
        }
        tab()->drmKeySystem = "-";
        layout();
        invalidate();
        break;
    default:
        if (id >= BarEntry && id < BarEntryEnd) {
            openBarEntry(id, GetKeyState(VK_CONTROL) < 0);
            break;
        }
        if (id >= ExtensionPanel && id < ExtensionPanel + ExtensionPanelLimit) {
            const auto panels = app.extensions ? app.extensions->sidebars().choices(*this) : std::vector<ExtensionSidebars::Choice>();
            if (id - ExtensionPanel < panels.size()) app.extensions->sidebars().toggle(*this, panels[id - ExtensionPanel].extension);
            break;
        }
        if (id >= MediaCard && id <= MediaCardClose) {
            sideMediaCommand(id);
            break;
        }
        if (id >= SpaceButton && id <= AddSpaceButton) {
            spaceButton(id);
            break;
        }
        if (pageCommand(id)) break;
        if (id >= NoticeButton && id - NoticeButton < noticeButtons.size()) {
            const auto chosen = noticeButtons[id - NoticeButton].second;
            const bool instead = tab()->failed;
            if (httpCommand(chosen) || warningCommand(chosen) || certificateCommand(chosen) || app.safeCommand(chosen)) {
                // The page came in place of the question, and its button went.
                if (instead && !closing && tab() && !tab()->failed) {
                    focusKey = leftKey = 0;
                    if (tab()->child) tab()->focus();
                    else focusAddress();
                }
                break;
            }
            if (!tor && tab()->failed && tab()->proxyScriptFailed && app.scriptNotice()) app.scriptCommand(*this, chosen);
            else if (app.captures && app.captures->notice(*tab())) app.captures->command(*tab(), chosen);
            else if (app.translation && app.translation->notice(*tab())) app.translation->command(*tab(), chosen);
            else if (chosen == kCrashReport || chosen == kNoCrashReports) crashReportAnswer(*this, chosen == kCrashReport);
            else if (chosen == "restart") {
                app.startAgain = true;
                for (const auto& window : app.windows) PostMessageW(window->hwnd, WM_CLOSE, 0, 0);
            } else if (chosen == kRegionalOn || chosen == kRegionalOff) regionalAnswer(chosen == kRegionalOn);
            else if (app.busyTabs) app.busyTabs->command(chosen);
            break;
        }
        if (cleanedCommand(id) || containerCommand(id) || (app.sinceLastVisit && app.sinceLastVisit->command(id, tab()))) break;
        if (id >= CloseUnused && id < CloseUnused + std::size(kCloseUnusedChoices)) {
            profile.tabPreferences.closeUnusedHours = kCloseUnusedChoices[id - CloseUnused];
            for (auto& window : app.windows) window->scheduleCleanUp();
            app.schedule();
        } else if (id >= TorBridges && id - TorBridges < summit::tor::BridgeChoices().size())
            app.setTorBridges(summit::tor::BridgeChoices()[id - TorBridges].id);
        else if (id >= ChoosePage && id - ChoosePage < menuURLs.size()) openBookmark(menuURLs[id - ChoosePage], GetKeyState(VK_CONTROL) < 0);
        else if (id >= ChooseTab && id < ChoosePage) {
            if (id - ChooseTab < menuTabs.size()) selectTab(menuTabs[id - ChooseTab]);
        }
        else if (id >= AgentProvider && id - AgentProvider < UserAgentPresets().size()) {
            profile.userAgent = UserAgentPresets()[id - AgentProvider].id;
            app.applyFingerprinting();
            for (auto& window : app.windows)
                for (auto& item : window->tabs) item->applyUserAgent();
            app.schedule();
            if (page) tab()->reloadByItself();
        } else if (id >= SearchProvider && id < AgentProvider) {
            auto engines = SearchEngines();
            if (id - SearchProvider < engines.size() && profile.ChooseSearchEngine(engines[id - SearchProvider].id)) app.schedule();
        }
    }
}

bool Window::handle(MSG& msg)
{
    if (!tab() || closing) return false;
    if (app.sync && app.sync->handle(msg)) return true;
    if (rowName && msg.hwnd == rowName) return rowNameKey(msg);
    if (lift) barsPointer(msg);
    if (msg.message == WM_MOUSEMOVE || msg.message == WM_NCMOUSEMOVE) modesPointer();
    if (searchButton && msg.hwnd != searchButton) {
        const bool pressed = msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN || msg.message == WM_MBUTTONDOWN || msg.message == WM_NCLBUTTONDOWN || msg.message == WM_POINTERDOWN;
        const bool key = (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) && (msg.wParam == VK_ESCAPE || msg.wParam == VK_APPS || msg.wParam == VK_F10);
        if (pressed || key) hideSearchButton();
        if (key && msg.wParam == VK_ESCAPE) return true;
    }
    // A finger on a page sends no mouse messages (#906).
    POINTER_INPUT_TYPE pointer = PT_POINTER;
    const bool finger = (msg.message == WM_POINTERDOWN || msg.message == WM_POINTERUP) && GetPointerType(GET_POINTERID_WPARAM(msg.wParam), &pointer) && pointer == PT_TOUCH;
    const bool fingerDown = finger && msg.message == WM_POINTERDOWN, fingerUp = finger && msg.message == WM_POINTERUP;
    if (msg.message == WM_LBUTTONUP || msg.message == WM_MBUTTONUP || fingerUp)
        lastClick = { GetTickCount64(), msg.message == WM_MBUTTONUP, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0, GetKeyState(VK_MENU) < 0 };
    // A click in another pane goes to it, and then to its page.
    if (msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN || msg.message == WM_MBUTTONDOWN || fingerDown)
        if (const auto* shown = shownTiling(); shown && msg.hwnd != hwnd)
            for (auto id : shown->Tabs())
                if (auto* pane = findTab(id); pane && pane != tab() && pane->child && (msg.hwnd == pane->child || IsChild(pane->child, msg.hwnd))) {
                    selectTab(id);
                    break;
                }
    const bool typing = msg.message == WM_KEYDOWN && (msg.hwnd == address || msg.hwnd == find) && GetKeyState(VK_CONTROL) >= 0
        && msg.wParam != VK_RETURN && (msg.wParam < VK_F1 || msg.wParam > VK_F24);
    if (msg.message == WM_LBUTTONUP || msg.message == WM_MBUTTONUP || fingerUp || (msg.message == WM_KEYDOWN && !typing)) {
        lastInput = GetTickCount64();
        for (const auto& item : tabs)
            if (item->quiet.Quiet() && item->child && (msg.hwnd == item->child || IsChild(item->child, msg.hwnd)) && GetKeyState(VK_CONTROL) >= 0) item->quiet.Used();
    }
    if (cycleKey(msg) || mouseKey(msg)) return true;
    if (previewKey(msg)) return true;
    if (preview.frame && GetAncestor(msg.hwnd, GA_ROOT) == preview.frame && msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    if (msg.message == WM_MOUSEHWHEEL && swipeSpaces(GET_WHEEL_DELTA_WPARAM(msg.wParam), { GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam) }))
        return true;
    if (msg.message == WM_MOUSEWHEEL && scrollStrip(GET_WHEEL_DELTA_WPARAM(msg.wParam), { GET_X_LPARAM(msg.lParam), GET_Y_LPARAM(msg.lParam) }))
        return true;
    if (msg.message == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(msg.wParam) & MK_CONTROL)) {
        if (!app.profile.mouse.wheelZoom) return false;
        command(GET_WHEEL_DELTA_WPARAM(msg.wParam) > 0 ? ZoomIn : ZoomOut);
        return true;
    }
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    unsigned key = unsigned(msg.wParam), id = 0;
    if (typesCharacter(msg)) return false; // AltGr
    // The keys of extensions' commands; none of these is Summit's.
    if (auto* commands = app.extensions ? app.extensions->commands() : nullptr; commands && commands->pressed(*this, msg)) return true;
    if (msg.hwnd == hwnd && focusKey && !ctrl && chromeKey(key, shift)) return true;
    if (liveList && liveList->key(msg)) return true;
    if (app.extensions && app.extensions->sidebars().key(*this, msg)) return true;
    // In a new tab, and with www. and .com around one word (#824).
    if (key == VK_RETURN && (ctrl || alt) && msg.hwnd == address) {
        palette->accept(alt ? Palette::Where::NewTab : Palette::Where::Here, ctrl);
        return true;
    }
    if (key == VK_ESCAPE && shift && !ctrl && !alt) {
        command(ShowTasks);
        return true;
    }
    // The registry's commands, with the keys the profile gives them.
    if (ctrl)
        if (auto number = commandNumber(shortcuts::CommandWith(app.profile.shortcuts, pressedKeys(msg)))) {
            // Find, Save, Print and the like: the page first.
            if (offerKey(*this, number, msg)) return false;
            command(number);
            return true;
        }
    if (ctrl && alt) return false;
    // Undo in the untouched address field of the empty tab that has the focus
    // after all others were closed means the tabs.
    const bool standsIn = msg.hwnd == address && key == 'Z' && !shift && tab() && tab()->id == standIn && !findTab(standsFor) && standInUnused();
    if (ctrl && (key == 'Z' || (key == 'Y' && !shift)) && (msg.hwnd != address || standsIn) && msg.hwnd != find) {
        const bool redo = shift || key == 'Y';
        if (msg.hwnd == hwnd || standsIn) {
            undoTabs(redo);
            return true;
        }
        undoKey = { GetTickCount64(), redo };
        return false;
    }
    if (ctrl) {
        switch (key) {
        case 'K': if (!shift) id = AddressBar; break;
        case 'W': if (shift) id = Exit; break;
        case 'R': if (shift) id = RefreshFromOrigin; break;
        case 'G':
            id = shift ? FindPrev : FindNext;
            if (offerKey(*this, id, msg)) return false;
            break;
        case 'O': id = OpenFile; break;
        case VK_NEXT: id = shift ? MoveTabForward : NextTab; break;
        case VK_PRIOR: id = shift ? MoveTabBack : PreviousTab; break;
        case VK_F4: id = CloseTab; break;
        case VK_F5: id = RefreshFromOrigin; break;
        case 'A':
            if (msg.hwnd == address || msg.hwnd == find) {
                SendMessageW(msg.hwnd, EM_SETSEL, 0, -1);
                return true;
            }
            break;
        default:
            if (key >= '1' && key <= '9') {
                const auto shown = listedKeys();
                const auto number = key == '9' ? shown.size() - 1 : size_t(key - '1');
                if (number < shown.size()) selectTab(shown[number]);
                return true;
            }
        }
    } else if (alt) {
        switch (key) {
        case VK_LEFT: id = Back; break;
        case VK_RIGHT: id = Forward; break;
        case 'D': id = AddressBar; break;
        case 'F': id = Menu; break;
        case 'N': if (shift) id = TorWindow; break;
        case 'X': if (!privateMode) id = ExtensionMenu; break;
        case VK_HOME: id = Home; break;
        // The page's window keeps every key from Windows: these are the
        // window's own.
        case VK_F4: PostMessageW(hwnd, WM_SYSCOMMAND, SC_CLOSE, 0); return true;
        case VK_SPACE:
            if (shift) break;
            PostMessageW(hwnd, WM_SYSCOMMAND, SC_KEYMENU, ' ');
            return true;
        }
    } else {
        switch (key) {
        case VK_F3: id = shift ? FindPrev : FindNext; break;
        case VK_F5: id = shift ? RefreshFromOrigin : Reload; break;
        case VK_F6:
            // Around the window: address field, tabs, page.
            if (msg.hwnd == address) id = shift && tab()->child && !tab()->failed ? 0 : FocusStrip;
            else if (msg.hwnd == hwnd && focusInStrip && !shift && tab()->child && !tab()->failed) id = 0;
            else id = shift && msg.hwnd != hwnd ? FocusStrip : AddressBar;
            if (!id) {
                tab()->focus();
                return true;
            }
            break;
        case VK_F11: id = Fullscreen; break;
        case VK_F12: id = Inspect; break;
        case VK_BROWSER_BACK: id = Back; break;
        case VK_BROWSER_FORWARD: id = Forward; break;
        case VK_RETURN:
            if (msg.hwnd == address) { palette->accept(Palette::Where::Here); return true; }
            if (msg.hwnd == find) id = shift ? FindPrev : FindNext;
            break;
        case VK_TAB:
            if (msg.hwnd == address && shift) {
                for (const auto& button : buttons)
                    if (button.enabled) { focusChrome(false, button.id); return true; }
            }
            if (msg.hwnd == address && palette->enterSite()) return true;
            if (msg.hwnd == address && tab()->failed) {
                // The buttons of the question that is shown, or the tabs.
                const bool asks = std::ranges::any_of(buttons, [](const auto& button) { return button.id == NoticeButton && button.enabled; });
                focusChrome(!asks, asks ? int64_t(NoticeButton) : tab()->id);
                return true;
            }
            if (msg.hwnd == address && tab()->child) { tab()->focus(); return true; }
            break;
        case VK_DOWN: case VK_UP: case VK_NEXT: case VK_PRIOR:
            if (msg.hwnd == address && palette->move(key)) return true;
            break;
        case VK_DELETE:
            if (msg.hwnd == address && shift && palette->removePage()) return true;
            break;
        case VK_BACK:
            if (msg.hwnd == address && palette->backspace()) return true;
            break;
        case VK_ESCAPE:
            if (fullscreen) id = Fullscreen;
            else if (finding) id = EndFind;
            else if (msg.hwnd == address) {
                // First the list goes, then what was typed.
                if (!palette->escape()) leaveAddress();
                return true;
            } else if (app.captures && app.captures->escape(*tab())) return true;
            else if (tab()->loading) id = StopLoading;
            break;
        }
    }
    if (!id) return false;
    command(id);
    return true;
}
LRESULT CALLBACK Window::proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    auto* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        window = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        window->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (!window) return DefWindowProcW(hwnd, msg, w, l);
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        auto result = DefWindowProcW(hwnd, msg, w, l);
        window->app.closed(window);
        return result;
    }
    return window->message(msg, w, l);
}

LRESULT Window::message(UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE:
    case WM_POINTERUP:
    case WM_POINTERCAPTURECHANGED:
        if (touchStrip(msg, w, l)) return 0;
        break;
    case WM_NCCALCSIZE:
        if (tabsInCaption()) {
            // Both forms start with the proposed window RECT. Keep the
            // system borders, including the part beyond the work area when
            // maximized, and reclaim just the title for the strip.
            auto& rect = *reinterpret_cast<RECT*>(l);
            const auto frame = rect;
            DefWindowProcW(hwnd, msg, w, l);
            rect.top = frame.top + (IsZoomed(hwnd) ? rect.left - frame.left : 0);
            return 0;
        }
        break;
    case WM_NCHITTEST:
        if (tabsInCaption()) {
            POINT point { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            ScreenToClient(hwnd, &point);
            RECT client {};
            GetClientRect(hwnd, &client);
            if (!PtInRect(&client, point)) break;
            if (!IsZoomed(hwnd) && point.y < px(4)) {
                if (point.x < px(8)) return HTTOPLEFT;
                if (point.x >= client.right - px(8)) return HTTOPRIGHT;
                return HTTOP;
            }
            if (point.y < stripRect.bottom) {
                auto button = hit(point);
                // Windows 11 uses HTMAXBUTTON for the Snap layouts flyout.
                if (button == ZoomFrame) return HTMAXBUTTON;
                if (button == CloseFrame) return HTCLOSE;
                if (button == MinimizeFrame) return HTMINBUTTON;
                if (!button && !stripHit(point)) return HTCAPTION;
            }
            return HTCLIENT;
        }
        break;
    case WM_NCRBUTTONUP:
        if (tabsInCaption() && w == HTCAPTION) {
            stripMenu({ GET_X_LPARAM(l), GET_Y_LPARAM(l) });
            return 0;
        }
        break;
    case WM_NCMOUSEMOVE:
    case WM_NCMOUSELEAVE:
        if (tabsInCaption()) {
            unsigned over = msg == WM_NCMOUSELEAVE ? 0 : w == HTMAXBUTTON ? ZoomFrame : w == HTMINBUTTON ? MinimizeFrame : w == HTCLOSE ? CloseFrame : 0;
            if (over != hover) {
                hover = over;
                invalidateBars();
            }
            if (over) {
                TRACKMOUSEEVENT track { sizeof(track), TME_LEAVE | TME_NONCLIENT, hwnd };
                TrackMouseEvent(&track);
            }
        }
        break;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (tabsInCaption() && (w == HTMAXBUTTON || w == HTMINBUTTON || w == HTCLOSE)) {
            captionPressed = true;
            heldButton = w == HTMAXBUTTON ? ZoomFrame : w == HTMINBUTTON ? MinimizeFrame : CloseFrame;
            SetCapture(hwnd);
            return 0;
        }
        break;
    case WM_CREATE:
        dpi = GetDpiForWindow(hwnd);
        controls();
        theme();
        acceptDrops();
        // A locked session shows none of the windows (#619, #692).
        WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION);
        app.watchCoverage();
        if (app.live) app.live->attach(*this);
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (w == WTS_SESSION_LOCK || w == WTS_SESSION_UNLOCK) {
            app.sessionLocked = w == WTS_SESSION_LOCK;
            if (app.sessionLocked && app.profile.lockPrivateWindowsOnScreenSaver) app.lockPrivateWindows();
            if (app.sessionLocked && app.profile.spaceLocks.withScreen) app.lockSpaces();
            app.checkCoverage();
        }
        return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = { px(compact ? 360 : 500), px(280) };
        return 0;
    case WM_DPICHANGED: {
        showBars();
        hideSearchButton();
        dpi = HIWORD(w);
        theme();
        RECT frame = *reinterpret_cast<RECT*>(l);
        if (fullscreen || !IsZoomed(hwnd)) frame = fitFrame(frame, fullscreen);
        SetWindowPos(hwnd, nullptr, frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top,
            SWP_NOZORDER | SWP_NOACTIVATE);
        closePreview();
        for (auto& item : tabs) {
            if (!item->page) continue;
            WKPageSetCustomBackingScaleFactor(item->page, dpi / 96.);
            // A full-screen view can keep the same size in device pixels.
            // WebView recomputes its viewport and input scale on WM_SIZE.
            RECT client;
            if (item->child && GetClientRect(item->child, &client))
                SendMessageW(item->child, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
        }
        layout();
        return 0;
    }
    case WM_DISPLAYCHANGE:
        fitWindow(hwnd, fullscreen);
        break;
    case WM_POWERBROADCAST:
        if (w == PBT_APMPOWERSTATUSCHANGE || w == PBT_APMRESUMEAUTOMATIC) app.updateEnergySaver();
        break;
    case WM_SETTINGCHANGE:
        if (w == SPI_SETWORKAREA) fitWindow(hwnd, fullscreen);
        [[fallthrough]];
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        if (address) {
            theme();
            layout();
            invalidate();
            app.tools->appearanceChanged();
            for (auto& item : tabs) item->applyDark();
            if (preview.tab) preview.tab->applyDark();
        }
        break;
    case WM_TIMER:
        if (w == swipeTimer) finishSwipe(true);
        if (w == fullscreenHintTimer) hideFullscreenHint();
        if (w == toastTimer) hideToast();
        if (w == holdTimer) stepsMenu(heldButton);
        if (w == noticeTimer) {
            KillTimer(hwnd, noticeTimer);
            if (tab()) translationChanged(*tab());
            mediaChanged();
            downloadsChanged();
        }
        if (w == joinTimer) {
            KillTimer(hwnd, joinTimer);
            if (drag.moving && drag.mark) showMarkedSpace();
            else if (drag.moving) dropPlace(drag.now, true);
            invalidate();
        }
        if (w == dragScrollTimer) dragScroll(true);
        if (w == cleanUpTimer) cleanUp();
        if (w == slideTimer) stepBars();
        if (w == modesTimer) modesTick();
        if (w == sideMediaTimer) sideMediaTick();
        if (w == cardTimer) cardDue();
        else if (w == panelTimer) panelDue();
        if (w == cycleTimer) cycleDue();
        if (w == Tab::captureTimer) {
            KillTimer(hwnd, Tab::captureTimer);
            for (auto& tab : tabs) tab->refreshCaptureState();
        }
        if (w == coverageSettleTimer) {
            KillTimer(hwnd, coverageSettleTimer);
            app.updateCoverage(*this);
        }
        break;
    case WM_SIZE:
        if (!address || closing) break;
        hideSearchButton();
        if (minimized != (w == SIZE_MINIMIZED)) {
            minimized = w == SIZE_MINIMIZED;
            showPages();
        } else revealSelected = true; // it may be outside of a smaller strip now
        if (!minimized) { layout(); invalidate(); }
        if (w != SIZE_MINIMIZED && maximized != (w == SIZE_MAXIMIZED)) {
            maximized = w == SIZE_MAXIMIZED;
            if (!privateMode) app.schedule();
        }
        return 0;
    case WM_MOVE:
        dismiss();
        hideSearchButton();
        layoutPreview();
        break;
    case WM_EXITSIZEMOVE:
        if (!privateMode) app.schedule();
        break;
    case syncExtensionTabs:
        extensionRefresh = false;
        if (app.extensions) app.extensions->sync(*this);
        return 0;
    case WM_APPCOMMAND: {
        // The keyboard's media keys, to the player that was heard last.
        const auto key = GET_APPCOMMAND_LPARAM(l);
        if ((key == APPCOMMAND_MEDIA_PLAY_PAUSE || key == APPCOMMAND_MEDIA_PLAY || key == APPCOMMAND_MEDIA_PAUSE) && playPause(key)) return TRUE;
        break;
    }
    case WM_ENABLE:
        if (w) questionOver();
        break;
    case WM_ACTIVATE:
        if (compact) {
            usedAt = TabUseNow();
            onMain([] { if (Application::shared && !Application::shared->ending) Application::shared->watchSmallWindows(); });
        }
        if (!LOWORD(w)) {
            finishSwipe(false);
            dismiss();
            // The find or replace bar has the keyboard again with the window.
            const auto focus = GetFocus();
            leftControl = focus == find || ReplaceBar::owns(focus) || ResponsiveBar::owns(focus) ? focus : nullptr;
            // A screen reader that presses it may activate it first.
            if (!searchButton || reinterpret_cast<HWND>(l) != searchButton) hideSearchButton();
            endCycle(true);
            // Its own buttons take the focus for a moment.
            if (card && !card->focused() && reinterpret_cast<HWND>(l) != card->hwnd()) closeCard();
            if (panel && !panel->focused() && reinterpret_cast<HWND>(l) != panel->hwnd()) closePanel();
        }
        else {
            if (tab() && tab()->mirror && !app.sharingTabs) {
                if (app.takePage(*this, tab()->id)) select(active);
            }
            shareReturned(*this);
            app.checkProxy();
            showSiteQuestions();
            if (app.signIns) onMain([id = id] {
                for (const auto& window : Application::shared->windows)
                    if (window->id == id) return Application::shared->signIns->show(*window);
            });
        }
        if (app.extensions) app.extensions->changed(*this);
        break;
    case WM_GETOBJECT:
        if (auto result = accessible(w, l)) return result;
        break;
    case WM_KILLFOCUS:
        leftKey = IsChild(hwnd, reinterpret_cast<HWND>(w)) ? 0 : focusKey;
        if (std::exchange(focusKey, 0)) invalidate();
        break;
    case WM_CAPTURECHANGED:
        if (captionPressed) {
            captionPressed = false;
            heldButton = 0;
            invalidateBars();
        }
        if (reinterpret_cast<HWND>(l) != hwnd && (drag.key || drag.resizing)) endDrag(false);
        if (reinterpret_cast<HWND>(l) != hwnd) endSplitter();
        if (reinterpret_cast<HWND>(l) != hwnd) endBarDrag();
        if (reinterpret_cast<HWND>(l) != hwnd && gesture.strokes.Active()) endGesture();
        return 0;
    case WM_NOTIFY:
        if (LRESULT result = 0; liveList && l && liveList->notify(*reinterpret_cast<NMHDR*>(l), result)) return result;
        break;
    case WM_CONTEXTMENU:
        if (liveList && liveList->menu(reinterpret_cast<HWND>(w), { GET_X_LPARAM(l), GET_Y_LPARAM(l) })) return 0;
        if (focusKey && focusInStrip && reinterpret_cast<HWND>(w) == hwnd) {
            for (const auto& item : stripItems) {
                if (item.key != focusKey) continue;
                POINT point { item.rect.left, item.rect.bottom };
                ClientToScreen(hwnd, &point);
                itemMenu(item.key, point);
                break;
            }
            return 0;
        }
        if (focusKey && !focusInStrip && reinterpret_cast<HWND>(w) == hwnd && (barContextMenu({}, true) || spaceContextMenu({}, true) || containerButtonMenu(unsigned(focusKey)))) return 0;
        if ((focusKey == Back || focusKey == Forward) && !focusInStrip && reinterpret_cast<HWND>(w) == hwnd) {
            stepsMenu(unsigned(focusKey));
            return 0;
        }
        break;
    case WM_SETFOCUS:
        if (const auto key = std::exchange(leftKey, 0); key && !fullscreen
            && (focusInStrip ? std::ranges::any_of(stripItems, [key](const auto& item) { return item.key == key; })
                             : std::ranges::any_of(buttons, [key](const auto& button) { return button.enabled && int64_t(button.id) == key; }))) {
            focusChrome(focusInStrip, key);
            return 0;
        }
        if (focusKey || (tab() && tab()->popped)) return 0;
        if (const auto control = std::exchange(leftControl, nullptr); control && IsWindowVisible(control) && IsWindowEnabled(control)) {
            SetFocus(control);
            return 0;
        }
        if (!tab()) return 0;
        if (tab()->child && !tab()->failed && !editing) SetFocus(tab()->child);
        else if (webApp.empty()) SetFocus(address);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps {};
        auto dc = BeginPaint(hwnd, &ps);
        paint(dc, ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MEASUREITEM:
        reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight = palette ? palette->rowHeight() : px(34);
        return TRUE;
    case WM_DRAWITEM:
        if (palette) palette->draw(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        return TRUE;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        SetTextColor(reinterpret_cast<HDC>(w), highContrast ? colors().ink : dark ? RGB(239, 244, 250) : RGB(26, 38, 52));
        SetBkColor(reinterpret_cast<HDC>(w), colors().input);
        return reinterpret_cast<LRESULT>(field);
    case WM_COMMAND:
        if (reinterpret_cast<HWND>(l) == address) {
            switch (HIWORD(w)) {
            case EN_SETFOCUS: needBars(); editing = true; invalidate(); break;
            case EN_KILLFOCUS:
                editing = false;
                siteShown = {};
                dismiss();
                if (!closing) palette->leaveSite();
                if (tab() && !closing) chrome();
                break;
            case EN_CHANGE:
                // Leaving the field for the notice's button drops the text.
                if (standIn && editing && tab() && tab()->id == standIn) standInTyped = windowText(address) != addressShown;
                palette->typed();
                connectionChanged();
                break;
            }
        } else if (reinterpret_cast<HWND>(l) == find && HIWORD(w) == EN_CHANGE) {
            if (!fillingFind) findText(false);
        }
        else if (!l) command(LOWORD(w));
        return 0;
    case WM_XBUTTONUP:
        command(GET_XBUTTON_WPARAM(w) == XBUTTON1 ? Back : Forward);
        return TRUE;
    case WM_MOUSEMOVE: {
        if (captionPressed) {
            hover = hit({ GET_X_LPARAM(l), GET_Y_LPARAM(l) }) == heldButton ? heldButton : 0;
            invalidateBars();
            return 0;
        }
        if (splitMouse(msg, { GET_X_LPARAM(l), GET_Y_LPARAM(l) })) return 0;
        if (barMouse(msg, { GET_X_LPARAM(l), GET_Y_LPARAM(l) })) return 0;
        if (stripMouse(msg, { GET_X_LPARAM(l), GET_Y_LPARAM(l) })) {
            if (hover) invalidateBars();
            hover = 0;
            return 0;
        }
        auto id = hit({ GET_X_LPARAM(l), GET_Y_LPARAM(l) });
        if (!(w & MK_LBUTTON)) heldButton = 0; // let go outside the window
        if (id != heldButton) KillTimer(hwnd, holdTimer);
        if (id != hover) {
            hover = id;
            invalidateBars();
            if (!IsRectEmpty(&sideRect)) InvalidateRect(hwnd, &sideRect, FALSE);
            TRACKMOUSEEVENT tracking { sizeof(tracking), TME_LEAVE, hwnd };
            TrackMouseEvent(&tracking);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        hover = 0;
        hoverItem = 0;
        cardHover(0);
        releaseTabs();
        invalidateBars();
        InvalidateRect(hwnd, &sideRect, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        if (splitMouse(msg, { GET_X_LPARAM(l), GET_Y_LPARAM(l) })) return 0;
        barMouse(msg, { GET_X_LPARAM(l), GET_Y_LPARAM(l) });
        stripMouse(msg, { GET_X_LPARAM(l), GET_Y_LPARAM(l) });
        heldButton = hit({ GET_X_LPARAM(l), GET_Y_LPARAM(l) });
        invalidateBars();
        if (heldButton == Back || heldButton == Forward) SetTimer(hwnd, holdTimer, 500, nullptr);
        return 0;
    case WM_LBUTTONUP:
    case WM_MBUTTONUP:
    case WM_RBUTTONUP: {
        POINT point { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        KillTimer(hwnd, holdTimer);
        if (msg == WM_LBUTTONUP && captionPressed) {
            const auto pressed = heldButton;
            ReleaseCapture();
            if (hit(point) == pressed) command(pressed);
            return 0;
        }
        if (msg == WM_LBUTTONUP && splitMouse(msg, point)) return 0;
        if (barMouse(msg, point)) return 0;
        if (stripMouse(msg, point)) return 0;
        if (msg == WM_RBUTTONUP && (barContextMenu(point, false) || spaceContextMenu(point, false) || containerButtonMenu(hit(point)))) return 0;
        if (msg == WM_RBUTTONUP && hit(point) == OpenInMainWindow && webApp.empty() && !privateMode && app.spaces().size() > 1) {
            PopupMenu menu;
            homeSpacesMenu(menu);
            ClientToScreen(hwnd, &point);
            menu.show(hwnd, point);
            return 0;
        }
        // A pane without a page has no window of its own.
        if (const auto* shown = shownTiling(); shown && PtInRect(&pageRect, point))
            for (auto id : shown->Tabs())
                if (auto* pane = findTab(id))
                    if (const auto area = frameOf(*pane); pane != tab() && PtInRect(&area, point)) {
                        selectTab(id);
                        return 0;
                    }
        if (msg == WM_LBUTTONUP && tab()->popped && PtInRect(&pageRect, point)) {
            app.pip->end();
            return 0;
        }
        auto id = hit(point);
        // The list of pages was shown for this press.
        invalidateBars();
        if (const auto held = std::exchange(heldButton, 0); msg == WM_LBUTTONUP && (id == Back || id == Forward) && held != id) return 0;
        // Caption commands require a press on the same button. A client
        // drag ending over Close must never close the window.
        if (id == CloseFrame || id == ZoomFrame || id == MinimizeFrame) return 0;
        if ((msg == WM_MBUTTONUP || (msg == WM_LBUTTONUP && w & MK_CONTROL)) && openBeside(id, w & MK_SHIFT)) return 0;
        if (msg == WM_LBUTTONUP && id) command(commandOf(id));
        else if (id == ReaderView) {
            ClientToScreen(hwnd, &point);
            readerMenu(point);
        } else if (msg == WM_MBUTTONUP && id >= BarEntry && id < BarEntryEnd) openBarEntry(id, true);
        else if (msg == WM_RBUTTONUP && id == Star) command(EditBookmark);
        else if (msg == WM_RBUTTONUP && (id == Back || id == Forward)) stepsMenu(id);
        else if (id == TranslateMenu) command(id);
        return 0;
    }
    case WM_COPYDATA: {
        auto data = reinterpret_cast<COPYDATASTRUCT*>(l);
        if (!data || !data->dwData || data->dwData > ULONG_PTR(Launch::RemoveWebApp) || data->cbData > 65534 || data->cbData % 2) return FALSE;
        if (closing || !tab()) return launchLater;
        if (data->dwData >= ULONG_PTR(Launch::WebApp)) {
            const auto id = utf8({ static_cast<const wchar_t*>(data->lpData), data->cbData / sizeof(wchar_t) });
            return data->dwData == ULONG_PTR(Launch::WebApp) ? !!app.webApps->open(id) : app.webApps->remove(id);
        }
        std::string url;
        if (data->cbData) {
            url = externalURL({ static_cast<const wchar_t*>(data->lpData), data->cbData / sizeof(wchar_t) });
            if (url.empty() && data->dwData == ULONG_PTR(Launch::Ordinary)) return FALSE;
        }
        if (const bool alone = data->dwData == ULONG_PTR(Launch::PrivateWindow); data->dwData != ULONG_PTR(Launch::Ordinary))
            return app.openAsked(alone, url) || (alone && app.unlockFirst());
        if (!url.empty() && app.routeOutside(url)) return TRUE;
        const auto before = app.windows.size();
        auto* target = privateMode || compact ? app.outsideWindow() : this;
        if (!target) return FALSE;
        if (IsIconic(target->hwnd)) ShowWindow(target->hwnd, SW_RESTORE);
        SetForegroundWindow(GetLastActivePopup(target->hwnd));
        // A window that came for this start is enough.
        if (url.empty()) {
            if (app.windows.size() == before) target->open();
        } else app.openOutside(*target, url);
        return TRUE;
    }
    case refreshPage:
        if (app.sharedTabs.Contains(id)) app.repaintShared();
        pendingRefresh = false;
        if (tab() && !closing) {
            fitPins();
            chrome();
            if (preview.frame) InvalidateRect(preview.frame, nullptr, FALSE);
            if (tilings.size()) InvalidateRect(hwnd, &pageRect, FALSE);
        }
        return 0;
    case closePage:
        // The page asked to close: its tab goes, pinned or not.
        if (!closing && preview.tab.get() == reinterpret_cast<Tab*>(l)) closePreview();
        else if (!closing) close(reinterpret_cast<Tab*>(l));
        return 0;
    case WM_ENDSESSION:
        // Another application or the user stopped the shutdown.
        if (!w) app.ending = false;
        else {
            // It may have waited for another application since it was asked
            // for: what changed meanwhile. Windows ends Summit after this.
            app.save();
            // Windows does not wait for the engine: the rest of what is to be
            // cleared goes at the next start.
            if (app.profile.clearOnQuit.contains("history")) app.forgetHistory();
            if (app.profile.clearFormsOnQuit) app.forgetForms();
            else app.flushForms();
            if (app.profile.clearOnQuit.contains("downloads")) app.downloads->clearForQuit();
            app.writer.Flush();
            if (app.ownHistories) app.ownHistories->Flush();
        }
        return 0;
    case WM_QUERYENDSESSION:
        app.ending = true;
        app.save();
        app.writer.Flush();
        return TRUE;
    case WM_CLOSE: {
        if (closing) return 0;
        const bool retain = app.sharedTabs.Contains(id) && std::ranges::any_of(app.windows, [this](const auto& peer) {
            return peer.get() != this && app.sharedTabs.Contains(peer->id) && !peer->closing;
        });
        if (retain && !app.retainPages(*this)) return 0;
        // w: closed by a command that says so itself (End Tor session).
        if (!retain && !w && !askToClose()) {
            app.startAgain = false;
            return 0;
        }
        app.save();
        // Reopen Closed Tab brings a window back while another stays.
        if (!retain && !privateMode && std::ranges::any_of(app.windows, [this](auto& other) { return other.get() != this && !other->privateMode && !other->closing; })) {
            auto closed = session().tabs;
            for (size_t i = 0; i < closed.size() && i < tabs.size(); ++i) {
                const auto* owner = tabs[i]->mirror ? app.findTab(tabs[i]->id) : tabs[i].get();
                auto page = owner ? owner->answeredPage() : PageRecord {};
                closed[i].url = std::move(page.url);
                closed[i].title = std::move(page.title);
                closed[i].sessionState = std::move(page.sessionState);
                auto place = *closedPlace(*tabs[i]);
                place.selected = i == active;
                closed[i].closedPlace = std::make_shared<const ClosedPlace>(std::move(place));
            }
            std::erase_if(closed, [](const auto& page) { return page.url.empty() || page.url == "summit:home"; });
            const bool several = closed.size() > 1;
            app.profile.RecordClosedSession(std::move(closed), several, several ? 0 : 512);
            if (app.containers)
                for (const auto& tab : tabs) app.containers->tabClosed(tab->container);
        }
        app.sharedTabs.Leave(id);
        closing = true;
        RevokeDragDrop(hwnd);
        if (app.extensions) app.extensions->closed(*this);
        fullscreenTab = nullptr;
        hideFullscreenHint();
        hideSearchButton();
        hideDropPanel();
        media.reset();
        downloadPanel.reset();
        card.reset();
        switcher.reset();
        cycle.Cancel();
        endGesture();
        closePreview();
        tilings.clear();
        tabs.clear();
        strip = {};
        stripItems.clear();
        WTSUnRegisterSessionNotification(hwnd);
        DestroyWindow(hwnd);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
}
