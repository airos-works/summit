// Names and icons of tabs (#712), Tidy Tabs (#723) and Undo Tab Change
// (#724). The rules are src/core's (TabOrganizer.h, ChangeStack.h);
// docs/tabs-and-links.md.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "BrowserImportWindow.h"
#include "core/Wording.h"
#include "Chrome.h"
#include "Containers.h"
#include "FaviconCache.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "NoticeBar.h"
#include "core/Address.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <LayoutItem.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <StringView.h>
#include <TextControl.h>
#include <WebKit/WebKitView.h>
#include <algorithm>
#include <map>
#include <mutex>

namespace summit {
namespace {
// The answer to "does a text field of the page have the focus?".
constexpr uint64 kUndoFocusQuery = 0x756e64664b6579ULL;
// Looks through shadow roots; a frame's own focus cannot be seen from here,
// so a focused frame counts as a field.
constexpr const char* kUndoFocusScript = R"((() => {
    let element = document.activeElement;
    while (element && element.shadowRoot && element.shadowRoot.activeElement) element = element.shadowRoot.activeElement;
    if (document.designMode === 'on') return true;
    if (!element || element === document.body || element === document.documentElement) return !!(element && element.isContentEditable);
    if (/^(IFRAME|FRAME|OBJECT|EMBED|TEXTAREA)$/i.test(element.tagName) || element.isContentEditable) return true;
    if (/^INPUT$/i.test(element.tagName))
        return !/^(button|checkbox|color|file|hidden|image|radio|range|reset|submit)$/i.test(element.type);
    return /^(textbox|searchbox|combobox)$/i.test(element.getAttribute('role') || '');
})())";

// Rename Tab… and Change Tab Icon…; the answer goes to the window
// (kTabNamed).
class TabNameWindow final : public BWindow {
public:
    TabNameWindow(BWindow* owner, int64 tab, bool icon, const std::string& now, const std::string& page, bool folder = false)
        : BWindow(BRect(0, 0, 360, 80), folder ? "Change folder icon" : icon ? "Change tab icon" : "Rename tab", B_MODAL_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
            B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fOwner(owner), fTab(tab), fIcon(icon)
    {
        AddToSubset(owner);
        fText = new BTextControl(icon ? "icon" : "name", icon ? "Icon:" : "Name:", now.empty() && !icon ? page.c_str() : now.c_str(), nullptr);
        fText->TextView()->SetMaxBytes(icon ? kMaxTabIcon : kMaxTabName);
        fText->SetExplicitMinSize(BSize(fText->StringWidth(fText->Label()) + 12 + be_plain_font->StringWidth("m") * (icon ? 8 : 26), B_SIZE_UNSET));
        auto* hint = new BStringView("hint", icon ? "An emoji, or one or two letters." : "Leave it empty to show the page's title again.");
        hint->SetHighUIColor(B_PANEL_TEXT_COLOR, 0.8f);
        auto* reset = new BButton("reset", folder ? "Use folder icon" : icon ? "Use site's icon" : "Use page's title", new BMessage('rset'));
        reset->SetEnabled(!now.empty());
        auto* done = new BButton("done", "Done", new BMessage('done'));
        auto* picks = new BGroupView(B_VERTICAL, 2);
        if (icon) {
            static const char* const kPicks[2][8] = {
                { "⭐", "❤️", "🔥", "✅", "📌", "📚", "💼", "🏠" },
                { "🛒", "🎵", "🎬", "📷", "💬", "📧", "🧪", "🐛" },
            };
            for (const auto& row : kPicks) {
                auto* line = new BGroupView(B_HORIZONTAL, 2);
                for (const char* mark : row) {
                    auto* pick = new BMessage('pick');
                    pick->AddString("icon", mark);
                    auto* button = new BButton(mark, mark, pick);
                    button->SetExplicitSize(BSize(be_plain_font->Size() * 2.8f, be_plain_font->Size() * 2.4f));
                    line->AddChild(button);
                }
                picks->AddChild(line);
            }
        }
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(fText)
            .Add(picks)
            .Add(hint)
            .AddGroup(B_HORIZONTAL)
                .Add(reset)
                .AddGlue()
                .Add(new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(done)
            .End();
        if (!icon) picks->Hide();
        SetDefaultButton(done);
        fText->MakeFocus();
        fText->TextView()->SelectAll();
        CenterIn(owner->Frame());
    }
    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case 'pick': Answer(message->GetString("icon", "")); break;
        case 'rset': Answer(""); break;
        case 'done': Answer(fText->Text()); break;
        default: BWindow::MessageReceived(message);
        }
    }
private:
    void Answer(const char* text)
    {
        BMessage named(kTabNamed);
        named.AddInt64("id", fTab);
        named.AddString(fIcon ? "icon" : "name", text);
        BMessenger(fOwner).SendMessage(&named);
        Quit();
    }
    BWindow* fOwner;
    int64 fTab;
    bool fIcon;
    BTextControl* fText;
};
}

// ---- Names and icons (#712) ----------------------------------------------

void BrowserWindow::ShowRenameTab(int64 id, bool icon)
{
    const auto* tab = FindTabByID(id ? id : SelectedTabID());
    if (!tab || tab->id == fPreview.page || IsClosing()) return;
    (new TabNameWindow(this, tab->id, icon, icon ? tab->icon : tab->name.empty() ? tab->pinTitle : tab->name, TabListTitle(*tab)))->Show();
}

void BrowserWindow::ShowPinFolderIcon(int64 folder, const std::string& icon, const std::string& title)
{
    (new TabNameWindow(this, folder, true, icon, title, true))->Show();
}

void BrowserWindow::TabNamed(const BMessage& message)
{
    if (const auto found = fPins.find(PinWithNumber(message.GetInt64("id", 0))); found != fPins.end() && found->second.folder) {
        BMessage icon(message);
        icon.what = kPinCommand;
        icon.AddString("action", "set-icon");
        PinCommand(icon);
        return;
    }
    if (const char* text = nullptr; message.FindString("name", &text) == B_OK && NamePin(message.GetInt64("id", 0), CleanTabName(text))) return;
    auto* tab = FindTabByID(message.GetInt64("id", 0));
    if (!tab) return;
    std::string name = tab->name, icon = tab->icon;
    if (const char* text = nullptr; message.FindString("name", &text) == B_OK) {
        name = CleanTabName(text);
        // The page's own title is no name of its own.
        if (tab->name.empty() && name == CleanTabName(TabListTitle(*tab))) name.clear();
    }
    if (const char* text = nullptr; message.FindString("icon", &text) == B_OK) icon = CleanTabIcon(text);
    if (name == tab->name && icon == tab->icon) return;
    NoteTabChange(name != tab->name ? "Rename tab" : "Change tab icon");
    tab->name = name;
    tab->icon = icon;
    RefreshChrome();
    SaveSession();
}

// The name of one of the profile's pins is the pin's, in every window (#1359).
bool BrowserWindow::NamePin(int64 id, const std::string& name)
{
    const auto* shown = FindListedTab(id);
    const auto pin = shown && PinsOn() ? fPins.find(shown->pinID) : fPins.end();
    if (pin == fPins.end()) return false;
    const bool own = !shown->name.empty();
    // The page's own title is no name of its own.
    if (own ? name == shown->name : name == pin->second.title || (pin->second.title.empty() && name == CleanTabName(TabListTitle(*shown)))) return true;
    TabChange change(*this, "Rename pin");
    if (auto* tab = FindTabByID(id)) tab->name.clear();
    const std::string identifier = pin->first, url = pin->second.url;
    ChangePin(identifier, url, name);
    RefreshChrome();
    SaveSession();
    return true;
}

void BrowserWindow::NameCreatedTab(int64 before, const PageRecord& page)
{
    if (fNextID == before || (page.tabName.empty() && page.tabIcon.empty())) return;
    auto* tab = FindTabByID(fNextID - 1);
    if (!tab) return;
    tab->name = page.tabName;
    tab->icon = page.tabIcon;
    RefreshChrome();
}

// ---- Tidy Tabs (#723) ------------------------------------------------------

std::vector<TidyTab> BrowserWindow::TidyableTabs() const
{
    std::vector<TidyTab> tabs;
    for (const auto& tab : fTabs)
        tabs.push_back({ tab.id, tab.url, tab.title, tab.group,
            tab.pinned || TilingOf(tab.id) || tab.playingAudio || tab.capturingCamera || tab.capturingMicrophone
                || tab.capturingScreen || tab.offTheRecord || !InStrip(tab) || tab.id == fPreview.source || tab.closeQueued
                || tab.closeRequested || tab.closeApproved });
    return tabs;
}

std::string BrowserWindow::SuggestedGroupName(const std::vector<int64>& ids) const
{
    std::vector<TidyTab> tabs;
    for (auto& tab : TidyableTabs()) if (std::find(ids.begin(), ids.end(), tab.id) != ids.end()) tabs.push_back(std::move(tab));
    return SuggestGroupName(tabs);
}

void BrowserWindow::TidyTabs()
{
    if (IsClosing() || !fWebApp.empty()) return;
    std::vector<std::string> colors;
    for (const auto& group : fTabGroups) colors.push_back(group.color);
    const auto plan = PlanTidy(TidyableTabs(), colors);
    if (plan.empty()) {
        fStatus->SetText("The tabs are tidy already.");
        return;
    }
    size_t moved = 0;
    {
        TabChange change(*this, "Tidy tabs");
        for (const auto& group : plan)
            if (GroupTabs(std::vector<int64>(group.tabs.begin(), group.tabs.end()), group.id, group.name, group.color)) moved += group.tabs.size();
    }
    ShowChangeNotice("Sorted " + std::to_string(moved) + (moved == 1 ? " tab into " : " tabs into ") + std::to_string(plan.size())
        + (plan.size() == 1 ? " group." : " groups."));
}

void BrowserWindow::ShowChangeNotice(const std::string& text)
{
    fUndoTabs.clear();
    fUndoIsChange = true;
    fUndoText = text;
    BMessage expire(kTabHygiene);
    expire.AddString("action", "undo-expired");
    expire.AddUInt64("generation", ++fUndoGeneration);
    fUndoRunner = std::make_unique<BMessageRunner>(BMessenger(this), &expire, 20000000, 1);
    RefreshNoticeBar();
}

// ---- Switch to the open tab (#731) -------------------------------------------

namespace {
struct OpenWindowTabs {
    BMessenger window;
    std::vector<LoadedTab> tabs;
};
std::mutex sOpenTabsLock;
std::map<uint64, OpenWindowTabs> sOpenTabs;
}

// An imported sidebar's open tabs (#1039): unloaded, in their spaces, behind
// the page on show. Nothing is asked for until one is selected.
void BrowserWindow::ImportedTabs(const BMessage& message)
{
    const int64 import = message.GetInt64("import", 0);
    if (!import || fPrivate) return;
    BMessenger waiting;
    message.FindMessenger("done", &waiting);
    fImportUndoneID = import;
    if (!message.HasString("url")) {
        std::vector<int64> unused;
        for (auto& tab : fTabs)
            if (tab.imported == import && !tab.deferredURL.empty() && !tab.pinned && tab.id != fSelected) {
                unused.push_back(tab.id);
                // Out of the strip at once: hundreds take a while to close.
                tab.imported = -1;
            }
        for (const auto id : unused) {
            // The import's Undo, not a change of the tabs to undo or to reopen.
            fRedoneCloses.insert(id);
            fForgottenCloses.insert(id);
            if (auto* tab = FindTabByID(id)) tab->closeQueued = true;
        }
        fImportUndone = waiting;
        RefreshChrome();
        ContinueTabCloses();
        return;
    }
    RefreshSpaces();
    const char* url = nullptr;
    fManyTabs = true;
    fOpenDiscarded = true;
    for (int32 i = 0; message.FindString("url", i, &url) == B_OK; ++i) {
        const std::string space = message.GetString("space", i, "");
        const auto& place = ResolveSpace(fSpaceList, space);
        const uint32 container = fSpaceList.empty() || !ContainerContext(place.container) ? 0 : place.container;
        fDiscardedTitle = message.GetString("title", i, "");
        const int64 before = fNextID;
        CreateTab(url, false, nullptr, -1, 0, 0, 0, container);
        auto* tab = fNextID == before ? nullptr : FindTabByID(fNextID - 1);
        if (!tab || tab->deferredURL.empty()) continue;
        tab->space = space;
        tab->imported = import;
    }
    fOpenDiscarded = false;
    fDiscardedTitle.clear();
    fManyTabs = false;
    SyncBrowserWindow();
    RefreshChrome();
    SaveSession();
    TellImportDone(waiting);
}

void BrowserWindow::TellImportDone(BMessenger window)
{
    BMessage done(kImportedTabsDone);
    done.AddInt64("import", fImportUndoneID);
    window.SendMessage(&done);
}

void BrowserWindow::PublishOpenTabs()
{
    const bool share = !fPrivate && !fPopup && fWebApp.empty() && !fClosingWindow
        && ParseSwitchToOpen(fTabPrefs.switchToOpen) == SwitchToOpen::Everywhere;
    if (!share && !fPublishedTabs) return;
    std::vector<LoadedTab> tabs;
    if (share)
        for (const auto& tab : fTabs)
            if (!tab.mirror && !tab.offTheRecord && tab.id != fPreview.page) tabs.push_back({ tab.id, tab.ShownURL(), tab.container, false, int64_t(tab.lastUsed) });
    std::lock_guard lock(sOpenTabsLock);
    if (share) sOpenTabs[fKey] = { BMessenger(this), std::move(tabs) };
    else sOpenTabs.erase(fKey);
    fPublishedTabs = share;
}

bool BrowserWindow::GoToOpenTab(const std::string& url, uint32 container, int64 except)
{
    const auto setting = ParseSwitchToOpen(fTabPrefs.switchToOpen);
    if (setting == SwitchToOpen::Off || fPrivate || fPopup || !fWebApp.empty()) return false;
    std::vector<LoadedTab> tabs;
    for (const auto* tab : ListedTabs(false))
        if (!tab->offTheRecord && tab->id != fPreview.page && tab->id != except && !tab->closeQueued && !tab->closeRequested)
            tabs.push_back({ tab->id, tab->ShownURL(), tab->container, true, int64_t(tab->lastUsed) });
    // Tabs of other windows are numbered after this one's.
    std::vector<std::pair<BMessenger, int64>> others;
    if (setting == SwitchToOpen::Everywhere) {
        std::lock_guard lock(sOpenTabsLock);
        for (const auto& [key, window] : sOpenTabs) {
            if (key == fKey) continue;
            for (auto tab : window.tabs) {
                others.emplace_back(window.window, tab.id);
                tab.id = -int64_t(others.size());
                tabs.push_back(std::move(tab));
            }
        }
    }
    const int64 found = FindOpenTab(tabs, url, container, setting);
    if (!found) return false;
    if (found > 0) {
        ShowOpenTab(found, url);
        return true;
    }
    const auto& [window, id] = others[size_t(-found - 1)];
    BMessage show(kGoToOpenTab);
    show.AddInt64("id", id);
    show.AddString("url", url.c_str());
    show.AddUInt32("container", container);
    return window.SendMessage(&show) == B_OK;
}

void BrowserWindow::ShowOpenTab(int64 id, const std::string& url)
{
    auto* tab = FindTabByID(id);
    // Another place on the page: scrolled to, not loaded again.
    const bool place = tab && tab->deferredURL.empty() && tab->url != url && url.find('#') != std::string::npos;
    SelectTab(id);
    if (tab = FindTabByID(id); tab && place && tab->view) tab->view->LoadURL(LoadableURL(url).c_str());
    fStatus->SetText("The page was open already: this is its tab.");
}

// ---- Undo Tab Change (#724) --------------------------------------------------

BrowserWindow::StripState BrowserWindow::CaptureStrip() const
{
    StripState state;
    state.tabs.reserve(fTabs.size());
    for (const auto& tab : fTabs)
        state.tabs.push_back({ tab.id, tab.pinned, tab.group, tab.space, tab.pinTarget, tab.pinTitle, tab.name, tab.icon, tab.pinID, tab.pinFolder });
    state.groups = fTabGroups;
    state.pinFolders = fPinFolders;
    state.tilings = fTilings;
    state.selected = SelectedTabID();
    return state;
}

void BrowserWindow::NoteTabChange(const char* what)
{
    if (fTabChangeDepth) return;
    fPinChange.reset();
    if (fRestoringSession || fClosingWindow || !fWebApp.empty()) return;
    auto state = CaptureStrip();
    if (PinsOn()) state.pins = fPinChange = std::make_shared<PinChange>();
    fTabChanges.Changed(std::move(state), what, system_time() / 1000);
}

void BrowserWindow::ClearTabChanges()
{
    fTabChanges.Clear();
    fClosedDetails.clear();
    fReopenedTabs.clear();
}

int64 BrowserWindow::CurrentTabID(int64 id) const
{
    for (auto found = fReopenedTabs.find(id); found != fReopenedTabs.end(); found = fReopenedTabs.find(id)) id = found->second;
    return id;
}

// The closed tab again, waiting unloaded with its back list, as a restored
// session's tabs do. Its new identifier, or 0.
int64 BrowserWindow::ReopenForUndo(const ClosedForUndo& closed)
{
    const uint32 container = closed.container && ContainerContext(closed.container) ? closed.container : 0;
    fRestoringState = closed.sessionState;
    fOpenDiscarded = true;
    fDiscardedTitle = closed.title;
    const int64 before = fNextID;
    CreateTab(closed.url, false, nullptr, int32(std::min(closed.index, fTabs.size())), 0, 0, 0, container);
    fOpenDiscarded = false;
    fDiscardedTitle.clear();
    auto* tab = fNextID == before ? nullptr : FindTabByID(fNextID - 1);
    if (!tab) return 0;
    tab->group = closed.group && FindTabGroup(closed.group) ? closed.group : 0;
    tab->lastUsed = TabUseNow();
    tab->name = closed.name;
    tab->icon = closed.icon;
    // In its space again, not the one on show.
    if (SpacesOn() && !fSpaceList.empty()) tab->space = ResolveSpace(fSpaceList, closed.space).id;
    if (closed.id) {
        fReopenedTabs[closed.id] = tab->id;
        // It is open again: not for Reopen Closed Tab any more.
        if (std::erase_if(fClosedTabs, [&](const ClosedTab& entry) { return entry.id == closed.id; })) ForgetClosedSessionTab(closed.url);
    }
    return tab->id;
}

// The empty tab that was opened when the last one closed, unless something was
// opened or typed in it; or 0. Asked before Undo brings tabs back: between the
// tabs of a group it would belong to the group.
int64 BrowserWindow::UnusedStandInTab() const
{
    const auto tab = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == fStandInTab; });
    if (!fStandInTab || tab == fTabs.end()) return 0;
    const bool typed = tab->id == fSelected && fAddress->Text() != fAddressOfPage;
    // Another page on its way there, or one that failed.
    const bool another = tab->url != fStandInURL && (tab->loading || tab->errorView);
    const bool used = typed || another || tab->back || tab->forward || tab->pinned || tab->group || TilingOf(tab->id)
        || !tab->name.empty() || !tab->icon.empty();
    return used ? 0 : tab->id;
}

// After Undo: that tab goes, and is not one of the closed tabs.
void BrowserWindow::CloseStandInTab(int64 id, int64 select)
{
    fStandInTab = 0;
    if (!FindTabByID(id) || fTabs.size() < 2) return;
    if (id == fSelected && select && FindTabByID(select)) SelectTab(select);
    fRedoneCloses.insert(id);
    fForgottenCloses.insert(id);
    CloseTab(id);
}

void BrowserWindow::StepTabChange(bool redo)
{
    if (IsClosing()) return;
    if (redo ? !fTabChanges.CanRedo() : !fTabChanges.CanUndo()) {
        fStatus->SetText(redo ? "There is no tab change to redo." : "There is no tab change to undo.");
        return;
    }
    if (fPreviewPage) FinishLinkPreview(fPreview.page, false);
    const std::string what = redo ? fTabChanges.RedoName() : fTabChanges.UndoName();
    auto now = CaptureStrip();
    const auto reopened = now.reopened = std::make_shared<std::vector<int64>>();
    const auto pins = now.pins = std::make_shared<PinChange>();
    const auto state = redo ? fTabChanges.Redo(std::move(now)) : fTabChanges.Undo(std::move(now));
    if (!state) return;
    if (state->pins && !state->pins->empty() && PinsOn()) {
        *pins = *state->pins;
        fShared->Change([&](Profile& profile) -> uint32 { return StepPinChange(profile.pins, *pins, redo) ? SharedProfile::kSettingsChanged : 0; });
        ReadPins();
    }
    const int64 standIn = UnusedStandInTab();
    int64 select = 0;
    std::vector<int64> closing;
    {
        ++fTabChangeDepth;
        // Undo of a close: the tabs again. A tab moved to another window, or
        // closed too long ago, is passed over.
        for (const auto& entry : state->tabs) {
            const int64 id = CurrentTabID(entry.id);
            if (FindTabByID(id)) continue;
            const auto closed = std::find_if(fClosedDetails.begin(), fClosedDetails.end(), [&](const ClosedForUndo& tab) { return tab.id == id; });
            if (closed == fClosedDetails.end()) continue;
            const auto details = *closed;
            if (const int64 fresh = ReopenForUndo(details)) {
                reopened->push_back(fresh);
                if (entry.id == state->selected) select = fresh;
            }
        }
        // The groups and folders, now that their tabs are open again: one
        // without a tab is dropped whenever a tab opens.
        for (const auto& saved : state->groups) {
            if (auto* group = FindTabGroup(saved.id)) {
                const bool collapsed = group->collapsed;
                *group = saved;
                group->collapsed = collapsed;
            }
            else fTabGroups.push_back(saved);
        }
        if (!PinsOn()) for (const auto& saved : state->pinFolders) {
            if (auto* folder = FindPinFolder(saved.id)) *folder = saved;
            else fPinFolders.push_back(saved);
        }
        std::vector<int64> saved, open;
        for (const auto& entry : state->tabs) {
            const int64 id = CurrentTabID(entry.id);
            auto* tab = FindTabByID(id);
            if (!tab) continue;
            saved.push_back(id);
            if (tab->pinned != entry.pinned) {
                tab->pinned = entry.pinned;
                tab->pinTarget = entry.pinTarget;
                tab->pinTitle = entry.pinTitle;
                tab->pinID = entry.pinID;
                fWebKitContext->SetBrowserTabPinned(tab->view, entry.pinned);
            }
            tab->group = tab->pinned ? 0 : entry.group;
            tab->pinFolder = tab->pinned ? entry.pinFolder : 0;
            tab->space = entry.space;
            tab->name = entry.name;
            tab->icon = entry.icon;
        }
        for (const auto& tab : fTabs) open.push_back(tab.id);
        std::vector<int64> moved;
        std::vector<Tab> strip;
        auto order = OrderAfterUndo(open, saved);
        // The empty tab, used since: behind the tabs that are back, not
        // between those of a group.
        if (!standIn && !reopened->empty())
            std::stable_partition(order.begin(), order.end(), [&](int64 id) { return id != fStandInTab; });
        // Nor any other one opened since (#920).
        KeepGroupsWhole(order, saved, [&](int64 id) {
            const auto* tab = FindTabByID(id);
            int64 outer = tab ? tab->group : 0;
            for (auto* group = FindTabGroup(outer); group && group->parent; group = FindTabGroup(outer)) outer = group->parent;
            return outer;
        });
        for (size_t i = 0; i < order.size(); ++i) if (order[i] != open[i]) moved.push_back(order[i]);
        for (const int64 id : order)
            strip.push_back(std::move(*std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == id; })));
        // Pinned tabs come first (one pinned since stays so).
        std::stable_partition(strip.begin(), strip.end(), [](const Tab& tab) { return tab.pinned; });
        fTabs = std::move(strip);
        // The pins stay as the profile has them (#1030): a tab of one that is
        // gone is an ordinary tab.
        for (auto& tab : fTabs) if (!tab.pinID.empty() && !fPins.contains(tab.pinID) && PinsOn()) LeavePin(tab);
        RefreshPins(true);
        // The tilings as they were, with the shares of one that is the same.
        std::vector<TabTiling> tilings;
        for (auto tiling : state->tilings) {
            for (auto& line : tiling.lines) for (auto& id : line) id = CurrentTabID(id);
            tiling.leader = CurrentTabID(tiling.leader);
            tiling.follower = CurrentTabID(tiling.follower);
            const auto same = std::find_if(fTilings.begin(), fTilings.end(),
                [&](const TabTiling& now) { return now.lines == tiling.lines && now.columns == tiling.columns; });
            tilings.push_back(same != fTilings.end() ? *same : std::move(tiling));
        }
        fTilings = std::move(tilings);
        // Without the tiles that are not open any more.
        PruneTilings();
        KeepTilesTogether();
        TabGroupsChanged(moved);
        // Redo of a close closes them again.
        if (state->reopened)
            for (const int64 id : *state->reopened)
                if (const int64 tab = CurrentTabID(id); FindTabByID(tab)) closing.push_back(tab);
        if (select) SelectTab(select);
        else ApplyTiling();
        --fTabChangeDepth;
    }
    if (!reopened->empty()) CloseStandInTab(standIn, select);
    for (const int64 id : closing) {
        fRedoneCloses.insert(id);
        CloseTab(id);
    }
    // The notice after closing or tidying offered the same.
    if (!fUndoText.empty()) {
        fUndoTabs.clear();
        fUndoIsChange = false;
        fUndoText.clear();
        fUndoRunner.reset();
        RefreshNoticeBar();
    }
    fStatus->SetText(((redo ? "Redone: " : "Undone: ") + what).c_str());
}

void BrowserWindow::AddTidyItem(BMenu* menu)
{
    auto* tidy = new BMenuItem("Tidy tabs", new BMessage(kTidyTabs));
    tidy->SetEnabled(fTabs.size() > 1);
    menu->AddItem(tidy);
}

void BrowserWindow::AddTabChangeItems(BMenu* menu, bool all)
{
    for (const bool redo : { false, true }) {
        const std::string what = redo ? fTabChanges.RedoName() : fTabChanges.UndoName();
        if (!all && (redo || what.empty())) continue;
        auto* item = new BMenuItem(SentenceCase((redo ? "Redo " : "Undo ") + (what.empty() ? "tab change" : what)).c_str(),
            new BMessage(redo ? kRedoTabChange : kUndoTabChange));
        item->SetEnabled(!what.empty());
        menu->AddItem(item);
    }
}

bool BrowserWindow::UndoKeyForTabs(uint32 what)
{
    if (what == B_UNDO ? !fTabChanges.CanUndo() : !fTabChanges.CanRedo()) return false;
    auto* tab = ActiveTab();
    auto* focus = CurrentFocus();
    if (!focus || !tab || !tab->view) { StepTabChange(what == B_REDO); return true; }
    if (dynamic_cast<BTextView*>(focus)) return false;
    if (focus != tab->view) { StepTabChange(what == B_REDO); return true; }
    if (!tab->deferredURL.empty() || tab->processExited || tab->errorView || tab->crashView || tab->safetyView) {
        StepTabChange(what == B_REDO);
        return true;
    }
    // The page knows whether one of its fields has the focus.
    fUndoKeyAsked = what;
    tab->view->EvaluateJavaScriptIsolated(kUndoFocusScript, BMessenger(this), kUndoFocusQuery, tab->loadGeneration);
    return true;
}

bool BrowserWindow::UndoFocusResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kUndoFocusQuery) return false;
    const uint32 what = std::exchange(fUndoKeyAsked, 0);
    if (!what) return true;
    // No answer (the page changed meanwhile): the page's own Undo, as before.
    if (std::strcmp(message.GetString("result", ""), "false") == 0) StepTabChange(what == B_REDO);
    else if (auto* tab = ActiveTab(); tab && tab->view) tab->view->ExecuteEditCommand(what);
    return true;
}
}
#endif
