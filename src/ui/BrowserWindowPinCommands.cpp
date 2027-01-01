// What a user does to the profile's pins (#1030): the items of the menus of a
// tab, a pin and a folder of pins, and their commands. The rules are in core
// (Pins.h). Only with PinsOn(), see BrowserWindowPins.cpp.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "FeatureMessages.h"
#include "SharedProfile.h"
#include "core/PlaceLinks.h"
#include "core/Pins.h"
#include "core/Profile.h"
#include "core/Spaces.h"
#include "core/TabHygiene.h"
#include "core/TabOrganizer.h"
#include <MenuItem.h>
#include <algorithm>
#include <optional>

namespace summit {

namespace {
BMenuItem* Command(const char* label, const char* action, int64 id, int64 folder = 0, const std::string& space = {})
{
    auto* message = new BMessage(kPinCommand);
    message->AddString("action", action);
    message->AddInt64("id", id);
    if (folder) message->AddInt64("folder", folder);
    if (!space.empty()) message->AddString("space", space.c_str());
    return new BMenuItem(label, message);
}
}

// The pin of a tab's number, or a folder's; empty for an ordinary tab.
std::string BrowserWindow::PinOrFolder(int64 id) const
{
    if (const auto* tab = FindListedTab(id)) return tab->pinID;
    return PinWithNumber(id);
}

// "Add to favorites", directly after "Pin tab".
void BrowserWindow::AddFavoriteItem(BMenu* menu, int64 id)
{
    const auto* place = PlaceOfPin(PinOrFolder(id));
    const bool favorite = place && place->space == kFavorites;
    menu->AddItem(Command(favorite ? "Remove from favorites" : "Add to favorites", favorite ? "unfavorite" : "favorite", id));
}

// Where else it can go: each drag in the sidebar has its item here. For a tab
// and a pin they are in the menu "Move"; a folder's menu is short.
void BrowserWindow::AddPinPlaceItems(BMenu* menu, int64 id)
{
    const std::string pin = PinOrFolder(id);
    const auto* place = PlaceOfPin(pin);
    const std::string space = place ? place->space : ActiveSpace().id;
    const bool folder = place && place->pin.folder;
    auto* folders = new BMenu(folder ? "Move to folder" : "To folder");
    folders->AddItem(Command("New folder…", "new", id));
    bool separated = false;
    for (const auto& each : fPlacedPins) {
        if (each.space != space || !each.pin.folder || (place && place->parent == each.id)) continue;
        if (place && !CanMovePin(fPins, fSpaceList, pin, space, each.id)) continue;
        if (!std::exchange(separated, true)) folders->AddSeparatorItem();
        const int64 into = PinNumber(each.id);
        folders->AddItem(Command(PinFolderTitle(into).c_str(), "into", id, into));
    }
    folders->SetTargetForItems(this);
    if (place) {
        for (const bool down : { false, true }) {
            auto pins = fPins;
            auto* move = Command(folder ? down ? "Move down" : "Move up" : down ? "Down" : "Up", down ? "down" : "up", id);
            move->SetEnabled(ShiftPin(pins, fSpaceList, pin, down));
            menu->AddItem(move);
        }
        if (!place->parent.empty()) menu->AddItem(Command(folder ? "Remove from folder" : "Out of the folder", "out", id));
    }
    menu->AddItem(folders);
}

void BrowserWindow::FillPinFolderCommands(BMenu* menu, int64 folder)
{
    const auto* place = PlaceOfPin(PinWithNumber(folder));
    if (!place) return;
    if (place->space == kFavorites) {
        auto* list = new BMessage(kPinFolderAction);
        list->AddInt64("folder", folder);
        list->AddString("action", "list");
        menu->AddItem(new BMenuItem("Show tabs…", list));
    } else {
        auto* toggle = new BMessage(kTogglePinFolder);
        toggle->AddInt64("folder", folder);
        menu->AddItem(new BMenuItem(fClosedPins.contains(place->id) ? "Expand" : "Collapse", toggle));
    }
    auto* inside = Command("New folder inside…", "inside", folder);
    inside->SetEnabled(place->depth + 1 < kMaxPinDepth);
    menu->AddItem(inside);
    menu->AddItem(Command("Name folder…", "rename", folder));
    menu->AddItem(Command("Change folder icon…", "icon", folder));
    menu->AddSeparatorItem();
    AddFavoriteItem(menu, folder);
    AddPinPlaceItems(menu, folder);
    if (SpacesOn() && fSpaceList.size() > 1) {
        auto* spaces = new BMenu("Move to space");
        for (const auto& entry : fSpaceList)
            if (entry.id != place->space)
                spaces->AddItem(Command((SpaceMark(entry.space) + "  " + entry.space.name).c_str(), "space", folder, 0, entry.id));
        spaces->SetTargetForItems(this);
        menu->AddItem(spaces);
    }
    menu->AddSeparatorItem();
    auto* all = Command("Open all", "open-all", folder);
    const bool any = !fShared->Read([&](const Profile& profile) { return PinsIn(profile, place->id); }).empty();
    all->SetEnabled(any);
    menu->AddItem(all);
    auto* copy = Command("Copy links", "copy-links", folder);
    copy->SetEnabled(any);
    menu->AddItem(copy);
    menu->AddSeparatorItem();
    menu->AddItem(Command("Ungroup", "ungroup", folder));
    menu->AddItem(Command("Delete folder", "delete", folder));
    menu->SetTargetForItems(this);
}

void BrowserWindow::PinCommand(const BMessage& message)
{
    if (!PinsOn() || IsClosing()) return;
    const std::string action = message.GetString("action", ""), space = message.GetString("space", "");
    const int64 id = message.GetInt64("id", 0);
    std::string pin = PinOrFolder(id);
    const std::string into = PinWithNumber(message.GetInt64("folder", 0));

    // A folder's name is asked for first: without one there is no new folder.
    if (const char* title = nullptr; message.FindString("title", &title) != B_OK
        && (action == "new" || action == "inside" || action == "make" || action == "rename")) {
        BMessage answer(message);
        answer.what = kPinCommand;
        const auto found = fPins.find(pin);
        const bool rename = action == "rename";
        if (rename && found == fPins.end()) return;
        AskForName(rename ? "Name folder" : "New folder", rename ? found->second.title : "Folder", answer);
        return;
    }
    if (action == "open-all") {
        // The alert's answer has "which", the button.
        const int32 answer = message.GetInt32("answer", message.GetInt32("which", 0), 0);
        if (answer || !message.HasInt32("which")) OpenPinsIn(pin, answer);
        return;
    }
    if (action == "copy-links") {
        if (const auto* place = PlaceOfPin(pin))
            CopyLinks(fShared->Read([&](const Profile& profile) { return PinLinks(profile, place->space, pin); }));
        return;
    }
    if (action == "icon") {
        if (const auto found = fPins.find(pin); found != fPins.end() && found->second.folder) ShowPinFolderIcon(id, found->second.icon, PinLabel(found->second));
        return;
    }
    const std::string title = CleanTabName(message.GetString("title", ""));
    const char* what = action == "favorite" ? "Add to favorites" : action == "unfavorite" ? "Remove from favorites"
        : action == "space" ? "Move to space" : action == "rename" ? "Name folder" : action == "set-icon" ? "Change folder icon"
        : action == "inside" || action == "make" ? "New folder" : action == "ungroup" ? "Ungroup" : action == "delete" ? "Delete folder"
        : action == "up" || action == "down" || action == "place" ? "Move pin" : "Move to folder";
    if (action == "place") { PlacePin(message); return; }
    size_t pages = 0;
    std::string name;
    {
        // An ordinary tab is pinned with it, as one change.
        std::optional<TabChange> change;
        if (pin.empty() && (action == "favorite" || action == "new" || action == "into")) {
            change.emplace(*this, what);
            if (UsePin(id)) PinTab(id, true, action == "favorite" ? kFavorites : "");
            pin = PinOrFolder(id);
            if (pin.empty()) return;
        }
        ChangePins(what, [&](PinMap& pins, const std::vector<SpaceEntry>& spaces) {
            if (action == "make") {
                Pin made;
                made.folder = true;
                made.title = title;
                made.space = ActiveSpace().id;
                return !AddPin(pins, spaces, made).empty();
            }
            const auto found = pins.find(pin);
            if (found == pins.end()) return false;
            const auto placed = PlacePins(pins, spaces);
            const auto at = [&](const std::string& which) {
                return std::find_if(placed.begin(), placed.end(), [&](const PlacedPin& each) { return each.id == which; });
            };
            const auto place = at(pin);
            if (action == "favorite") return MovePin(pins, spaces, pin, kFavorites, "");
            if (action == "unfavorite") return MovePin(pins, spaces, pin, ActiveSpace().id, "");
            if (action == "space") return MovePin(pins, spaces, pin, space, "");
            if (action == "up" || action == "down") return ShiftPin(pins, spaces, pin, action == "down");
            if (action == "into") return at(into) != placed.end() && MovePin(pins, spaces, pin, at(into)->space, into);
            if (action == "out") {
                // Beside the folder, one level out.
                const auto around = at(place->parent);
                return around != placed.end() && MovePin(pins, spaces, pin, place->space, around->parent, place->parent);
            }
            if (action == "new" || action == "inside") {
                Pin made;
                made.folder = true;
                made.title = title;
                made.space = place->space;
                made.parent = action == "inside" ? pin : place->parent;
                const auto fresh = AddPin(pins, spaces, made, action == "inside" ? "" : pin);
                return !fresh.empty() && (action == "inside" || MovePin(pins, spaces, pin, place->space, fresh));
            }
            if (!found->second.folder) return false;
            if (action == "rename") { found->second.title = title; return !title.empty(); }
            if (action == "set-icon") { found->second.icon = CleanTabIcon(message.GetString("icon", "")); return true; }
            if (action == "ungroup") return !UngroupPin(pins, spaces, pin).empty();
            if (action == "delete") {
                name = PinLabel(found->second);
                pages = 0;
                for (const auto& [each, gone] : RemovePin(pins, spaces, pin)) pages += !gone.folder;
                return true;
            }
            return false;
        });
        PinsChangedHere();
        KeepPinInSight(pin);
    }
    if (action == "delete" && pages)
        ShowChangeNotice("Deleted the folder " + name + " with " + std::to_string(pages) + (pages == 1 ? " pinned tab." : " pinned tabs."));
}

// Something was dropped in the strip.
void BrowserWindow::PlacePin(const BMessage& message)
{
    const int64 id = message.GetInt64("id", 0);
    const std::string to = message.GetString("to", ""), into = PinWithNumber(message.GetInt64("folder", 0)), before = PinOrFolder(message.GetInt64("before", 0));
    std::string pin = PinOrFolder(id);
    if (to == "tabs") {
        // Below the pins: an ordinary tab at that place.
        if (pin.empty() || !UsePin(id) || !FindTabByID(id)) return;
        // The strip counts the pins that have no tab too.
        const auto shown = ListedTabs(true);
        const size_t index = std::clamp<int32>(message.GetInt32("index", 0), 0, int32(shown.size()));
        const int64 next = index < shown.size() ? shown[index]->id : 0;
        TabChange change(*this, "Unpin tab");
        PinTab(id, false);
        size_t place = 0;
        for (const auto& tab : fTabs) {
            if (next && tab.id == next) break;
            if (tab.id != id) ++place;
        }
        MoveTabTo(id, place);
        return;
    }
    const std::string space = to == "favorites" ? kFavorites : ActiveSpace().id;
    std::optional<TabChange> change;
    if (pin.empty()) {
        change.emplace(*this, to == "favorites" ? "Add to favorites" : "Pin tab");
        if (!FindTabByID(id)) return;
        PinTab(id, true, space);
        pin = PinOrFolder(id);
        if (pin.empty()) return;
    }
    ChangePins("Move pin", [&](PinMap& pins, const std::vector<SpaceEntry>& spaces) { return MovePin(pins, spaces, pin, space, into, before); });
    PinsChangedHere();
}

// The selected tab's pin went to another space: the window stays where it is
// and shows its next tab, or goes there when it has none.
void BrowserWindow::KeepPinInSight(const std::string& pin)
{
    const auto* tab = FindTabByID(fSelected);
    const auto* place = PlaceOfPin(pin);
    if (!tab || !place || tab->pinID != pin || place->space == kFavorites || place->space == ActiveSpace().id) return;
    const std::string space = place->space;
    std::vector<const Tab*> here;
    for (const auto& each : fTabs) if (each.id != fSelected && InStrip(each)) here.push_back(&each);
    const auto last = std::max_element(here.begin(), here.end(), [](const Tab* a, const Tab* b) { return a->selectionOrder < b->selectionOrder; });
    if (last != here.end()) SelectTab((*last)->id);
    else SelectSpace(space);
}

}
#endif
