// Tab groups in tab groups, folders of pinned tabs, and the panel that lists
// the tabs of a closed one (#736): the window's side of core TabGroups.h;
// docs/tabs-and-links.md.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "Containers.h"
#include "FeatureMessages.h"
#include "GroupPanel.h"
#include "core/Address.h"
#include "core/Spaces.h"
#include <Menu.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <StringView.h>
#include <algorithm>
#include <atomic>

namespace summit {
namespace {
constexpr bigtime_t kPanelDelay = 450000, kPanelPoll = 200000;
// Unique among the windows: tabs move between them with their folders.
std::atomic<int64> sNextPinFolder { 1 };
}

// ---- Groups in groups ----------------------------------------------------------

std::vector<groups::Group> BrowserWindow::CoreGroups() const
{
    std::vector<groups::Group> core;
    core.reserve(fTabGroups.size());
    for (const auto& group : fTabGroups) core.push_back({ group.id, group.parent, group.title, group.collapsed });
    return core;
}

bool BrowserWindow::GroupInside(int64 group, int64 around) const
{
    // No deeper than kMaxDepth (a damaged session's circle ends too).
    for (int depth = 0; group && around && depth <= groups::kMaxDepth; ++depth) {
        if (group == around) return true;
        const auto found = std::find_if(fTabGroups.begin(), fTabGroups.end(), [&](const TabGroup& candidate) { return candidate.id == group; });
        group = found == fTabGroups.end() ? 0 : found->parent;
    }
    return false;
}

std::vector<int64> BrowserWindow::TabsInGroup(int64 group) const
{
    std::vector<int64> ids;
    for (const auto& tab : fTabs) if (InGroup(tab, group)) ids.push_back(tab.id);
    return ids;
}

void BrowserWindow::GroupMovedTab(int64 id)
{
    const auto at = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == id; });
    if (at == fTabs.end() || at->pinned) return;
    const int64 before = at != fTabs.begin() ? (at - 1)->group : 0, after = at + 1 != fTabs.end() ? (at + 1)->group : 0;
    // Into the middle of a group, whatever group it came from.
    if (const int64 around = CommonGroup(before, after); around && !InGroup(*at, around)) {
        at->group = around;
        return;
    }
    // Away from the others of its group: into the one around that, if any.
    while (const auto* own = FindTabGroup(at->group)) {
        if (GroupInside(before, own->id) || GroupInside(after, own->id)
            || std::none_of(fTabs.begin(), fTabs.end(), [&](const Tab& other) { return other.id != id && InGroup(other, own->id); })) return;
        at->group = own->parent;
    }
}

int64 BrowserWindow::CommonGroup(int64 a, int64 b) const
{
    if (!a || !b) return 0;
    if (a == b) return a;
    const auto path = groups::Path(CoreGroups(), a);
    for (auto step = path.rbegin(); step != path.rend(); ++step) if (GroupInside(b, *step)) return *step;
    return 0;
}

std::string BrowserWindow::TabGroupTitle(int64 group) const
{
    const auto title = groups::FullTitle(CoreGroups(), group);
    return title.empty() ? std::string("Unnamed group") : title;
}

void BrowserWindow::ExpandGroupsOf(const Tab& tab)
{
    for (const int64 id : groups::Path(CoreGroups(), tab.group)) FindTabGroup(id)->collapsed = false;
}

void BrowserWindow::PutTabGroup(int64 id, int64 into)
{
    auto* group = FindTabGroup(id);
    if (!group || group->parent == into || !groups::CanMove(CoreGroups(), id, into)) return;
    TabChange change(*this, into ? "Move group" : "Move group out");
    // After the last tab of the group it goes into, or of the one it leaves.
    const int64 beside = into ? into : groups::Path(CoreGroups(), id).front();
    std::vector<Tab> moving, rest;
    std::vector<int64> ids;
    size_t first = 0;
    while (first < fTabs.size() && !InGroup(fTabs[first], id)) ++first;
    if (first == fTabs.size()) return;
    for (auto& tab : fTabs) {
        if (InGroup(tab, id)) { ids.push_back(tab.id); moving.push_back(std::move(tab)); }
        else rest.push_back(std::move(tab));
    }
    // Where it is, when that one holds nothing else.
    size_t position = first;
    const Tab* last = nullptr;
    for (size_t i = 0; i < rest.size(); ++i)
        if (InGroup(rest[i], beside)) {
            position = i + 1;
            last = &rest[i];
        }
    // Its tabs join the space of the group's (#629).
    if (into && last) for (auto& tab : moving) tab.space = last->space;
    rest.insert(rest.begin() + long(position), std::make_move_iterator(moving.begin()), std::make_move_iterator(moving.end()));
    fTabs = std::move(rest);
    group->parent = into;
    // The window goes with the selected tab.
    if (const auto* selected = FindTabByID(fSelected)) FollowTabToSpace(*selected);
    TabGroupsChanged(ids);
}

void BrowserWindow::SortTabGroup(int64 id, TabSort by)
{
    std::vector<HygieneTab> inside;
    std::vector<groups::Tab> all;
    const auto tabs = HygieneTabs();
    for (size_t i = 0; i < fTabs.size(); ++i) {
        // Hidden tabs keep their places.
        const bool sorts = fTabs[i].group == id && !fTabs[i].hidden;
        all.push_back({ fTabs[i].id, sorts ? id : 0 });
        if (!sorts) continue;
        inside.push_back(tabs[i]);
        // Sorted as if they were all the tabs there are.
        inside.back().group = 0;
        inside.back().grouped = false;
    }
    const auto order = groups::SortedInside(all, id, SortedTabs(inside, by));
    std::vector<int64> moved;
    for (size_t i = 0; i < order.size(); ++i) if (order[i] != fTabs[i].id) moved.push_back(order[i]);
    if (moved.empty()) return;
    TabChange change(*this, "Sort group");
    std::vector<Tab> sorted;
    for (const int64 tabID : order)
        sorted.push_back(std::move(*std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == tabID; })));
    fTabs = std::move(sorted);
    TabGroupsChanged(moved);
}

void BrowserWindow::AddGroupsTo(BMessage& adopt, const std::vector<TabGroup>& from, int64 group) const
{
    // The outermost first.
    std::vector<const TabGroup*> path;
    for (int64 id = group; id && path.size() < size_t(groups::kMaxDepth);) {
        const auto found = std::find_if(from.begin(), from.end(), [&](const TabGroup& candidate) { return candidate.id == id; });
        if (found == from.end()) break;
        path.insert(path.begin(), &*found);
        id = found->parent;
    }
    for (const auto* step : path) {
        adopt.AddInt64("group", step->id);
        adopt.AddString("group_title", step->title.c_str());
        adopt.AddString("group_color", step->color.c_str());
        adopt.AddBool("group_collapsed", step->collapsed);
    }
}

int64 BrowserWindow::TakeGroupsFrom(const BMessage& adopt)
{
    int64 around = 0, id = 0;
    for (int32 i = 0; adopt.FindInt64("group", i, &id) == B_OK && id; ++i) {
        if (!FindTabGroup(id))
            fTabGroups.push_back({ id, adopt.GetString("group_title", i, ""), adopt.GetString("group_color", i, "grey"),
                adopt.GetBool("group_collapsed", i, false), around });
        around = id;
    }
    return around;
}

// ---- Folders of pinned tabs ------------------------------------------------------

int64 BrowserWindow::NewPinFolderID() { return sNextPinFolder++; }

BrowserWindow::PinFolder* BrowserWindow::FindPinFolder(int64 id)
{
    for (auto& folder : fPinFolders) if (id && folder.id == id) return &folder;
    return nullptr;
}

std::string BrowserWindow::PinFolderTitle(int64 id) const
{
    if (PinsOn()) {
        // With the folders around it (#1030).
        std::string path;
        for (const auto* place = PlaceOfPin(PinWithNumber(id)); place; place = PlaceOfPin(place->parent))
            path = PinLabel(place->pin) + (path.empty() ? "" : " / " + path);
        if (!path.empty()) return path;
    }
    for (const auto& folder : fPinFolders) if (folder.id == id && !folder.title.empty()) return folder.title;
    return "Folder";
}

bool BrowserWindow::NormalizePinFolders()
{
    if (PinsOn()) return false; // the profile's
    bool changed = false;
    std::set<int64> used;
    for (auto& tab : fTabs) {
        if (!tab.pinFolder) continue;
        if (tab.pinned && FindPinFolder(tab.pinFolder)) used.insert(tab.pinFolder);
        else { tab.pinFolder = 0; changed = true; }
    }
    // A folder goes with its last pin.
    return std::erase_if(fPinFolders, [&](const PinFolder& folder) { return !used.contains(folder.id); }) || changed;
}

void BrowserWindow::PinFoldersChanged()
{
    NormalizePinFolders();
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::PutInPinFolder(int64 id, int64 folder)
{
    const auto* tab = FindTabByID(id);
    if (!tab || !tab->pinned || (folder && (tab->pinFolder == folder || !FindPinFolder(folder)))) return;
    if (!tab->pinID.empty() && PinsOn()) { PinIntoFolder(id, folder); return; }
    TabChange change(*this, "Move to folder");
    if (!folder) {
        folder = NewPinFolderID();
        fPinFolders.push_back({ folder, "", "", "" });
    } else {
        // Next to the folder's last pin: across the top they are side by side.
        auto from = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& candidate) { return candidate.id == id; });
        Tab moving = std::move(*from);
        fTabs.erase(from);
        size_t position = 0;
        for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].pinned && fTabs[i].pinFolder == folder) position = i + 1;
        fTabs.insert(fTabs.begin() + long(position), std::move(moving));
    }
    FindTabByID(id)->pinFolder = folder;
    SyncBrowserWindow({ id });
    PinFoldersChanged();
}

// ---- Reopen Closed Tab (#818) ------------------------------------------------

ClosedPlace BrowserWindow::PlaceOf(const Tab& tab) const
{
    ClosedPlace place;
    place.pinned = tab.pinned;
    place.space = tab.space;
    // A temporary container ends with its tabs.
    if (tab.container && !Containers::Shared().IsTemporary(tab.container)) place.container = tab.container;
    if (tab.pinned) {
        place.pinTarget = tab.pinTarget;
        place.pinTitle = tab.pinTitle;
        for (const auto& folder : fPinFolders)
            if (folder.id == tab.pinFolder) place.pinFolder = ClosedPlace::Folder { folder.title, folder.icon, folder.color };
    } else if (tab.group)
        for (const int64 id : groups::Path(CoreGroups(), tab.group))
            for (const auto& group : fTabGroups)
                if (group.id == id) place.groups.push_back({ group.title, group.color });
    return place;
}

void BrowserWindow::RestoreCreatedTab(int64 before, const PageRecord& page, size_t index)
{
    if (fNextID == before) return;
    NameCreatedTab(before, page);
    const int64 id = fNextID - 1;
    auto* tab = FindTabByID(id);
    if (!tab) return;
    // Part of opening the tab, not a change of its own to undo.
    ++fTabChangeDepth;
    ClosedPlace place = page.closedPlace ? *page.closedPlace : ClosedPlace {};
    if (place.pinned && PinsOn()) {
        // Its pin's tab again (#1030), or an ordinary one.
        tab->pinID = PinFor(place);
        place.pinned = tab->pinned = !tab->pinID.empty();
        place.space.clear();
        if (tab->pinned) {
            tab->pinTarget = place.pinTarget;
            fWebKitContext->SetBrowserTabPinned(tab->view, true);
            RefreshPins(true);
            RefreshChrome();
            SaveSession();
            --fTabChangeDepth;
            return;
        }
    }
    // In its space again (#629); in the one on show when that is not known or
    // gone. A pinned tab stays on show: its container says where it is.
    if (SpacesOn() && HasSpace(fSpaceList, place.space)) {
        tab->space = place.space;
        if (id == fSelected && !place.pinned) FollowTabToSpace(*tab);
    }
    if (place.pinned) {
        tab->pinned = true;
        tab->pinTarget = place.pinTarget;
        tab->pinTitle = place.pinTitle;
        tab->group = 0;
        fWebKitContext->SetBrowserTabPinned(tab->view, true);
        if (place.pinFolder) {
            const auto same = std::find_if(fPinFolders.begin(), fPinFolders.end(), [&](const PinFolder& folder) {
                return folder.title == place.pinFolder->title && folder.icon == place.pinFolder->icon && folder.color == place.pinFolder->color;
            });
            const bool open = same != fPinFolders.end();
            PutInPinFolder(id, open ? same->id : 0);
            if (!open)
                if (auto* folder = FindPinFolder(FindTabByID(id)->pinFolder)) {
                    folder->title = place.pinFolder->title;
                    folder->icon = place.pinFolder->icon;
                    folder->color = place.pinFolder->color;
                }
        }
        MoveTabTo(id, index);
    } else if (place.groups.empty()) MoveTabTo(id, index);
    else {
        // Not into a group that is around its place only now.
        MoveTabTo(id, index, 0);
        int64 inside = 0;
        for (const auto& wanted : place.groups) {
            const auto same = std::find_if(fTabGroups.begin(), fTabGroups.end(), [&](const TabGroup& group) {
                return group.parent == inside && group.title == wanted.title && group.color == wanted.color
                    // One of the tab's space (#629).
                    && std::any_of(fTabs.begin(), fTabs.end(), [&](const Tab& each) {
                        return each.id != id && InGroup(each, group.id) && !each.hidden
                            && (!SpacesOn() || ResolveSpace(fSpaceList, each.space).id == ResolveSpace(fSpaceList, FindTabByID(id)->space).id);
                    });
            });
            if (same == fTabGroups.end()) {
                inside = GroupTabs({ id }, 0, wanted.title, wanted.color, inside);
                if (!inside) break;
                continue;
            }
            inside = same->id;
            // At the group's end; then at its old place, when the group is there.
            GroupTabs({ id }, inside);
            std::vector<const Tab*> others;
            for (const auto& other : fTabs) if (other.id != id) others.push_back(&other);
            if ((index && index <= others.size() && InGroup(*others[index - 1], inside)) || (index < others.size() && InGroup(*others[index], inside)))
                MoveTabTo(id, index, inside);
        }
        // Not hidden in a collapsed group.
        if (const auto* opened = FindTabByID(id))
            for (const int64 group : groups::Path(CoreGroups(), opened->group)) FindTabGroup(group)->collapsed = false;
        TabGroupsChanged({ id });
    }
    --fTabChangeDepth;
}

void BrowserWindow::SavePinFolders(WindowSession& session) const
{
    if (fPinFolders.empty()) return;
    for (const auto& folder : fPinFolders) session.pinFolders.push_back({ folder.title, folder.icon, folder.color });
    for (size_t i = 0; i < session.pinned && i < fTabs.size(); ++i) {
        uint32 index = 0;
        for (size_t f = 0; f < fPinFolders.size(); ++f) if (fPinFolders[f].id == fTabs[i].pinFolder) index = uint32(f) + 1;
        session.pinFolderOf.push_back(index);
    }
}

void BrowserWindow::FillPinFolderMenu(BMenu* menu, int64 folder)
{
    auto action = [folder](const char* label, const char* name) {
        auto* invocation = new BMessage(kPinFolderAction);
        invocation->AddInt64("folder", folder);
        invocation->AddString("action", name);
        return new BMenuItem(label, invocation);
    };
    menu->AddItem(action("Show tabs…", "list"));
    menu->AddItem(action("Name folder…", "rename"));
    menu->AddSeparatorItem();
    menu->AddItem(action("Remove folder", "remove"));
    menu->SetTargetForItems(this);
}

void BrowserWindow::AddPinFolderItems(BMenu* menu, const Tab& tab)
{
    auto action = [&](const char* label, const char* name, int64 folder) {
        auto* invocation = new BMessage(kPinFolderAction);
        invocation->AddInt64("id", tab.id);
        invocation->AddInt64("folder", folder);
        invocation->AddString("action", name);
        return new BMenuItem(label, invocation);
    };
    auto* move = new BMenu("To folder");
    move->AddItem(action("New folder", "new", 0));
    bool separated = false;
    for (const auto& folder : fPinFolders) {
        if (folder.id == tab.pinFolder) continue;
        if (!std::exchange(separated, true)) move->AddSeparatorItem();
        move->AddItem(action(PinFolderTitle(folder.id).c_str(), "add", folder.id));
    }
    move->SetTargetForItems(this);
    menu->AddItem(move);
    if (!tab.pinFolder) return;
    menu->AddItem(action("Out of the folder", "take", tab.pinFolder));
}

// What the folder's tile has, for the keyboard.
void BrowserWindow::AddPinFolderMenu(BMenu* menu, const Tab& tab)
{
    if (!tab.pinFolder) return;
    auto* folder = new BMenu("Pinned folder");
    FillPinFolderMenu(folder, tab.pinFolder);
    menu->AddItem(folder);
}

void BrowserWindow::PinFolderMessage(const BMessage& message)
{
    if (IsClosing()) return;
    const int64 id = message.GetInt64("id", 0), folderID = message.GetInt64("folder", 0);
    switch (message.what) {
    case kGroupPanelTimer: GroupPanelTimer(message); return;
    case kGroupPanelClosed: CloseGroupPanel(); return;
    case kGroupPanelPick:
        CloseGroupPanel();
        Activate();
        if (FindListedTab(id)) SelectTab(id);
        return;
    case kTogglePinFolder:
        if (const std::string folder = PinWithNumber(folderID); !folder.empty()) {
            if (!fClosedPins.erase(folder)) fClosedPins.insert(folder);
            CloseGroupPanel();
            RefreshChrome();
            SaveSession();
        }
        return;
    case kShowGroupPanel: ShowGroupPanel(message.GetInt64("group", 0), folderID, true); return;
    case kPinFolderMenu: {
        BPoint where;
        if (!FindPinFolder(folderID) || message.FindPoint("where", &where) != B_OK) return;
        CloseGroupPanel();
        auto* menu = new CancellableMenu("pin-folder", fMenusCancelled);
        if (PinsOn()) FillPinFolderCommands(menu, folderID);
        else FillPinFolderMenu(menu, folderID);
        menu->SetAsyncAutoDestruct(true);
        menu->Go(where, true, false, true);
        return;
    }
    }
    const std::string action = message.GetString("action", "");
    if (action == "new" || action == "add") { PutInPinFolder(id, action == "new" ? 0 : folderID); return; }
    if (action == "take") {
        if (const auto* tab = FindTabByID(id); tab && !tab->pinID.empty() && PinsOn()) { PinIntoFolder(id, -1); return; }
        if (auto* tab = FindTabByID(id); tab && tab->pinFolder) {
            TabChange change(*this, "Remove from folder");
            tab->pinFolder = 0;
            PinFoldersChanged();
        }
        return;
    }
    auto* folder = FindPinFolder(folderID);
    if (!folder) return;
    if (action == "list") ShowGroupPanel(0, folderID, true);
    else if (action == "rename") {
        BMessage answer(kPinFolderAction);
        answer.AddInt64("folder", folderID);
        answer.AddString("action", "title");
        AskForName("Name folder", folder->title, answer);
    } else if (action == "title") {
        TabChange change(*this, "Name folder");
        folder->title = CleanTabName(message.GetString("title", ""));
        PinFoldersChanged();
    } else if (action == "remove") {
        TabChange change(*this, "Remove folder");
        for (auto& tab : fTabs) if (tab.pinFolder == folderID) tab.pinFolder = 0;
        PinFoldersChanged();
    }
}

// ---- The panel -------------------------------------------------------------------

void BrowserWindow::GroupHovered(int64 group, int64 folder)
{
    if (group == fPanelHoverGroup && folder == fPanelHoverFolder) return;
    fPanelHoverGroup = group;
    fPanelHoverFolder = folder;
    if (fPanelGroup || fPanelFolder) {
        // From one to the next at once; gone otherwise when the timer finds
        // the pointer elsewhere.
        if ((group || folder) && IsActive()) ShowGroupPanel(group, folder, false);
        return;
    }
    ++fPanelSerial;
    fPanelRunner.reset();
    if ((!group && !folder) || !IsActive()) return;
    BMessage open(kGroupPanelTimer);
    open.AddInt32("serial", fPanelSerial);
    fPanelRunner = std::make_unique<BMessageRunner>(BMessenger(this), &open, kPanelDelay, 1);
}

void BrowserWindow::GroupPanelTimer(const BMessage& message)
{
    if (message.GetInt32("serial", 0) != fPanelSerial) return;
    BPoint where;
    uint32 buttons = 0;
    if (get_mouse(&where, &buttons) != B_OK) return;
    const auto over = [&](int64 group, int64 folder) {
        const BRect frame = fTabStrip->GroupFrame(group, folder);
        return frame.IsValid() && fTabStrip->ConvertToScreen(frame).InsetByCopy(-2, -2).Contains(where);
    };
    if (!fPanelGroup && !fPanelFolder) {
        fPanelRunner.reset();
        if (!buttons && IsActive() && !fTabStrip->Dragging() && over(fPanelHoverGroup, fPanelHoverFolder))
            ShowGroupPanel(fPanelHoverGroup, fPanelHoverFolder, false);
        return;
    }
    bool active = false;
    BRect panel;
    if (fGroupPanel && fGroupPanel->Lock()) {
        active = fGroupPanel->IsActive();
        panel = fGroupPanel->Frame();
        fGroupPanel->Unlock();
    }
    // In use, it stays until something else is.
    if (active) return;
    if (!IsActive() || (!over(fPanelGroup, fPanelFolder) && !panel.InsetByCopy(-8, -8).Contains(where))) CloseGroupPanel();
}

void BrowserWindow::ShowGroupPanel(int64 group, int64 folder, bool focus)
{
    std::vector<GroupPanelTab> tabs;
    for (const auto* listed : ListedTabs(false)) {
        const auto& tab = *listed;
        if (group ? !InGroup(tab, group) : !InPinFolder(tab, folder)) continue;
        std::string title = TabListTitle(tab);
        if (title.empty()) title = tab.ShownURL().empty() ? "New tab" : DisplayURL(tab.ShownURL());
        tabs.push_back({ tab.id, std::move(title), tab.ShownURL(), TabListIcon(tab), !tab.deferredURL.empty() });
    }
    if (tabs.empty() || IsClosing() || fLocked || fMobile) { CloseGroupPanel(); return; }
    CloseTabCard();
    BRect frame = fTabStrip->GroupFrame(group, folder);
    const bool beside = fTabStrip->Vertical();
    // Folders across the top have no tile: the panel is under the strip.
    if (!frame.IsValid()) frame = beside ? BRect(0, 0, fTabStrip->Bounds().right, 24) : fTabStrip->TabFrame(tabs.front().id);
    if (!frame.IsValid()) frame = fTabStrip->Bounds();
    if (beside) {
        frame.left = 0;
        frame.right = fTabStrip->Bounds().right;
    }
    else frame.bottom = fTabStrip->Bounds().bottom;
    const std::string title = (group ? TabGroupTitle(group) : PinFolderTitle(folder)) + " · " + std::to_string(tabs.size())
        + (tabs.size() == 1 ? " tab" : " tabs");
    if (!fGroupPanel) fGroupPanel = new GroupPanelWindow(this);
    if (!fGroupPanel->Lock()) return;
    fGroupPanel->ShowTabs(title, std::move(tabs), SelectedTabID(), fTabStrip->ConvertToScreen(frame), beside, focus, fTabStrip->Right());
    fGroupPanel->Unlock();
    fPanelGroup = group;
    fPanelFolder = folder;
    BMessage look(kGroupPanelTimer);
    look.AddInt32("serial", ++fPanelSerial);
    // Shown with the keyboard, it closes itself when it loses it.
    if (focus) fPanelRunner.reset();
    else fPanelRunner = std::make_unique<BMessageRunner>(BMessenger(this), &look, kPanelPoll);
}

void BrowserWindow::CloseGroupPanel()
{
    ++fPanelSerial;
    fPanelRunner.reset();
    if (!fPanelGroup && !fPanelFolder) return;
    fPanelGroup = fPanelFolder = 0;
    if (!fGroupPanel || !fGroupPanel->Lock()) return;
    fGroupPanel->HidePanel();
    fGroupPanel->Unlock();
}

void BrowserWindow::QuitGroupPanel()
{
    fPanelRunner.reset();
    fPanelGroup = fPanelFolder = 0;
    if (auto* panel = std::exchange(fGroupPanel, nullptr); panel && panel->Lock()) panel->Quit();
}
}
#endif
