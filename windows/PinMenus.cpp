#include "Browser.h"
#include "Containers.h"
#include "DeviceTabs.h"
#include "Menu.h"
#include "MenuLook.h"
#include "core/SiteDefaults.h"
#include "core/TabOrganizer.h"
#include "core/PlaceLinks.h"
#include <algorithm>

// The menus of the profile's pinned tabs and of their folders (#1030). Every
// drag has its item here. What they do is Window::pinCommand's.
namespace summit::win {

using Do = PinCommand::Do;

namespace {
std::wstring titleOf(const Pin& pin) { return wide(DisplayText(PinLabel(pin), 60)); }
}

// Empty: cancelled.
std::string Window::askFolderName(const std::wstring& title, const std::wstring& accept, const std::string& now)
{
    const auto answer = askForm(hwnd, title, { { L"Name", wide(now), L"Such as Reading", kMaxTabName } }, accept, {}, nullptr,
        [](const std::vector<std::wstring>& values) -> FormProblem { return { 0, CleanTabName(utf8(values[0])).empty() ? L"Enter a name." : L"" }; });
    return answer ? CleanTabName(utf8(answer->front())) : std::string();
}

void Window::newPinFolder(PinCommand command)
{
    command.text = askFolderName(L"New folder", L"Create", {});
    if (!command.text.empty()) pinCommand(command);
}

// Up, down, out, into another folder or space.
void Window::pinPlacesMenu(PopupMenu& menu, const std::string& id)
{
    const auto& pins = app.profile.pins;
    const auto* place = app.placeOfPin(id);
    if (!place) return;
    const auto run = [this, id](Do what, const std::string& into = {}, const std::string& space = {}) {
        return [this, command = PinCommand { .what = what, .pin = id, .into = into, .space = space }] { pinCommand(command); };
    };
    const auto moves = [&](bool down) {
        auto copy = pins;
        return ShiftPin(copy, app.spaces(), id, down);
    };
    const bool tiles = place->space == kFavorites;
    menu.add(tiles ? L"&Earlier" : L"&Up", run(Do::Up), moves(false));
    menu.add(tiles ? L"&Later" : L"&Down", run(Do::Down), moves(true));
    menu.add(L"&Out of the folder", run(Do::Out), !place->parent.empty());
    menu.separator();
    menu.add(L"To a &new folder…", [this, id] { newPinFolder({ .what = Do::FolderAround, .pin = id }); }, place->depth < kMaxPinDepth);
    for (const auto& each : app.placedPins())
        if (each.space == place->space && each.pin.folder && place->parent != each.id && CanMovePin(pins, app.spaces(), id, place->space, each.id))
            menu.add(PopupMenu::plain(std::wstring(size_t(each.depth) * 4, L' ') + L"To “" + titleOf(each.pin) + L"”"), run(Do::Into, each.id));
    if (app.spaces().size() < 2 && !tiles) return;
    menu.separator();
    auto spaces = menu.sub(L"To &space");
    for (const auto& entry : app.spaces())
        spaces.add(PopupMenu::plain((entry.space.icon.empty() ? L"" : wide(entry.space.icon) + L"  ") + wide(DisplayText(entry.space.name, 60))),
            run(Do::Space, {}, entry.id), entry.id != place->space);
}

// Of a pin's tab, which is there while the menu is open (usePin).
void Window::pinMenu(Tab& target, POINT screen)
{
    dismiss();
    const auto id = target.id;
    const auto pin = target.pin;
    const auto* place = app.placeOfPin(pin);
    if (!place) return;
    const auto& profile = app.profile;
    // The menu's loop delivers messages: look the tab up again afterwards.
    auto on = [this, id](auto action) { return [this, id, action] { if (auto* chosen = findTab(id)) action(*chosen); }; };
    const bool may = mayPin(target), away = target.record.url != target.pinTarget, favorite = place->space == kFavorites;
    PopupMenu menu;
    menu.add(keyed(L"&Reload", "reload"), on([](Tab& t) { t.reload(); }), target.page);
    if (target.offTheRecord) menu.add(L"End Off-the-Record &Visit", on([](Tab& t) { t.endVisit(); }));
    else menu.add(L"Reload Off the Record", on([](Tab& t) { if (t.canGoOffTheRecord()) t.visitOffTheRecord(t.record.url); }), target.canGoOffTheRecord());
    menu.add(L"&Duplicate", on([this](Tab& t) { duplicate(t); }));
    menu.add(L"Cop&y address", on([this](Tab& t) { copyAddress(t); }));
    if (!target.unrecorded()) sendMenu(menu, *this, "Send to device", target.record.url, target.record.title);
    menu.add(target.muted ? L"Un&mute tab" : L"&Mute tab", on([this](Tab& t) { mute(t, !t.muted); }));
    if (canMuteSite(target)) menu.add(SiteMuted(profile.mutedSites, target.record.url) ? L"Unmute site" : L"Mute site", on([this](Tab& t) { muteSite(t); }));
    menu.separator();
    menu.add(L"U&npin tab", on([this](Tab& t) { pinTab(t, false); }));
    menu.add(favorite ? L"Remove from &favorites" : L"Add to &favorites", [this, pin, favorite] { pinCommand({ .what = favorite ? Do::Unfavorite : Do::Favorite, .pin = pin }); }, may);
    menu.add(L"&Back to pinned page", on([this](Tab& t) { backToPin(t); }), away);
    menu.add(L"Rena&me\tF2", on([this](Tab& t) { renameTab(t); }), may);
    menu.add(L"&Edit pin…", on([this](Tab& t) { editPin(t); }), may);
    auto page = menu.sub(L"&Page");
    page.add(L"&Use current page as pin", on([this](Tab& t) { changePin(t, "Use current page as pin", t.record.url, nullptr, t.record.title); }), may && away);
    page.add(L"&Separate from pin", on([this](Tab& t) { separateFromPin(t); }), away);
    page.add(L"Change &icon…", on([this](Tab& t) { chooseTabIcon(t); }));
    const auto host = AddressHost(target.pinTarget);
    page.add(L"Show unread &count", [this, host] {
        auto& off = app.profile.tabPreferences.unreadBadgesOff;
        if (!off.erase(host)) off.insert(host);
        layout();
        invalidate();
        app.schedule();
    }, !host.empty() && profile.tabPreferences.unreadBadges, !profile.tabPreferences.unreadBadgesOff.contains(host));
    auto move = menu.sub(L"Mo&ve");
    if (may) {
        pinPlacesMenu(move, pin);
        move.separator();
    }
    moveMenu(move, target);
    if (app.containers) app.containers->tabMenu(menu, target);
    auto split = menu.sub(L"&Split view");
    splitMenu(split, target);
    menu.separator();
    menu.add(L"Show &tab details", on([this](Tab& t) { showDetails(t); }), !fullscreen);
    menu.add(L"Un&load tab", on([this](Tab& t) { app.unloadByUser({ t.id }, hwnd); }), target.page && !onScreen(target));
    menu.add(keyed(L"&Close tab", "close-tab"), on([this](Tab& t) { closeByUser(&t); }), !target.unloaded() || away);
    std::vector<int64_t> others; // pins stay
    for (const auto* item : stripTabs()) if (!strip.Find(item->id)->pinned) others.push_back(item->id);
    menu.add(L"Close ot&her tabs", [this, others, id] { selectTab(id); closeTogether(others, {}); }, !others.empty());
    menu.add(keyed(L"Reopen closed tab", "reopen-closed-tab"), [this] { command(UndoClose); }, !app.closedID().empty());
    if (changes.CanUndo()) menu.add(L"Undo: " + wide(changes.UndoName()) + L"\tCtrl+Z", [this] { undoTabs(false); });
    if (changes.CanRedo()) menu.add(L"Redo: " + wide(changes.RedoName()) + L"\tCtrl+Shift+Z", [this] { undoTabs(true); });
    menu.show(hwnd, screen);
    tidyPins();
}

void Window::namePinFolder(const std::string& id)
{
    const auto found = app.profile.pins.find(id);
    if (found == app.profile.pins.end()) return;
    if (const auto name = askFolderName(L"Name folder", L"Save", found->second.title); !name.empty() && app.profile.pins.contains(id)) pinCommand({ .what = Do::Name, .pin = id, .text = name });
}

void Window::choosePinFolderIcon(const std::string& id)
{
    const auto found = app.profile.pins.find(id);
    if (found == app.profile.pins.end()) return;
    FormField field { L"Icon", wide(found->second.icon), L"A folder", kMaxTabIcon };
    field.choices = {
        { L"\U0001F4DA", L"Books" }, { L"\U0001F4BC", L"Work" }, { L"\U0001F3E0", L"Home" }, { L"\U0001F4DD", L"Notes" }, { L"\U0001F4AC", L"Chat" }, { L"\U0001F6D2", L"Shopping" },
        { L"\u2708\uFE0F", L"Travel" }, { L"\U0001F3B5", L"Music" }, { L"\U0001F3AC", L"Film" }, { L"\U0001F3AE", L"Games" }, { L"\u2B50", L"Star" }, { L"\u2764\uFE0F", L"Heart" },
    };
    const auto answer = askForm(hwnd, L"Change folder icon", { field }, L"Change", L"An emoji, or one or two letters. Win+period has all emoji. Leave it empty for a folder.");
    const auto now = app.profile.pins.find(id);
    if (answer && now != app.profile.pins.end()) pinCommand({ .what = Do::Look, .pin = id, .text = utf8(answer->front()), .color = now->second.color });
}

void Window::pinFolderMenu(const std::string& id, POINT screen)
{
    dismiss();
    const auto* place = app.placeOfPin(id);
    if (!place || !place->pin.folder) return;
    const auto pin = place->pin;
    const auto key = pinKey(id);
    const bool favorite = place->space == kFavorites, panel = pinPanel(key);
    PopupMenu menu;
    if (panel) menu.add(L"&Show tabs", [this, key] { openPanel(key, true); }, !pinsInFolder(id).empty());
    menu.add(L"Open &all", [this, id] { openPinsIn(id); }, !pinsInFolder(id).empty());
    menu.add(L"Cop&y links", [this, id, space = place->space] { copyLinks(PinLinks(app.profile, space, id)); }, !pinsInFolder(id).empty());
    if (vertical() && !favorite) menu.add(closedPins.contains(id) ? L"E&xpand" : L"C&ollapse", [this, id] { closePinFolder(id, !closedPins.contains(id)); });
    menu.separator();
    menu.add(L"Re&name\tF2", [this, id, key] { if (!nameRow(key, false)) namePinFolder(id); });
    menu.add(L"Change &icon…", [this, id] { choosePinFolderIcon(id); });
    auto colors = menu.sub(L"&Color");
    const auto color = [&](const std::wstring& label, const std::string& name) {
        colors.add(label, [this, id, name] {
            if (const auto now = app.profile.pins.find(id); now != app.profile.pins.end()) pinCommand({ .what = Do::Look, .pin = id, .text = now->second.icon, .color = name });
        }, true, pin.color == name, true);
        const auto rgb = FindGroupColor(name).rgb;
        colors.icon(colorDot(name.empty() ? RGB(128, 134, 139) : RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255), name.empty() && !pin.color.empty(), px(16), pin.color == name));
    };
    for (const auto& each : GroupColors()) color(wide(each.label), each.name);
    colors.separator();
    color(L"&None", {});
    menu.separator();
    menu.add(L"New folder in&side…", [this, id] { newPinFolder({ .what = Do::FolderInside, .pin = id }); }, place->depth + 1 < kMaxPinDepth);
    menu.add(favorite ? L"Remove from &favorites" : L"Add to &favorites", [this, id, favorite] { pinCommand({ .what = favorite ? Do::Unfavorite : Do::Favorite, .pin = id }); });
    auto move = menu.sub(L"&Move");
    pinPlacesMenu(move, id);
    menu.separator();
    menu.add(L"&Ungroup", [this, id] { pinCommand({ .what = Do::Ungroup, .pin = id }); });
    menu.add(L"&Delete folder", [this, id] { pinCommand({ .what = Do::Delete, .pin = id }); });
    if (changes.CanUndo()) menu.add(L"Undo: " + wide(changes.UndoName()) + L"\tCtrl+Z", [this] { undoTabs(false); });
    menu.show(hwnd, screen);
}

// Of anything of the profile's pins in the strip. False: it is none.
bool Window::pinItemMenu(int64_t key, POINT screen)
{
    if (key == morePins) return openPanel(key, true), true;
    const auto id = pinAt(key);
    if (id.empty()) return false;
    if (key < 0) pinFolderMenu(id, screen);
    else if (auto* target = usePin(id)) pinMenu(*target, screen);
    return true;
}
}
