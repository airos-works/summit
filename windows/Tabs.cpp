#include "Browser.h"
#include "MenuLook.h"
#include "Bookmarks.h"
#include "SiteWarnings.h"
#include "DeviceTabs.h"
#include "Containers.h"
#include "Extensions.h"
#include "GroupPanel.h"
#include "PageSource.h"
#include "SiteQuestions.h"
#include "Menu.h"
#include "core/SiteDefaults.h"
#include "core/TabOrganizer.h"
#include "core/PlaceLinks.h"
#include <WebKit/WKBackForwardListItemRef.h>
#include <WebKit/WKBackForwardListRef.h>
#include <WebKit/WKData.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKURL.h>
#include <set>

// What a person does with tabs: pinning, groups, closing several, clean-up,
// sorting, and taking it back. The rules are core/TabStrip.h, TabHygiene.h
// and ChangeStack.h.
namespace summit::win {

int64_t Tab::newID()
{
    static int64_t next = 1;
    return next++;
}

std::wstring label(const Tab& tab)
{
    if (!tab.record.tabName.empty()) return wide(tab.record.tabName);
    const auto* entry = tab.window.strip.Find(tab.id);
    if (entry && entry->pinned) {
        if (!tab.pinTitle.empty()) return wide(tab.pinTitle);
        if (tab.window.app.profile.tabPreferences.unreadBadges) {
            auto record = tab.record;
            record.title = ParseUnreadTitle(record.title).title;
            return label(record);
        }
    }
    return label(tab.record);
}

// ---- Pages of tabs ----

void Tab::keepSession()
{
    // One that waits for the extensions, or for its first page after it came
    // back, has the list it came with. A state taken now would name the page
    // as a load of its address, and the answer to a form came back without it.
    if (!page || failed || waitingForExtensions || (returning && !record.sessionState.empty()) || !std::exchange(sessionChanged, false)) return;
    // Without a context the engine gives the state as data.
    auto data = adopt(static_cast<WKDataRef>(WKPageCopySessionState(page, nullptr, nullptr)));
    record.sessionState.clear();
    if (data && WKDataGetSize(data.get()) <= kMaxTabSessionState)
        record.sessionState.assign(reinterpret_cast<const char*>(WKDataGetBytes(data.get())), WKDataGetSize(data.get()));
}

void Tab::load()
{
    if (mirror) return;
    if (page || record.url.empty() || record.url == "summit:home") return;
    if (containerMissing() && !containerAgain()) return askAboutContainer();
    const auto saved = record;
    const bool again = loadStart == LoadStart::Person;
    // Needed again soon after it went: Memory Saver leaves it for a while.
    if (const auto at = std::exchange(unloadedAt, 0); at && TabUseNow() - at < 30 * 60) reopened = TabUseNow();
    // Tor windows wait for tor with the address alone. Pages that wait for
    // their extensions get their list when those are there.
    const bool alone = saved.sessionState.empty() || pagesource::is(saved.url) || window.tor;
    if (alone || (window.app.extensions && !apart() && window.app.extensions->starting())) {
        navigate(saved.url);
        // A warning has its own, and a tab that stayed empty none.
        if (!failed && !record.url.empty()) record.title = saved.title;
        if (!alone && waitingForExtensions) record.sessionState = saved.sessionState;
        return;
    }
    if (withoutContainer()) return;
    if (const auto found = window.app.warningFor(*this, saved.url); !found.url.empty()) return warn(found);
    failed = false;
    error.clear();
    loading = true;
    progress = 0;
    create(nullptr, saved.url);
    show(window.onScreen(*this) && !window.minimized);
    // Not by the person, except for the button that sends a form again.
    loadStart = again ? LoadStart::Person : LoadStart::Summit;
    restoreList(saved);
}

// The page as it was, with its Back and Forward.
void Tab::restoreList(const PageRecord& saved)
{
    auto data = adopt(WKDataCreate(reinterpret_cast<const unsigned char*>(saved.sessionState.data()), saved.sessionState.size()));
    asked = saved.url;
    returning = true;
    WKPageRestoreFromSessionState(page, data.get());
    // A state without a page, or from another version of the engine.
    // The engine would refuse a local file that it restores (loadURL).
    if (saved.url.starts_with("file:") || BookmarkPages::is(saved.url) || (urlString(adopt(WKPageCopyActiveURL(page)).get()).empty() && urlString(adopt(WKPageCopyPendingAPIRequestURL(page)).get()).empty()))
        loadURL(page, saved.url);
    changed();
}

// The installed extensions are there, or could not start.
void Tab::extensionsReady()
{
    if (!waitingForExtensions) return;
    const auto target = asked.empty() ? record.url : asked;
    if (!page || record.sessionState.empty() || target != record.url) return navigate(target);
    // An extension's own page needs a page made for it.
    if (window.app.extensions->prepare(target) != extensionPage) {
        const auto saved = record;
        release();
        record = saved;
        return load();
    }
    waitingForExtensions = false;
    loadStart = LoadStart::Summit;
    const auto saved = record;
    restoreList(saved);
}

void Tab::unload()
{
    if (!page) return;
    sessionChanged = true;
    keepSession();
    if (window.fullscreenTab == this) window.toggleFullscreen();
    release();
    loading = audible = false;
    progress = 0;
    captureState = 0;
    status.clear();
    media = {};
    window.mediaChanged();
}

void Tab::applyMuted()
{
    if (page) WKPageSetMuted(page, muted ? kWKMediaAudioMuted : kWKMediaNoneMuted);
}

// ---- The list ----

size_t Window::indexOf(int64_t id) const
{
    return size_t(std::ranges::find_if(tabs, [id](auto& item) { return item->id == id; }) - tabs.begin());
}

Tab* Window::findTab(int64_t id) const
{
    const auto index = indexOf(id);
    return index < tabs.size() ? tabs[index].get() : nullptr;
}

void Window::follow()
{
    const auto current = tab() ? tab()->id : 0;
    // Put in a group, a pin's tab is an ordinary one; the pin stays.
    if (pinsOn())
        for (const auto& item : tabs)
            if (const auto* entry = item->pin.empty() ? nullptr : strip.Find(item->id); entry && !entry->pinned) leavePin(*item, false);
    const bool untiled = alignSpaces();
    std::map<int64_t, size_t> place;
    for (size_t i = 0; i < strip.tabs.size(); ++i) place[strip.tabs[i].id] = i;
    std::ranges::stable_sort(tabs, {}, [&](const auto& item) { return place.contains(item->id) ? place[item->id] : place.size(); });
    active = std::min(indexOf(current), tabs.empty() ? 0 : tabs.size() - 1);
    followSpace();
    if (!staysPut) revealSelected = true;
    layout();
    if (untiled) showPages();
    app.publish(*this);
    invalidate();
    if (panel) panel->refresh();
    if (app.extensions) app.extensions->changed(*this);
    if (!privateMode) app.schedule();
    scheduleCleanUp();
}

void Window::step(int by)
{
    if (pinsOn()) {
        const auto keys = listedKeys();
        const auto count = int(keys.size()), here = int(std::ranges::find(keys, tab()->id) - keys.begin());
        for (int i = 1; i <= count; ++i) {
            const auto key = keys[size_t(((here + by * i) % count + count) % count)];
            if (strip.Hidden(key)) continue;
            return selectTab(key);
        }
        return;
    }
    const auto count = int(tabs.size());
    for (int i = 1; i <= count; ++i) {
        const auto index = size_t(((int(active) + by * i) % count + count) % count);
        if (!inStrip(*tabs[index]) || strip.Hidden(tabs[index]->id)) continue;
        select(index);
        return;
    }
}

// ---- Undo ----

StripState Window::snapshot(const std::vector<int64_t>& closing) const
{
    StripState state;
    state.strip = strip;
    state.tilings = tilings;
    state.selected = tab() ? tab()->id : 0;
    for (const auto& item : tabs) {
        const bool goes = std::ranges::find(closing, item->id) != closing.end();
        // Only a tab about to close needs its back list.
        if (goes) item->keepSession();
        StripState::Entry entry { item->record, item->pinTarget, item->pinTitle, item->lastUsed, item->muted, item->space, item->pin, goes, item->answeredURL, item->container };
        if (!goes) entry.record.sessionState.clear();
        // Undo would bring it back in the ordinary session.
        if (!privateMode && item->unrecorded()) {
            auto& kept = entry.record;
            kept.url = kept.title = kept.sessionState = {};
            entry.pinTarget.clear();
            entry.answeredURL.clear();
        }
        state.tabs.emplace(item->id, std::move(entry));
    }
    return state;
}

// Those of them that Undo can bring back.
std::vector<int64_t> Window::undoable(std::vector<int64_t> ids) const
{
    if (!privateMode) std::erase_if(ids, [this](auto id) { const auto* item = findTab(id); return item && item->unrecorded(); });
    return ids;
}

// "3 tabs", for the message about closing them: as many as Undo brings back.
std::wstring Window::closedTabs(const std::vector<int64_t>& ids) const
{
    const auto back = undoable(ids).size();
    const auto count = back ? back : ids.size();
    return count == 1 ? L"1 tab" : std::to_wstring(count) + L" tabs";
}

void Window::changing(const char* what, const std::vector<int64_t>& closing)
{
    // Undo brings back no tab that went off the record, and nothing of it is
    // kept, not in an older step either.
    const auto kept = undoable(closing);
    if (kept.size() != closing.size()) {
        changes.Clear();
        pinChange.reset();
        if (kept.empty()) return;
    }
    auto before = snapshot(closing);
    for (auto id : closing)
        if (std::ranges::find(kept, id) == kept.end()) {
            before.strip.Remove(id);
            before.tabs.erase(id);
            std::erase_if(before.tilings, [id](auto& tiling) { return RemoveTile(tiling, id) && tiling.Count() < 2; });
        }
    if (pinsOn()) before.pins = std::make_shared<PinChange>();
    changes.Changed(std::move(before), what, int64_t(GetTickCount64()));
    pinChange = changes.NextUndo()->pins; // two that come together are one change
}

bool Window::standInUnused() const
{
    const auto* item = findTab(standIn);
    if (!item || item->page || item->loading || item->failed || !item->record.tabName.empty() || !item->record.tabIcon.empty() || tilingOf(standIn)) return false;
    if (!item->record.url.empty() && item->record.url != "summit:home") return false;
    if (const auto* entry = strip.Find(standIn); !entry || entry->pinned || entry->group) return false;
    return !standInTyped;
}

void Window::undoTabs(bool redo)
{
    // A tab that Redo closes again comes back with its back list.
    const auto* next = redo ? changes.NextRedo() : nullptr;
    auto now = snapshot(next ? next->gone : std::vector<int64_t>());
    if (const auto* step = redo ? next : changes.NextUndo()) now.pins = step->pins;
    pinChange.reset();
    auto state = redo ? changes.Redo(now) : changes.Undo(now);
    if (!state) return;
    hideToast();
    // Asked before the tabs come back: between those of a group it would
    // belong to the group.
    const auto blank = !redo && standInUnused() && !findTab(standsFor) ? standIn : 0;
    apply(*state, redo);
    if (blank && findTab(standsFor) && tabs.size() > 1) {
        // Redo opens it again and does not count it among the closed tabs.
        remove({ blank }, false);
        if (tab()) tab()->changed();
    }
}

void Window::apply(const StripState& state, bool redo)
{
    if (state.pins && StepPinChange(app.profile.pins, *state.pins, redo)) {
        // Before anything asks where they are.
        app.placed.reset();
        app.pinSpaces.reset();
    }
    // Tabs this strip lacks were closed by the change: they come back.
    std::vector<int64_t> back, lost, unused;
    for (const auto& [id, entry] : state.tabs) {
        if (auto* present = findTab(id)) {
            present->record.tabName = entry.record.tabName;
            present->record.tabIcon = entry.record.tabIcon;
            present->pinTitle = entry.pinTitle;
            if (privateMode || !present->unrecorded()) {
                present->pinTarget = entry.pinTarget;
                present->pin = entry.pin;
            }
            present->space = SpaceAfterChange(app.spaces(), entry.space);
            continue;
        }
        if (std::ranges::find(state.gone, id) != state.gone.end()) continue;
        // Its container is gone, and its page belongs nowhere else.
        if (entry.container && !(app.containers && app.containers->find(entry.container))) {
            lost.push_back(id);
            continue;
        }
        // The tab of a pin that needed none any more, not closed by a person.
        if (pinsOn() && !entry.pin.empty() && (!entry.closing || tabOfPin(entry.pin))) {
            unused.push_back(id);
            continue;
        }
        auto& added = tabs.emplace_back(std::make_unique<Tab>(*this, entry.record, id));
        added->pinTarget = entry.pinTarget;
        added->pinTitle = entry.pinTitle;
        added->pin = entry.pin;
        added->space = SpaceAfterChange(app.spaces(), entry.space);
        added->muted = entry.muted;
        added->container = entry.container;
        added->placed = true;
        added->lastUsed = TabUseNow();
        added->answeredURL = entry.answeredURL;
        back.push_back(id);
        // Out of the closed tabs, where the close put it.
        const auto listed = added->answeredPage().url;
        auto& closed = app.profile.closedSessions;
        bool found = privateMode || listed.empty();
        for (auto it = closed.rbegin(); !found && it != closed.rend(); ++it)
            if (!it->window && it->tabs.size() == 1 && it->tabs.front().url == listed && ContainerOf(it->tabs.front()) == entry.container) {
                closed.erase(std::next(it).base());
                found = true;
                break;
            }
        if (!found) cleanedReturned(listed, entry.container);
    }
    std::vector<int64_t> gone;
    for (auto id : state.gone) if (findTab(id)) gone.push_back(id);
    auto merged = strip.Merged(state.strip, gone);
    for (auto id : unused) merged.Remove(id);
    if (!back.empty() && !redo) changes.MarkReturned(back);
    if (!gone.empty()) remove(gone);
    strip = std::move(merged);
    tilings = state.tilings;
    for (auto id : unused) dropTile(id);
    for (auto id : lost) {
        dropTile(id);
        strip.Remove(id);
    }
    tilingsChanged();
    if (state.pins) app.pinsChanged();
    refreshPins();
    if (!back.empty()) selectTab(findTab(state.selected) ? state.selected : back.front());
    // Its name may be another now.
    if (tab()) tab()->changed();
}

// ---- Closing ----

void Window::remove(const std::vector<int64_t>& ids, bool record)
{
    const auto selected = tab() ? tab()->id : 0;
    int64_t next = 0;
    if (std::ranges::find(ids, selected) != ids.end()) {
        next = openerReturn.AfterClose(selected, app.profile.tabPreferences.returnToOpener);
        if (std::ranges::find(ids, next) != ids.end() || !findTab(next) || !inStrip(*findTab(next))) next = 0;
        // The nearest tab that stays: to the right, then to the left; not
        // into a collapsed group, nor another space, while there is another.
        for (int pass = 0; !next && pass < 3; ++pass) {
            auto good = [&](size_t i) {
                return std::ranges::find(ids, tabs[i]->id) == ids.end() && !tabs[i]->lockedAway() && (pass > 1 || inStrip(*tabs[i])) && (pass || !strip.Hidden(tabs[i]->id));
            };
            for (size_t i = active; !next && i < tabs.size(); ++i) if (good(i)) next = tabs[i]->id;
            for (size_t i = active; !next && i-- > 0;) if (good(i)) next = tabs[i]->id;
        }
        closeFind();
    }
    // A window whose last ordinary tab closes shows one of its pins.
    if (const auto* shown = std::ranges::find(ids, selected) != ids.end() ? findTab(selected) : nullptr)
        if (auto* pinned = pinAfterClose(*shown); pinned && std::ranges::find(ids, pinned->id) == ids.end()) next = pinned->id;
    const bool tiled = std::ranges::any_of(ids, [this](auto id) { return tilingOf(id); });
    // Beside a closed pane is another.
    if (const auto* tiling = next ? tilingOf(selected) : nullptr)
        if (const auto beside = NextTile(*tiling, selected); std::ranges::find(ids, beside) == ids.end()) next = beside;
    for (auto id : ids) dropTile(id);
    // Closed together: one close of the 25 that are kept (#818).
    uint64_t batch = 0;
    for (auto id : ids) {
        const auto index = indexOf(id);
        if (index >= tabs.size()) continue;
        if (tabs[index]->mirror && !app.takePage(*this, id)) continue;
        auto* target = tabs[index].get();
        if (fullscreenTab == target) toggleFullscreen();
        dropSiteQuestions(*target, {}); // refused, with the tab
        if (record && !target->unrecorded()) target->keepSession();
        if (auto page = record ? target->answeredPage() : PageRecord {}; !page.url.empty() && page.url != "summit:home") {
            page.closedPlace = closedPlace(*target);
            app.profile.RecordClosedSession({ std::move(page) }, false, index, ids.size() > 1 ? &batch : nullptr);
        }
        openerReturn.Forget(id);
        if (app.sharedTabs.Contains(this->id) && !app.sharingTabs) app.sharedTabs.Close(this->id, id);
        if (app.containers) app.containers->tabClosed(target->container);
        strip.Remove(id);
        const auto stays = tab() ? tab()->id : 0;
        // The page's own callbacks may ask the window for its tabs.
        auto removed = std::move(tabs[index]);
        tabs.erase(tabs.begin() + std::ptrdiff_t(index));
        active = std::min(indexOf(stays), tabs.empty() ? 0 : tabs.size() - 1);
        removed.reset();
    }
    app.publish(*this);
    if (tabs.empty()) return;
    // Only tabs of locked spaces are left.
    if (!next && tab()->lockedAway()) return void(open());
    if (next) {
        active = indexOf(next);
        selectTab(next);
    } else follow();
    if (tiled) tilingsChanged();
}

// What a closed tab was in, for Reopen Closed Tab, and back there (#818).
std::shared_ptr<const ClosedPlace> Window::closedPlace(const Tab& target) const
{
    auto place = strip.PlaceOf(target.id);
    if (place.pinned) {
        place.pinTarget = target.pinTarget;
        place.pinTitle = target.pinTitle;
    }
    if (spacesOn()) place.space = target.space;
    place.container = target.container;
    return std::make_shared<const ClosedPlace>(std::move(place));
}

// Ctrl+Shift+T and chrome.sessions.restore use the same placement rules.
// putBack can reorder the strip, so keep the original tab order for the reply.
std::vector<Tab*> Window::reopenSession(ClosedSession closed)
{
    std::vector<Tab*> result;
    if (closed.window) {
        WindowSession session;
        session.tabs = std::move(closed.tabs);
        const auto shown = std::ranges::find_if(session.tabs, [](const auto& page) { return page.closedPlace && page.closedPlace->selected; });
        if (shown != session.tabs.end()) session.selected = size_t(shown - session.tabs.begin());
        if (auto* opened = app.open(false, &session)) {
            for (const auto& item : opened->tabs) result.push_back(item.get());
            for (size_t i = 0; i < result.size(); ++i) opened->putBack(*result[i], i);
        }
    } else {
        for (auto& entry : closed.tabs) {
            if (auto* added = open(std::move(entry))) {
                putBack(*added, closed.index);
                result.push_back(added);
            }
        }
    }
    return result;
}

void Window::putBack(Tab& target, size_t index)
{
    if (!target.record.closedPlace) {
        if (strip.Move(target.id, index)) follow();
        return;
    }
    const auto place = std::exchange(target.record.closedPlace, nullptr);
    target.pinTarget = place->pinTarget;
    target.pinTitle = place->pinTitle;
    if (spacesOn() && HasSpace(app.spaces(), place->space)) target.space = place->space;
    if (pinsOn() && place->pinned) {
        // The profile's pin that it was, else an ordinary tab.
        const auto pin = mayPin(target) ? pinOfClosed(*place) : std::string();
        target.pinTarget.clear();
        target.pinTitle.clear();
        if (!pin.empty()) {
            strip.SetPinned(target.id, true);
            target.pin = pin;
        } else strip.Move(target.id, index);
        refreshPins();
        follow();
        return;
    }
    // A group of another space keeps to itself, whatever its name.
    strip.PutBack(target.id, *place, index, [&](int64_t group) {
        return !spacesOn() || std::ranges::any_of(strip.Members(group), [&](int64_t id) {
            const auto* other = id == target.id ? nullptr : findTab(id);
            return other && spaceOf(*other).id == spaceOf(target).id;
        });
    });
    // Not hidden in a collapsed group.
    if (&target == tab() && strip.Hidden(target.id))
        for (auto group : strip.Path(strip.Find(target.id)->group)) strip.SetCollapsed(group, false);
    follow();
}

void Window::closeTogether(const std::vector<int64_t>& ids, const std::wstring& message, bool cleaned, const char* change)
{
    std::vector<int64_t> closing;
    for (auto id : ids) if (findTab(id)) closing.push_back(id);
    if (closing.empty()) return;
    if (closing.size() == tabs.size()) {
        open();
        standIn = tab()->id;
        standsFor = closing.front();
        standInTyped = false;
    }
    const auto text = message.empty() ? L"Closed " + closedTabs(closing) + L"." : message;
    const auto kept = undoable(closing);
    if (!kept.empty() && standsFor == closing.front()) standsFor = kept.front();
    changing(cleaned ? "Clean up tabs" : change, closing);
    remove(closing, !cleaned);
    if (kept.empty()) showToast(text);
    else showToast(text, L"Undo", [this] { undoTabs(false); });
}

void Window::closeByUser(Tab* target)
{
    if (!target) return;
    const auto* entry = strip.Find(target->id);
    const bool pinned = entry && entry->pinned;
    const bool atPage = target->pinTarget.empty() || target->record.url == target->pinTarget;
    switch (DecideTabClose(pinned, ParsePinnedClose(app.profile.tabPreferences.pinnedClose), target->unloaded(), atPage)) {
    case CloseAction::Close:
        if (!target->page || WKPageTryClose(target->page)) close(target);
        break;
    case CloseAction::Unload: unloadPinned(*target, false); break;
    case CloseAction::Reset: unloadPinned(*target, true); break;
    }
}

void Window::unloadPinned(Tab& target, bool reset)
{
    if (&target == tab()) {
        const auto* pinned = pinAfterClose(target);
        const auto shown = stripTabs();
        const auto at = size_t(std::ranges::find(shown, &target) - shown.begin());
        if (pinned) selectTab(pinned->id);
        else if (shown.size() < 2) open({}, true, nullptr, nullptr, spaceContainer());
        else selectTab(shown[at + 1 < shown.size() ? at + 1 : at - 1]->id);
    }
    target.unload();
    if (reset && !target.pinTarget.empty() && target.record.url != target.pinTarget) {
        // What it loads next is its own page, without the back list.
        target.record.url = target.pinTarget;
        target.record.title = DisplayAddress(AddressHost(target.pinTarget));
        target.record.sessionState.clear();
    }
    layout();
    invalidate();
    tidyPins();
    if (!privateMode) app.schedule();
}

// ---- Clean-up ----

std::vector<HygieneTab> Window::hygieneTabs() const
{
    std::vector<HygieneTab> list;
    for (const auto& item : tabs) {
        const auto* entry = strip.Find(item->id);
        HygieneTab one;
        one.record = item->mayRecord();
        one.container = item->container;
        one.id = item->id;
        // Nor groups named after it, nor counted as another tab's copy.
        if (privateMode || !item->unrecorded()) {
            one.url = item->record.url;
            one.title = utf8(label(*item));
        }
        one.lastUsed = item->lastUsed;
        one.pinned = entry && entry->pinned;
        if (spacesOn()) one.space = spaceOf(*item).id;
        one.group = entry ? entry->group : 0;
        one.grouped = one.group;
        one.audible = item->audible && !item->muted;
        one.capturing = item->captureKinds();
        one.shown = onScreen(*item);
        if (const auto* tiling = tilingOf(item->id)) {
            one.tiled = true;
            one.tiling = tiling->id;
        }
        list.push_back(std::move(one));
    }
    return list;
}

void Window::closeDuplicates()
{
    auto list = hygieneTabs();
    std::erase_if(list, [this](const auto& one) { return findTab(one.id)->lockedAway(); });
    const auto ids = DuplicateTabs(list);
    if (ids.empty()) showToast(L"No tabs show the same page.");
    else closeTogether(ids, ids.size() == 1 ? L"Closed 1 duplicate tab." : L"Closed " + std::to_wstring(ids.size()) + L" duplicate tabs.");
}

void Window::sort(TabSort by)
{
    auto next = strip;
    auto list = hygieneTabs();
    // Those of the other spaces keep their places.
    for (auto& one : list) if (!inStrip(*findTab(one.id))) one.pinned = true;
    if (!next.SetOrder(SortedTabs(list, by))) return;
    changing("Sort tabs");
    strip = std::move(next);
    follow();
}

void Window::scheduleCleanUp()
{
    const auto hours = CloseUnusedHours(app.profile.tabPreferences.closeUnusedHours);
    const auto due = privateMode || closing ? 0 : NextCleanUpTime(hygieneTabs(), hours, app.profile.spaces);
    if (due == cleanUpDue) return;
    cleanUpDue = due;
    KillTimer(hwnd, cleanUpTimer);
    if (const auto delay = CleanUpDelay(due, TabUseNow()); delay >= 0) SetTimer(hwnd, cleanUpTimer, UINT(delay * 1000), nullptr);
}

void Window::cleanUp()
{
    KillTimer(hwnd, cleanUpTimer);
    cleanUpDue = 0;
    const auto hours = CloseUnusedHours(app.profile.tabPreferences.closeUnusedHours);
    if (!privateMode && !closing) {
        const auto ids = TabsToCleanUp(hygieneTabs(), TabUseNow(), hours, app.profile.spaces);
        if (!ids.empty()) {
            recordCleaned(ids);
            closeTogether(ids, L"Closed " + closedTabs(ids) + L" you had not used for a while.", true);
        }
    }
    scheduleCleanUp();
}

// ---- Pins ----

void Window::pin(Tab& target, bool on)
{
    if (pinsOn()) return void(pinTab(target, on));
    auto next = strip;
    if (!next.SetPinned(target.id, on)) return;
    changing(on ? "Pin tab" : "Unpin tab");
    target.pinTarget = on && target.record.url != "summit:home" ? target.record.url : std::string();
    target.pinTitle.clear();
    target.pin.clear();
    // Pinned tabs are the spaces' together; unpinned, in the one on show.
    if (!on) target.space = newTabSpace();
    strip = std::move(next);
    follow();
    // Pinned, it stays awake.
    app.updateFreezing();
}

void Window::editPin(Tab& target)
{
    auto name = target.pinTitle.empty() ? label(target) : wide(target.pinTitle);
    auto answer = askForm(hwnd, L"Edit pin", { { L"Name", name, L"The page’s title", kMaxTabName }, { L"Address", wide(target.pinTarget) } }, L"Save", {}, nullptr,
        [target = wide(target.pinTarget)](const std::vector<std::wstring>& values) -> FormProblem {
            if (values[1] == target) return {};
            const auto address = ResolveAddress(utf8(values[1]));
            return { 1, address.error.empty() && !address.search && !address.url.empty() ? L"" : L"Enter an address, such as https://example.com." };
        });
    if (!answer) return;
    if (pinsOn()) {
        const auto asked = ResolveAddress(utf8((*answer)[1]));
        auto own = CleanTabName(utf8((*answer)[0]));
        if (own == target.record.title || own == ParseUnreadTitle(target.record.title).title) own.clear();
        changePin(target, "Edit pin", asked.error.empty() && !asked.search ? asked.url : std::string(), &own, {});
        return;
    }
    changing("Edit pin");
    auto typed = CleanTabName(utf8((*answer)[0]));
    target.pinTitle = typed == target.record.title || typed == ParseUnreadTitle(target.record.title).title ? std::string() : typed;
    const auto address = ResolveAddress(utf8((*answer)[1]));
    if (address.error.empty() && !address.search && !address.url.empty()) {
        // An unloaded pin waiting at its old page waits at the new one.
        if (target.unloaded() && target.record.url == target.pinTarget && address.url != target.pinTarget) {
            target.record.url = address.url;
            target.record.sessionState.clear();
        }
        target.pinTarget = address.url;
    }
    chrome();
    invalidate();
    if (!privateMode) app.schedule();
}

void Window::renameTab(Tab& target)
{
    if (nameRow(target.id, false)) return;
    if (!target.pin.empty() && mayPin(target)) return editPin(target);
    const auto id = target.id;
    auto record = target.record;
    record.tabName.clear();
    auto answer = askForm(hwnd, L"Rename tab", { { L"Name", wide(target.record.tabName), label(record), kMaxTabName } }, L"Rename", L"Leave it empty for the page’s title.");
    auto* tab = findTab(id);
    if (!answer || !tab) return;
    setTabName(*tab, CleanTabName(utf8(answer->front())));
}

void Window::setTabName(Tab& target, const std::string& name)
{
    if (name == target.record.tabName) return;
    changing("Rename tab");
    target.record.tabName = name;
    target.changed();
    layout();
    invalidate();
    if (!privateMode) app.schedule();
}

void Window::chooseTabIcon(Tab& target)
{
    // The other desktops' choice.
    static const std::vector<std::pair<std::wstring, std::wstring>> choices {
        { L"\U0001F4CC", L"Pin" }, { L"\u2B50", L"Star" }, { L"\u2764\uFE0F", L"Heart" }, { L"\u2705", L"Done" }, { L"\U0001F525", L"Fire" }, { L"\U0001F4A1", L"Idea" },
        { L"\U0001F4BC", L"Work" }, { L"\U0001F3E0", L"Home" }, { L"\U0001F4DA", L"Books" }, { L"\U0001F4DD", L"Notes" }, { L"\U0001F4C5", L"Calendar" }, { L"\U0001F4AC", L"Chat" },
        { L"\U0001F6D2", L"Shopping" }, { L"\u2708\uFE0F", L"Travel" }, { L"\U0001F3B5", L"Music" }, { L"\U0001F3AC", L"Film" }, { L"\U0001F3AE", L"Games" }, { L"\U0001F41B", L"Bug" },
    };
    const auto id = target.id;
    FormField field { L"Icon", wide(target.record.tabIcon), L"The site’s icon", kMaxTabIcon };
    field.choices = choices;
    auto answer = askForm(hwnd, L"Change tab icon", { field }, L"Change",
        L"An emoji, or one or two letters. Win+period has all emoji. Leave it empty for the site’s icon.");
    auto* tab = findTab(id);
    if (!answer || !tab) return;
    const auto icon = CleanTabIcon(utf8(answer->front()));
    if (icon == tab->record.tabIcon) return;
    changing("Change tab icon");
    tab->record.tabIcon = icon;
    invalidate();
    if (!privateMode) app.schedule();
}

void Window::tidyTabs()
{
    std::vector<TidyTab> loose;
    for (const auto& item : tabs) {
        // A group is in one space.
        if (!inStrip(*item)) continue;
        const auto* entry = strip.Find(item->id);
        loose.push_back({ item->id, item->record.url, item->record.title, entry->group,
            entry->pinned || tilingOf(item->id) || item->audible || item->captureKinds() });
    }
    std::vector<std::string> colors;
    for (const auto& group : strip.groups) colors.push_back(group.color);
    const auto plan = PlanTidy(loose, colors);
    if (plan.empty()) {
        showToast(L"No loose tabs of the same site to group.");
        return;
    }
    changing("Tidy tabs");
    size_t moved = 0;
    for (const auto& group : plan) {
        const auto made = strip.AddToGroup(group.tabs, group.id, group.name, group.color);
        moved += group.tabs.size();
        // The current tab does not vanish into a collapsed group.
        if (tab() && strip.Find(tab()->id)->group == made) strip.SetCollapsed(made, false);
    }
    follow();
    auto count = [](size_t n, const wchar_t* one, const wchar_t* many) { return std::to_wstring(n) + L" " + (n == 1 ? one : many); };
    showToast(L"Put " + count(moved, L"tab", L"tabs") + L" into " + count(plan.size(), L"group", L"groups") + L".", L"Undo", [this] { undoTabs(false); });
}

void Window::separateFromPin(Tab& target)
{
    if (target.pinTarget.empty() || target.record.url == target.pinTarget) return;
    target.sessionChanged |= !!target.page;
    target.keepSession();
    auto page = target.record;
    page.tabName.clear();
    page.tabIcon.clear();
    const auto id = target.id;
    changing("Separate from pin");
    open(std::move(page), true, nullptr, target.offTheRecord ? &target : nullptr, target.container);
    tab()->placed = true;
    strip.Move(tab()->id, strip.PinnedCount());
    if (auto* pinned = findTab(id)) unloadPinned(*pinned, true);
    follow();
}

// ---- Groups ----

void Window::group(Tab& target, int64_t to, int64_t parent)
{
    const auto name = to || (!privateMode && target.unrecorded()) ? std::string() : SuggestGroupName({ { target.id, target.record.url, target.record.title } });
    changing("Group tab");
    const auto made = strip.AddToGroup({ target.id }, to, name, {}, parent);
    follow();
    if (!to) nameGroup(made);
}

std::wstring Window::groupName(int64_t id) const
{
    const auto title = strip.FullTitle(id);
    return title.empty() ? L"Unnamed group" : wide(title);
}

std::wstring Window::folderName(int64_t id) const
{
    const auto* folder = strip.FindFolder(id);
    return !folder || folder->title.empty() ? L"Folder" : wide(folder->title);
}

void Window::nameFolder(int64_t id)
{
    const auto* folder = strip.FindFolder(id);
    if (!folder) return;
    auto answer = askForm(hwnd, L"Name folder", { { L"Name", wide(folder->title), L"Folder", kMaxTabName } }, L"Save");
    if (!answer || !strip.FindFolder(id)) return;
    const auto name = CleanTabName(utf8(answer->front()));
    if (name == strip.FindFolder(id)->title) return;
    changing("Name folder");
    strip.SetFolderTitle(id, name);
    follow();
}

// 0: a new one, which gets its name at once.
void Window::putInFolder(Tab& target, int64_t folder)
{
    auto next = strip;
    const auto made = next.PutInFolder(target.id, folder);
    if (!made || next == strip) return;
    changing("Move to folder");
    strip = std::move(next);
    follow();
    if (!folder) nameFolder(made);
}

void Window::nameGroup(int64_t id)
{
    const auto* group = strip.FindGroup(id);
    if (!group) return;
    auto answer = askForm(hwnd, L"Name group", { { L"Name", wide(group->title), L"Group name", kMaxTabName } }, L"Save");
    if (!answer || !strip.FindGroup(id)) return;
    const auto name = CleanTabName(utf8(answer->front()));
    if (name == strip.FindGroup(id)->title) return;
    changing("Name group");
    strip.SetTitle(id, name);
    follow();
}

// The selected tab stays in sight below the header of a closed group.
void Window::collapse(int64_t id, bool on)
{
    if (!strip.SetCollapsed(id, on)) return;
    follow();
    accessCollapsed(id, on);
}

void Window::duplicate(Tab& target, bool show)
{
    target.sessionChanged |= !!target.page;
    target.keepSession();
    const auto id = target.id;
    auto copy = target.record;
    if (auto* made = open(std::move(copy), show, nullptr, findTab(id))) made->placed = true;
}

// Back, Forward or Reload with the middle button or Ctrl (#1370): the page in
// a tab beside this one.
bool Window::openBeside(unsigned button, bool show)
{
    auto* from = tab();
    if (!from || (button != Back && button != Forward && button != Reload)) return false;
    if (button == Reload) {
        if (from->loading || from->record.url.empty()) return false; // it is Stop
        duplicate(*from, show);
        return true;
    }
    PageRecord page;
    if (button == Back && from->coversPage()) page.url = from->arrivedURL();
    else if (const auto item = from->page ? WKBackForwardListGetItemAtIndex(WKPageGetBackForwardList(from->page), button == Back ? -1 : 1) : nullptr) {
        page.url = app.bookmarkPages->address(urlString(adopt(WKBackForwardListItemCopyURL(item)).get()));
        page.title = utf8(string(adopt(WKBackForwardListItemCopyTitle(item)).get()));
    }
    if (!page.url.empty()) open(std::move(page), show, nullptr, from);
    return true;
}

void Window::moveBy(Tab& target, int by)
{
    if (!pinAt(target.id).empty()) {
        // Among the profile's pins, in every window.
        if (!mayPin(target)) return;
        changing("Move pin");
        changePins([&](auto& pins, const auto& spaces) {
            int left = std::abs(by);
            while (left && ShiftPin(pins, spaces, target.pin, by > 0)) --left;
            return left != std::abs(by);
        });
        app.pinsChanged();
        return;
    }
    // Past its neighbour in the strip, over the tabs of other spaces between.
    const auto shown = stripTabs();
    const auto at = std::ranges::find(shown, &target) - shown.begin() + by;
    if (at < 0 || at >= std::ssize(shown) || strip.Find(shown[size_t(at)]->id)->pinned != strip.Find(target.id)->pinned) return;
    auto next = strip;
    if (!next.Move(target.id, strip.Index(shown[size_t(at)]->id))) return;
    changing("Move tab");
    strip = std::move(next);
    follow();
}

void Window::mute(Tab& target, bool on)
{
    target.muted = on;
    target.mutedBySite = false; // The callers for a site say so after.
    target.applyMuted();
    layout();
    invalidate();
}

// Mute Site (#730): the sites whose sound is off in every tab. A private
// page's site is never written down.
bool Window::canMuteSite(const Tab& target) const { return !target.unrecorded() && !MuteSiteName(target.record.url).empty(); }

void Window::muteSite(Tab& target)
{
    if (!canMuteSite(target)) return;
    const auto url = target.record.url;
    const auto site = MuteSiteName(url);
    const bool on = !SiteMuted(app.profile.mutedSites, url);
    app.setSiteMuted(url, on);
    showToast((on ? L"Muted " : L"Unmuted ") + wide(site) + (on ? L" in every tab." : L"."));
}

void Application::setSiteMuted(const std::string& url, bool on)
{
    if (!SetSiteMuted(profile.mutedSites, url, on)) return;
    const auto site = MuteSiteName(url);
    for (const auto& window : windows) {
        if (window->privateMode) continue;
        for (const auto& tab : window->tabs) {
            if (tab->unrecorded() || MuteSiteName(tab->record.url) != site) continue;
            tab->muteSite = site;
            window->mute(*tab, on);
            tab->mutedBySite = on;
        }
    }
    schedule();
}

// Once for each site a tab goes to: a tab the person unmuted there stays so
// until it leaves.
void Tab::applySiteMute()
{
    if (unrecorded()) return;
    auto site = MuteSiteName(record.url);
    if (site == muteSite) return;
    muteSite = std::move(site);
    const bool on = SiteMuted(window.app.profile.mutedSites, record.url);
    if (on && !muted) {
        window.mute(*this, true);
        mutedBySite = true;
    } else if (!on && std::exchange(mutedBySite, false)) window.mute(*this, false);
}

// One rule for every address that is copied or sent (#822).
std::string Window::copied(const std::string& url) const
{
    return linkprivacy::CopiedAddress(&linkRules(), url, app.profile.removeTrackingParameters, unrecorded());
}

void Window::copyAddress(Tab& target)
{
    const auto& url = target.record.url;
    const auto text = copied(url);
    copyText(hwnd, wide(text));
    if (text == url) return showToast(L"Copied the address.");
    showToast(L"Copied the address without tracking.", L"Copy original", [this, url] { copyText(hwnd, wide(url)); });
}

// ---- Messages ----

void Window::showToast(const std::wstring& text, const std::wstring& button, std::function<void()> action)
{
    toast = text;
    toastButton = button;
    toastAction = std::move(action);
    SetTimer(hwnd, toastTimer, button.empty() ? 5000 : 20000, nullptr);
    layout();
    invalidate();
    announce(button.empty() ? text : text + L" " + button + L" is in the bar below the toolbar.");
}

void Window::hideToast()
{
    KillTimer(hwnd, toastTimer);
    if (toast.empty()) return;
    toast.clear();
    toastButton.clear();
    toastAction = {};
    layout();
    invalidate();
}

// ---- Menus ----

void Window::tabMenu(Tab& target, POINT screen)
{
    if (!pinAt(target.id).empty()) return pinMenu(target, screen);
    dismiss();
    const auto id = target.id;
    const auto entry = *strip.Find(id);
    const bool address = !target.record.url.empty() && target.record.url != "summit:home";
    const auto& profile = app.profile;
    const auto index = indexOf(id);
    // The menu's loop delivers messages: look the tab up again afterwards.
    auto on = [this, id](auto action) { return [this, id, action] { if (auto* chosen = findTab(id)) action(*chosen); }; };
    PopupMenu menu;
    menu.add(L"&New tab to the right", on([this](Tab& t) {
        const auto at = strip.Index(t.id) + 1;
        const auto group = strip.Find(t.id)->group;
        open();
        strip.Drop(tab()->id, at, group);
        follow();
    }));
    menu.separator();
    menu.add(keyed(L"&Reload", "reload"), on([](Tab& t) { t.reload(); }), target.page);
    if (target.offTheRecord) menu.add(L"End Off-the-Record &Visit", on([](Tab& t) { t.endVisit(); }));
    else if (!privateMode && webApp.empty()) menu.add(L"Reload Off the Record", on([](Tab& t) { if (t.canGoOffTheRecord()) t.visitOffTheRecord(t.record.url); }), target.canGoOffTheRecord());
    menu.add(L"&Duplicate", on([this](Tab& t) { duplicate(t); }), address);
    menu.add(L"Cop&y address", on([this](Tab& t) { copyAddress(t); }), address);
    if (address && copied(target.record.url) != target.record.url)
        menu.add(L"Copy original address", on([this](Tab& t) { copyText(hwnd, wide(t.record.url)); }));
    if (!target.unrecorded()) sendMenu(menu, *this, "Send to device", target.record.url, target.record.title);
    menu.add(target.muted ? L"Un&mute tab" : L"&Mute tab", on([this](Tab& t) { mute(t, !t.muted); }));
    if (canMuteSite(target)) menu.add(SiteMuted(profile.mutedSites, target.record.url) ? L"Unmute site" : L"Mute site", on([this](Tab& t) { muteSite(t); }));
    if (canMuteSite(target)) {
        auto media = menu.sub(L"Media that play by themselves");
        const auto answer = app.siteAutoplay(target.record.url);
        auto add = [&](const std::wstring& label, std::optional<bool> value) {
            media.add(label, on([this, value](Tab& t) { app.setSiteAutoplay(t.record.url, value); }), true, answer == value, true);
        };
        add(profile.autoplay == "allow" ? L"As in Settings (allow)" : profile.autoplay == "block" ? L"As in Settings (block)" : L"As in Settings (only without sound)", std::nullopt);
        add(L"Allow on this site", true);
        add(L"Block on this site", false);
    }
    menu.separator();
    menu.add(entry.pinned ? L"Un&pin tab" : L"&Pin tab", on([this, pinned = entry.pinned](Tab& t) { pin(t, !pinned); }), !pinsOn() || mayPin(target));
    if (pinsOn()) menu.add(L"Add to favorites", [this, id] { pinCommand({ .what = PinCommand::Do::Favorite, .tab = id }); }, mayPin(target));
    menu.add(L"Rename tab\tF2", on([this](Tab& t) { renameTab(t); }));
    menu.add(L"Change icon…", on([this](Tab& t) { chooseTabIcon(t); }));
    if (entry.pinned) {
        menu.add(L"&Edit pin…", on([this](Tab& t) { editPin(t); }));
        menu.add(L"Separate from p&in", on([this](Tab& t) { separateFromPin(t); }), !target.pinTarget.empty() && target.pinTarget != target.record.url);
        const auto host = AddressHost(target.pinTarget.empty() ? target.record.url : target.pinTarget);
        menu.add(L"Show unre&ad count", [this, host] {
            auto& off = app.profile.tabPreferences.unreadBadgesOff;
            if (!off.erase(host)) off.insert(host);
            invalidate();
            app.schedule();
        }, !host.empty() && profile.tabPreferences.unreadBadges, !profile.tabPreferences.unreadBadgesOff.contains(host));
        auto folders = menu.sub(L"Move to &folder");
        folders.add(L"&New folder…", on([this](Tab& t) { putInFolder(t, 0); }));
        std::vector<int64_t> others;
        for (const auto& other : strip.folders) if (other.id != entry.folder && !shownMembers(other.id).empty()) others.push_back(other.id);
        if (!others.empty()) folders.separator();
        for (auto other : others) folders.add(PopupMenu::plain(folderName(other)), on([this, other](Tab& t) { putInFolder(t, other); }));
        if (entry.folder) {
            menu.add(L"Name folder…", [this, folder = entry.folder] { nameFolder(folder); });
            menu.add(L"Remove from folder", on([this](Tab& t) {
                changing("Remove from folder");
                strip.TakeFromFolder(t.id);
                follow();
            }));
        }
    } else {
        auto groups = menu.sub(L"&Add to group");
        groups.add(L"&New group…", on([this](Tab& t) { group(t); }));
        if (entry.group && strip.Path(entry.group).size() < size_t(summit::groups::kMaxDepth))
            groups.add(L"New group &inside this one…", on([this, parent = entry.group](Tab& t) { group(t, 0, parent); }));
        std::vector<int64_t> others;
        for (const auto& other : strip.groups) if (other.id != entry.group && !shownMembers(other.id).empty()) others.push_back(other.id);
        if (!others.empty()) groups.separator();
        for (auto other : others) groups.add(PopupMenu::plain(groupName(other)), on([this, other](Tab& t) { group(t, other); }));
        menu.add(L"Remove &from group", on([this](Tab& t) {
            changing("Ungroup tab");
            strip.Ungroup({ t.id });
            follow();
        }), entry.group);
    }
    if (app.containers) app.containers->tabMenu(menu, target);
    if (tilingOf(id)) {
        auto split = menu.sub(L"Split &view");
        splitMenu(split, target);
    } else splitMenu(menu, target);
    menu.separator();
    menu.add(L"Tidy tabs", [this] { tidyTabs(); }, tabs.size() > 1);
    auto order = menu.sub(L"&Sort tabs");
    order.add(L"By &site", [this] { sort(TabSort::Site); }, tabs.size() > 1);
    order.add(L"By &title", [this] { sort(TabSort::Title); }, tabs.size() > 1);
    moveMenu(menu, target);
    menu.add(L"Show tab details", on([this](Tab& t) { showDetails(t); }), !fullscreen);
    menu.add(L"&Unload tab", on([this](Tab& t) {
        app.unloadByUser({ t.id }, hwnd);
    }), target.page && !onScreen(target));
    menu.add(L"Unload o&ther tabs", on([this](Tab& t) { unloadOthers(t); }), tabs.size() > 1);
    menu.separator();
    menu.add(keyed(L"&Close tab", "close-tab"), on([this](Tab& t) { closeByUser(&t); }));
    // Pinned tabs stay.
    std::vector<int64_t> others, left, right;
    for (size_t i = 0; i < strip.tabs.size(); ++i) {
        const auto& other = strip.tabs[i];
        if (other.id == id || other.pinned || !inStrip(*findTab(other.id))) continue;
        others.push_back(other.id);
        (i < index ? left : right).push_back(other.id);
    }
    menu.add(L"Close ot&her tabs", [this, others, id] { selectTab(id); closeTogether(others, {}); }, !others.empty());
    menu.add(vertical() ? L"Close tabs a&bove" : L"Close tabs to the &left", [this, left] { closeTogether(left, {}); }, !left.empty());
    menu.add(vertical() ? L"Close tabs be&low" : L"Close tabs to the ri&ght", [this, right] { closeTogether(right, {}); }, !right.empty());
    menu.add(L"Close duplicate tabs", [this] { closeDuplicates(); }, tabs.size() > 1);
    menu.add(keyed(L"Re&open closed tab", "reopen-closed-tab"), [this] { command(UndoClose); }, !privateMode && !app.closedID().empty());
    if (changes.CanUndo()) menu.add(L"Undo: " + wide(changes.UndoName()) + L"\tCtrl+Z", [this] { undoTabs(false); });
    if (changes.CanRedo()) menu.add(L"Redo: " + wide(changes.RedoName()) + L"\tCtrl+Shift+Z", [this] { undoTabs(true); });
    menu.show(hwnd, screen);
}

void Window::groupMenu(int64_t id, POINT screen)
{
    dismiss();
    const auto* group = strip.FindGroup(id);
    if (!group) return;
    PopupMenu menu;
    menu.add(L"&Name group…", [this, id] { nameGroup(id); });
    auto colors = menu.sub(L"&Color");
    for (const auto& color : GroupColors())
        colors.add(wide(color.label), [this, id, name = std::string(color.name)] {
            changing("Color group");
            strip.SetColor(id, name);
            follow();
        }, true, group->color == color.name, true);
    menu.add(group->collapsed ? L"&Expand" : L"C&ollapse", [this, id, on = !group->collapsed] { collapse(id, on); });
    const auto own = std::ranges::count(strip.tabs, id, &TabStrip::Tab::group);
    auto order = menu.sub(L"&Sort tabs", own > 1);
    for (const auto by : { TabSort::Site, TabSort::Title })
        order.add(by == TabSort::Site ? L"By &site" : L"By &title", [this, id, by] {
            auto next = strip;
            if (!next.SortGroup(id, hygieneTabs(), by)) return;
            changing("Sort group");
            strip = std::move(next);
            follow();
        });
    auto put = [this, id](int64_t to) {
        return [this, id, to] {
            auto next = strip;
            if (!next.PutGroup(id, to)) return;
            changing(to ? "Move group" : "Move group out");
            strip = std::move(next);
            follow();
        };
    };
    std::vector<int64_t> places;
    for (const auto& other : strip.groups) if (strip.CanPutGroup(id, other.id) && !shownMembers(other.id).empty()) places.push_back(other.id);
    auto into = menu.sub(L"&Move group into", group->parent || !places.empty());
    if (group->parent) into.add(L"&Top level", put(0));
    if (group->parent && !places.empty()) into.separator();
    for (auto to : places) into.add(PopupMenu::plain(groupName(to)), put(to));
    menu.separator();
    menu.add(L"New &tab in group", [this, id] {
        const auto members = strip.Members(id);
        if (members.empty()) return;
        strip.SetCollapsed(id, false);
        open();
        strip.Drop(tab()->id, strip.Index(members.back()) + 1, id);
        follow();
    });
    menu.add(L"Cop&y links", [this, id] {
        std::vector<PageRecord> pages;
        for (const auto member : strip.Members(id)) if (const auto* item = findTab(member); item && !item->lockedAway()) pages.push_back(item->answeredPage());
        const auto* named = strip.FindGroup(id);
        copyLinks(TabLinks(pages, named ? named->title : std::string()));
    });
    menu.add(L"&Ungroup", [this, id] {
        changing("Ungroup tabs");
        strip.Dissolve(id);
        follow();
    });
    menu.add(L"Un&load tabs", [this, id] { unloadGroup(id); }, std::ranges::any_of(strip.Members(id), [this](int64_t member) {
        auto* tab = findTab(member);
        return tab && tab->page && !onScreen(*tab);
    }));
    menu.add(L"&Close group", [this, id] { closeGroup(id); });
    menu.show(hwnd, screen);
}

void Window::folderMenu(int64_t id, POINT screen)
{
    dismiss();
    if (!strip.FindFolder(id)) return;
    PopupMenu menu;
    menu.add(L"&Show tabs", [this, id] { openPanel(-id, true); });
    menu.add(L"&Name folder…", [this, id] { nameFolder(id); });
    menu.add(L"&Remove folder", [this, id] {
        changing("Remove folder");
        strip.RemoveFolder(id);
        follow();
    });
    menu.show(hwnd, screen);
}

void Window::stripMenu(POINT screen)
{
    dismiss();
    PopupMenu menu;
    menu.add(keyed(L"New &tab", "new-tab"), [this] { command(NewTab); });
    if (app.containers && !privateMode) {
        auto inside = menu.sub(L"New container ta&b");
        app.containers->newTabMenu(inside, *this);
    }
    menu.add(keyed(L"&Reopen closed tab", "reopen-closed-tab"), [this] { command(UndoClose); }, !privateMode && !app.closedID().empty());
    menu.add(changes.CanUndo() ? L"&Undo: " + wide(changes.UndoName()) + L"\tCtrl+Z" : std::wstring(L"&Undo tab change"), [this] { undoTabs(false); }, changes.CanUndo());
    menu.add(changes.CanRedo() ? L"R&edo: " + wide(changes.RedoName()) + L"\tCtrl+Shift+Z" : std::wstring(L"R&edo tab change"), [this] { undoTabs(true); }, changes.CanRedo());
    menu.separator();
    menu.add(L"Close &duplicate tabs", [this] { closeDuplicates(); }, tabs.size() > 1);
    menu.add(L"Tid&y tabs", [this] { tidyTabs(); }, tabs.size() > 1);
    auto order = menu.sub(L"&Sort tabs");
    order.add(L"By &site", [this] { sort(TabSort::Site); }, tabs.size() > 1);
    order.add(L"By &title", [this] { sort(TabSort::Title); }, tabs.size() > 1);
    menu.separator();
    if (spacesOn()) {
        auto spaces = menu.sub(L"Spa&ces");
        spacesMenu(spaces);
        menu.add(L"&New space…", [this] { command(NewSpace); }, app.spaces().size() < kMaxSpaces);
        if (pinsOn()) menu.add(L"New &folder of pinned tabs…", [this] { newPinFolder({ .what = PinCommand::Do::NewFolder }); });
    }
    menu.add(L"&Vertical tabs", [this] { command(VerticalTabs); }, true, app.profile.verticalTabs);
    if (vertical()) menu.add(L"&Icons only", [this] { command(SidebarCollapse); }, true, app.profile.verticalTabsCollapsed);
    if (vertical()) {
        auto side = menu.sub(L"S&ide of the vertical tabs");
        side.add(L"&Left", [this] { setSideOnRight(false); }, true, !sideOnRight());
        side.add(L"&Right", [this] { setSideOnRight(true); }, true, sideOnRight());
    }
    if (!privateMode) menu.add(L"New &live folder…", [this] { command(NewLiveFolder); });
    menu.show(hwnd, screen);
}

void Window::itemMenu(int64_t key, POINT screen)
{
    if (pinItemMenu(key, screen)) return;
    if (key < 0 && strip.FindFolder(-key)) folderMenu(-key, screen);
    else if (key < 0) groupMenu(-key, screen);
    else if (auto* target = findTab(key)) tabMenu(*target, screen);
}
}
