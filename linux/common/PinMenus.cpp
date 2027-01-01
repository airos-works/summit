// Summit for Linux: what the menus of a pinned tab and of a folder of them
// offer (#1030), for GNOME and KDE. Each drag of the sidebar has its item here.
// Window::pinCommand (Pins.cpp) does them.
#include "Browser.h"

#include "core/PlaceLinks.h"

namespace summit::desktop {

using Command = Window::PinCommand;
using Item = Window::PinMenuItem;

namespace {
Item Separator()
{
    return { .separator = true };
}
} // namespace

std::string Window::pinFolderTitle(const std::string& id) const
{
    const auto& pins = fBrowser->profile().pins;
    const auto found = pins.find(id);
    return found == pins.end() ? std::string() : summit::PinLabel(found->second);
}

// Where else it can go. A tab's menu is long, so there they are in a menu of
// their own; a folder's is short.
void Window::addPinPlaces(std::vector<PinMenuItem>& menu, const std::string& pin, uint64_t tab) const
{
    const auto& pins = fBrowser->profile().pins;
    const auto spaces = fBrowser->spaces();
    const auto* place = fBrowser->placeOfPin(pin);
    const std::string space = place ? place->space : activeSpace().id;
    const bool page = place && !place->pin.folder;
    const auto command = [&](Command::Do what, const std::string& into = {}) { return Command { .what = what, .pin = pin, .tab = tab, .into = into }; };
    Item where { .label = page ? "Move Pin" : "Move to Folder" };
    const auto steps = [&](std::vector<PinMenuItem>& into) {
        for (const bool down : { false, true }) {
            auto copy = pins;
            into.push_back({ .label = down ? "Move Down" : "Move Up", .command = command(down ? Command::Do::Down : Command::Do::Up),
                .enabled = summit::ShiftPin(copy, spaces, pin, down) });
        }
        if (!place->parent.empty())
            into.push_back({ .label = "Remove from Folder", .command = command(Command::Do::Out) });
    };
    if (page) {
        steps(where.items);
        where.items.push_back(Separator());
    }
    where.items.push_back({ .label = page ? "To a New Folder…" : "New Folder…", .command = command(Command::Do::FolderAround), .ask = Item::Ask::Name });
    bool separated = false;
    for (const auto& each : fBrowser->fPlacedPins) {
        if (each.space != space || !each.pin.folder || (place && (place->parent == each.id || !summit::CanMovePin(pins, spaces, pin, space, each.id))))
            continue;
        if (!std::exchange(separated, true))
            where.items.push_back(Separator());
        const auto title = pinFolderTitle(each.id);
        where.items.push_back({ .label = page ? "To “" + title + "”" : title, .command = command(Command::Do::Into, each.id) });
    }
    menu.push_back(std::move(where));
    if (place && !page)
        steps(menu);
}

void Window::addPinSpaces(std::vector<PinMenuItem>& menu, const std::string& pin) const
{
    const auto spaces = fBrowser->spaces();
    const auto* place = fBrowser->placeOfPin(pin);
    if (!place || spaces.size() < 2)
        return;
    Item to { .label = "Move to Space" };
    for (const auto& entry : spaces)
        if (entry.id != place->space)
            to.items.push_back({ .label = summit::SpaceMark(entry.space) + "  " + entry.space.name,
                .command = { .what = Command::Do::Space, .pin = pin, .space = entry.id } });
    menu.push_back(std::move(to));
}

// For the menu of any tab, below Pin Tab: empty where the pins are not the
// profile's, or the tab may be none of them (mayPin).
std::vector<Window::PinMenuItem> Window::pinMenu(const Tab& tab) const
{
    std::vector<PinMenuItem> menu;
    if (!mayPin(tab))
        return menu;
    const auto* place = fBrowser->placeOfPin(tab.fPinID);
    const bool favorite = place && place->space == summit::kFavorites;
    menu.push_back({ .label = favorite ? "Remove from Favorites" : "Add to Favorites",
        .command = { .what = favorite ? Command::Do::Unfavorite : Command::Do::Favorite, .pin = tab.fPinID, .tab = tab.fId } });
    addPinPlaces(menu, tab.fPinID, tab.fId);
    if (place)
        addPinSpaces(menu, tab.fPinID);
    return menu;
}

std::vector<Window::PinMenuItem> Window::pinFolderMenu(const std::string& id) const
{
    std::vector<PinMenuItem> menu;
    const auto* place = pinsOn() ? fBrowser->placeOfPin(id) : nullptr;
    if (!place || !place->pin.folder)
        return menu;
    const auto command = [&](Command::Do what) { return Command { .what = what, .pin = id }; };
    if (place->space != summit::kFavorites)
        menu.push_back({ .label = fClosedPins.contains(id) ? "Expand" : "Collapse", .command = command(Command::Do::Toggle) });
    const bool pages = !summit::PinsIn(fBrowser->profile(), id).empty();
    menu.push_back({ .label = "Open All", .command = command(Command::Do::OpenAll), .enabled = pages });
    menu.push_back({ .label = "Copy Links", .command = command(Command::Do::Links), .enabled = pages });
    menu.push_back({ .label = "New Folder Inside…", .command = command(Command::Do::FolderInside), .enabled = place->depth + 1 < summit::kMaxPinDepth, .ask = Item::Ask::Name });
    menu.push_back({ .label = "Name Folder…", .command = command(Command::Do::Name), .ask = Item::Ask::Name, .value = pinFolderTitle(id) });
    menu.push_back({ .label = "Change Folder Icon…", .command = command(Command::Do::Icon), .ask = Item::Ask::Icon, .value = place->pin.icon });
    Item colors { .label = "Color" };
    const auto now = place->pin.color;
    const auto color = [&](const char* label, const char* name) {
        auto set = command(Command::Do::Color);
        set.text = name;
        colors.items.push_back({ .label = label, .command = set, .checked = now == name });
    };
    color("None", "");
    for (const auto& each : kTabGroupColors)
        color(each.label, each.name);
    menu.push_back(std::move(colors));
    menu.push_back(Separator());
    const bool favorite = place->space == summit::kFavorites;
    menu.push_back({ .label = favorite ? "Remove from Favorites" : "Add to Favorites", .command = command(favorite ? Command::Do::Unfavorite : Command::Do::Favorite) });
    addPinPlaces(menu, id, 0);
    addPinSpaces(menu, id);
    menu.push_back(Separator());
    menu.push_back({ .label = "Ungroup", .command = command(Command::Do::Ungroup) });
    menu.push_back({ .label = "Delete Folder", .command = command(Command::Do::Delete) });
    return menu;
}

} // namespace summit::desktop
