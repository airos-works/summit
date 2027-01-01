// Tab hygiene (#632, #633, #645): pinned tabs that hold their place (close
// unloads and resets, Edit Pin…, Separate from Pin, unread counts), faded
// unloaded tabs, closing long-unused and duplicate tabs, sorting, more tab
// menu actions, the Undo notice, Recently Cleaned, opening tabs next to the
// current one and back to the opener, and the link preview's click and
// Split. The rules are src/core/TabHygiene's; docs/browser-ui.md.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "FaviconCache.h"
#include "FeatureMessages.h"
#include "LinkPrivacyService.h"
#include "Messages.h"
#include "NoticeBar.h"
#include "SharedProfile.h"
#include "SourceView.h"
#include "core/Address.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <LayoutItem.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <StringView.h>
#include <TextControl.h>
#include <WebKit/WebKitView.h>

namespace summit {
namespace {
BMessage* Hygiene(const char* action, int64 id = 0)
{
    auto* message = new BMessage(kTabHygiene);
    message->AddString("action", action);
    if (id) message->AddInt64("id", id);
    return message;
}

// Edit Pin…: the pin's own name and its page; the answer goes to the
// window as kTabHygiene "pin-edited".
class EditPinWindow final : public BWindow {
public:
    EditPinWindow(BWindow* owner, int64 tab, const std::string& title, const std::string& url)
        : BWindow(BRect(0, 0, 420, 100), "Edit pin", B_MODAL_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
            B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fOwner(owner), fTab(tab)
    {
        AddToSubset(owner);
        fTitle = new BTextControl("title", "Name:", title.c_str(), nullptr);
        fURL = new BTextControl("url", "Address:", url.c_str(), nullptr);
        fProblem = new BStringView("problem", "");
        fProblem->SetHighUIColor(B_FAILURE_COLOR);
        auto* done = new BButton("done", "Save", new BMessage('done'));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
                .AddTextControl(fTitle, 0, 0)
                .AddTextControl(fURL, 0, 1)
            .End()
            .Add(fProblem)
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(done)
            .End();
        // Room for an address: the fields' own layout items.
        for (auto* field : { fTitle, fURL }) field->CreateTextViewLayoutItem()->SetExplicitMinSize(BSize(be_plain_font->StringWidth("m") * 30, B_SIZE_UNSET));
        SetDefaultButton(done);
        fTitle->MakeFocus();
        fTitle->TextView()->SelectAll();
        CenterIn(owner->Frame());
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what != 'done') { BWindow::MessageReceived(message); return; }
        const auto url = WebActionURL(fURL->Text());
        if (url.empty()) {
            fProblem->SetText("Enter a web address (https://…).");
            fURL->MakeFocus();
            return;
        }
        BMessage edited(kTabHygiene);
        edited.AddString("action", "pin-edited");
        edited.AddInt64("id", fTab);
        edited.AddString("title", Trim(fTitle->Text()).c_str());
        edited.AddString("url", url.c_str());
        BMessenger(fOwner).SendMessage(&edited);
        Quit();
    }
private:
    BWindow* fOwner;
    int64 fTab;
    BTextControl* fTitle;
    BTextControl* fURL;
    BStringView* fProblem;
};

std::string UnusedLabel(int hours)
{
    if (hours < 24) return std::to_string(hours) + " hours";
    if (hours == 24) return "a day";
    return std::to_string(hours / 24) + " days";
}

// The site a pin's unread count is turned off for.
std::string UnreadSite(const std::string& pinTarget, const std::string& url)
{
    return AddressHost(pinTarget.empty() ? url : pinTarget);
}

// A menu row: the title, or the address, at most 70 characters.
std::string ShortTitle(const std::string& title, const std::string& url)
{
    std::string label = title.empty() ? url : title;
    if (label.size() > 70) {
        size_t cut = 70;
        while (cut && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;
        label = label.substr(0, cut) + "…";
    }
    return label;
}
}

void BrowserWindow::ReadTabPreferences()
{
    fTabPrefs = fShared->Read([](const Profile& profile) { return profile.tabPreferences; });
    PublishSharedTabs();
    ReadMousePreferences();
    ReadPageToolPreferences();
    PublishOpenTabs();
    if (fTabStrip) fTabStrip->SetHoverCards(fTabPrefs.hoverCards);
    if (!fTabPrefs.hoverCards) CloseTabCard();
    if (!WantsTabPictures()) ForgetTabPictures();
}

uint32 BrowserWindow::PreviewModifiers() const
{
    if (fPopup || !fWebApp.empty() || fExtensionPopup) return 0;
    switch (ParsePreviewClick(fTabPrefs.linkPreviewClick)) {
    case PreviewClick::Shift: return B_SHIFT_KEY;
    case PreviewClick::Alt: return B_OPTION_KEY;
    case PreviewClick::Off: break;
    }
    return 0;
}

std::shared_ptr<const BBitmap> BrowserWindow::TabListIcon(const Tab& tab)
{
    // Its own icon (#712).
    if (!tab.icon.empty())
        if (auto mark = MarkIcon(tab.icon)) return tab.deferredURL.empty() ? mark : FadedIcon(mark);
    if (tab.errorView) return nullptr;
    auto icon = fFavicons->Icon(tab.url);
    return !icon || tab.deferredURL.empty() ? icon : FadedIcon(icon);
}

std::shared_ptr<const BBitmap> BrowserWindow::FadedIcon(const std::shared_ptr<const BBitmap>& icon)
{
    auto& entry = fFadedIcons[icon.get()];
    if (entry.first.lock() != icon || !entry.second) entry = { icon, MakeFadedIcon(*icon) };
    auto faded = entry.second ? entry.second : icon;
    if (fFadedIcons.size() > 256)
        std::erase_if(fFadedIcons, [](const auto& item) { return item.second.first.expired(); });
    return faded;
}

std::string BrowserWindow::TabListTitle(const Tab& tab) const
{
    if (!tab.name.empty()) return tab.name;
    const std::string& shown = tab.ShownTitle();
    if (!tab.pinned || &shown != &tab.title) return shown;
    if (!tab.pinTitle.empty()) return tab.pinTitle;
    if (!fTabPrefs.unreadBadges || fTabPrefs.unreadBadgesOff.contains(UnreadSite(tab.pinTarget, tab.url))) return shown;
    return ParseUnreadTitle(tab.title).title;
}

void BrowserWindow::DecorateTabLabel(StripTab& label, const Tab& tab)
{
    label.unloaded = !tab.deferredURL.empty();
    label.icon = TabListIcon(tab);
    label.title = TabListTitle(tab);
    if (tab.pinned && fTabPrefs.unreadBadges && !fTabPrefs.unreadBadgesOff.contains(UnreadSite(tab.pinTarget, tab.url)))
        label.unread = ParseUnreadTitle(tab.title).count;
    // #645, #632: the engine hands such link clicks to LinkOpenRequested.
    if (tab.view) tab.view->SetLinkOpenRules(PreviewModifiers(), tab.pinned && !tab.offTheRecord && !fPrivate);
}

std::vector<HygieneTab> BrowserWindow::HygieneTabs() const
{
    std::vector<HygieneTab> tabs;
    for (const auto& tab : fTabs) {
        HygieneTab entry;
        entry.record = MayRecord(tab);
        entry.id = tab.id;
        entry.url = tab.url;
        entry.title = TabListTitle(tab);
        entry.lastUsed = tab.lastUsed;
        entry.pinned = tab.pinned;
        entry.space = ResolveSpace(fSpaceList, tab.space).id;
        entry.container = tab.container;
        entry.group = tab.group;
        entry.grouped = tab.group != 0;
        if (const auto* tiling = TilingOf(tab.id)) {
            entry.tiled = true;
            entry.tiling = tiling->id;
        }
        entry.audible = tab.playingAudio;
        entry.capturing = tab.capturingCamera || tab.capturingMicrophone || tab.capturingScreen;
        // On screen, or busy closing, hidden by an extension or an
        // off-the-record visit's: never closed by these commands.
        entry.shown = TabOnScreen(tab.id) || tab.id == fPreview.source || tab.hidden || tab.offTheRecord
            || tab.closeQueued || tab.closeRequested || tab.closeApproved;
        tabs.push_back(std::move(entry));
    }
    return tabs;
}

void BrowserWindow::UserCloseTab(int64 id)
{
    auto* tab = FindTabByID(id);
    // A pin without a tab has nothing to close; Unpin tab removes it.
    if (!tab && std::any_of(fUnusedPins.begin(), fUnusedPins.end(), [&](const Tab& pin) { return pin.id == id; })) {
        fStatus->SetText("This pinned tab is not open.");
        if (fMobile) MobileToast(fStatus->Text());
        return;
    }
    if (!tab || id == fPreview.page) { CloseTab(id); return; }
    const bool pinned = tab->pinned && !tab->offTheRecord;
    const auto action = DecideTabClose(pinned, ParsePinnedClose(fTabPrefs.pinnedClose), !tab->deferredURL.empty(),
        tab->pinTarget.empty() || tab->url == tab->pinTarget);
    if (action == CloseAction::Close || !ResetPinnedTab(id, action)) CloseTab(id);
}

bool BrowserWindow::ResetPinnedTab(int64 id, CloseAction action)
{
    auto* tab = FindTabByID(id);
    if (!tab || !tab->pinned) return false;
    // A pinned tile leaves its tiling; a tab on screen makes way first.
    if (TilingOf(id)) UntileTab(id);
    if (TabOnScreen(id)) {
        size_t index = 0;
        while (index < fTabs.size() && fTabs[index].id != id) ++index;
        int64 next = 0;
        // With the profile's pins (#1030) one that is shown here first.
        if (PinsOn()) {
            for (size_t i = index + 1; i < fTabs.size() && !next; ++i) if (InStrip(fTabs[i])) next = fTabs[i].id;
            for (size_t i = index; i-- > 0 && !next;) if (InStrip(fTabs[i])) next = fTabs[i].id;
            if (!next && PinToSelect(tab->pinID) != id) next = PinToSelect(tab->pinID);
        }
        for (size_t i = index + 1; i < fTabs.size() && !next; ++i) if (!fTabs[i].hidden) next = fTabs[i].id;
        for (size_t i = index; i-- > 0 && !next;) if (!fTabs[i].hidden) next = fTabs[i].id;
        if (next) SelectTab(next);
        else CreateTab(NewTabAddress(), true);
    }
    tab = FindTabByID(id);
    if (!tab) return true;
    const bool wasLoaded = tab->deferredURL.empty();
    const auto error = DiscardTab(id, true);
    tab = FindTabByID(id);
    if (!tab) return true;
    const std::string target = tab->pinTarget;
    if (action == CloseAction::Reset && !target.empty() && tab->url != target) {
        if (!error.empty()) {
            // It could not be unloaded (Developer Tools, an error page...):
            // it goes back to its page loaded.
            if (tab->view && PrepareTabNavigation(*tab)) LoadIn(*tab, target);
        } else {
            // As a pin just opened: its page, no back list.
            tab->sessionState.clear();
            tab->url = tab->answeredURL = target;
            tab->title = tab->pinTitle.empty() ? DisplayAddress(AddressHost(target)) : tab->pinTitle;
            tab->deferredURL = LoadableURL(target);
            fWebKitContext->SetBrowserTabDiscarded(tab->view, true, tab->url.c_str(), tab->title.c_str());
        }
    }
    if (wasLoaded && error.empty()) fStatus->SetText("Pinned tab unloaded.");
    RefreshChrome();
    SaveSession();
    return true;
}

void BrowserWindow::SeparateFromPin(int64 id)
{
    auto* tab = FindTabByID(id);
    if (!tab || !tab->pinned || tab->pinTarget.empty() || tab->url == tab->pinTarget) return;
    // The page as it is, its back list too, in a tab of its own after the pins.
    UpdateSessionState(*tab);
    const std::string url = tab->url;
    const uint32 container = tab->container;
    fRestoringState = tab->sessionState;
    size_t pinned = 0;
    for (const auto& candidate : fTabs) if (candidate.pinned) ++pinned;
    const int64 before = fNextID;
    CreateTab(url, true, nullptr, int32(pinned), 0, 0, 0, container);
    if (fNextID == before) return;
    ResetPinnedTab(id, CloseAction::Reset);
}

void BrowserWindow::ShowEditPin(int64 id)
{
    const auto* tab = FindTabByID(id);
    if (!tab || !tab->pinned || tab->offTheRecord) return;
    const std::string title = tab->pinTitle.empty() ? TabListTitle(*tab) : tab->pinTitle;
    (new EditPinWindow(this, id, title, tab->pinTarget.empty() ? tab->url : tab->pinTarget))->Show();
}

void BrowserWindow::AddTabHygieneItems(BMenu* menu, int64 id)
{
    const auto* clicked = FindTabByID(id);
    if (!clicked || !clicked->pinned || clicked->offTheRecord) return;
    menu->AddItem(new BMenuItem("Edit pin…", Hygiene("edit-pin", id)));
    if (!clicked->pinTarget.empty() && clicked->url != clicked->pinTarget && !WebActionURL(clicked->url).empty())
        menu->AddItem(new BMenuItem("Separate from pin", Hygiene("separate-pin", id)));
    if (fTabPrefs.unreadBadges && !UnreadSite(clicked->pinTarget, clicked->url).empty()) {
        auto* unread = new BMenuItem("Show unread count", Hygiene("unread", id));
        unread->SetMarked(!fTabPrefs.unreadBadgesOff.contains(UnreadSite(clicked->pinTarget, clicked->url)));
        menu->AddItem(unread);
    }
}

void BrowserWindow::ShowStripMenu(BPoint where)
{
    if (IsClosing()) return;
    auto* menu = new CancellableMenu("tab-strip", fMenusCancelled);
    menu->AddItem(new BMenuItem("New tab", new BMessage(kNewTab)));
    if (PinsOn()) {
        auto* folder = new BMessage(kPinCommand);
        folder->AddString("action", "make");
        menu->AddItem(new BMenuItem("New folder of pinned tabs…", folder));
    }
    menu->AddSeparatorItem();
    auto* duplicates = new BMenuItem("Close duplicate tabs", Hygiene("close-duplicates"));
    duplicates->SetEnabled(!DuplicateTabs(HygieneTabs()).empty());
    menu->AddItem(duplicates);
    auto* sort = new BMenu("Sort tabs");
    sort->AddItem(new BMenuItem("By site", Hygiene("sort-site")));
    sort->AddItem(new BMenuItem("By title", Hygiene("sort-title")));
    sort->SetTargetForItems(this);
    menu->AddItem(new BMenuItem(sort));
    menu->AddItem(new BMenuItem("Unload other tabs", Hygiene("unload-others", SelectedTabID())));
    AddTidyItem(menu);
    AddTabChangeItems(menu, true);
    menu->AddSeparatorItem();
    if (fTabStrip->Vertical()) {
        auto* sides = new BMenu("Side of the sidebar");
        sides->SetRadioMode(true);
        for (const auto& [label, side] : { std::pair("Left", "left"), std::pair("Right", "right") }) {
            auto* move = new BMessage(kSidebarSide);
            move->AddString("side", side);
            auto* item = new BMenuItem(label, move);
            item->SetMarked(fSidebarRight == !std::strcmp(side, "right"));
            sides->AddItem(item);
        }
        sides->SetTargetForItems(this);
        menu->AddItem(new BMenuItem(sides));
    }
    auto* reopen = new BMenuItem("Reopen closed tab", new BMessage(kReopenTab));
    reopen->SetEnabled(HasClosedTab());
    menu->AddItem(reopen);
    menu->SetTargetForItems(this);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(where, true, false, true);
}

void BrowserWindow::CloseTabsWithUndo(const std::vector<int64>& ids, const std::string& what, bool cleaned)
{
    if (ids.empty()) return;
    fBulkClose = { std::set<int64>(ids.begin(), ids.end()), {}, what, cleaned, false };
    fBulkClose.selected = fSelected;
    fUndoGroups = fTabGroups;
    for (const auto id : ids) CloseTab(id);
}

void BrowserWindow::NoteTabClosing(const Tab& tab, size_t index)
{
    const auto page = fBulkClose.pending.contains(tab.id) && !GoneContainer(tab.container) ? ListedPage(tab) : std::nullopt;
    if (page) fBulkClose.closed.push_back({ index, page->url, page->title, tab.sessionState, tab.group, tab.container, tab.id, tab.name, tab.icon, tab.space });
}

void BrowserWindow::BulkCloseSettled(int64 id)
{
    if (!fBulkClose.pending.erase(id) || !fBulkClose.pending.empty()) return;
    auto done = std::exchange(fBulkClose, {});
    if (done.closed.empty()) return;
    // Recently Cleaned (History menu) keeps what the clean-up closed.
    if (done.cleaned && !fPrivate) {
        std::vector<CleanedTab> pages;
        // NoteTabClosing has left out those that may not be noted.
        for (const auto& closed : done.closed)
            pages.emplace_back(closed.url, closed.title, closed.space, closed.container, fShared->HasOwnHistory(closed.container) ? TabRecord::OwnHistory : TabRecord::Allowed);
        fShared->Change([&](Profile& profile) {
            profile.RecordCleanedTabs(std::move(pages), TabUseNow());
            return SharedProfile::kClosedSessionsChanged;
        });
    }
    const size_t count = done.closed.size();
    fUndoTabs = std::move(done.closed);
    fUndoSelected = done.selected;
    fUndoIsChange = false;
    fUndoText = (count == 1 ? std::string("Closed 1 tab") : "Closed " + std::to_string(count) + " tabs") + done.what + ".";
    BMessage expire(kTabHygiene);
    expire.AddString("action", "undo-expired");
    expire.AddUInt64("generation", ++fUndoGeneration);
    fUndoRunner = std::make_unique<BMessageRunner>(BMessenger(this), &expire, 20000000, 1);
    RefreshNoticeBar();
}

void BrowserWindow::UndoTabClose()
{
    // After Tidy Tabs: back to the strip before it (#723, #724). The same after
    // closing tabs when that is still the last change, so that Redo closes them.
    const auto* last = fTabChanges.NextUndo();
    const bool closeIsLast = last && !fUndoTabs.empty() && std::all_of(fUndoTabs.begin(), fUndoTabs.end(), [&](const ClosedForUndo& closed) {
        return std::any_of(last->tabs.begin(), last->tabs.end(), [&](const auto& entry) { return CurrentTabID(entry.id) == closed.id; })
            && std::any_of(fClosedDetails.begin(), fClosedDetails.end(), [&](const ClosedForUndo& kept) { return kept.id == closed.id; });
    });
    if (std::exchange(fUndoIsChange, false) || closeIsLast) {
        StepTabChange(false);
        return;
    }
    const int64 standIn = UnusedStandInTab();
    auto tabs = std::exchange(fUndoTabs, {});
    fUndoText.clear();
    fUndoRunner.reset();
    // Last closed first: each goes back to the place it had then. They wait
    // unloaded, as a restored session's tabs do.
    std::vector<std::pair<int64, int64>> grouped;
    for (auto closed = tabs.rbegin(); closed != tabs.rend(); ++closed)
        if (const int64 id = ReopenForUndo(*closed); id && closed->group) grouped.push_back({ id, closed->group });
    // Their groups too, which went with the last tab in them.
    for (const auto& group : std::exchange(fUndoGroups, {})) if (!FindTabGroup(group.id)) fTabGroups.push_back(group);
    for (const auto& [id, group] : grouped) if (auto* tab = FindTabByID(id)) tab->group = group;
    RefreshNoticeBar();
    TabGroupsChanged();
    CloseStandInTab(standIn, CurrentTabID(std::exchange(fUndoSelected, 0)));
}

void BrowserWindow::ScheduleTabCleanUp()
{
    const int hours = CloseUnusedHours(fTabPrefs.closeUnusedHours);
    int64 due = 0;
    if (!fPrivate && !fPopup && fWebApp.empty() && !fExtensionPopup && !fClosingWindow) {
        std::vector<HygieneTab> tabs;
        for (const auto& tab : fTabs) {
            HygieneTab entry;
            entry.record = MayRecord(tab);
            entry.lastUsed = tab.lastUsed;
            entry.space = ResolveSpace(fSpaceList, tab.space).id;
            entry.pinned = tab.pinned;
            entry.grouped = tab.group != 0;
            entry.tiled = TilingOf(tab.id) != nullptr;
            entry.audible = tab.playingAudio;
            entry.capturing = tab.capturingCamera || tab.capturingMicrophone || tab.capturingScreen;
            entry.shown = TabOnScreen(tab.id) || tab.hidden;
            tabs.push_back(entry);
        }
        due = fShared->Read([&](const Profile& profile) { return NextCleanUpTime(tabs, hours, profile.spaces); });
    }
    if (due == fCleanUpDue && (due != 0) == (fCleanUpRunner != nullptr)) return;
    fCleanUpDue = due;
    fCleanUpRunner.reset();
    if (!due) return;
    // One timer aimed at the next tab that falls due (at most an hour ahead,
    // as the clock may jump while the computer sleeps).
    BMessage tick(kTabHygiene);
    tick.AddString("action", "clean-up");
    fCleanUpRunner = std::make_unique<BMessageRunner>(BMessenger(this), &tick, bigtime_t(CleanUpDelay(due, TabUseNow())) * 1000000, 1);
}

void BrowserWindow::CleanUpUnusedTabs()
{
    fCleanUpRunner.reset();
    fCleanUpDue = 0;
    const int hours = CloseUnusedHours(fTabPrefs.closeUnusedHours);
    if (!fPrivate && fBulkClose.pending.empty()) {
        const auto tabs = HygieneTabs();
        const auto ids = fShared->Read([&](const Profile& profile) { return TabsToCleanUp(tabs, TabUseNow(), hours, profile.spaces); });
        // A space can have a time of its own (#1361).
        const bool own = std::any_of(fSpaceList.begin(), fSpaceList.end(), [](const SpaceEntry& entry) { return entry.space.hours >= 0; });
        CloseTabsWithUndo(ids, own ? " not used for the time you chose" : " not used for " + UnusedLabel(hours), true);
    }
    ScheduleTabCleanUp();
}

void BrowserWindow::RefreshRecentlyCleanedMenu()
{
    if (!fRecentlyCleanedMenu) return;
    fReopenWindowItem->SetEnabled(fShared->Read([](const Profile& profile) {
        return std::any_of(profile.closedSessions.begin(), profile.closedSessions.end(), [](const auto& closed) { return closed.window; });
    }));
    while (fRecentlyCleanedMenu->CountItems() > 0) delete fRecentlyCleanedMenu->RemoveItem(int32(0));
    const auto cleaned = fShared->Read([](const Profile& profile) { return profile.recentlyCleaned; });
    // Newest first.
    for (size_t i = cleaned.size(); i-- > 0;) {
        auto* restore = Hygiene("restore-cleaned");
        restore->AddInt32("index", int32(i));
        restore->AddString("url", cleaned[i].url.c_str());
        auto* item = NewPageMenuItem(ShortTitle(cleaned[i].title, DisplayURL(cleaned[i].url)).c_str(), restore,
            fFavicons->Icon(cleaned[i].url));
        item->SetTarget(this);
        fRecentlyCleanedMenu->AddItem(item);
        if (fRecentlyCleanedMenu->CountItems() >= 40) break;
    }
    if (!cleaned.empty()) {
        fRecentlyCleanedMenu->AddSeparatorItem();
        auto* all = new BMenuItem("Reopen all", Hygiene("restore-cleaned"));
        all->Message()->AddInt32("index", -1);
        all->SetTarget(this);
        fRecentlyCleanedMenu->AddItem(all);
    }
    fRecentlyCleanedMenu->SetEnabled(!cleaned.empty() && !fPrivate);
}

void BrowserWindow::NoteOpener(int64 nextIDBefore, int64 opener)
{
    if (opener && fNextID > nextIDBefore && FindTabByID(fNextID - 1)) fOpenerReturn.Opened(fNextID - 1, opener);
}

int64 BrowserWindow::NewTabGroup() const
{
    if (!fTabPrefs.newTabsInGroup) return 0;
    for (const auto& tab : fTabs) if (tab.id == fSelected) return tab.group;
    return 0;
}

void BrowserWindow::JoinGroup(int64 id, int64 group)
{
    auto* tab = group && FindTabGroup(group) ? FindTabByID(id) : nullptr;
    if (!tab || tab->pinned) return;
    tab->group = group;
    ExpandGroupsOf(*tab);
    TabGroupsChanged();
}

int32 BrowserWindow::NewTabIndex() const
{
    using Place = Profile::TabPreferences::Place;
    const auto place = fTabPrefs.NewTabPlace();
    if (place != Place::Next) {
        // With its group, at the group's end or start.
        const int64 group = NewTabGroup();
        if (!group && place == Place::End) return -1;
        size_t first = 0;
        while (first < fTabs.size() && (fTabs[first].pinned || (group && !InGroup(fTabs[first], group)))) ++first;
        size_t end = first;
        while (place == Place::End && end < fTabs.size() && InGroup(fTabs[end], group)) ++end;
        return int32(end);
    }
    const int64 current = SelectedTabID();
    size_t index = 0;
    while (index < fTabs.size() && fTabs[index].id != current) ++index;
    if (index == fTabs.size()) return -1;
    // After the pins, and after the current tab's tiling (its tabs stay together).
    const auto* tiling = TilingOf(current);
    ++index;
    while (index < fTabs.size() && (fTabs[index].pinned || (tiling && tiling->Contains(fTabs[index].id)))) ++index;
    return int32(index);
}

void BrowserWindow::TabHygieneCommand(const BMessage& message)
{
    const std::string action = message.GetString("action", "");
    const int64 id = message.GetInt64("id", 0);
    if (action == "clean-up") { CleanUpUnusedTabs(); return; }
    if (action == "undo") { UndoTabClose(); return; }
    if (action == "undo-expired") {
        if (message.GetUInt64("generation", 0) != fUndoGeneration) return;
        fUndoIsChange = false;
        fUndoTabs.clear();
        fUndoText.clear();
        fUndoRunner.reset();
        RefreshNoticeBar();
        return;
    }
    if (action == "edit-pin") { ShowEditPin(id); return; }
    if (action == "separate-pin") { SeparateFromPin(id); return; }
    if (action == "pin-edited") {
        auto* tab = FindTabByID(id);
        const std::string url = WebActionURL(message.GetString("url", ""));
        if (!tab || !tab->pinned || tab->offTheRecord || url.empty()) return;
        std::string title = message.GetString("title", "");
        if (title.size() > 1024) title.resize(1024);
        if (!tab->pinID.empty() && PinsOn()) {
            ChangePin(tab->pinID, url, title == ParseUnreadTitle(tab->title).title || title == tab->title ? std::string() : title);
            return;
        }
        // The page's own title is no name of its own.
        tab->pinTitle = title == ParseUnreadTitle(tab->title).title || title == tab->title ? std::string() : title;
        const bool atOld = tab->url == tab->pinTarget;
        tab->pinTarget = url;
        // An unloaded pin at its old page waits at the new one.
        if (atOld && !tab->deferredURL.empty() && tab->url != url) {
            tab->sessionState.clear();
            tab->url = tab->answeredURL = url;
            tab->deferredURL = LoadableURL(url);
            fWebKitContext->SetBrowserTabDiscarded(tab->view, true, tab->url.c_str(), tab->title.c_str());
        }
        RefreshChrome();
        SaveSession();
        return;
    }
    if (action == "unread") {
        const auto* tab = FindTabByID(id);
        const std::string site = tab ? UnreadSite(tab->pinTarget, tab->url) : std::string();
        if (site.empty()) return;
        fShared->Change([&](Profile& profile) {
            auto& off = profile.tabPreferences.unreadBadgesOff;
            if (!off.erase(site)) off.insert(site);
            return SharedProfile::kSettingsChanged;
        });
        return;
    }
    if (action == "close-left") {
        std::vector<int64> left;
        for (const auto& tab : fTabs) {
            if (tab.id == id) break;
            if (!tab.pinned && InStrip(tab)) left.push_back(tab.id);
        }
        CloseTabsWithUndo(left, " to the left", false);
        return;
    }
    if (action == "close-duplicates") {
        const auto ids = DuplicateTabs(HygieneTabs());
        if (ids.empty()) fStatus->SetText("There are no duplicate tabs.");
        CloseTabsWithUndo(ids, " showing the same page as another", false);
        return;
    }
    if (action == "sort-site" || action == "sort-title") {
        auto tabs = HygieneTabs();
        // Hidden tabs keep their places, as tiles do.
        for (size_t i = 0; i < tabs.size(); ++i) if (fTabs[i].hidden) tabs[i].tiled = true;
        const auto order = SortedTabs(tabs, action == "sort-site" ? TabSort::Site : TabSort::Title);
        std::vector<Tab> sorted;
        std::vector<int64> moved;
        for (size_t i = 0; i < order.size(); ++i) {
            auto found = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == order[i]; });
            if (found == fTabs.end()) return;
            if (size_t(found - fTabs.begin()) != i) moved.push_back(order[i]);
        }
        if (moved.empty()) return;
        NoteTabChange("Sort tabs");
        for (const auto tabID : order)
            sorted.push_back(std::move(*std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == tabID; })));
        fTabs = std::move(sorted);
        SyncBrowserWindow(moved);
        RefreshChrome();
        SaveSession();
        return;
    }
    if (action == "unload-others") {
        size_t unloaded = 0;
        for (const auto& candidate : HygieneTabs())
            if (candidate.id != id && !candidate.shown) {
                auto* tab = FindTabByID(candidate.id);
                if (tab && tab->deferredURL.empty() && DiscardTab(candidate.id).empty()) ++unloaded;
            }
        fStatus->SetText(unloaded == 1 ? "Unloaded 1 tab." : ("Unloaded " + std::to_string(unloaded) + " tabs.").c_str());
        return;
    }
    if (action == "copy-addresses") {
        const auto* clicked = FindTabByID(id);
        if (!clicked) return;
        std::vector<std::string> urls;
        // Several selected tabs, with the clicked one among them: all of them.
        const bool several = clicked->highlighted || id == fSelected;
        for (const auto& tab : fTabs)
            if (tab.id == id || (several && (tab.highlighted || tab.id == fSelected))) urls.push_back(SharingAddress(tab));
        const auto text = AddressLines(urls);
        if (text.empty()) return;
        CopyToClipboard(text);
        fStatus->SetText(urls.size() == 1 ? "Address copied." : ("Copied " + std::to_string(urls.size()) + " addresses.").c_str());
        return;
    }
    if (action == "restore-cleaned") {
        const int32 index = message.GetInt32("index", -1);
        const std::string url = message.GetString("url", "");
        std::vector<PageRecord> restore;
        fShared->Change([&](Profile& profile) -> uint32 {
            auto& cleaned = profile.recentlyCleaned;
            if (index < 0) restore = std::exchange(cleaned, {});
            else if (size_t(index) < cleaned.size() && cleaned[size_t(index)].url == url) {
                restore.push_back(cleaned[size_t(index)]);
                cleaned.erase(cleaned.begin() + index);
            }
            return restore.empty() ? 0u : uint32(SharedProfile::kClosedSessionsChanged);
        });
        DropOfGoneContainers(restore);
        for (size_t i = 0; i < restore.size(); ++i) {
            // One comes to the front; all of them wait unloaded.
            const bool front = restore.size() == 1;
            fOpenDiscarded = !front;
            fDiscardedTitle = restore[i].title;
            CreateTab(restore[i].url, front, nullptr, -1, 0, 0, 0, ContainerOf(restore[i]));
            fOpenDiscarded = false;
            fDiscardedTitle.clear();
        }
        return;
    }
    if (action == "split-preview") {
        const int64 page = message.GetInt64("page", 0), source = fPreview.source;
        if (!fPreviewPage || page != fPreview.page || !FindTabByID(source)) return;
        // The live page becomes a tab (no new request) and a tile beside its source.
        FinishLinkPreview(page, true);
        BMessage tile(kTileCommand);
        tile.AddString("action", "with");
        tile.AddInt64("id", page);
        tile.AddInt64("anchor", source);
        tile.AddInt32("side", int32(TileSide::Right));
        TilingCommand(&tile);
        return;
    }
}
}
#endif
