// Tab names and icons (#712), Tidy Tabs and group names (#723), Undo Tab
// Change (#724) and the open tab that already shows a link (#731): what
// GNOME and KDE share. The rules are core/TabOrganizer.h's and
// core/ChangeStack.h's (docs/tabs-and-links.md).
#include "common/Browser.h"
#include "common/Pages.h"
#include "common/TabCards.h"

#include "core/TabOrganizer.h"

namespace summit::desktop {

namespace {
// Closed tabs a window keeps for Undo, and of how many the back/forward
// list too (Recently Closed keeps its own).
constexpr size_t kMaxGone = 400, kMaxGoneStates = 50;

std::string Count(size_t count, const char* one, const char* many)
{
    return std::to_string(count) + " " + (count == 1 ? one : many);
}
} // namespace

// ---------------------------------------------------------------- names (#712)

void Tab::setChosenIcon(const std::string& cleaned)
{
    fChosenIcon = cleaned;
    const auto& draw = Browser::shared().drawTabIcon;
    fDrawnIcon = cleaned.empty() || !draw ? Icon() : draw(cleaned);
}

void Window::renameTab(Tab& tab, const std::string& typed)
{
    const std::string name = summit::CleanTabName(typed);
    if (name == tab.fName)
        return;
    StripChange change(*this, "Rename Tab");
    tab.fName = name;
    fBrowser->changed(tab, TitleChanged);
    fBrowser->saveSoon();
}

void Window::setTabIcon(Tab& tab, const std::string& typed)
{
    const std::string icon = summit::CleanTabIcon(typed);
    if (icon == tab.fChosenIcon)
        return;
    StripChange change(*this, "Change Tab Icon");
    tab.setChosenIcon(icon);
    fBrowser->changed(tab, IconChanged);
    fBrowser->saveSoon();
}

summit::PageRecord Browser::closedPage(const Tab& tab) const
{
    summit::PageRecord page { tab.closedURL(), tab.fTitle };
    page.sessionState = tab.sessionState();
    page.tabName = tab.fName;
    page.tabIcon = tab.fChosenIcon;
    return page;
}

void Browser::restoreName(Tab& tab, const summit::PageRecord& page)
{
    if (page.tabName.empty() && page.tabIcon.empty())
        return;
    tab.fName = page.tabName;
    tab.setChosenIcon(page.tabIcon);
    changed(tab, TitleChanged | IconChanged);
}

// ---------------------------------------------------------------- Tidy Tabs (#723)

std::string Window::tidyTabs()
{
    std::vector<summit::TidyTab> tabs;
    for (const auto& tab : fTabs) {
        // The space on show (#685): a group is in one space.
        if (!inStrip(*tab))
            continue;
        const bool fixed = tab->fPinned || tab->fOtr || tilingOf(*tab) || tab->fPlayingAudio || tab->capturing();
        tabs.push_back({ static_cast<int64_t>(tab->fId), tab->fUrl, tab->fTitle, tab->fGroup, fixed });
    }
    std::vector<std::string> colors;
    for (const auto& group : fGroups)
        colors.push_back(group.color);
    const auto plan = summit::PlanTidy(tabs, colors);
    if (plan.empty())
        return "No loose tabs of the same site to group.";
    size_t moved = 0;
    {
        StripChange change(*this, "Tidy Tabs");
        for (const auto& group : plan) {
            std::vector<Tab*> joining;
            for (int64_t id : group.tabs)
                if (Tab* tab = find(static_cast<uint64_t>(id)))
                    joining.push_back(tab);
            const int64_t made = groupTabs(joining, group.id, group.name, group.color);
            if (!made)
                continue;
            moved += joining.size();
            // The selected tab does not vanish into a collapsed group.
            if (fSelected && fSelected->fGroup == made)
                for (int64_t each : summit::groups::Path(coreGroups(), made))
                    updateGroup(each, std::nullopt, std::nullopt, false);
        }
    }
    fUndo.clear();
    fOfferedSerial = fChangeSerial;
    if (fDelegate)
        fDelegate->offerUndoClose("Put " + Count(moved, "tab", "tabs") + " into " + Count(plan.size(), "group", "groups"));
    return {};
}

std::string Window::suggestedGroupName(int64_t id) const
{
    std::vector<summit::TidyTab> tabs;
    for (const auto& tab : fTabs)
        if (tab->fGroup == id && !tab->fOtr)
            tabs.push_back({ static_cast<int64_t>(tab->fId), tab->fUrl, tab->fTitle, id, false });
    return id && !tabs.empty() ? summit::SuggestGroupName(tabs) : std::string();
}

// ---------------------------------------------------------------- Undo Tab Change (#724)

StripChange::StripChange(Window& window, const std::string& what)
    : fWindow(window)
    , fQuiet(what.empty())
{
    if (fQuiet) {
        ++fWindow.fQuietChanges;
        return;
    }
    if (fWindow.fChangeDepth++ || !fWindow.recordsChanges())
        return;
    auto state = fWindow.stripState();
    if (fWindow.pinsOn())
        state.pins = fWindow.fPinChange = std::make_shared<summit::PinChange>();
    fWindow.fChanges.Changed(std::move(state), what, g_get_monotonic_time() / 1000);
    ++fWindow.fChangeSerial;
}

StripChange::~StripChange()
{
    if (fQuiet)
        --fWindow.fQuietChanges;
    else if (!--fWindow.fChangeDepth)
        fWindow.fPinChange.reset();
}

bool Window::recordsChanges() const
{
    return !fQuietChanges && !fApplyingChange && !fClosing && !fBrowser->fQuitting && fWebApp.empty();
}

Tab* Window::findKey(uint64_t key) const
{
    for (const auto& tab : fTabs)
        if (tab->fStripKey == key)
            return tab.get();
    return nullptr;
}

Window::StripState Window::stripState() const
{
    StripState state;
    state.tabs.reserve(fTabs.size());
    for (const auto& tab : fTabs)
        state.tabs.push_back({ tab->fStripKey, tab->fPinned, tab.get() == fSelected, tab->fGroup, tab->fPinFolder, tab->fPinTarget, tab->fPinTitle,
            tab->fPinID, tab->fName, tab->fChosenIcon, tab->fSpace });
    state.groups = fGroups;
    state.pinFolders = fPinFolders;
    for (const auto& [key, place] : fGone)
        state.closed.insert(key);
    return state;
}

void Window::keepGone(const Tab& tab, uint64_t closedSession)
{
    if (tab.fOtr || tab.fUrl.empty() || fClosing || fBrowser->fQuitting || (fQuietChanges && !fApplyingChange))
        return;
    ClosedPlace place;
    place.page = fBrowser->closedPage(tab);
    place.container = tab.fContainer;
    place.pinned = tab.fPinned;
    place.cleaned = fCleaning;
    place.awaitsAnswer = tab.fAwaitsAnswer;
    place.pinTarget = tab.fPinTarget;
    place.pinTitle = tab.fPinTitle;
    place.pinID = tab.fPinID;
    place.space = tab.fSpace;
    place.closedSession = closedSession;
    std::erase(fGoneOrder, tab.fStripKey);
    fGoneOrder.push_back(tab.fStripKey);
    fGone[tab.fStripKey] = std::move(place);
    if (fGoneOrder.size() > kMaxGoneStates)
        if (auto older = fGone.find(fGoneOrder[fGoneOrder.size() - kMaxGoneStates - 1]); older != fGone.end())
            older->second.page.sessionState.clear();
    while (fGoneOrder.size() > kMaxGone) {
        fGone.erase(fGoneOrder.front());
        fGoneOrder.pop_front();
    }
}

Tab* Window::reopenGone(uint64_t key)
{
    auto found = fGone.find(key);
    if (found == fGone.end())
        return nullptr;
    const ClosedPlace place = std::move(found->second);
    fGone.erase(found);
    std::erase(fGoneOrder, key);
    // A container that is gone took its pages with it (#634).
    if (place.container && !fBrowser->findContainer(place.container))
        return nullptr;
    Tab& tab = newTab(place.page.url, false, nullptr, 0, place.container, place.page.title, place.page.sessionState);
    tab.fStripKey = key;
    tab.fAwaitsAnswer = place.awaitsAnswer;
    // (A pin of the profile's that was removed since: an ordinary tab.)
    if (place.pinned && (!pinsOn() || (fBrowser->fProfile.pins.contains(place.pinID) && !tabOfPin(place.pinID)))) {
        fBrowser->markPinned(tab, true, place.pinTarget);
        tab.fPinTitle = place.pinTitle;
        tab.fPinID = place.pinID;
    }
    // In its space again (#685).
    const auto* pin = pinsOn() && tab.fPinned ? fBrowser->placeOfPin(tab.fPinID) : nullptr;
    if (const auto space = pin ? pin->space : summit::ResolveSpace(fBrowser->spaces(), place.space).id; spacesOn() && tab.fSpace != space) {
        tab.fSpace = space;
        stripChanged();
    }
    fBrowser->restoreName(tab, place.page);
    tab.fLastUsed = summit::TabUseNow();
    // Out of Recently Cleaned, or of the closed tabs, where the close put it.
    if (place.cleaned) {
        auto& cleaned = fBrowser->fProfile.recentlyCleaned;
        for (auto it = cleaned.rbegin(); it != cleaned.rend(); ++it)
            if (it->url == place.page.url && summit::ContainerOf(*it) == place.container) {
                cleaned.erase(std::next(it).base());
                break;
            }
        fBrowser->fPages->refresh(summit::kArchivePage);
    } else if (place.closedSession)
        fBrowser->takeClosed(place.closedSession);
    return &tab;
}

void Window::undoTabs()
{
    if (!fChanges.CanUndo() || fClosing)
        return;
    ++fChangeSerial;
    auto now = stripState();
    const auto pins = now.pins = std::make_shared<summit::PinChange>();
    if (auto state = fChanges.Undo(std::move(now))) {
        stepPins(*state, *pins, false);
        applyStrip(*state);
    }
}

void Window::takeBackTabDrag(uint64_t id)
{
    Tab* tab = find(id);
    if (!tab)
        return;
    // Its moves are one change (move()), if nothing came after them.
    if (fMovedKey == tab->fStripKey && fMoveSerial == fChangeSerial)
        undoTabs();
    fMovedKey = 0;
    if ((tab = find(id)))
        select(*tab);
}

void Window::redoTabs()
{
    if (!fChanges.CanRedo() || fClosing)
        return;
    ++fChangeSerial;
    auto now = stripState();
    const auto pins = now.pins = std::make_shared<summit::PinChange>();
    if (auto state = fChanges.Redo(std::move(now))) {
        stepPins(*state, *pins, true);
        applyStrip(*state);
    }
}

// The profile's pins as before the change (or after it, for Redo), where
// nobody changed them since; the other windows follow in applyStrip.
void Window::stepPins(const StripState& state, summit::PinChange& other, bool redo)
{
    if (!state.pins || !pinsOn())
        return;
    other = *state.pins;
    if (summit::StepPinChange(fBrowser->fProfile.pins, other, redo)) {
        fBrowser->placePins();
        fBrowser->saveSoon();
    }
}

void Window::dropTabChanges()
{
    fChanges.Clear();
    fGone.clear();
    fGoneOrder.clear();
    fUndo.clear();
    fOfferedSerial = 0;
}

void Browser::dropTabChanges()
{
    for (auto& window : fWindows)
        window->dropTabChanges();
    fTabCards->forget();
}

void Browser::addTabKeysScript(WebKitWebView* view)
{
    static constexpr char kWorld[] = "summit-tab-keys";
    // Last of the window's listeners, so that a page that uses the key
    // itself (a drawing program, a spreadsheet) keeps it: moved to the end
    // as each key press begins.
    static constexpr char kScript[] = R"JS((() => {
const other = ['button', 'checkbox', 'color', 'file', 'image', 'radio', 'range', 'reset', 'submit'];
const last = event => {
    if (!event.isTrusted || event.defaultPrevented || !event.ctrlKey || event.altKey || event.metaKey) return;
    const key = event.key.toLowerCase();
    if (key !== 'z' && !(key === 'y' && !event.shiftKey)) return;
    const target = event.composedPath()[0];
    if (target instanceof Element && (target.isContentEditable || target.localName === 'textarea' || target.localName === 'iframe'
        || (target.localName === 'input' && !other.includes(target.type)))) return;
    if (document.designMode === 'on') return;
    event.preventDefault();
    webkit.messageHandlers.summitTabKeys.postMessage(key === 'y' || event.shiftKey ? 'redo' : 'undo');
};
addEventListener('keydown', event => {
    if (!event.ctrlKey) return;
    removeEventListener('keydown', last);
    addEventListener('keydown', last);
}, true);
})())JS";
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager || g_object_get_data(G_OBJECT(manager), kWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kWorld, GINT_TO_POINTER(1));
    auto* script = webkit_user_script_new_for_world(kScript, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, kWorld, nullptr, nullptr);
    webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
    webkit_user_content_manager_register_script_message_handler(manager, "summitTabKeys", kWorld);
    g_signal_connect(manager, "script-message-received::summitTabKeys", G_CALLBACK(+[](WebKitUserContentManager* manager, JSCValue* value, Browser* self) {
        g_autofree char* what = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
        for (auto& window : self->fWindows) {
            auto* tab = window->selected();
            if (!what || !tab || !tab->fView || webkit_web_view_get_user_content_manager(tab->fView) != manager)
                continue;
            if (window->delegate() && !window->delegate()->windowIsActive())
                continue;
            !strcmp(what, "redo") ? window->redoTabs() : window->undoTabs();
            return;
        }
    }), this);
}

void Window::applyStrip(const StripState& state)
{
    StripChange quiet(*this, {});
    fApplyingChange = true;
    fGroupsBusy = true;
    // Closed then, open now (Redo of a close, Undo of nothing else): closed.
    std::vector<uint64_t> closing;
    for (const auto& tab : fTabs)
        if (state.closed.count(tab->fStripKey))
            closing.push_back(tab->fId);
    // Never the whole window: it would close with its Undo.
    if (!closing.empty() && closing.size() < fTabs.size())
        closeTabs(closing);
    for (const auto& group : state.groups) {
        auto found = std::find_if(fGroups.begin(), fGroups.end(), [&](const TabGroup& open) { return open.id == group.id; });
        if (found == fGroups.end())
            fGroups.push_back(group);
        else {
            found->title = group.title;
            found->color = group.color;
            found->parent = group.parent;
        }
    }
    // The folders as they were, and those that came with tabs of another window
    // since (Merge All Windows).
    auto folders = state.pinFolders;
    for (const auto& folder : fPinFolders) {
        const bool came = std::none_of(folders.begin(), folders.end(), [&](const auto& then) { return then.id == folder.id; })
            && std::any_of(fTabs.begin(), fTabs.end(), [&](const auto& tab) {
                   return tab->fPinFolder == folder.id
                       && std::none_of(state.tabs.begin(), state.tabs.end(), [&](const auto& entry) { return entry.key == tab->fStripKey; });
               });
        if (came)
            folders.push_back(folder);
    }
    fPinFolders = std::move(folders);
    Tab* show = nullptr;
    std::vector<Tab*> order;
    for (const auto& entry : state.tabs) {
        Tab* tab = findKey(entry.key);
        const bool reopened = !tab;
        if (!tab)
            tab = reopenGone(entry.key);
        if (!tab)
            continue; // closed by its page, or in another window
        // The profile's pins stay as they are now (#1030): the tab of one that
        // is gone, or that has another tab, is an ordinary one.
        const bool pinned = entry.pinned && (!pinsOn() || entry.pinID.empty() || tab->fPinID == entry.pinID
            || (fBrowser->fProfile.pins.contains(entry.pinID) && !tabOfPin(entry.pinID)));
        if (tab->fPinned != pinned || (pinned && tab->fPinID != entry.pinID)) {
            if (tab->fPinned == pinned)
                fBrowser->markPinned(*tab, false);
            fBrowser->markPinned(*tab, pinned, entry.pinTarget);
            tab->fPinTitle = pinned ? entry.pinTitle : std::string();
            tab->fPinID = pinned ? entry.pinID : std::string();
        }
        tab->fGroup = pinned ? 0 : entry.group;
        tab->fPinFolder = pinned ? entry.pinFolder : 0;
        // Its space then (#685), if there is still one of that id.
        if (const auto& space = summit::ResolveSpace(fBrowser->spaces(), entry.space).id;
            spacesOn() && summit::ResolveSpace(fBrowser->spaces(), tab->fSpace).id != space) {
            tab->fSpace = space;
            fStripChanged = true;
        }
        if (tab->fName != entry.name || tab->fChosenIcon != entry.icon) {
            tab->fName = entry.name;
            tab->setChosenIcon(entry.icon);
            fBrowser->changed(*tab, TitleChanged | IconChanged);
        }
        if (reopened && entry.selected)
            show = tab;
        order.push_back(tab);
    }
    std::vector<Tab*> now;
    for (const auto& tab : fTabs)
        now.push_back(tab.get());
    const auto saved = order;
    order = summit::OrderAfterUndo(now, saved);
    // A tab opened since goes behind the tabs of a group, not between them (#920).
    summit::KeepGroupsWhole(order, saved, [this](const Tab* tab) {
        int64_t outer = tab->fGroup;
        for (const auto* around = group(outer); around && around->parent; around = group(outer))
            outer = around->parent;
        return outer;
    });
    std::stable_partition(order.begin(), order.end(), [](Tab* tab) { return tab->fPinned; });
    applyOrder(order);
    if (fSelected)
        followTabToSpace(*fSelected);
    if (fStripChanged)
        stripChanged();
    fGroupsBusy = false;
    fApplyingChange = false;
    groupsChanged();
    refreshPins();
    fBrowser->pinsChanged();
    if (show)
        select(*show);
    // A selected tab in a collapsed group shows.
    if (fSelected)
        for (int64_t id : summit::groups::Path(coreGroups(), fSelected->fGroup))
            if (group(id)->collapsed)
                updateGroup(id, std::nullopt, std::nullopt, false);
    if (fDelegate)
        fDelegate->tabChangeUndone();
}

// ---------------------------------------------------------------- the open tab (#731)

bool Browser::switchToOpenTab(const std::string& url, uint32_t container, Tab* source)
{
    const auto mode = summit::ParseSwitchToOpen(fProfile.tabPreferences.switchToOpen);
    if (mode == summit::SwitchToOpen::Off || (source && (source->unrecorded() || !source->window().webApp().empty())))
        return false;
    auto entry = [](const Tab& tab, bool thisWindow) {
        return summit::LoadedTab { static_cast<int64_t>(tab.fId), tab.restorableURL(), tab.fContainer, thisWindow, tab.fLastUsed };
    };
    // A link to a place on the page itself stays on it.
    if (source && summit::FindOpenTab({ entry(*source, true) }, url, container, mode))
        return false;
    const Window* here = source ? &source->window() : fFocused && !fFocused->isPrivate() ? fFocused : nullptr;
    std::vector<summit::LoadedTab> tabs;
    for (const auto& window : fWindows) {
        if (window->isPrivate() || !window->webApp().empty())
            continue;
        for (const auto& tab : window->tabs())
            if (tab.get() != source && !tab->unrecorded() && mayShow(*tab))
                tabs.push_back(entry(*tab, window.get() == here));
    }
    const int64_t id = summit::FindOpenTab(tabs, url, container, mode);
    Tab* found = id ? findTab(static_cast<uint64_t>(id)) : nullptr;
    if (!found)
        return false;
    Window& window = found->window();
    if (const auto* parent = window.group(found->group()); parent && parent->collapsed)
        window.updateGroup(parent->id, std::nullopt, std::nullopt, false);
    window.select(*found);
    // To the link's place on the page.
    if (found->fUrl != url && url.find('#') != std::string::npos)
        navigate(*found, url);
    if (window.delegate() && (!source || &window != &source->window()))
        window.delegate()->presentWindow();
    return true;
}

Window* Browser::openFromOutside(const std::vector<std::string>& urls, bool routed)
{
    std::vector<std::string> here, opening;
    for (const auto& url : urls)
        if (!(routed && routeOutside(url)))
            here.push_back(url);
    if (!here.empty())
        openLastSessionFirst();
    for (const auto& url : here)
        if (!switchToOpenTab(url, 0, nullptr))
            opening.push_back(url);
    if (opening.empty())
        return fFocused;
    Window* target = outsideWindow();
    if (!target)
        return nullptr;
    for (size_t i = 0; i < opening.size(); ++i)
        target->newTab(opening[i], i == 0);
    if (target->delegate())
        target->delegate()->presentWindow();
    return target;
}

} // namespace summit::desktop
