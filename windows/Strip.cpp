#include "Browser.h"
#include <windowsx.h>
#include <WebKit/WKPage.h>

// The tab strip and the vertical tab sidebar: where the tabs and the group
// headers are, how they look, and what the pointer does with them. The order
// itself is core/TabStrip.h's.
namespace summit::win {
namespace {
constexpr int kSideMinimum = 150, kSideDefault = 230, kSideMaximum = 480, kSideCollapsed = 52, kSideCollapseBelow = 110;
constexpr int kRow = 34, kTile = 40;

RECT inset(RECT r, int x, int y) { InflateRect(&r, -x, -y); return r; }

COLORREF groupColor(const std::string& name)
{
    const auto rgb = FindGroupColor(name).rgb;
    return RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255);
}
}

// A collapsed group says how many tabs it hides.
std::wstring Window::groupText(const TabStrip::Group& group) const
{
    auto text = group.title.empty() ? std::wstring(L"Group") : wide(group.title);
    if (group.collapsed) text += L"  " + std::to_wstring(strip.Members(group.id).size());
    return text;
}

bool Window::vertical() const { return app.profile.verticalTabs && !fullscreen && !compact; }

int Window::sideWidth() const
{
    if (!vertical()) return 0;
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
        window->layout();
        window->invalidate();
    }
    app.schedule();
}

// Fills stripItems for stripRect (the tabs' part of the strip, or the
// sidebar's list).
void Window::layoutStrip()
{
    stripItems.clear();
    if (IsRectEmpty(&stripRect)) return;
    const bool narrow = vertical() && app.profile.verticalTabsCollapsed;
    auto dc = GetDC(hwnd);
    Painter measure { dc };
    const auto* selected = tab();
    struct Place { int64_t key; bool pinned; };
    std::vector<Place> places;
    int64_t header = 0;
    for (const auto& item : strip.tabs) {
        const auto* owner = strip.FindGroup(item.group);
        if (owner && owner->id != header) places.push_back({ -owner->id, false });
        header = item.group;
        // A collapsed group shows its header, and the selected tab.
        if (owner && owner->collapsed && !(selected && selected->id == item.id)) continue;
        places.push_back({ item.id, item.pinned });
    }
    if (vertical()) {
        const int left = stripRect.left + px(6), right = stripRect.right - px(6);
        const int tile = px(kTile), columns = std::max(1, (right - left) / tile);
        int y = stripRect.top - stripScroll, column = 0;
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
                rect = { left, y, right, y + height };
                y += height;
            }
            StripItem item { place.key, inset(rect, 0, px(1)), {}, {} };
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
        int fixed = 0, loose = 0;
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
        const int each = loose ? std::clamp((room - fixed) / loose, px(76), px(232)) : 0;
        int x = stripRect.left - stripScroll;
        for (size_t i = 0; i < places.size(); ++i) {
            const int width = widths[i] ? widths[i] : each;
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
            if (item.key != selected->id) continue;
            const int start = (vertical() ? item.rect.top - stripRect.top : item.rect.left - stripRect.left) + stripScroll;
            const int end = start + (vertical() ? item.rect.bottom - item.rect.top : item.rect.right - item.rect.left);
            if (start < scroll) scroll = start;
            else if (end > scroll + view) scroll = end - view;
        }
    }
    if (const int by = scroll - stripScroll) {
        stripScroll = scroll;
        for (auto& item : stripItems)
            for (RECT* r : { &item.rect, &item.close, &item.audio })
                if (!IsRectEmpty(r)) OffsetRect(r, vertical() ? 0 : -by, vertical() ? -by : 0);
    }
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
    const int view = vertical() ? stripRect.bottom - stripRect.top : stripRect.right - stripRect.left;
    const int next = std::clamp(stripScroll - MulDiv(delta, px(90), WHEEL_DELTA), 0, std::max(0, stripLength - view));
    if (next != stripScroll) {
        stripScroll = next;
        layoutStrip();
        invalidate();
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

void Window::paintTab(const Painter& paint, const Colors& color, const StripItem& item, Tab& shown)
{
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
    if (here) {
        if (side) paint.fill({ area.left, area.top + px(6), area.left + px(3), area.bottom - px(6) }, color.accent, px(1));
        else paint.fill({ area.left + px(10), area.top, area.right - px(10), area.top + px(2) }, color.accent);
    }
    if (group) {
        const auto tint = groupColor(group->color);
        if (side) paint.fill({ area.left + (here ? px(4) : 0), area.top, area.left + (here ? px(6) : px(3)), area.bottom }, tint);
        else paint.fill({ area.left, area.bottom - px(3), area.right, area.bottom - px(1) }, tint);
    }
    const int size = px(16), middle = (area.top + area.bottom - size) / 2;
    const bool centred = entry->pinned || narrow;
    int x = centred ? (area.left + area.right - size) / 2 : area.left + px(group && side ? 14 : 10);
    if (shown.loading && shown.page) paint.text({ x, middle, x + size, middle + size }, icons, color.accent, L"\uE72C");
    else if (auto bitmap = icon(shown, size)) paint.icon(bitmap, size, x, middle, faded ? 110 : 255);
    else paint.text({ x - px(2), middle, x + size + px(2), middle + size }, icons, color.soft, L"\uE80F");
    // A debugging client acts in it (docs/mcp.md).
    if (std::ranges::find(remoteTabs, shown.id) != remoteTabs.end()) {
        const RECT dot { x - px(4), middle - px(4), x + px(5), middle + px(5) };
        paint.fill(dot, here ? color.bar : color.strip, px(5));
        paint.fill({ dot.left + px(1), dot.top + px(1), dot.right - px(1), dot.bottom - px(1) }, RGB(240, 130, 20), px(4));
    }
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
    paint.text({ x, area.top, right, area.bottom }, smallFont, faded ? mix(ink, here ? color.bar : color.strip, 40) : ink, title.c_str(), DT_LEFT);
    if (!IsRectEmpty(&item.audio)) paint.text(item.audio, tinyIcons, ink, shown.muted ? L"\uE74F" : L"\uE767");
    if (here || hoverItem == item.key || area.right - area.left > px(120)) {
        POINT point;
        GetCursorPos(&point);
        ScreenToClient(hwnd, &point);
        if (hoverItem == item.key && PtInRect(&item.close, point)) paint.fill(inset(item.close, px(3), px(side ? 5 : 5)), mix(color.over, color.ink, 18), px(4));
        paint.text(item.close, font, color.soft, L"×");
    }
}

void Window::paintStrip(const Painter& paint, const Colors& color)
{
    if (!IsRectEmpty(&sideRect)) {
        paint.fill(sideRect, color.strip);
        paint.fill({ sideRect.right - 1, sideRect.top, sideRect.right, sideRect.bottom }, mix(color.strip, color.ink, 14));
        if (!IsRectEmpty(&liveLine)) paint.fill(liveLine, mix(color.strip, color.ink, 14));
    }
    const int saved = SaveDC(paint.dc);
    IntersectClipRect(paint.dc, stripRect.left, stripRect.top - px(1), stripRect.right, stripRect.bottom + px(vertical() ? 0 : 1));
    for (const auto& item : stripItems) {
        if (!vertical() && (item.rect.right < stripRect.left || item.rect.left > stripRect.right)) continue;
        if (vertical() && (item.rect.bottom < stripRect.top || item.rect.top > stripRect.bottom)) continue;
        if (item.group()) {
            if (const auto* group = strip.FindGroup(-item.key)) paintGroup(paint, color, item, *group);
        } else if (auto* shown = findTab(item.key)) paintTab(paint, color, item, *shown);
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
    // Over the middle of another tab for a moment: the two go side by side.
    const auto joined = std::exchange(drag.join, 0);
    if (const auto* over = drag.key > 0 ? stripHit(point) : nullptr; over && !over->group() && over->key != drag.key && !strip.Find(over->key)->pinned) {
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
    const auto pinned = strip.PinnedCount();
    size_t index = strip.tabs.size();
    int64_t group = 0;
    RECT marker {};
    const StripItem* last = nullptr;
    auto line = [&](const RECT& at, bool after) {
        const bool tile = side && moving && moving->pinned;
        if (side && !tile) {
            const int y = after ? at.bottom : at.top;
            marker = { at.left, y - px(1), at.right, y + px(1) };
        } else {
            const int x = after ? at.right : at.left;
            marker = { x - px(1), at.top + px(2), x + px(1), at.bottom - px(2) };
        }
    };
    for (const auto& item : stripItems) {
        const auto* here = item.group() ? nullptr : strip.Find(item.key);
        // Pins move among the pins, the others after them.
        if (here && moving && here->pinned != moving->pinned) continue;
        if (item.group() && moving && moving->pinned) continue;
        if (here && drag.key < 0 && here->pinned) continue;
        last = &item;
        const bool inRow = !side || (moving && moving->pinned);
        const int from = inRow ? item.rect.left : item.rect.top, to = inRow ? item.rect.right : item.rect.bottom;
        const int at = inRow ? point.x : point.y;
        if (inRow && side && point.y >= item.rect.bottom) continue;
        if (at >= to) continue;
        const bool after = at > (from + to) / 2;
        line(item.rect, after);
        if (item.group()) {
            const auto members = strip.Members(-item.key);
            index = strip.Index(members.front());
            // Right of a header is inside its group.
            group = after ? -item.key : 0;
            if (after && strip.FindGroup(-item.key)->collapsed) index += members.size();
        } else {
            index = strip.Index(item.key) + (after ? 1 : 0);
            group = here->group;
        }
        drag.index = index;
        drag.group = group;
        drag.marker = marker;
        return;
    }
    if (last) line(last->rect, true);
    drag.index = moving && moving->pinned ? pinned : index;
    drag.group = 0;
    drag.marker = marker;
}

void Window::endDrag(bool drop)
{
    auto done = std::exchange(drag, {});
    KillTimer(hwnd, joinTimer);
    hideDropPanel();
    if (!done.key && !done.resizing) return;
    if (GetCapture() == hwnd) ReleaseCapture();
    if (done.moving && drop && !done.resizing && (done.join || done.tile)) {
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
        auto next = strip;
        const bool changed = done.key > 0 ? next.Drop(done.key, done.index, done.group) : next.MoveGroup(-done.key, done.index);
        if (changed) {
            changing("Move tab");
            strip = std::move(next);
            // Away from the tabs of its split view it leaves it.
            if (const auto* tiling = done.key > 0 ? tilingOf(done.key) : nullptr) {
                const auto at = std::ptrdiff_t(strip.Index(done.key));
                const bool beside = std::ranges::any_of(tiling->Tabs(), [&](int64_t id) { return id != done.key && std::abs(std::ptrdiff_t(strip.Index(id)) - at) == 1; });
                if (!beside) dropTile(done.key);
            }
            tilingsChanged();
        }
    }
    invalidate();
}

// Mouse messages of the strip and the sidebar's edge; true when they were
// for them.
bool Window::stripMouse(UINT msg, POINT point)
{
    const bool onEdge = vertical() && point.x >= sideRect.right - px(5) && point.x < sideRect.right + px(2) && PtInRect(&sideRect, { sideRect.left, point.y });
    if (msg == WM_MOUSEMOVE) {
        if (drag.resizing) {
            const int width = MulDiv(point.x, 96, dpi);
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
                    || std::abs(point.y - drag.start.y) >= GetSystemMetricsForDpi(SM_CYDRAG, dpi) + px(2))) drag.moving = true;
            if (drag.moving) {
                dragOverPage(point);
                if (drag.tile) drag.marker = {}, drag.join = 0;
                else dropPlace(point);
                invalidate();
            }
            return true;
        }
        if (onEdge) SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
        const auto* item = stripHit(point);
        const auto key = item ? item->key : 0;
        if (key != hoverItem || item) {
            const bool entered = key != hoverItem;
            hoverItem = key;
            InvalidateRect(hwnd, &stripRect, FALSE);
            if (entered) {
                cardHover(key);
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
        if (!item->group()) selectTab(item->key);
        return true;
    }
    if (msg == WM_LBUTTONUP && (drag.key || drag.resizing)) {
        const auto key = drag.key;
        const bool moved = drag.moving, resized = drag.resizing;
        endDrag(true);
        if (resized) app.schedule();
        else if (!moved && key < 0) {
            if (const auto* group = strip.FindGroup(-key)) collapse(group->id, !group->collapsed);
        }
        return true;
    }
    const auto* item = stripHit(point);
    if (!item) {
        // The empty part: a double click opens a tab, a right click its menu.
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
        else if (target && PtInRect(&item->close, point)) closeByUser(target);
    } else if (msg == WM_MBUTTONUP) {
        if (key > 0) closeByUser(findTab(key));
        else closeGroup(-key);
    } else if (msg == WM_RBUTTONUP) {
        ClientToScreen(hwnd, &point);
        itemMenu(key, point);
    } else if (msg == WM_LBUTTONDBLCLK && item->group()) nameGroup(-key);
    return true;
}
}
