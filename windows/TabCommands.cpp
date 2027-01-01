#include "Browser.h"
#include "MediaPanel.h"
#include "Menu.h"
#include "Script.h"
#include "OwnPages.h"
#include "core/TabOrganizer.h"
#include <algorithm>

// What the menus of tabs, pins and spaces do, as commands for the address
// field and for keys (#1354), and what came with them: a space emptied (#1356),
// pins that left their page (#1357), all sound at once (#1367) and the panes by
// direction (#1369). docs/windows.md.
namespace summit::win {
namespace {
std::wstring counted(size_t count, const wchar_t* one, const wchar_t* many)
{
    return std::to_wstring(count) + L" " + (count == 1 ? one : many);
}
}

// ---- Pins that left their page ----

bool Window::leftPin(const Tab& target) const
{
    const auto* entry = strip.Find(target.id);
    return entry && entry->pinned && LeftPin(target.pinTarget, target.record.url);
}

void Window::backToPin(Tab& target)
{
    if (&target != tab()) selectTab(target.id);
    target.navigate(target.pinTarget);
}

std::vector<int64_t> Window::pinsAway(const std::string& id) const
{
    std::vector<int64_t> away;
    for (const auto& item : tabs) {
        // (A call goes on.)
        if (!leftPin(*item) || item->captureKinds() || !inSpace(*item, id)) continue;
        // The favorites are in every space: only with the one on show.
        const auto* place = app.pinSpace(item->pin);
        if (!place || *place != kFavorites || id == activeSpace().id) away.push_back(item->id);
    }
    return away;
}

void Window::returnPins(const std::string& id)
{
    const auto away = pinsAway(id);
    for (auto each : away) {
        // The page may be in another window that shows the same tabs.
        auto* item = findTab(each);
        if (item && item->mirror) item = app.findTab(each);
        if (!item) continue;
        if (item->unloaded()) item->window.unloadPinned(*item, true);
        else item->navigate(item->pinTarget);
    }
    showToast(away.empty() ? L"Every pinned tab is at its page." : counted(away.size(), L"pinned tab went", L"pinned tabs went") + L" back.");
}

// ---- A space emptied ----

// Their pages, in Recently Cleaned; nothing of a tab off the record.
void Window::recordCleaned(const std::vector<int64_t>& ids)
{
    if (privateMode) return;
    std::vector<summit::CleanedTab> pages;
    for (auto id : ids)
        if (const auto* old = findTab(id)) {
            auto page = old->answeredPage();
            pages.emplace_back(std::move(page.url), std::move(page.title), old->space, old->container, old->mayRecord());
        }
    app.profile.RecordCleanedTabs(std::move(pages), TabUseNow());
    app.cleanedPage->changed();
}

std::vector<int64_t> Window::clearable(const std::string& id) const
{
    return spacesOn() ? TabsToClear(hygieneTabs(), id) : std::vector<int64_t>();
}

void Window::clearSpace(const std::string& id)
{
    const auto ids = clearable(id);
    const auto name = wide(DisplayText(ResolveSpace(app.spaces(), id).space.name, 60));
    if (ids.empty()) return showToast(L"“" + name + L"” has no other tabs to close.");
    recordCleaned(ids);
    closeTogether(ids, L"Closed " + closedTabs(ids) + L" of “" + name + L"”.", true);
}

// ---- All sound ----

// Every window's. Again: those come back that it muted and nobody touched since.
void Application::muteAll(Window& from)
{
    size_t count = 0;
    const auto before = std::exchange(mutedTogether, {});
    for (const auto& window : windows)
        for (const auto& item : window->tabs)
            if (before.contains(item->id) && item->muted) window->mute(*item, false), ++count;
    if (count) return from.showToast(L"Unmuted " + counted(count, L"tab", L"tabs") + L".");
    for (const auto& window : windows)
        for (const auto& item : window->tabs)
            if (!item->mirror && item->page && !item->muted) {
                window->mute(*item, true);
                mutedTogether.insert(item->id);
            }
    count = mutedTogether.size();
    if (!count) return from.showToast(L"Every tab is muted already.");
    from.showToast(L"Muted " + counted(count, L"tab", L"tabs") + L".", L"Unmute", [this, &from] { if (!mutedTogether.empty()) muteAll(from); });
}

void Application::pauseAll(Window& from)
{
    size_t count = 0;
    for (const auto& window : windows)
        for (const auto& item : window->tabs) {
            if (!item->page || item->mirror) continue;
            count += item->audible || (item->media.known && !item->media.paused);
            askWorld(*item, L"summit-lock", "String((document.querySelectorAll('video, audio').forEach(media => media.pause()), 'paused'))", [](Tab& tab, std::optional<std::string>) {
                if (tab.media.known) MediaPanel::ask(tab); // what its card shows
            });
        }
    from.showToast(count ? L"Paused " + counted(count, L"tab", L"tabs") + L"." : std::wstring(L"Nothing is playing."));
}

// ---- The commands ----

// Where a menu opens that a command asked for: at the tab, else under the
// address field.
POINT Window::menuPlace(int64_t key) const
{
    RECT at = addressRect;
    for (const auto& item : stripItems)
        if (RECT seen; item.key == stripKey(key) && IntersectRect(&seen, &item.rect, &stripRect)) at = seen;
    POINT point { at.left + px(12), at.bottom };
    ClientToScreen(hwnd, &point);
    return point;
}

std::vector<int64_t> Window::otherTabs() const
{
    std::vector<int64_t> others; // pins stay
    for (const auto* item : stripTabs()) if (item != tab() && !strip.Find(item->id)->pinned) others.push_back(item->id);
    return others;
}

// Whether the address field offers it now; nothing: it is not one of these.
std::optional<bool> Window::offersTabCommand(unsigned id) const
{
    const auto* current = tab();
    const auto* entry = strip.Find(current->id);
    if (!entry) return std::nullopt;
    const auto& all = app.spaces();
    if (id >= GoToSpace && id < GoToSpace + 9) return spacesOn() && all.size() > id - GoToSpace;
    switch (id) {
    case NewSpace: return spacesOn() && all.size() < kMaxSpaces;
    case MoveToSpace: return spacesOn() && (entry->pinned ? all.size() > 1 && mayPin(*current) : true);
    case ClearSpace: return !clearable(activeSpace().id).empty();
    case PinTab: return !compact && (!pinsOn() || mayPin(*current));
    case FavoriteTab: case NewPinFolderHere: return pinsOn() && (id != FavoriteTab || mayPin(*current));
    case BackToPin: return leftPin(*current);
    case ReturnPins: return pinsOn() && !pinsAway(activeSpace().id).empty();
    case CloseOtherTabs: return !compact && !otherTabs().empty();
    case CloseDuplicateTabs: case SortBySite: case SortByTitle: case UnloadTab: return !compact && tabs.size() > 1;
    case PaneLeft: case PaneRight: case PaneUp: case PaneDown: return paneBeside(id);
    case MuteAllTabs: case PauseAllMedia: return true;
    default: return std::nullopt;
    }
}

int64_t Window::paneBeside(unsigned id) const
{
    const auto side = id == PaneLeft ? TileSide::Left : id == PaneRight ? TileSide::Right : id == PaneUp ? TileSide::Top : TileSide::Bottom;
    const auto* tiling = shownTiling();
    return tiling ? TileTowards(*tiling, tab()->id, side) : 0;
}

bool Window::tabCommand(unsigned id)
{
    auto& current = *tab();
    if (id >= GoToSpace && id < GoToSpace + 9) {
        if (spacesOn() && app.spaces().size() > id - GoToSpace) selectSpace(app.spaces()[id - GoToSpace].id);
        return true;
    }
    const bool can = offersTabCommand(id).value_or(false);
    switch (id) {
    case MoveToSpace:
        if (can) {
            PopupMenu menu;
            spaceChoices(menu, current);
            menu.show(hwnd, menuPlace(current.id));
        }
        return true;
    case ClearSpace: if (spacesOn()) clearSpace(activeSpace().id); return true;
    case FavoriteTab:
        if (can) {
            const auto* place = app.placeOfPin(current.pin);
            pinCommand({ .what = place && place->space == kFavorites ? PinCommand::Do::Unfavorite : PinCommand::Do::Favorite, .tab = current.id });
        }
        return true;
    case NewPinFolderHere: if (can) newPinFolder({ .what = PinCommand::Do::NewFolder }); return true;
    case BackToPin: if (can) backToPin(current); return true;
    case ReturnPins: if (pinsOn()) returnPins(activeSpace().id); return true;
    case CloseOtherTabs: if (can) closeTogether(otherTabs(), {}); return true;
    case UnloadTab:
        if (!can) return true;
        // Another is on show first: the one used last.
        {
            const Tab* next = nullptr;
            for (const auto* item : stripTabs()) if (item != &current && !onScreen(*item) && (!next || item->turn > next->turn)) next = item;
            if (!next) return showToast(L"There is no other tab here to show."), true;
            const auto leaving = current.id;
            selectTab(next->id);
            app.unloadByUser({ leaving }, hwnd);
        }
        return true;
    case PaneLeft: case PaneRight: case PaneUp: case PaneDown: if (const auto beside = paneBeside(id)) selectTab(beside); return true;
    case MuteAllTabs: app.muteAll(*this); return true;
    case PauseAllMedia: app.pauseAll(*this); return true;
    default: return false;
    }
}

// Chosen in the address field's list.
void Window::showPlace(const std::string& id, bool folder)
{
    if (!folder) return selectSpace(id);
    const auto* place = app.placeOfPin(id);
    if (!place) return;
    if (place->space != kFavorites) selectSpace(place->space);
    for (const auto* each = app.placeOfPin(id); each; each = app.placeOfPin(each->parent)) closePinFolder(each->id, false);
    layout();
    const auto key = pinItemOf(id);
    focusChrome(true, key);
    if (pinPanel(key)) openPanel(key, true);
}
}
