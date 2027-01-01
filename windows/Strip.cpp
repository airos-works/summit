#include "Browser.h"
#include "core/SpaceTheme.h"
#include "SpaceThemes.h"
#include <windowsx.h>
#include <WebKit/WKPage.h>

// The tab strip and the vertical tab sidebar: where the tabs and the group
// headers are, how they look, and what the pointer does with them. The order
// itself is core/TabStrip.h's.
namespace summit::win {
namespace {
constexpr int kSideMinimum = 150, kSideDefault = 230, kSideMaximum = 480, kSideCollapsed = 52, kSideCollapseBelow = 110;
constexpr int kRow = 34, kTile = 40, kIndent = 12;

RECT inset(RECT r, int x, int y) { InflateRect(&r, -x, -y); return r; }

COLORREF groupColor(const std::string& name)
{
    const auto rgb = FindGroupColor(name).rgb;
    return RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255);
}
}

// A collapsed group says how many tabs it hides. Across the top one inside
// another is called by both names.
std::wstring Window::groupText(const TabStrip::Group& group) const
{
    auto text = wide(vertical() ? group.title : strip.FullTitle(group.id));
    if (text.empty()) text = L"Group";
    if (group.collapsed) text += L"  " + std::to_wstring(strip.Members(group.id).size());
    return text;
}

bool Window::vertical() const { return app.profile.verticalTabs && !fullscreen && !compact; }

bool Window::sideOnRight() const { return vertical() && app.profile.sidebarSide == "right"; }

void Window::setSideOnRight(bool on)
{
    app.profile.sidebarSide = on ? "right" : "left";
    for (auto& window : app.windows) {
        window->layout();
        window->invalidate();
    }
    app.schedule();
}

int Window::sideWidth() const
{
    if (!vertical() || (reveal.hides() && !reveal.shown().side)) return 0;
    if (app.profile.verticalTabsCollapsed) return px(kSideCollapsed);
    RECT client {};
    GetClientRect(hwnd, &client);
    const int wanted = std::clamp(app.profile.verticalTabsWidth ? app.profile.verticalTabsWidth : kSideDefault, kSideMinimum, kSideMaximum);
    // The page keeps at least half of a narrow window.
    return std::max(px(kSideCollapsed), std::min(px(wanted), int(client.right) / 2));
}

void Window::setVertical(bool on)
{
    if (app.profile.verticalTabs == on) return;
    app.profile.verticalTabs = on;
    for (auto& window : app.windows) {
        window->stripScroll = 0;
        window->revealSelected = true;
        window->showBars();
        if (!window->compact && !window->fullscreen)
            SetWindowPos(window->hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        window->layout();
        window->invalidate();
        window->tidyPins();
    }
    app.schedule();
}

// Fills stripItems for stripRect (the tabs' part of the strip, or the
// sidebar's list).
void Window::layoutStrip()
{
    stripItems.clear();
    pinItems.clear();
    pinsBehind.clear();
    pinLine = {};
    if (IsRectEmpty(&stripRect)) return;
    const bool narrow = vertical() && app.profile.verticalTabsCollapsed;
    auto dc = GetDC(hwnd);
    Painter measure { dc };
    const auto* selected = tab();
    struct Place { int64_t key; bool pinned, folder = false; int depth = 0; };
    std::vector<Place> places;
    std::vector<int64_t> folders;
    for (const auto& item : strip.tabs) {
        if (!item.pinned || pinsOn()) break; // the profile's: PinStrip.cpp
        if (const auto* pin = findTab(item.id); pin && !inStrip(*pin)) continue;
        // In the sidebar a folder is one tile, where its first pin is.
        const bool folder = item.folder && vertical();
        if (!folder) places.push_back({ item.id, true });
        else if (std::ranges::find(folders, item.folder) == folders.end()) {
            folders.push_back(item.folder);
            places.push_back({ -item.folder, true, true });
        }
    }
    // A collapsed group shows its header, and the selected tab.
    for (const auto& row : strip.Rows(selected ? selected->id : 0)) {
        const auto* item = row.header ? nullptr : findTab(row.id);
        if (row.header ? shownMembers(row.id).empty() : item && !inStrip(*item)) continue;
        places.push_back({ row.header ? -row.id : row.id, false, false, row.depth });
    }
    if (vertical()) {
        const int left = stripRect.left + px(6), right = stripRect.right - px(6);
        const int tile = px(kTile), columns = std::max(1, (right - left) / tile);
        int y = stripRect.top - stripScroll, column = 0;
        if (pinsOn()) y = layoutPins(left, right, y, narrow);
        bool pins = false;
        for (const auto& place : places) {
            RECT rect;
            if (place.pinned) {
                // Pinned tabs are tiles at the top.
                if (column == columns) { column = 0; y += tile; }
                const int x = left + column * ((right - left) / columns);
                rect = { x, y, x + (right - left) / columns, y + tile };
                ++column;
                pins = true;
            } else {
                if (pins) { y += tile + px(6); pins = false; }
                const int height = px(place.key < 0 ? 28 : kRow);
                rect = { left + (narrow ? 0 : std::min(place.depth, summit::groups::kMaxDepth) * px(kIndent)), y, right, y + height };
                y += height;
            }
            StripItem item { place.key, inset(rect, 0, px(1)), {}, {}, place.folder, place.depth };
            if (place.key > 0 && !place.pinned && !narrow) {
                item.close = { rect.right - px(28), rect.top, rect.right - px(2), rect.bottom };
                auto* shown = findTab(place.key);
                if (shown && (shown->audible || shown->muted)) item.audio = { rect.right - px(52), rect.top, rect.right - px(28), rect.bottom };
            }
            stripItems.push_back(item);
        }
        if (pins) y += tile;
        stripLength = y + stripScroll - stripRect.top;
    } else {
        const int start = pinsOn() ? layoutPinsAcross(0, stripRect.right - stripRect.left) : 0;
        int fixed = start, loose = 0;
        std::vector<int> widths;
        for (const auto& place : places) {
            int width = 0;
            if (place.pinned) width = px(kTile);
            else if (place.key < 0) width = std::clamp(measure.width(smallFont, groupText(*strip.FindGroup(-place.key))) + px(23), px(31), px(190));
            else ++loose;
            fixed += width;
            widths.push_back(width);
        }
        const int room = stripRect.right - stripRect.left;
        int each = loose ? std::clamp((room - fixed) / loose, px(76), px(232)) : 0, wider = 0;
        if (heldTabs.width && (room != heldTabs.room || size_t(loose) > heldTabs.fewest)) heldTabs = {}; // or a new tab
        heldTabs.fewest = std::min(heldTabs.fewest, size_t(loose));
        if (heldTabs.width && loose) {
            each = std::min(each, heldTabs.width);
            // The last one was closed: the one before it ends where that did.
            if (const int space = heldTabs.end - fixed; heldTabs.end && size_t(loose) < heldTabs.count) {
                each = std::clamp(space / loose, px(76), px(232));
                if (each < px(232)) wider = std::max(0, space - each * loose);
            }
        }
        for (auto& item : stripItems) OffsetRect(&item.rect, stripRect.left - stripScroll, 0);
        OffsetRect(&pinLine, stripRect.left - stripScroll, 0);
        int x = stripRect.left - stripScroll + start;
        for (size_t i = 0; i < places.size(); ++i) {
            const int width = widths[i] ? widths[i] : each + (wider-- > 0 ? 1 : 0);
            StripItem item { places[i].key, { x, stripRect.top, x + width, stripRect.bottom }, {}, {} };
            if (places[i].key > 0 && !places[i].pinned) {
                item.close = { item.rect.right - px(28), item.rect.top, item.rect.right - px(4), item.rect.bottom };
                auto* shown = findTab(places[i].key);
                if (shown && (shown->audible || shown->muted) && each >= px(100))
                    item.audio = { item.rect.right - px(50), item.rect.top, item.rect.right - px(28), item.rect.bottom };
            }
            stripItems.push_back(item);
            x += width;
        }
        stripLength = x + stripScroll - stripRect.left;
    }
    ReleaseDC(hwnd, dc);
    // Scroll to the selected tab after it changed, and never past the end.
    const int view = vertical() ? stripRect.bottom - stripRect.top : stripRect.right - stripRect.left;
    int scroll = std::clamp(stripScroll, 0, std::max(0, stripLength - view));
    if (std::exchange(revealSelected, false) && selected) {
        for (const auto& item : stripItems) {
            if (item.key != stripKey(selected->id)) continue;
            const int start = (vertical() ? item.rect.top - stripRect.top : item.rect.left - stripRect.left) + stripScroll;
            const int end = start + (vertical() ? item.rect.bottom - item.rect.top : item.rect.right - item.rect.left);
            if (start < scroll) scroll = start;
            else if (end > scroll + view) scroll = end - view;
        }
    }
    if (const int by = scroll - stripScroll) {
        stripScroll = scroll;
        OffsetRect(&pinLine, vertical() ? 0 : -by, vertical() ? -by : 0);
        for (auto& item : stripItems)
            for (RECT* r : { &item.rect, &item.close, &item.audio })
                if (!IsRectEmpty(r)) OffsetRect(r, vertical() ? 0 : -by, vertical() ? -by : 0);
    }
    placeRowName();
}

int64_t Window::stripKey(int64_t id) const
{
    const auto* entry = strip.Find(id);
    if (const auto* item = pinsOn() && entry && entry->pinned ? findTab(id) : nullptr) return pinItemOf(item->pin);
    return entry && entry->folder && vertical() ? -entry->folder : id;
}

const StripItem* Window::stripHit(POINT point) const
{
    if (!PtInRect(&stripRect, point)) return nullptr;
    for (const auto& item : stripItems)
        if (PtInRect(&item.rect, point)) return &item;
    return nullptr;
}

bool Window::scrollStrip(int delta, POINT screen)
{
    ScreenToClient(hwnd, &screen);
    if (!PtInRect(&stripRect, screen)) return false;
    scrollStripTo(stripScroll - MulDiv(delta, px(90), WHEEL_DELTA));
    return true;
}

void Window::scrollStripTo(int position)
{
    const int view = vertical() ? stripRect.bottom - stripRect.top : stripRect.right - stripRect.left;
    const int next = std::clamp(position, 0, std::max(0, stripLength - view));
    if (next != stripScroll) {
        stripScroll = next;
        layoutStrip();
        invalidate();
    }
}

// Wait for release before selecting a tab. A finger that moves is scrolling
// the row or sidebar, even when it started over a close button (#906).
bool Window::touchStrip(UINT message, WPARAM w, LPARAM l)
{
    const auto id = GET_POINTERID_WPARAM(w);
    POINT point { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    ScreenToClient(hwnd, &point);
    if (message == WM_POINTERDOWN) {
        POINTER_INPUT_TYPE type;
        if (!PtInRect(&stripRect, point) || !GetPointerType(id, &type) || type != PT_TOUCH) return false;
        if (stripTouch.id) {
            stripTouch.moved = true;
            return true;
        }
        closeCard();
        stripTouch = { id, point, stripScroll, GetTickCount64() };
        return true;
    }
    if (!stripTouch.id || id != stripTouch.id) return false;
    if (message == WM_POINTERCAPTURECHANGED || IS_POINTER_CANCELED_WPARAM(w)) {
        stripTouch = {};
        return true;
    }
    const int dx = point.x - stripTouch.start.x, dy = point.y - stripTouch.start.y;
    if (std::max(std::abs(dx), std::abs(dy)) > px(6)) stripTouch.moved = true;
    if (stripTouch.moved) scrollStripTo(stripTouch.scroll - (vertical() ? dy : dx));
    if (message == WM_POINTERUP) {
        const auto touch = std::exchange(stripTouch, {});
        if (!touch.moved && PtInRect(&stripRect, touch.start)) {
            if (GetTickCount64() - touch.time >= 550)
                stripMouse(WM_RBUTTONUP, touch.start);
            else {
                stripMouse(WM_LBUTTONDOWN, touch.start);
                stripMouse(WM_LBUTTONUP, touch.start);
            }
        }
    }
    return true;
}

// ---- Painting ----

void Window::paintGroup(const Painter& paint, const Colors& color, const StripItem& item, const TabStrip::Group& group)
{
    const auto tint = groupColor(group.color);
    const bool narrow = vertical() && app.profile.verticalTabsCollapsed;
    RECT chip = inset(item.rect, px(vertical() ? 0 : 3), px(vertical() ? 3 : 7));
    if (!vertical()) chip.left += px(3);
    paint.fill(chip, hoverItem == item.key ? mix(tint, RGB(255, 255, 255), 18) : tint, px(6));
    const auto words = 3 * GetRValue(tint) + 6 * GetGValue(tint) + GetBValue(tint) > 1500 ? RGB(24, 24, 24) : RGB(255, 255, 255);
    if (narrow) {
        paint.text(chip, icons, words, group.collapsed ? L"\uE76C" : L"\uE70D");
        return;
    }
    const auto text = groupText(group);
    if (vertical()) {
        paint.text({ chip.left + px(4), chip.top, chip.left + px(24), chip.bottom }, icons, words, group.collapsed ? L"\uE76C" : L"\uE70D");
        paint.text({ chip.left + px(28), chip.top, chip.right - px(6), chip.bottom }, smallFont, words, text.c_str(), DT_LEFT);
    } else paint.text(inset(chip, px(5), 0), smallFont, words, group.title.empty() && !group.collapsed ? L"" : text.c_str());
}

// A folder of pinned tabs: the icons of its first four.
void Window::paintFolder(const Painter& paint, const Colors& color, const StripItem& item)
{
    const auto pins = shownMembers(-item.key);
    const bool here = tab() && std::ranges::find(pins, tab()->id) != pins.end(), hot = hoverItem == item.key, joins = drag.join == item.key;
    const RECT area = item.rect;
    const int size = px(12), gap = px(3), half = size + (gap + 1) / 2;
    const int middle = (area.left + area.right) / 2, centre = (area.top + area.bottom) / 2;
    const RECT box { middle - half - px(4), centre - half - px(4), middle + half + px(4), centre + half + px(4) };
    if (here || hot) paint.fill(area, here ? color.bar : color.over, px(8));
    if (here) paint.fill({ area.left, area.top + px(6), area.left + px(3), area.bottom - px(6) }, color.accent, px(1));
    if (highContrast) paint.frame(area, here ? color.accent : color.ink, px(here ? 3 : 1));
    paint.fill(box, joins ? mix(color.strip, color.accent, 35) : mix(here ? color.bar : hot ? color.over : color.strip, color.ink, 12), px(6));
    for (size_t i = 0; i < std::min<size_t>(pins.size(), 4); ++i) {
        const int x = middle + (i % 2 ? (gap + 1) / 2 : -half), y = centre + (i / 2 ? (gap + 1) / 2 : -half);
        auto* pin = findTab(pins[i]);
        if (!pin) continue;
        if (auto bitmap = icon(*pin, size)) paint.icon(bitmap, size, x, y, pin->unloaded() ? 110 : 255);
        else paint.text({ x, y, x + size, y + size }, tinyIcons, color.soft, L"\uE80F");
    }
    if (joins) paint.frame(area, color.accent, px(2));
}

void Window::paintTab(const Painter& paint, const Colors& usual, const StripItem& item, Tab& shown)
{
    auto color = tab() == &shown ? barColors() : usual;
    if (highContrast && tab() == &shown) {
        color.bar = color.over = color.accent;
        color.ink = color.soft = color.accent = GetSysColor(COLOR_HIGHLIGHTTEXT);
    }
    const auto* entry = strip.Find(shown.id);
    if (!entry) return;
    const bool here = tab() == &shown, side = vertical(), narrow = side && app.profile.verticalTabsCollapsed;
    const bool faded = shown.unloaded();
    const auto* group = strip.FindGroup(entry->group);
    const RECT area = item.rect;
    // A split view's tabs are one entry, the shown pane brighter than the others.
    const auto* tiling = tilingOf(shown.id);
    const bool together = tiling && !here && shownTiling() == tiling;
    if (drag.join == item.key) {
        paint.fill(area, mix(color.strip, color.accent, 35), px(8));
        auto outline = area;
        if (!side) outline.bottom -= px(1);
        paint.frame(outline, color.accent, px(2));
    } else if (together) {
        auto panel = area;
        if (!side) panel.bottom += px(8);
        paint.fill(panel, mix(color.strip, color.bar, 60), px(8));
        if (side) paint.fill({ area.left, area.top + px(6), area.left + px(3), area.bottom - px(6) }, mix(color.strip, color.accent, 45), px(1));
        else paint.fill({ area.left + px(10), area.top, area.right - px(10), area.top + px(2) }, mix(color.strip, color.accent, 45));
    }
    if (drag.join != item.key && (here || hoverItem == item.key)) {
        auto panel = area;
        if (!side && here) panel.bottom += px(8);
        paint.fill(panel, here ? color.bar : color.over, px(8));
    }
    // Where every surface has the window's colour, only a line shows where a tab ends.
    if (highContrast && !here && drag.join != item.key) paint.frame(area, color.ink, px(1));
    if (here) {
        if (side) paint.fill({ area.left, area.top + px(6), area.left + px(3), area.bottom - px(6) }, color.accent, px(1));
        else paint.fill({ area.left + px(10), area.top, area.right - px(10), area.top + px(2) }, color.accent);
    }
    if (group) {
        const auto tint = groupColor(group->color);
        if (side) paint.fill({ area.left + (here ? px(4) : 0), area.top, area.left + (here ? px(6) : px(3)), area.bottom }, tint);
        else paint.fill({ area.left, area.bottom - px(3), area.right, area.bottom - px(1) }, tint);
    }
    // A sleeping tab: its icon is faded, its title only as far as it can be
    // read on what is behind it (#1252); not at all in high contrast.
    const auto behind = here ? color.bar : hoverItem == item.key ? color.over : together ? mix(color.strip, color.bar, 60) : color.strip;
    const auto* theme = side && !here && hoverItem != item.key ? sideTheme() : nullptr;
    const auto sleeping = [&](COLORREF ink) {
        // On a theme what can be read is known for the whole sidebar.
        if (faded && theme) return mix(behind, color.ink, theme->sleeping());
        const auto rgb = [](COLORREF each) { return uint32_t(GetRValue(each) << 16 | GetGValue(each) << 8 | GetBValue(each)); };
        return faded && !highContrast ? mix(ink, behind, int((1 - ReadableFade({ rgb(ink), .6 }, rgb(behind))) * 100)) : ink;
    };
    const int size = px(16), middle = (area.top + area.bottom - size) / 2;
    const bool centred = entry->pinned || narrow;
    int x = centred ? (area.left + area.right - size) / 2 : area.left + px(group && side ? 14 : 10);
    if (shown.loading && shown.page) paint.text({ x, middle, x + size, middle + size }, icons, color.accent, L"\uE72C");
    else if (auto bitmap = icon(shown, size)) paint.icon(bitmap, size, x, middle, faded ? 110 : 255);
    else paint.text({ x - px(2), middle, x + size + px(2), middle + size }, icons, faded && !highContrast ? mix(color.soft, behind, 40) : color.soft, L"\uE80F");
    if (shown.container && !shown.offTheRecord) paintContainerDot(paint, shown.container, x + size - px(6), middle + size - px(6), here ? color.bar : hoverItem == item.key ? color.over : color.strip);
    // A debugging client acts in it (docs/mcp.md).
    if (std::ranges::find(remoteTabs, shown.id) != remoteTabs.end()) {
        const RECT dot { x - px(4), middle - px(4), x + px(5), middle + px(5) };
        paint.fill(dot, here ? color.bar : color.strip, px(5));
        paint.fill({ dot.left + px(1), dot.top + px(1), dot.right - px(1), dot.bottom - px(1) }, RGB(240, 130, 20), px(4));
    }
    if (leftPin(shown)) paintLeft(paint, color, behind, { x, middle, x + size, middle + size });
    const auto unread = entry->pinned && app.profile.tabPreferences.unreadBadges
            && !app.profile.tabPreferences.unreadBadgesOff.contains(AddressHost(shown.pinTarget.empty() ? shown.record.url : shown.pinTarget))
        ? ParseUnreadTitle(shown.record.title).count : 0;
    if (centred) {
        if (unread) {
            const auto count = wide(UnreadBadgeText(unread));
            const int width = count.empty() ? px(8) : std::max(px(15), paint.width(tinyFont, count) + px(7));
            RECT badge { x + size - px(5), middle - px(6), x + size - px(5) + width, middle - px(6) + (count.empty() ? px(8) : px(14)) };
            paint.fill(badge, RGB(200, 40, 48), px(count.empty() ? 4 : 7));
            if (!count.empty()) paint.text(badge, tinyFont, RGB(255, 255, 255), count.c_str());
        }
        if (shown.captureKinds() || shown.audible || shown.muted)
            paint.text({ x - px(9), middle + px(7), x + px(5), middle + size + px(5) }, tinyIcons, shown.captureKinds() ? RGB(216, 60, 50) : color.ink,
                shown.captureKinds() ? L"\uE7C8" : shown.muted ? L"\uE74F" : L"\uE767");
        return;
    }
    x += size + px(8);
    auto title = label(shown);
    // A dot on a tab that captures (#606).
    if (shown.captureKinds()) title = L"\u25CF " + title;
    if (tiling && !entry->pinned) {
        // A line joins the tabs of a split view.
        const auto ids = tiling->Tabs();
        const auto at = std::ranges::find(ids, shown.id);
        const auto index = strip.Index(shown.id);
        if (at + 1 != ids.end() && strip.Index(*(at + 1)) == index + 1)
            paint.fill(side ? RECT { area.left + px(17), area.bottom - px(6), area.left + px(19), area.bottom + px(6) }
                : RECT { area.right - px(1), area.top + px(8), area.right + px(1), area.bottom - px(8) }, mix(color.strip, color.accent, 70));
    }
    const int right = IsRectEmpty(&item.audio) ? area.right - px(29) : item.audio.left;
    const auto ink = here ? color.ink : color.soft;
    paint.text({ x, area.top, right, area.bottom }, smallFont, sleeping(ink), title.c_str(), DT_LEFT);
    if (!IsRectEmpty(&item.audio)) paint.text(item.audio, tinyIcons, ink, shown.muted ? L"\uE74F" : L"\uE767");
    if (here || hoverItem == item.key || area.right - area.left > px(120)) {
        paintClose(paint, color, item);
    }
}
void Window::paintClose(const Painter& paint, const Colors& color, const StripItem& item)
{
    POINT point;
    GetCursorPos(&point);
    ScreenToClient(hwnd, &point);
    if (hoverItem == item.key && PtInRect(&item.close, point)) paint.fill(inset(item.close, px(3), px(5)), mix(color.over, color.ink, 18), px(4));
    paint.text(item.close, font, color.soft, L"×");
}

void Window::paintStrip(const Painter& paint, const Colors& color)
{
    if (!IsRectEmpty(&sideRect)) {
        paintSide(paint, sideRect);
        const int line = sideOnRight() ? sideRect.left : sideRect.right - 1;
        paint.fill({ line, sideRect.top, line + 1, sideRect.bottom }, mix(color.strip, color.ink, 14));
        if (!IsRectEmpty(&liveLine)) paint.fill(liveLine, mix(color.strip, color.ink, 14));
    }
    const int saved = SaveDC(paint.dc);
    IntersectClipRect(paint.dc, stripRect.left, stripRect.top - px(1), stripRect.right, stripRect.bottom + px(vertical() ? 0 : 1));
    const auto* themed = vertical() ? sideTheme() : nullptr;
    for (const auto& item : stripItems) {
        if (!vertical() && (item.rect.right < stripRect.left || item.rect.left > stripRect.right)) continue;
        if (vertical() && (item.rect.bottom < stripRect.top || item.rect.top > stripRect.bottom)) continue;
        const auto here = themed ? sideColors(&item.rect) : color;
        if (item.pin >= 0) paintPin(paint, here, item);
        else if (item.folder) paintFolder(paint, here, item);
        else if (item.group()) {
            if (const auto* group = strip.FindGroup(-item.key)) paintGroup(paint, here, item, *group);
        } else if (auto* shown = findTab(item.key)) paintTab(paint, here, item, *shown);
    }
    if (!IsRectEmpty(&pinLine)) {
        const auto here = themed ? sideColors(&pinLine) : color;
        paint.fill(pinLine, mix(here.strip, here.ink, highContrast ? 100 : 20));
    }
    if (rowName)
        for (const auto& item : stripItems)
            if (item.key == rowNamed) {
                const auto field = nameRect(item);
                paint.fill(field, color.input);
                paint.frame(field, color.accent, px(1));
            }
    // Also while something from another application is over it.
    if (drag.moving || !IsRectEmpty(&drag.marker)) paint.fill(drag.marker, color.accent, px(1));
    RestoreDC(paint.dc, saved);
}

// ---- The pointer ----

// Where the dragged tab or group would go: drag.index is the tab it would
// be put before, drag.group the group it would be in.
void Window::dropPlace(POINT point, bool rested)
{
    if (dropPinPlace(point)) return;
    // Over the middle of another tab for a moment: the two go side by side.
    const auto joined = std::exchange(drag.join, 0);
    if (const auto* over = drag.key > 0 ? stripHit(point) : nullptr; over && over->key > 0 && over->pin < 0 && over->key != drag.key && !strip.Find(over->key)->pinned) {
        const bool side = vertical();
        const int from = side ? over->rect.top : over->rect.left, length = side ? over->rect.bottom - over->rect.top : over->rect.right - over->rect.left;
        const int at = side ? point.y : point.x;
        if (at >= from + length / 4 && at < from + length - length / 4) {
            if (rested || joined == over->key) {
                drag.join = over->key;
                drag.marker = {};
                return;
            }
            SetTimer(hwnd, joinTimer, 350, nullptr);
        } else KillTimer(hwnd, joinTimer);
    } else KillTimer(hwnd, joinTimer);
    const bool side = vertical();
    const auto* moving = drag.key > 0 ? strip.Find(drag.key) : nullptr;
    const auto* taken = drag.key < 0 ? strip.FindGroup(-drag.key) : nullptr;
    const auto pinned = strip.PinnedCount();
    const bool pin = moving ? moving->pinned : drag.key < 0 && !taken;
    // A pinned tab goes into the folder it is held over.
    if (const auto* over = moving && pin ? stripHit(point) : nullptr; over && over->folder) {
        const int quarter = (over->rect.right - over->rect.left) / 4;
        if (point.x >= over->rect.left + quarter && point.x < over->rect.right - quarter) {
            drag.join = over->key;
            drag.marker = {};
            return;
        }
    }
    // The groups a group can go into: across the top those it is in, so that
    // it passes others whole; in the sidebar any that has room for it.
    auto into = [&](int64_t group) {
        if (!taken) return group;
        for (; group; group = strip.FindGroup(group)->parent) {
            const auto around = strip.Path(taken->parent);
            if (std::ranges::find(around, group) != around.end() || (side && (group == taken->parent || strip.CanPutGroup(taken->id, group)))) break;
        }
        return group;
    };
    size_t index = strip.tabs.size();
    int64_t group = 0;
    RECT marker {};
    const StripItem* last = nullptr;
    auto line = [&](const RECT& at, bool after) {
        if (side && !pin) {
            const int y = after ? at.bottom : at.top;
            // As far in as the tabs of the group it goes into.
            const int left = stripRect.left + px(6) + (app.profile.verticalTabsCollapsed ? 0 : int(strip.Path(group).size()) * px(kIndent));
            marker = { left, y - px(1), at.right, y + px(1) };
        } else {
            const int x = after ? at.right : at.left;
            marker = { x - px(1), at.top + px(2), x + px(1), at.bottom - px(2) };
        }
    };
    for (const auto& item : stripItems) {
        if (item.pin >= 0) continue;
        const auto* here = item.key < 0 ? nullptr : strip.Find(item.key);
        // Pins move among the pins, the others after them.
        if ((item.folder || (here && here->pinned)) != pin) continue;
        last = &item;
        const bool inRow = !side || pin;
        const int from = inRow ? item.rect.left : item.rect.top, to = inRow ? item.rect.right : item.rect.bottom;
        const int at = inRow ? point.x : point.y;
        if (inRow && side && point.y >= item.rect.bottom) continue;
        if (at >= to) continue;
        const bool after = at > (from + to) / 2;
        if (item.folder) {
            const auto pins = strip.Pins(-item.key);
            index = strip.Index(after ? pins.back() : pins.front()) + (after ? 1 : 0);
        } else if (item.group()) {
            const auto members = strip.Members(-item.key);
            index = strip.Index(members.front());
            // Right of a header is inside its group, left of it beside it.
            const auto* header = strip.FindGroup(-item.key);
            group = into(after ? header->id : header->parent);
            if (after && header->collapsed) index += members.size();
        } else {
            index = strip.Index(item.key) + (after ? 1 : 0);
            group = into(here->group);
        }
        line(item.rect, after);
        drag.index = index;
        drag.group = group;
        drag.marker = marker;
        return;
    }
    if (last) line(last->rect, true);
    drag.index = pin ? pinned : index;
    drag.group = 0;
    drag.marker = marker;
}

void Window::endDrag(bool drop)
{
    auto done = std::exchange(drag, {});
    KillTimer(hwnd, joinTimer);
    dragScroll(false);
    hideDropPanel();
    if (!done.key && !done.resizing) return;
    if (GetCapture() == hwnd) ReleaseCapture();
    barDrag = {};
    tidyPins();
    if (done.moving && drop && done.mark) {
        dropOnSpace(done.key, done.mark);
    } else if (const auto* moved = done.moving && drop && done.key > 0 && !privateMode ? findTab(done.key) : nullptr; moved && dropOnBar(done.now, { moved->record })) {
        // A bookmark of it.
    } else if (RECT client; done.moving && drop && done.pin && GetClientRect(hwnd, &client) && PtInRect(&client, done.now) && !PtInRect(&pageRect, done.now)) {
        pinCommand(*done.pin);
    } else if (done.moving && drop && !done.resizing && done.join < 0) {
        if (auto* moved = findTab(done.key)) putInFolder(*moved, -done.join);
    } else if (done.moving && drop && !done.resizing && (done.join || done.tile)) {
        auto* moved = findTab(done.key);
        auto* anchor = findTab(done.join ? done.join : done.tile);
        if (moved && anchor) {
            if (done.join) join(*moved, *anchor);
            else tile(*moved, *anchor, done.side);
        }
    } else if (RECT client; done.moving && drop && !done.resizing && done.key > 0 && GetClientRect(hwnd, &client) && !PtInRect(&client, done.now)) {
        POINT screen = done.now;
        ClientToScreen(hwnd, &screen);
        dropOutside(done.key, screen);
    } else if (done.moving && drop && !done.resizing && PtInRect(&pageRect, done.now)) {
        // Over the page, where it cannot be a pane.
    } else if (done.moving && drop && !done.resizing) {
        auto* crossing = done.key > 0 ? findTab(done.key) : nullptr;
        if (crossing && (!spacesOn() || inSpace(*crossing, activeSpace().id))) crossing = nullptr;
        if (crossing) {
            // The sidebar went to another space on the way (#1360).
            changing("Move tab to space");
            dropTile(done.key);
            while (strip.Find(done.key)->group && strip.Ungroup({ done.key })) { }
            crossing->space = activeSpace().id;
        }
        auto next = strip;
        const bool folder = done.key < 0 && next.FindFolder(-done.key);
        const bool changed = done.key > 0 ? next.Drop(done.key, done.index, done.group)
            : folder ? next.MoveFolder(-done.key, done.index) : next.MoveGroup(-done.key, done.index, done.group);
        if (changed) {
            if (!crossing) changing(done.key > 0 ? "Move tab" : folder ? "Move folder" : "Move group");
            strip = std::move(next);
            // Away from the tabs of its split view it leaves it.
            if (const auto* tiling = done.key > 0 ? tilingOf(done.key) : nullptr) {
                const auto at = std::ptrdiff_t(strip.Index(done.key));
                const bool beside = std::ranges::any_of(tiling->Tabs(), [&](int64_t id) { return id != done.key && std::abs(std::ptrdiff_t(strip.Index(id)) - at) == 1; });
                if (!beside) dropTile(done.key);
            }
            tilingsChanged();
        } else if (crossing) tilingsChanged();
        if (crossing) selectTab(done.key);
    }
    invalidate();
}

// Before a tab is closed by the mouse.
void Window::holdTabs(const StripItem& item)
{
    const auto* closing = strip.Find(item.key);
    if (vertical() || !closing || closing->pinned) return;
    size_t count = 0;
    for (const auto& other : stripItems) if (const auto* tab = other.key > 0 ? strip.Find(other.key) : nullptr; tab && !tab->pinned) ++count;
    const bool last = stripItems.back().key == item.key;
    heldTabs = { int(item.rect.right - item.rect.left), last ? int(item.rect.right) + stripScroll - int(stripRect.left) : 0, int(stripRect.right - stripRect.left), count, count };
}

void Window::releaseTabs()
{
    if (!std::exchange(heldTabs, {}).width) return;
    layout();
    invalidate();
}

// Mouse messages of the strip and the sidebar's edge; true when they were
// for them.
bool Window::stripMouse(UINT msg, POINT point)
{
    const int inward = sideOnRight() ? sideRect.left - 1 - point.x : point.x - sideRect.right; // from the edge to the page
    const bool onEdge = vertical() && inward >= -px(5) && inward < px(2) && PtInRect(&sideRect, { sideRect.left, point.y });
    if (msg == WM_MOUSEMOVE) {
        if (drag.resizing) {
            RECT client {};
            GetClientRect(hwnd, &client);
            const int width = MulDiv(sideOnRight() ? client.right - point.x : point.x, 96, dpi);
            auto& profile = app.profile;
            const bool collapse = width < kSideCollapseBelow;
            const int wanted = std::clamp(width, kSideMinimum, kSideMaximum);
            if (collapse != profile.verticalTabsCollapsed || (!collapse && wanted != profile.verticalTabsWidth)) {
                profile.verticalTabsCollapsed = collapse;
                if (!collapse) profile.verticalTabsWidth = wanted;
                layout();
                invalidate();
                UpdateWindow(hwnd);
            }
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
            return true;
        }
        if (drag.key) {
            drag.now = point;
            if (!drag.moving && (std::abs(point.x - drag.start.x) >= GetSystemMetricsForDpi(SM_CXDRAG, dpi) + px(2)
                    || std::abs(point.y - drag.start.y) >= GetSystemMetricsForDpi(SM_CYDRAG, dpi) + px(2))) {
                drag.moving = true;
                pinTip(0);
                // It may go to the page or to another window: with a tab.
                if (const auto pin = pinAt(drag.key); !pin.empty() && drag.key > 0) usePin(pin);
            }
            if (drag.moving) {
                dragOverPage(point);
                barDrag = {};
                if (overSpace(point) || drag.tile || (drag.key > 0 && !privateMode && barPlace(point))) drag.marker = {}, drag.join = 0, drag.pin.reset();
                else dropPlace(point);
                dragScroll(false);
                invalidate();
            }
            return true;
        }
        if (onEdge) SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
        if (point.y < 0 || point.y >= stripRect.bottom) releaseTabs();
        const auto* item = stripHit(point);
        const auto key = item ? item->key : 0;
        if (key != hoverItem || item) {
            const bool entered = key != hoverItem;
            hoverItem = key;
            InvalidateRect(hwnd, &stripRect, FALSE);
            if (entered) {
                cardHover(key);
                pinTip(key);
                TRACKMOUSEEVENT tracking { sizeof(tracking), TME_LEAVE, hwnd };
                TrackMouseEvent(&tracking);
            }
        }
        return onEdge || item;
    }
    closeCard();
    if (msg == WM_LBUTTONDOWN) {
        if (onEdge) {
            drag = {};
            drag.resizing = true;
            SetCapture(hwnd);
            return true;
        }
        const auto* item = stripHit(point);
        if (!item) return false;
        if (PtInRect(&item->close, point) || PtInRect(&item->audio, point)) return true;
        drag = {};
        drag.key = item->key;
        drag.start = drag.now = point;
        drag.before = tab() ? tab()->id : 0;
        SetCapture(hwnd);
        // As in other browsers a tab comes forward when it is pressed.
        // A pin when it is let go: to move one is not to load it.
        if (item->key > 0 && item->pin < 0) selectTab(item->key);
        return true;
    }
    if (msg == WM_LBUTTONUP && (drag.key || drag.resizing)) {
        const auto key = drag.key;
        const bool moved = drag.moving, resized = drag.resizing;
        endDrag(true);
        if (resized) app.schedule();
        else if (!moved && pinRowAt(key)) {
            const auto* pressed = stripHit(point);
            const auto back = pressed ? backIcon(*pressed) : RECT {};
            if (key < 0) chooseFolder(key);
            else if (pressed && pressed->key == key && PtInRect(&back, point)) backToPin(*findTab(key));
            else selectTab(key);
        } else if (!moved && key < 0) {
            if (const auto* group = strip.FindGroup(-key)) collapse(group->id, !group->collapsed);
            else if (strip.FindFolder(-key)) openPanel(key, true);
        }
        return true;
    }
    const auto* item = stripHit(point);
    if (!item) {
        // In the sidebar a double click opens a tab. The caption handles its own clicks.
        const bool empty = PtInRect(&stripRect, point) || (PtInRect(&sideRect, point) && !hit(point))
            || (!vertical() && point.y < stripRect.bottom && point.y >= 0 && !hit(point) && !fullscreen);
        if (!empty) return false;
        if (msg == WM_LBUTTONDBLCLK) command(NewTab);
        else if (msg == WM_RBUTTONUP) {
            ClientToScreen(hwnd, &point);
            stripMenu(point);
        }
        return true;
    }
    const auto key = item->key;
    if (msg == WM_LBUTTONUP) {
        auto* target = findTab(key);
        if (target && PtInRect(&item->audio, point)) mute(*target, !target->muted);
        else if (target && PtInRect(&item->close, point)) {
            holdTabs(*item);
            closeByUser(target);
        }
    } else if (msg == WM_MBUTTONUP) {
        if (key > 0) {
            holdTabs(*item);
            closeByUser(findTab(key));
        } else if (item->pin < 0) closeGroup(-key);
    } else if (msg == WM_RBUTTONUP) {
        ClientToScreen(hwnd, &point);
        itemMenu(key, point);
    } else if (msg == WM_LBUTTONDBLCLK && (item->pin >= 0 || item->group())) {
        // A folder and a group take the second click as they took the first.
        // On the name it is typed there.
        const auto name = nameRect(*item);
        const bool group = item->group(), named = PtInRect(&name, point) || (group && IsRectEmpty(&name));
        const auto* row = pinRowAt(key);
        if (const auto* closing = group ? strip.FindGroup(-key) : nullptr) collapse(closing->id, !closing->collapsed);
        else if (row && row->folder && vertical() && row->space != kFavorites) chooseFolder(key);
        if (named && !nameRow(key, false) && group) nameGroup(-key);
    }
    return true;
}
}
