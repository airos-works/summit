#include "Browser.h"
#include "Containers.h"
#include "Menu.h"
#include "MenuLook.h"
#include "core/SpaceLock.h"
#include "core/TabOrganizer.h"

// What a person does with spaces (#1033): the menus, making, renaming and
// deleting one, and moving a tab. The rules are Spaces.cpp's and
// core/Spaces.h's. docs/spaces.md.
namespace summit::win {
namespace {
std::wstring nameOf(const SpaceEntry& entry) { return wide(DisplayText(entry.space.name, 60)); }

// Its icon goes before the name; without one the name says it all.
std::wstring itemOf(const SpaceEntry& entry)
{
    return PopupMenu::plain((entry.space.icon.empty() ? L"" : wide(entry.space.icon) + L"  ") + nameOf(entry));
}

std::wstring hoursLabel(int hours)
{
    if (!hours) return L"Never";
    return std::to_wstring(hours < 24 ? hours : hours / 24) + (hours < 24 ? L" hours" : hours == 24 ? L" day" : L" days");
}

HBITMAP dotOf(const std::string& color, int side, bool ticked = false)
{
    // Without a color a gray ring: the rows of a list are alike.
    if (color.empty()) return colorDot(RGB(128, 134, 139), !ticked, side, ticked);
    const auto rgb = FindGroupColor(color).rgb;
    return colorDot(RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255), false, side, ticked);
}

// Its name and icon.
std::optional<std::pair<std::string, std::string>> askSpace(HWND owner, const std::wstring& title, const std::wstring& accept, const Space& now)
{
    FormField name { L"Name", wide(now.name), L"Such as Work", kMaxSpaceName };
    FormField icon { L"Icon", wide(now.icon), L"The first letter of the name", kMaxTabIcon };
    icon.choices = {
        { L"\U0001F3E0", L"Home" }, { L"\U0001F4BC", L"Work" }, { L"\U0001F4DA", L"Books" }, { L"\U0001F4DD", L"Notes" }, { L"\U0001F4AC", L"Chat" }, { L"\U0001F6D2", L"Shopping" },
        { L"\u2708\uFE0F", L"Travel" }, { L"\U0001F3B5", L"Music" }, { L"\U0001F3AE", L"Games" }, { L"\u2B50", L"Star" }, { L"\u2764\uFE0F", L"Heart" }, { L"\U0001F4A1", L"Idea" },
    };
    const auto answer = askForm(owner, title, { name, icon }, accept, L"An icon is an emoji, or one or two letters. Win+period has all emoji.", nullptr,
        [](const std::vector<std::wstring>& values) -> FormProblem {
            return { 0, CleanTabName(utf8(values[0])).empty() ? L"Enter a name." : L"" };
        });
    if (!answer) return std::nullopt;
    return std::pair { CleanTabName(utf8((*answer)[0])), CleanTabIcon(utf8((*answer)[1])) };
}
}

// ---- The profile's list ----

// Edits one space by its key in the profile. The space of a profile without
// any becomes a real one with that.
bool Application::editSpace(const std::string& id, const std::function<bool(const std::string& key)>& edit)
{
    const std::string key = id.empty() ? std::string(kDefaultSpaceID) : id;
    const auto before = profile.spaces;
    if (profile.spaces.empty() && key == kDefaultSpaceID) profile.spaces[key] = Space { kDefaultSpaceName, "", "", 0 };
    if (!profile.spaces.contains(key) || !edit(key)) {
        profile.spaces = before;
        return false;
    }
    refreshSpaces();
    schedule();
    return true;
}

// ---- Moving and making ----

// Out of its group and split view, which are in one space.
void Window::moveTabToSpace(Tab& item, const std::string& id)
{
    if (!spacesOn() || strip.Find(item.id)->pinned) return;
    const auto target = ResolveSpace(app.spaces(), id);
    if (spaceOf(item).id == target.id) return;
    changing("Move tab to space");
    const auto moving = item.id;
    if (&item == tab()) {
        // The window stays in its space while that has another tab: the next
        // one, else the one before, not in a closed group while there is another.
        int64_t next = 0;
        const auto here = activeSpace().id;
        for (int pass = 0; !next && pass < 2; ++pass) {
            const auto good = [&](size_t i) { return i != active && inSpace(*tabs[i], here) && (pass || !strip.Hidden(tabs[i]->id)); };
            for (size_t i = active + 1; !next && i < tabs.size(); ++i) if (good(i)) next = tabs[i]->id;
            for (size_t i = active; !next && i-- > 0;) if (good(i)) next = tabs[i]->id;
        }
        if (next) selectTab(next);
    }
    auto* moved = findTab(moving);
    if (!moved) return;
    dropTile(moving);
    while (strip.Find(moving)->group && strip.Ungroup({ moving })) { }
    moved->space = target.id;
    tilingsChanged();
    showToast(L"Moved the tab to " + nameOf(target) + L".", L"Undo", [this] { undoTabs(false); });
}

// moving: a tab that goes into it; otherwise the window shows it.
void Window::newSpace(int64_t moving)
{
    if (!spacesOn() || app.spaces().size() >= kMaxSpaces) return;
    const auto answer = askSpace(hwnd, L"New space", L"Create", {});
    if (!answer) return;
    // A color that no space has yet.
    std::string color;
    for (const char* each : { "blue", "green", "purple", "orange", "red", "cyan", "pink", "yellow", "grey" })
        if (color.empty() && std::ranges::none_of(app.spaces(), [&](const auto& entry) { return entry.space.color == each; })) color = each;
    // Its new tabs open in the container of the tab on show.
    const auto container = app.containers && tab() && !app.containers->temporary(tab()->container) ? app.containers->known(tab()->container) : 0;
    const auto made = AddSpace(app.profile.spaces, answer->first, color, answer->second);
    if (made.empty()) return showToast(L"The space could not be made.");
    if (container) app.profile.spaceContainers[made] = container;
    app.refreshSpaces();
    app.schedule();
    if (auto* item = moving ? findTab(moving) : nullptr) moveTabToSpace(*item, made);
    else if (!moving) selectSpace(made);
}

void Window::renameSpace(const std::string& id)
{
    const auto entry = ResolveSpace(app.spaces(), id);
    const auto answer = askSpace(hwnd, L"Rename space", L"Rename", entry.space);
    // It may have gone, or become a real one, while the dialog was open.
    if (!answer) return;
    const auto key = SpaceAfterChange(app.spaces(), entry.id);
    if (key != entry.id && !entry.id.empty()) return;
    app.editSpace(key, [&](const std::string& found) {
        const bool renamed = RenameSpace(app.profile.spaces, found, answer->first);
        return SetSpaceIcon(app.profile.spaces, found, answer->second) || renamed;
    });
}

void Window::deleteSpace(const std::string& id)
{
    if (app.spaces().size() < 2 || !HasSpace(app.spaces(), id)) return;
    if (!spacelock::MayShow(app.profile, id)) return unlockSpace(id, [id](Window& window) { window.deleteSpace(id); });
    const auto entry = ResolveSpace(app.spaces(), id);
    size_t held = 0;
    for (const auto& window : app.windows)
        if (window->spacesOn() && !window->closing)
            for (const auto& item : window->tabs) held += !window->strip.Find(item->id)->pinned && window->spaceOf(*item).id == id;
    if (held) {
        const auto& first = app.spaces()[app.spaces().front().id == id ? 1 : 0];
        if (!askQuestion(hwnd, L"Delete space", L"Delete the space “" + nameOf(entry) + L"”? Its " + (held == 1 ? L"tab goes" : std::to_wstring(held) + L" tabs go")
                + L" to “" + nameOf(first) + L"” and stay" + (held == 1 ? L"s" : L"") + L" open.", L"Delete")) return;
    }
    if (!spacelock::MayShow(app.profile, id)) return; // shut while the question was there
    spacelock::RemoveLock(app.profile, id);
    app.editSpace(id, [this](const std::string& key) { return RemoveSpace(app.profile.spaces, app.profile.spaceContainers, key); });
}

// ---- Menus ----

// The menu of one space.
void Window::spaceMenu(PopupMenu& menu, const std::string& id)
{
    const auto& all = app.spaces();
    const auto entry = ResolveSpace(all, id);
    menu.add(L"&Rename…", [this, id] { renameSpace(id); });
    auto colors = menu.sub(L"&Color");
    const auto color = [&](const std::wstring& label, const std::string& name) {
        colors.add(label, [this, id, name] { app.editSpace(id, [&](const std::string& key) { return SetSpaceColor(app.profile.spaces, key, name); }); }, true, entry.space.color == name, true);
        colors.icon(dotOf(name, px(16), entry.space.color == name));
    };
    for (const auto& each : GroupColors()) color(wide(each.label), each.name);
    colors.separator();
    color(L"&None", {});
    if (app.containers) {
        auto box = menu.sub(L"Co&ntainer for new tabs");
        const auto now = app.containers->known(entry.container);
        const auto choice = [&](const std::wstring& label, uint32_t container) {
            box.add(label, [this, id, container] {
                app.editSpace(id, [&](const std::string& key) {
                    auto& all = app.profile.spaceContainers;
                    const auto current = all.find(key);
                    if ((current == all.end() ? 0 : current->second) == container) return false;
                    if (container) all[key] = container;
                    else all.erase(key);
                    return true;
                });
            }, true, now == container, true);
        };
        choice(L"&No container", 0);
        for (const auto& one : app.containers->all()) {
            if (app.containers->temporary(one.id)) continue;
            choice(PopupMenu::plain(wide(DisplayText(one.name, 60))), one.id);
        }
    }
    menu.add(L"&Theme…", [this, id] { themeSpace(id); });
    // A time of its own for the tabs that are closed for not being used (#1361).
    auto unused = menu.sub(L"Close tabs not &used for");
    const auto after = [&](const std::wstring& label, int hours) {
        unused.add(label, [this, id, hours] { app.editSpace(id, [&](const std::string& key) { return SetSpaceHours(app.profile.spaces, key, hours); }); }, true, entry.space.hours == hours, true);
    };
    after(L"&As in Settings (" + hoursLabel(CloseUnusedHours(app.profile.tabPreferences.closeUnusedHours)) + L")", -1);
    unused.separator();
    for (int hours : kCloseUnusedChoices) after(hoursLabel(hours), hours);
    menu.separator();
    const auto move = [this, id](int by) { return [this, id, by] { app.editSpace(id, [&](const std::string& key) { return MoveSpace(app.profile.spaces, key, by); }); }; };
    menu.add(L"Move &earlier", move(-1), all.front().id != entry.id);
    menu.add(L"Move &later", move(1), all.back().id != entry.id);
    menu.separator();
    const bool locked = !spacelock::MayShow(app.profile, entry.id);
    if (!locked) menu.add(spacelock::HasLock(app.profile, entry.id) ? L"Loc&k this space" : L"Loc&k this space…", [this, id = entry.id] { lockSpace(id); });
    else menu.add(L"Unloc&k…", [this, id = entry.id] { selectSpace(id); });
    if (spacelock::HasLock(app.profile, entry.id)) menu.add(locked ? L"Take the lock o&ff…" : L"Take the lock o&ff", [this, id = entry.id] { removeSpaceLock(id); });
    menu.separator();
    if (pinsOn()) menu.add(L"Re&turn all pinned tabs to their pages", [this, id] { returnPins(id); }, !locked && !pinsAway(id).empty());
    menu.add(L"Close &unpinned tabs", [this, id] { clearSpace(id); }, !locked && !clearable(id).empty());
    menu.add(L"Cop&y links", [this, id = entry.id] { copySpaceLinks(id); }, !locked);
    menu.separator();
    menu.add(locked ? L"&Delete space…" : L"&Delete space", [this, id] { deleteSpace(id); }, all.size() > 1);
}

// Every space, and what can be done with them.
void Window::spacesMenu(PopupMenu& menu)
{
    const auto shown = activeSpace().id;
    const auto& all = app.spaces();
    for (const auto& entry : all) {
        menu.add(itemOf(entry) + (spacelock::MayShow(app.profile, entry.id) ? L"" : L" (locked)"), [this, id = entry.id] { selectSpace(id); }, true, entry.id == shown, true);
        menu.icon(dotOf(entry.space.color, px(16), entry.id == shown));
    }
    menu.separator();
    menu.add(keyed(L"Ne&xt space", "next-space"), [this] { switchSpace(1); }, all.size() > 1);
    menu.add(keyed(L"&Previous space", "previous-space"), [this] { switchSpace(-1); }, all.size() > 1);
    menu.add(L"&New space…", [this] { newSpace(); }, all.size() < kMaxSpaces);
    menu.separator();
    if (!app.profile.spaceLocks.open.empty()) menu.add(keyed(L"Loc&k all spaces that have a lock", "lock-spaces"), [this] { app.lockSpaces(); });
    if (!spacelock::GoneSpaces(app.profile).empty()) menu.add(L"&Unlock the tabs of a deleted space…", [this] { unlockGone(); });
    menu.add(L"E&xport spaces…", [this] { exportSpaces(); });
    auto current = menu.sub(L"&Current space");
    spaceMenu(current, shown);
}

// The page of a small window goes to one of them, in the main window.
void Window::homeSpacesMenu(PopupMenu& menu)
{
    for (const auto& entry : app.spaces()) {
        menu.add(itemOf(entry), [this, id = entry.id] {
            if (auto& home = tabHome(); &home != this) app.moveToWindow(*tab(), home, &id);
        });
        menu.icon(dotOf(entry.space.color, px(16)));
    }
}

// In a tab's menu.
void Window::toSpaceMenu(PopupMenu& menu, Tab& target)
{
    if (!spacesOn() || strip.Find(target.id)->pinned) return;
    auto list = menu.sub(L"Move tab to s&pace");
    spaceChoices(list, target);
}

void Window::spaceChoices(PopupMenu& list, Tab& target)
{
    const auto* place = app.placeOfPin(target.pin);
    const auto own = place ? place->space : spaceOf(target).id;
    for (const auto& entry : app.spaces()) {
        if (entry.id == own) continue;
        list.add(itemOf(entry), [this, id = target.id, pin = place ? target.pin : std::string(), to = entry.id] {
            if (!pin.empty()) pinCommand({ .what = PinCommand::Do::Space, .pin = pin, .space = to });
            else if (auto* item = findTab(id)) moveTabToSpace(*item, to);
        });
        list.icon(dotOf(entry.space.color, px(16)));
    }
    if (place) return;
    list.separator();
    list.add(L"&New space…", [this, id = target.id] { newSpace(id); }, app.spaces().size() < kMaxSpaces);
}
}
