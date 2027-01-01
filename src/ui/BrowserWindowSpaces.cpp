// Spaces (#629): named sets of tabs in a window, as Arc's and Zen's. The
// profile keeps the list (core/Spaces.h); the window shows one space at a
// time, its tabs in the strip, the space's marks at the sidebar's foot.
// Tabs of the other spaces stay open in the background as any tab that is
// not selected does (unloading and the hidden-tab rules treat them alike),
// and are not hidden in the extensions' sense. docs/spaces.md.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "Containers.h"
#include "Messages.h"
#include "FeatureMessages.h"
#include "SharedProfile.h"
#include "SpaceThemes.h"
#include "core/Profile.h"
#include "core/Spaces.h"
#include "core/TabHygiene.h"
#include "core/SpaceLock.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <MenuItem.h>
#include <TextControl.h>
#include <algorithm>
#include <optional>

namespace summit {

namespace {
const char* const kSpaceColors[][2] = {
    {"grey", "Gray"}, {"blue", "Blue"}, {"red", "Red"}, {"yellow", "Yellow"}, {"green", "Green"},
    {"pink", "Pink"}, {"purple", "Purple"}, {"cyan", "Cyan"}, {"orange", "Orange"},
};

// Asks for a space's name and icon: a new space (empty id), or one to
// rename. The answer goes to the window: kNewSpace with "name" and "icon"
// (and "tab" when a tab is to move into the new space), or kSpaceAction
// "rename".
class SpaceNameWindow final : public BWindow {
public:
    SpaceNameWindow(BWindow* owner, const std::string& id, const Space& space, int64 tab)
        : BWindow(BRect(0, 0, 340, 100), id.empty() ? "New space" : "Rename space", B_MODAL_WINDOW_LOOK,
            B_MODAL_SUBSET_WINDOW_FEEL,
            B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fOwner(owner), fID(id), fTab(tab)
    {
        AddToSubset(owner);
        fName = new BTextControl("name", "Name:", space.name.c_str(), nullptr);
        fIcon = new BTextControl("icon", "Icon:", space.icon.c_str(), nullptr);
        fIcon->SetToolTip("An emoji or a letter or two; empty: the name's first letter");
        fIcon->TextView()->SetMaxBytes(kMaxSpaceIcon);
        fName->TextView()->SetMaxBytes(kMaxSpaceName);
        auto* done = new BButton("done", id.empty() ? "Create" : "Done", new BMessage('done'));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
                .AddTextControl(fName, 0, 0)
                .AddTextControl(fIcon, 0, 1)
            .End()
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(done)
            .End();
        SetDefaultButton(done);
        fName->MakeFocus();
        fName->TextView()->SelectAll();
        CenterIn(owner->Frame());
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what != 'done') { BWindow::MessageReceived(message); return; }
        BMessage answer(fID.empty() ? kNewSpace : kSpaceAction);
        answer.AddBool("named", true);
        answer.AddString("space", fID.c_str());
        answer.AddString("action", "rename");
        answer.AddString("name", fName->Text());
        answer.AddString("icon", fIcon->Text());
        if (fTab) answer.AddInt64("tab", fTab);
        BMessenger(fOwner).SendMessage(&answer);
        Quit();
    }
private:
    BWindow* fOwner;
    std::string fID;
    int64 fTab;
    BTextControl* fName;
    BTextControl* fIcon;
};
}

bool BrowserWindow::SpacesOn() const
{
    return SpacesKept() && !fMobile;
}
bool BrowserWindow::SpacesKept() const
{
    return !fPrivate && fWebApp.empty() && !fPopup && !fExtensionPopup;
}

bool BrowserWindow::RefreshSpaces()
{
    auto list = fShared->Read([](const Profile& profile) { return OrderedSpaces(profile.spaces, profile.spaceContainers); });
    const bool same = list.size() == fSpaceList.size() && std::equal(list.begin(), list.end(), fSpaceList.begin(),
        [](const SpaceEntry& a, const SpaceEntry& b) { return a.id == b.id && a.space == b.space && a.container == b.container; });
    if (same) return false;
    fSpaceList = std::move(list);
    // The window's space was deleted (here, in another window or on another
    // device): the first one, which its tabs now belong to.
    fSpace = ResolveSpace(fSpaceList, fSpace).id;
    RefreshSpacesMenu();
    return true;
}

const SpaceEntry& BrowserWindow::ActiveSpace() const
{
    static const SpaceEntry none;
    return fSpaceList.empty() ? none : ResolveSpace(fSpaceList, fSpace);
}

bool BrowserWindow::InStrip(const Tab& tab) const
{
    if (tab.id == fSelected) return true;
    if (!MayShow(tab)) return false;
    if (tab.hidden || tab.imported < 0) return false;
    if (!SpacesKept() || fSpaceList.size() < 2) return true;
    if (!tab.pinID.empty() && PinsOn()) return tab.space == kFavorites || tab.space == ActiveSpace().id;
    return TabInSpace(fSpaceList, fSpace, tab.space, tab.pinned, tab.container);
}

uint32 BrowserWindow::SpaceContainer() const
{
    if (!SpacesOn()) return 0;
    const uint32 container = ActiveSpace().container;
    // A container that is gone: none.
    return container && Containers::Shared().Context(container) ? container : 0;
}

void BrowserWindow::FollowTabToSpace(const Tab& tab)
{
    if (!SpacesKept() || fSpaceList.size() < 2 || tab.hidden) return;
    const bool pin = !tab.pinID.empty() && PinsOn();
    if (pin ? tab.space == kFavorites || tab.space == fSpace : TabInSpace(fSpaceList, fSpace, tab.space, tab.pinned, tab.container)) return;
    std::string target = ResolveSpace(fSpaceList, tab.space).id;
    // A pinned tab: the first space with its container.
    if (tab.pinned && !pin)
        for (const auto& entry : fSpaceList)
            if (TabInSpace(fSpaceList, entry.id, tab.space, true, tab.container)) { target = entry.id; break; }
    if (target == fSpace) return;
    fSpace = target;
    RefreshSpacesMenu();
    UpdateSpaceFoot();
}

void BrowserWindow::SelectSpace(const std::string& id)
{
    if (!SpacesOn() || IsClosing()) return;
    const auto& entry = ResolveSpace(fSpaceList, id);
    const bool shut = SpaceShut(entry.id);
    // A favorite that is on show makes way for the space's lock.
    if (entry.id == fSpace && !(shut && fSelected)) return;
    fSpace = entry.id;
    if (shut) {
        fCoveredTab = 0;
        RefreshSpacesMenu();
        CoverLockedSpace();
        SaveSession();
        return;
    }
    ShowTabOfSpace();
}

// The tab of the window's space that was selected last, else its first.
void BrowserWindow::ShowTabOfSpace()
{
    const Tab* best = nullptr;
    for (const auto& tab : fTabs) {
        if (tab.hidden || tab.closeQueued || tab.closeRequested) continue;
        if (!SpaceShut(fSpace) && !MayShow(tab)) continue;
        if (!tab.pinID.empty() && PinsOn() ? tab.space != kFavorites && tab.space != fSpace
            : !TabInSpace(fSpaceList, fSpace, tab.space, tab.pinned, tab.container)) continue;
        // Its own tabs before the pinned tiles it shares.
        const auto shared = [&](const Tab& each) { return each.pinned && (each.pinID.empty() || !PinsOn() || each.space == kFavorites); };
        const bool better = !best || (shared(*best) && !shared(tab))
            || (shared(*best) == shared(tab) && tab.selectionOrder > best->selectionOrder);
        if (better) best = &tab;
    }
    RefreshSpacesMenu();
    if (best) SelectTab(best->id);
    else {
        // An empty space starts with a new tab in its container.
        BMessage open(kNewTab);
        open.AddUInt32("container", SpaceContainer());
        PostMessage(&open);
    }
    UpdateSpaceFoot();
    RefreshChrome();
    SaveSession();
}

// A tab, or a pin or a folder of the profile, with or without a tab.
void BrowserWindow::MoveTabToSpace(int64 id, const std::string& space)
{
    auto* tab = FindTabByID(id);
    if (const auto* place = PinsOn() ? PlaceOfPin(PinOrFolder(id)) : nullptr) {
        if (place->space == ResolveSpace(fSpaceList, space).id) return;
        BMessage move(kPinCommand);
        move.AddString("action", "space");
        move.AddInt64("id", id);
        move.AddString("space", ResolveSpace(fSpaceList, space).id.c_str());
        PinCommand(move);
        return;
    }
    if (!tab || !SpacesOn() || tab->pinned) return;
    const auto& target = ResolveSpace(fSpaceList, space);
    if (ResolveSpace(fSpaceList, tab->space).id == target.id) return;
    NoteTabChange("Move tab to space");
    tab->space = target.id;
    // A tile shows with its tiling: it leaves it (#336).
    if (TilingOf(id)) UntileTab(id);
    if (id == fSelected) {
        // The window stays in its space: the next tab there.
        int64 next = 0;
        for (size_t i = 0; i < fTabs.size() && !next; ++i)
            if (fTabs[i].id != id && !fTabs[i].hidden && TabInSpace(fSpaceList, fSpace, fTabs[i].space, fTabs[i].pinned, fTabs[i].container))
                next = fTabs[i].id;
        if (next) SelectTab(next);
        else SelectSpace(target.id);
    }
    RefreshChrome();
    SaveSession();
}

// Dragged to a space's mark, or into a space that the drag has shown (#1360):
// with it the other tabs that are selected. Without a drag, from a menu.
void BrowserWindow::DropInSpace(int64 id, const BMessage& message)
{
    const std::string space = message.GetString("space", "");
    const int32 drag = message.GetInt32("drag", 0);
    if (!drag) { MoveTabToSpace(id, space); return; }
    std::vector<int64> moving { id };
    if (const auto* dragged = FindTabByID(id); dragged && dragged->highlighted)
        for (const auto& tab : fTabs) if (tab.highlighted && !tab.pinned && tab.id != id) moving.push_back(tab.id);
    // One change, with the places that it passed on its way.
    if (drag != fNotedDrag && FindTabByID(id) && !FindTabByID(id)->pinned) NoteTabChange("Move tab to space");
    const bool pin = PinsOn() && PlaceOfPin(PinOrFolder(id));
    fNotedDrag = drag;
    if (!pin) ++fTabChangeDepth;
    for (const int64 each : moving) MoveTabToSpace(each, space);
    if (!pin) {
        if (message.HasInt32("index") && FindTabByID(id))
            MoveTabTo(id, TabIndexForStrip(size_t(std::max<int32>(0, message.GetInt32("index", 0))), id));
        --fTabChangeDepth;
    }
}

std::string BrowserWindow::SpaceLabelText(const SpaceEntry& entry) const
{
    return entry.space.name + (fShutSpaces.contains(entry.id.empty() ? kDefaultSpaceID : entry.id) ? " (locked)" : "");
}

void BrowserWindow::UpdateSpaceFoot()
{
    std::vector<SpaceLabel> labels;
    auto SpaceColor = [](const std::string& color) { return color.empty() ? rgb_color {0, 0, 0, 0} : TabGroupColor(color); };
    if (SpacesOn() && fSpaceList.size() > 1) {
        for (const auto& entry : fSpaceList)
            labels.push_back({entry.id, SpaceLabelText(entry), SpaceMark(entry.space), SpaceColor(entry.space.color), entry.id == fSpace, entry.space.theme});
    } else if (SpacesOn()) {
        // One space: the foot only offers New Space.
        const auto& only = ActiveSpace();
        labels.push_back({only.id, SpaceLabelText(only), SpaceMark(only.space), SpaceColor(only.space.color), true, only.space.theme});
    }
    fTabStrip->SetSpaces(std::move(labels));
#if SUMMIT_MODERN_WEBKIT
    ThemeAddressRow();
#endif
}

void BrowserWindow::FillSpaceMenu(BMenu* menu, const std::string& id)
{
    const auto& entry = ResolveSpace(fSpaceList, id);
    // The default space is saved as "home" once it is changed.
    const std::string key = entry.id.empty() ? kDefaultSpaceID : entry.id;
    auto action = [&](const char* label, const char* name) {
        auto* message = new BMessage(kSpaceAction);
        message->AddString("space", key.c_str());
        message->AddString("action", name);
        return new BMenuItem(label, message);
    };
    menu->AddItem(action("Rename…", "edit"));
    auto* colors = new BMenu("Color");
    for (const auto& [name, label] : kSpaceColors) {
        auto* message = new BMessage(kSpaceAction);
        message->AddString("space", key.c_str());
        message->AddString("action", "color");
        message->AddString("color", name);
        auto* item = NewColorMenuItem(label, message, BrowserWindow::TabGroupColor(name));
        item->SetMarked(entry.space.color == name);
        colors->AddItem(item);
    }
    auto* plain = new BMessage(kSpaceAction);
    plain->AddString("space", key.c_str());
    plain->AddString("action", "color");
    plain->AddString("color", "");
    colors->AddSeparatorItem();
    auto* none = new BMenuItem("None", plain);
    none->SetMarked(entry.space.color.empty());
    colors->AddItem(none);
    colors->SetTargetForItems(this);
    menu->AddItem(colors);
    menu->AddItem(action("Theme…", "edit-theme"));
    // The container its new tabs open in.
    auto* containers = new BMenu("Container for new tabs");
    auto container = [&](const char* label, uint32 value, std::optional<rgb_color> color) {
        auto* message = new BMessage(kSpaceAction);
        message->AddString("space", key.c_str());
        message->AddString("action", "container");
        message->AddUInt32("container", value);
        auto* item = color ? NewColorMenuItem(label, message, *color) : new BMenuItem(label, message);
        item->SetMarked(entry.container == value);
        containers->AddItem(item);
    };
    container("No container", 0, std::nullopt);
    for (const auto& info : Containers::Shared().List())
        if (!info.temporary)
            container(info.name.c_str(), info.id, rgb_color { uint8(info.rgb >> 16), uint8(info.rgb >> 8), uint8(info.rgb), 255 });
    containers->SetTargetForItems(this);
    menu->AddItem(containers);
    // "Close tabs not used for" in this space (#1361).
    auto* unused = new BMenu("Close tabs not used for");
    auto hours = [&](const char* label, int32 value) {
        auto* message = new BMessage(kSpaceAction);
        message->AddString("space", key.c_str());
        message->AddString("action", "hours");
        message->AddInt32("hours", value);
        auto* item = new BMenuItem(label, message);
        item->SetMarked(entry.space.hours == value);
        unused->AddItem(item);
    };
    hours("As in Settings", -1);
    unused->AddSeparatorItem();
    for (const int choice : kCloseUnusedChoices)
        hours((!choice ? "Never" : choice < 24 ? std::to_string(choice) + " hours"
            : choice == 24 ? "1 day" : std::to_string(choice / 24) + " days").c_str(), choice);
    unused->SetTargetForItems(this);
    menu->AddItem(unused);
    menu->AddSeparatorItem();
    auto* earlier = action(fTabStrip->Vertical() ? "Move space left" : "Move space earlier", "earlier");
    auto* later = action(fTabStrip->Vertical() ? "Move space right" : "Move space later", "later");
    earlier->SetEnabled(!entry.id.empty() && fSpaceList.front().id != entry.id);
    later->SetEnabled(!entry.id.empty() && fSpaceList.back().id != entry.id);
    menu->AddItem(earlier);
    menu->AddItem(later);
    menu->AddSeparatorItem();
    menu->AddItem(action("Copy links", "copy-links"));
    auto* clear = action("Close unpinned tabs", "clear");
    clear->SetEnabled(SpaceShut(entry.id) || !TabsToClear(HygieneTabs(), entry.id).empty());
    menu->AddItem(clear);
    if (PinsOn() && entry.id == ActiveSpace().id) {
        auto* back = new BMessage(kTabCommand);
        back->AddString("action", "return-pins");
        auto* pins = new BMenuItem("Return all pinned tabs to their pages", back);
        pins->SetEnabled(!LeftPins().empty());
        menu->AddItem(pins);
    }
    menu->AddSeparatorItem();
    AddSpaceLockItems(menu, key);
    menu->AddSeparatorItem();
    auto* remove = action("Delete space", "delete");
    remove->SetEnabled(fSpaceList.size() > 1);
    menu->AddItem(remove);
}

// The other spaces, or a new one, for a tab.
void BrowserWindow::FillMoveToSpaceMenu(BMenu* spaces, int64 id)
{
    const auto* clicked = FindTabByID(id);
    const auto& current = clicked ? ResolveSpace(fSpaceList, clicked->space) : ActiveSpace();
    for (const auto& entry : fSpaceList) {
        if (entry.id == current.id && !(clicked && clicked->space == kFavorites)) continue;
        auto* move = new BMessage(kMoveTabToSpace);
        move->AddInt64("id", id);
        move->AddString("space", entry.id.c_str());
        spaces->AddItem(new BMenuItem((SpaceMark(entry.space) + "  " + SpaceLabelText(entry)).c_str(), move));
    }
    if (spaces->CountItems()) spaces->AddSeparatorItem();
    auto* fresh = new BMessage(kMoveTabToSpace);
    fresh->AddInt64("id", id);
    fresh->AddBool("new", true);
    spaces->AddItem(new BMenuItem("New space…", fresh));
    spaces->SetTargetForItems(this);
}

void BrowserWindow::ShowSpaceMenu(const BMessage& message)
{
    BPoint where;
    if (message.FindPoint("where", &where) != B_OK || IsClosing() || !SpacesOn()) return;
    auto* menu = new CancellableMenu("space", fMenusCancelled);
    if (message.GetBool("list", false)) {
        // The collapsed sidebar's one mark: every space, then New Space.
        for (const auto& entry : fSpaceList) {
            auto* select = new BMessage(kSelectSpace);
            select->AddString("space", entry.id.c_str());
            auto* item = new BMenuItem((SpaceMark(entry.space) + "  " + SpaceLabelText(entry)).c_str(), select);
            item->SetMarked(entry.id == fSpace);
            menu->AddItem(item);
        }
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("New space…", new BMessage(kNewSpace)));
    } else FillSpaceMenu(menu, message.GetString("space", ""));
    menu->SetTargetForItems(this);
    menu->SetAsyncAutoDestruct(true);
    // Above the foot: the menu opens upwards from the point.
    menu->Go(where, true, false, true);
}

void BrowserWindow::RefreshSpacesMenu()
{
    if (!fSpacesMenu) return;
    while (auto* item = fSpacesMenu->RemoveItem(int32(0))) delete item;
    fSpacesMenu->SetEnabled(SpacesOn());
    if (!SpacesOn()) return;
    for (const auto& entry : fSpaceList) {
        auto* select = new BMessage(kSelectSpace);
        select->AddString("space", entry.id.c_str());
        auto* item = new BMenuItem((SpaceMark(entry.space) + "  " + SpaceLabelText(entry)).c_str(), select);
        item->SetMarked(entry.id == fSpace || (fSpaceList.size() == 1));
        fSpacesMenu->AddItem(item);
    }
    fSpacesMenu->AddSeparatorItem();
    auto* next = new BMessage(kSwitchSpace);
    next->AddInt32("direction", 1);
    next->AddString("action", "next");
    auto* previous = new BMessage(kSwitchSpace);
    previous->AddInt32("direction", -1);
    previous->AddString("action", "previous");
    auto* nextItem = new BMenuItem("Next space", next);
    auto* previousItem = new BMenuItem("Previous space", previous);
    SetCommandKeys(nextItem, "next-space", kNextSpaceKey, kSwitchSpaceModifiers);
    SetCommandKeys(previousItem, "previous-space", kPreviousSpaceKey, kSwitchSpaceModifiers);
    nextItem->SetEnabled(fSpaceList.size() > 1);
    previousItem->SetEnabled(fSpaceList.size() > 1);
    fSpacesMenu->AddItem(nextItem);
    fSpacesMenu->AddItem(previousItem);
    fSpacesMenu->AddSeparatorItem();
    fSpacesMenu->AddItem(new BMenuItem("New space…", new BMessage(kNewSpace)));
    auto* lock = new BMessage(kTabCommand);
    lock->AddString("action", "lock-spaces");
    auto* lockItem = new BMenuItem("Lock all spaces", lock);
    lockItem->SetEnabled(fShutSpaces != fLockableSpaces);
    fSpacesMenu->AddItem(lockItem);
    AddGoneSpaceItems(fSpacesMenu);
    auto* current = new BMenu("Current space");
    FillSpaceMenu(current, fSpace);
    current->SetTargetForItems(this);
    fSpacesMenu->AddItem(current);
    fSpacesMenu->SetTargetForItems(this);
}

void BrowserWindow::SpaceMessage(BMessage* message)
{
    if (IsClosing()) return;
    switch (message->what) {
        case kSelectSpace:
            fStripFocusUntil = message->GetBool("keep_focus", false) ? system_time() + 1000000 : 0;
            SelectSpace(message->GetString("space", ""));
            return;
        case kSwitchSpace:
            if (SpacesOn() && fSpaceList.size() > 1)
                SelectSpace(NeighbourSpace(fSpaceList, fSpace, message->GetInt32("direction", 1)));
            return;
        case kSpaceMenu:
            ShowSpaceMenu(*message);
            return;
        case kMoveTabToSpace: {
            const int64 tab = message->GetInt64("id", message->GetInt32("id", 0));
            if (message->GetBool("new", false)) {
                (new SpaceNameWindow(this, "", Space {}, tab))->Show();
                return;
            }
            DropInSpace(tab, *message);
            return;
        }
        case kNewSpace: {
            if (!SpacesOn()) return;
            if (!message->GetBool("named", false)) {
                (new SpaceNameWindow(this, "", Space {}, 0))->Show();
                return;
            }
            // A colour no space has yet, and the container of the tab the
            // window shows (as Zen's).
            std::string color;
            for (const char* name : {"blue", "green", "purple", "orange", "red", "cyan", "pink", "yellow", "grey"}) {
                if (std::none_of(fSpaceList.begin(), fSpaceList.end(), [&](const SpaceEntry& entry) { return entry.space.color == name; })) {
                    color = name;
                    break;
                }
            }
            const auto* active = ActiveTab();
            const uint32 container = active && active->container && !Containers::Shared().IsTemporary(active->container) ? active->container : 0;
            const std::string name = message->GetString("name", ""), icon = message->GetString("icon", "");
            std::string created, home;
            fShared->Change([&](Profile& profile) -> uint32 {
                created = AddSpace(profile.spaces, name, color, icon, &home);
                if (created.empty()) return 0;
                if (container) profile.spaceContainers[created] = container;
                return SharedProfile::kSettingsChanged;
            });
            if (created.empty()) return;
            // The tabs that were in the one space are in Home now.
            for (auto& tab : fTabs) if (tab.space.empty()) tab.space = home;
            if (fSpace.empty()) fSpace = home;
            RefreshSpaces();
            if (const int64 tab = message->GetInt64("tab", 0)) MoveTabToSpace(tab, created);
            else SelectSpace(created);
            UpdateSpaceFoot();
            RefreshChrome();
            return;
        }
        case kSpaceAction: {
            const std::string id = message->GetString("space", "");
            const std::string action = message->GetString("action", "");
            if (SpaceLockAction(*message, id, action)) return;
            if (action == "edit") {
                const auto& entry = ResolveSpace(fSpaceList, id);
                if (entry.id.empty()) {
                    // The default space is not saved yet: renaming makes it.
                    (new SpaceNameWindow(this, "home", entry.space, 0))->Show();
                } else (new SpaceNameWindow(this, entry.id, entry.space, 0))->Show();
                return;
            }
            if (action == "clear") { ClearSpace(ResolveSpace(fSpaceList, id).id); return; }
            if (action == "copy-links") { CopySpaceLinks(ResolveSpace(fSpaceList, id).id); return; }
            if (action == "edit-theme") {
                const auto& entry = ResolveSpace(fSpaceList, id);
                ShowSpaceThemeWindow(this, entry.id.empty() ? kDefaultSpaceID : entry.id, entry.space.name, entry.space.color, entry.space.theme);
                return;
            }
            fShared->Change([&](Profile& profile) -> uint32 {
                // The default space becomes a real one when it is changed.
                if (id == kDefaultSpaceID && !profile.spaces.contains(id) && profile.spaces.empty())
                    profile.spaces[kDefaultSpaceID] = Space { kDefaultSpaceName, "", "", 0 };
                bool changed = false;
                if (action == "rename") {
                    changed |= RenameSpace(profile.spaces, id, message->GetString("name", ""));
                    changed |= SetSpaceIcon(profile.spaces, id, message->GetString("icon", ""));
                } else if (action == "color") changed = SetSpaceColor(profile.spaces, id, message->GetString("color", ""));
                else if (action == "theme") {
                    SpaceTheme theme;
                    const char* color = nullptr;
                    for (int32 i = 0; message->FindString("colors", i, &color) == B_OK; ++i)
                        if (uint32_t rgb = 0; ParseThemeColor(color, rgb)) theme.colors.push_back(rgb);
                    theme.angle = message->GetInt32("angle", theme.angle);
                    theme.strength = message->GetInt32("strength", theme.strength);
                    theme.grain = message->GetInt32("grain", theme.grain);
                    changed = SetSpaceTheme(profile.spaces, id, theme);
                } else if (action == "container" && profile.spaces.contains(id)) {
                    // (int32 from scripts: hey.)
                    const uint32 container = message->GetUInt32("container", uint32(message->GetInt32("container", 0)));
                    auto& current = profile.spaceContainers[id];
                    changed = current != container;
                    current = container;
                    if (!container) profile.spaceContainers.erase(id);
                } else if (action == "hours") changed = SetSpaceHours(profile.spaces, id, message->GetInt32("hours", -1));
                else if (action == "earlier" || action == "later")
                    changed = MoveSpace(profile.spaces, id, action == "earlier" ? -1 : 1);
                else if (action == "delete") {
                    changed = RemoveSpace(profile.spaces, profile.spaceContainers, id);
                    // Its tabs are the first space's now: nothing stays hidden.
                    if (changed) spacelock::RemoveLock(profile, id);
                }
                return changed ? SharedProfile::kSettingsChanged : 0;
            });
            if (action == "delete" && fSpace == id) fSpace.clear();
            if (action == "color" || action == "theme" || action == "container" || action == "rename"
                || action == "hours") {
                // Edits of the unsaved default space name it in this window too.
                if (fSpace.empty() && id == kDefaultSpaceID) fSpace = id;
            }
            if (RefreshSpaces()) {
                // A deleted space's tabs are the first space's now.
                SelectTab(fSelected);
                UpdateSpaceFoot();
                RefreshChrome();
                SaveSession();
            }
            return;
        }
    }
}
}
#endif
