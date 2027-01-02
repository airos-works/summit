#include "Browser.h"
#include "SpaceThemes.h"
#include <algorithm>
#include <commctrl.h>
#include <utility>

// The profile's pinned tabs in the strip and the sidebar (#1030): favorites as
// tiles, the space's pins as rows with their folders, and across the top both
// as icons. What they do is Pins.cpp's.
namespace summit::win {
namespace {
constexpr int kRow = 34, kTile = 40, kIndent = 12;
constexpr UINT_PTR kTip = 0x7ffe, kBackTip = 0x7ffd;

RECT inset(RECT r, int x, int y) { InflateRect(&r, -x, -y); return r; }
uint32_t rgbOf(COLORREF color) { return uint32_t(GetRValue(color) << 16 | GetGValue(color) << 8 | GetBValue(color)); }
COLORREF colorOf(const std::string& name)
{
    const auto rgb = FindGroupColor(name).rgb;
    return RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255);
}
}

// ---- Where they are ----

// In the sidebar, from y on: where the tabs begin.
int Window::layoutPins(int left, int right, int y, bool narrow)
{
    const int tile = px(kTile), columns = std::max(1, (right - left) / tile), width = (right - left) / columns;
    auto add = [this](PinRow&& row, const RECT& rect) {
        StripItem item { row.key, inset(rect, 0, px(1)), {}, {}, row.folder, row.depth, int(pinItems.size()) };
        pinItems.push_back(std::move(row));
        stripItems.push_back(item);
        return &stripItems.back();
    };
    int column = 0;
    auto tiles = favorites();
    for (auto& row : tiles) {
        if (column == columns) { column = 0; y += tile; }
        const int x = left + column++ * width;
        add(std::move(row), { x, y, x + width, y + tile });
    }
    if (!tiles.empty()) y += tile + px(6);
    auto rows = pinRows();
    for (auto& row : rows) {
        const RECT rect { left + (narrow ? 0 : std::min(row.depth, kMaxPinDepth) * px(kIndent)), y, right, y + px(kRow) };
        const bool sound = !narrow && row.tab && (row.tab->audible || row.tab->muted);
        // Closing ends the tab of a pin and leaves the pin.
        const bool closes = !narrow && row.tab && !row.tab->unloaded();
        auto* item = add(std::move(row), rect);
        int end = rect.right - px(2);
        if (closes) item->close = { end - px(26), rect.top, end, rect.bottom }, end -= px(26);
        if (sound) item->audio = { end - px(26), rect.top, end, rect.bottom };
        y += px(kRow);
    }
    if (!rows.empty()) {
        pinLine = { left + px(4), y + px(4), right - px(4), y + px(5) };
        y += px(9);
    }
    return y;
}

// Across the top, from x on, where the tabs begin: an icon for each, a folder
// is one. They take at most half of the row; the others are in a list behind
// a button at their end, but not the one on show.
int Window::layoutPinsAcross(int x, int room)
{
    auto rows = favorites();
    std::set<std::string> folders;
    for (const auto& each : app.placedPins()) if (each.pin.folder) folders.insert(each.id);
    std::ranges::move(pinRowsOf(activeSpace().id, folders, {}), std::back_inserter(rows));
    if (rows.empty()) return x;
    const int tile = px(kTile);
    if (const auto most = size_t(std::max(2, room / 2 / tile)); rows.size() > most) {
        const auto holds = [this](const PinRow& row) {
            if (!tab() || tab()->pin.empty()) return false;
            for (const auto* place = app.placeOfPin(tab()->pin); place; place = app.placeOfPin(place->parent)) if (place->id == row.id) return true;
            return false;
        };
        const auto cut = rows.begin() + std::ptrdiff_t(most - 1);
        if (const auto shown = std::find_if(cut, rows.end(), holds); shown != rows.end()) std::rotate(cut - 1, shown, shown + 1);
        size_t pages = 0;
        for (auto row = cut; row != rows.end(); ++row) {
            if (!row->folder) pinsBehind.push_back(row->key);
            else for (const auto& page : pinsInFolder(row->id)) pinsBehind.push_back(page.key);
        }
        pages = pinsBehind.size();
        rows.erase(cut, rows.end());
        PinRow more;
        more.key = morePins;
        more.folder = true;
        more.pages = pages;
        more.title = L"More pinned tabs";
        rows.push_back(std::move(more));
    }
    for (auto& row : rows) {
        stripItems.push_back({ row.key, { x, stripRect.top, x + tile, stripRect.bottom }, {}, {}, row.folder, 0, int(pinItems.size()) });
        pinItems.push_back(std::move(row));
        x += tile;
    }
    pinLine = { x + px(2), stripRect.top + px(8), x + px(3), stripRect.bottom - px(8) };
    return x + px(6);
}

// The item that shows a pin's tab: its own, or that of a folder around it.
int64_t Window::pinItemOf(const std::string& pin) const
{
    for (const auto* place = app.placeOfPin(pin); place; place = app.placeOfPin(place->parent)) {
        const auto row = std::ranges::find(pinItems, place->id, &PinRow::id);
        if (row != pinItems.end()) return row->key;
    }
    return std::ranges::find(pinItems, morePins, &PinRow::key) != pinItems.end() ? morePins : pinKey(pin);
}

const Window::PinRow* Window::pinRowAt(int64_t key) const
{
    const auto row = std::ranges::find(pinItems, key, &PinRow::key);
    return key && row != pinItems.end() ? &*row : nullptr;
}

// Its tabs are in a panel: a tile's or an icon's, or a closed folder's.
bool Window::pinPanel(int64_t key) const
{
    const auto* row = key < 0 ? pinRowAt(key) : nullptr;
    return row && row->folder && (!vertical() || row->space == kFavorites || row->closed);
}

bool Window::hasPanel(int64_t key) const { return pinPanel(key) || (key < 0 && strip.FindFolder(-key)); }

void Window::chooseFolder(int64_t key)
{
    const auto* row = pinRowAt(key);
    if (row && vertical() && row->space != kFavorites) closePinFolder(std::string(row->id), !row->closed);
    else openPanel(key, true);
}

// What lists show of a tab, or of a pin that has none.
Window::Listed Window::listed(int64_t key) const
{
    if (auto* item = findTab(key)) return { label(*item), item->record.url, item, !item->unloaded(), key };
    const auto id = pinAt(key);
    if (id.empty()) return {};
    const auto& pin = app.profile.pins.at(id);
    return { wide(PinLabel(pin)), pin.url, nullptr, false, key };
}

HBITMAP Window::listedIcon(const Listed& item, int side) const
{
    return item.tab ? icon(*item.tab, side) : item.url.empty() ? nullptr : pageIcon(item.url, side, false);
}

// The icon of a row whose tab left the pin's page: a click there goes back
// (#1357). Empty where there is no room for that, as in a tile.
RECT Window::backIcon(const StripItem& item) const
{
    const auto* row = item.pin < 0 ? nullptr : &pinItems[size_t(item.pin)];
    if (!row || !row->tab || !vertical() || app.profile.verticalTabsCollapsed || row->space == kFavorites || !leftPin(*row->tab)) return {};
    return { item.rect.left + px(4), item.rect.top, item.rect.left + px(32), item.rect.bottom };
}

// ---- Painting ----

// At the corner of its icon.
void Window::paintLeft(const Painter& paint, const Colors& color, COLORREF behind, const RECT& icon)
{
    const RECT mark { icon.right - px(8), icon.bottom - px(8), icon.right + px(5), icon.bottom + px(5) };
    paint.fill(mark, behind, px(6));
    paint.text(mark, tinyIcons, highContrast ? color.ink : color.accent, L"\uE7A7");
}

void Window::paintPin(const Painter& paint, const Colors& usual, const StripItem& item)
{
    const auto& row = pinItems[size_t(item.pin)];
    const bool side = vertical(), line = side && row.space != kFavorites && !app.profile.verticalTabsCollapsed;
    if (row.tab && !line) return paintTab(paint, usual, item, *row.tab);
    const bool holds = row.folder && tab() && !tab()->pin.empty() && stripKey(tab()->id) == item.key;
    const bool here = holds || (row.tab && row.tab == tab()), hot = hoverItem == item.key, joins = drag.join == item.key;
    auto color = here ? barColors() : usual;
    if (highContrast && here) {
        color.bar = color.over = color.accent;
        color.ink = color.soft = color.accent = GetSysColor(COLOR_HIGHLIGHTTEXT);
    }
    const RECT area = item.rect;
    const auto* tiling = row.tab ? tilingOf(row.tab->id) : nullptr;
    const bool together = tiling && !here && shownTiling() == tiling;
    const auto behind = here ? color.bar : hot ? color.over : together ? mix(color.strip, color.bar, 60) : color.strip;
    if (here || hot || together) {
        auto panel = area;
        if (!side && here) panel.bottom += px(8);
        paint.fill(panel, behind, px(8));
    }
    if (here && side) paint.fill({ area.left, area.top + px(6), area.left + px(3), area.bottom - px(6) }, color.accent, px(1));
    else if (here) paint.fill({ area.left + px(10), area.top, area.right - px(10), area.top + px(2) }, color.accent);
    if (highContrast && !here) paint.frame(area, color.ink, px(1));
    if (joins) paint.frame(area, color.accent, px(2));
    const int size = px(16), middle = (area.top + area.bottom - size) / 2;
    int x = line ? area.left + px(10) : (area.left + area.right - size) / 2;
    const bool asleep = !row.folder && (!row.tab || row.tab->unloaded());
    const RECT place { x - px(2), middle, x + size + px(2), middle + size };
    if (row.key == morePins) return paint.text(place, icons, color.ink, L"\uE712");
    if (row.folder && !line && (!side || row.space == kFavorites)) {
        // As large as a site's icon: those of its first four pages.
        const int small = px(12), gap = px(3), half = small + (gap + 1) / 2, across = (area.left + area.right) / 2, centre = (area.top + area.bottom) / 2;
        paint.fill({ across - half - px(4), centre - half - px(4), across + half + px(4), centre + half + px(4) },
            row.color.empty() || highContrast ? mix(behind, color.ink, 12) : mix(behind, colorOf(row.color), 35), px(6));
        const auto pages = pinsInFolder(row.id);
        for (size_t i = 0; i < std::min<size_t>(pages.size(), 4); ++i) {
            // One is in the middle, two are side by side there.
            const int left = pages.size() == 1 ? across - small / 2 : across + (i % 2 ? (gap + 1) / 2 : -half);
            const int top = pages.size() < 3 ? centre - small / 2 : centre + (i / 2 ? (gap + 1) / 2 : -half);
            const auto page = listed(pages[i].key);
            if (auto bitmap = listedIcon(page, small)) paint.icon(bitmap, small, left, top, page.loaded ? 255 : 110);
            else paint.text({ left, top, left + small, top + small }, tinyIcons, color.soft, L"\uE80F");
        }
        if (pages.empty()) paint.text(place, icons, color.soft, L"\uE8B7");
        return;
    }
    if (row.folder) {
        if (auto bitmap = row.icon.empty() ? nullptr : chosenIcon(row.icon, size)) paint.icon(bitmap, size, x, middle);
        else {
            // As near to its color as a sign can be seen on what is behind it.
            auto tint = row.color.empty() || highContrast ? color.ink : colorOf(row.color);
            for (int share = 0; share < 100 && ColorContrast(rgbOf(tint), rgbOf(behind)) < 3; share += 10) tint = mix(tint, color.ink, share);
            paint.text(place, icons, tint, row.closed ? L"\uE8B7" : L"\uE838");
        }
    } else if (row.tab && row.tab->loading && row.tab->page) paint.text(place, icons, color.accent, L"\uE72C");
    else if (auto bitmap = listedIcon(listed(row.key), size)) paint.icon(bitmap, size, x, middle, asleep ? 110 : 255);
    else paint.text(place, icons, asleep && !highContrast ? mix(color.soft, behind, 40) : color.soft, L"\uE80F");
    if (const auto container = !row.tab ? row.container : row.tab->offTheRecord ? 0 : row.tab->container; container && !row.folder)
        paintContainerDot(paint, container, x + size - px(6), middle + size - px(6), behind);
    if (row.tab && leftPin(*row.tab)) {
        const auto back = backIcon(item);
        POINT point;
        GetCursorPos(&point);
        ScreenToClient(hwnd, &point);
        if (hot && PtInRect(&back, point)) {
            paint.fill(inset(back, px(1), px(4)), mix(behind, color.ink, 15), px(4));
            paint.text(place, icons, color.ink, L"\uE7A7");
        } else paintLeft(paint, color, behind, { x, middle, x + size, middle + size });
    }
    if (row.tab && std::ranges::find(remoteTabs, row.tab->id) != remoteTabs.end())
        paint.fill({ x - px(4), middle - px(4), x + px(5), middle + px(5) }, RGB(240, 130, 20), px(4));
    if (!line) {
        if (row.unread) paint.fill({ x + size - px(4), middle - px(5), x + size + px(4), middle + px(3) }, RGB(200, 40, 48), px(4));
        return;
    }
    x += size + px(8);
    int right = area.right - px(8);
    const auto ink = here || row.folder ? color.ink : color.soft;
    if (row.folder) {
        paint.text({ area.right - px(28), area.top, area.right - px(4), area.bottom }, icons, ink, row.closed ? L"\uE76C" : L"\uE70D");
        right = area.right - px(30);
    } else if (!IsRectEmpty(&item.audio)) {
        paint.text(item.audio, tinyIcons, ink, row.tab->muted ? L"\uE74F" : L"\uE767");
        right = item.audio.left;
    } else if (!IsRectEmpty(&item.close)) right = item.close.left;
    // (The title keeps its length when the pointer comes.)
    if (!IsRectEmpty(&item.close) && (here || hot)) paintClose(paint, color, item);
    const bool counts = row.tab && app.profile.tabPreferences.unreadBadges
        && !app.profile.tabPreferences.unreadBadgesOff.contains(AddressHost(row.url));
    const auto unread = counts ? ParseUnreadTitle(row.tab->record.title).count : 0;
    if (unread || row.unread) {
        const auto count = unread ? wide(UnreadBadgeText(unread)) : std::wstring();
        const int width = count.empty() ? px(8) : std::max(px(16), paint.width(tinyFont, count) + px(8)), height = count.empty() ? px(8) : px(16);
        const RECT badge { right - width, (area.top + area.bottom - height) / 2, right, (area.top + area.bottom - height) / 2 + height };
        paint.fill(badge, RGB(200, 40, 48), height / 2);
        if (!count.empty()) paint.text(badge, tinyFont, RGB(255, 255, 255), count.c_str());
        right = badge.left - px(6);
    }
    // One that is not loaded: only as faded as can be read (#1252).
    auto words = ink;
    if (const auto* theme = here || hot || !side ? nullptr : sideTheme(); asleep && theme) words = mix(behind, color.ink, theme->sleeping());
    else if (asleep && !highContrast) words = mix(ink, behind, int((1 - ReadableFade({ rgbOf(ink), .6 }, rgbOf(behind))) * 100));
    auto title = row.title;
    if (row.tab && row.tab->captureKinds()) title = L"\u25CF " + title;
    paint.text({ x, area.top, right, area.bottom }, smallFont, words, title.c_str(), DT_LEFT);
}

// A pin's page was loaded or let go: its row has a close button only then.
void Window::fitPins()
{
    const bool stale = vertical() && !app.profile.verticalTabsCollapsed && std::ranges::any_of(stripItems, [this](const auto& item) {
        const auto* row = item.pin < 0 ? nullptr : &pinItems[size_t(item.pin)];
        return row && row->space != kFavorites && !IsRectEmpty(&item.close) != (row->tab && !row->tab->unloaded());
    });
    if (stale) layoutStrip();
}

// What the pointer is over has no room for its name, or no card that says it.
void Window::pinTip(int64_t key)
{
    TOOLINFOW tool { sizeof(tool) };
    tool.hwnd = hwnd;
    tool.uId = kTip;
    tool.uFlags = TTF_SUBCLASS;
    SendMessageW(tip, TTM_DELTOOLW, 0, LPARAM(&tool));
    tool.uId = kBackTip;
    SendMessageW(tip, TTM_DELTOOLW, 0, LPARAM(&tool));
    const auto* row = pinRowAt(key);
    const auto item = std::ranges::find(stripItems, key, &StripItem::key);
    if (!row || item == stripItems.end() || pinPanel(key)) return;
    if (const auto back = backIcon(*item); IntersectRect(&tool.rect, &back, &stripRect)) {
        tool.lpszText = const_cast<wchar_t*>(L"Back to pinned page");
        SendMessageW(tip, TTM_ADDTOOLW, 0, LPARAM(&tool));
    }
    tool.uId = kTip;
    // A loaded one has a card, and a tip on its close button.
    if (row->tab && IsRectEmpty(&item->close)) return;
    IntersectRect(&tool.rect, row->tab ? &item->close : &item->rect, &stripRect);
    pinTipText = row->tab ? L"Close tab, keep pin" : row->title;
    if (!row->tab && !row->folder) pinTipText += L"\n" + wide(DisplayAddress(row->url));
    tool.lpszText = pinTipText.data();
    SendMessageW(tip, TTM_ADDTOOLW, 0, LPARAM(&tool));
}

// ---- Dragging ----

void Window::dragScroll(bool due)
{
    const int edge = px(24), room = stripRect.bottom - stripRect.top;
    const bool up = drag.now.y < stripRect.top + edge && stripScroll > 0, down = drag.now.y > stripRect.bottom - edge && stripScroll < stripLength - room;
    if (!drag.moving || drag.mark || !pinsOn() || !vertical() || drag.now.x < stripRect.left || drag.now.x >= stripRect.right || (!up && !down)) {
        if (std::exchange(dragScrolling, false)) KillTimer(hwnd, dragScrollTimer);
        return;
    }
    if (!std::exchange(dragScrolling, true)) SetTimer(hwnd, dragScrollTimer, 40, nullptr);
    if (!due) return;
    stripScroll = std::clamp(stripScroll + (up ? -px(10) : px(10)), 0, std::max(0, stripLength - room));
    layoutStrip();
    dropPlace(drag.now);
    invalidate();
}

// Where a pin or a tab goes among the pins, or a pin among the tabs: in
// drag.pin. False: a tab stays among the tabs, or nothing of the strip moves.
bool Window::dropPinPlace(POINT point)
{
    drag.pin.reset();
    if (!pinsOn() || !drag.key) return false;
    const auto moving = pinAt(drag.key);
    const bool pin = !moving.empty();
    if (!pin && (drag.key < 0 || !findTab(drag.key))) return false;
    KillTimer(hwnd, joinTimer);
    drag.join = 0;
    drag.marker = {};
    if (const auto* own = findTab(drag.key); own && !mayPin(*own)) return pin;
    const auto* moved = app.placeOfPin(moving);
    const bool folder = moved && moved->pin.folder, side = vertical();
    using Do = PinCommand::Do;
    PinCommand place;
    place.pin = moving;
    place.tab = pin ? 0 : drag.key;
    const int thick = std::max(px(1), 1);
    // The favorites, then the rows: those on screen, by their numbers.
    std::vector<const StripItem*> tiles, rows;
    for (const auto& item : stripItems)
        if (item.pin >= 0 && item.key != morePins) (pinItems[size_t(item.pin)].space == kFavorites ? tiles : rows).push_back(&item);
    const auto rowOf = [this](const StripItem* item) -> const PinRow& { return pinItems[size_t(item->pin)]; };
    const auto drop = [&](const std::vector<const StripItem*>& among, size_t at, double share) -> std::optional<PinDrop> {
        std::vector<PinRowShape> shapes;
        int own = -1;
        for (const auto* item : among) {
            const auto& row = rowOf(item);
            if (row.id == moving && row.folder) own = int(shapes.size());
            const bool list = side && row.space != kFavorites;
            shapes.push_back({ list ? row.depth : 0, row.folder, !list || row.closed });
        }
        const auto found = PinDropAt(shapes, at, std::clamp(share, 0., 1.), own);
        if (!found) return {};
        place.what = Do::Place;
        place.into = found->parent >= 0 ? rowOf(among[size_t(found->parent)]).id : std::string();
        place.before = found->before >= 0 ? rowOf(among[size_t(found->before)]).id : std::string();
        if (found->into) drag.join = among[size_t(found->parent)]->key;
        return found;
    };
    const auto inRow = [&](const std::vector<const StripItem*>& among, const std::string& space) {
        // Tiles: the last one that begins before the pointer, in its line.
        size_t at = 0;
        for (size_t i = 0; i < among.size(); ++i) {
            const auto& rect = among[i]->rect;
            if ((!side || rect.top <= point.y) && (rect.left <= point.x || (side && rect.top > among[at]->rect.top))) at = i;
        }
        const RECT over = among[at]->rect;
        place.space = space;
        const auto found = drop(among, at, double(point.x - over.left) / std::max(1L, over.right - over.left));
        if (!found) return;
        const int x = found->line > at ? over.right : over.left;
        if (!found->into) drag.marker = { x - thick, over.top + px(2), x + thick, over.bottom - px(2) };
        drag.pin = place;
    };
    if (!side) {
        // A tab is pinned by its menu there; the place between the pins and
        // the tabs is the tabs'.
        const LONG end = rows.empty() ? tiles.empty() ? stripRect.left : tiles.back()->rect.right : rows.back()->rect.right;
        if (!pin) return false;
        if (point.x < end + px(3)) {
            const bool favorite = !tiles.empty() && (rows.empty() || point.x < tiles.back()->rect.right);
            if (favorite || !rows.empty()) inRow(favorite ? tiles : rows, favorite ? std::string(kFavorites) : std::string());
            return true;
        }
    } else {
        const int tilesEnd = tiles.empty() ? int(stripRect.top) - stripScroll : int(tiles.back()->rect.bottom) + px(3);
        const int rowsEnd = rows.empty() ? tilesEnd : int(rows.back()->rect.bottom);
        const int left = stripRect.left + px(6), right = stripRect.right - px(6);
        const auto line = [&](int y, int depth) {
            const int from = left + (app.profile.verticalTabsCollapsed ? 0 : depth * px(kIndent));
            drag.marker = { from, y - thick, right, y + thick };
        };
        if (tiles.empty() && point.y < tilesEnd + px(6)) {
            // The first favorite.
            place.what = Do::Place;
            place.space = kFavorites;
            line(tilesEnd + px(2), 0);
            drag.pin = place;
            return true;
        }
        if (point.y < tilesEnd) return inRow(tiles, kFavorites), true;
        if (point.y < rowsEnd + px(rows.empty() ? 10 : 7)) {
            place.space.clear();
            size_t at = 0;
            while (at < rows.size() && point.y >= rows[at]->rect.bottom) ++at;
            const double share = at < rows.size() ? double(point.y - rows[at]->rect.top) / std::max(1L, rows[at]->rect.bottom - rows[at]->rect.top) : 1;
            if (const auto found = drop(rows, at, share)) {
                if (!found->into) line(found->line < rows.size() ? int(rows[found->line]->rect.top) : rowsEnd + px(rows.empty() ? 4 : 0), found->depth);
                drag.pin = place;
            }
            return true;
        }
    }
    if (!pin) return false;
    if (folder) return true; // stays above the tabs
    // Among the tabs: no longer pinned.
    place.what = Do::PlaceTab;
    const StripItem* last = nullptr;
    for (const auto& item : stripItems) {
        if (item.pin >= 0) continue;
        last = &item;
        if (side ? point.y >= (item.rect.top + item.rect.bottom) / 2 : point.x >= (item.rect.left + item.rect.right) / 2) continue;
        if (item.group()) {
            const auto members = strip.Members(-item.key);
            place.beforeTab = members.empty() ? 0 : members.front();
        } else place.beforeTab = item.key;
        break;
    }
    RECT at = last ? last->rect : RECT { stripRect.left + px(6), pinLine.bottom + px(4), stripRect.right - px(6), pinLine.bottom + px(4) };
    const bool before = place.beforeTab || !last;
    if (side) drag.marker = { at.left, (before ? at.top : at.bottom) - thick, at.right, (before ? at.top : at.bottom) + thick };
    else drag.marker = { (before ? at.left : at.right) - thick, at.top + px(2), (before ? at.left : at.right) + thick, at.bottom - px(2) };
    drag.pin = place;
    return true;
}
}
