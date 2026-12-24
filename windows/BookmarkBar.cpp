#include "Bookmarks.h"
#include "Menu.h"
#include "core/Address.h"
#include "core/BookmarkQueries.h"
#include "core/Suggest.h"
#include <ctime>

// The bookmarks bar (#931): the bookmarks of the folder of that name in a row
// under the toolbar. Its entries are buttons of the window, as the toolbar's
// are: for the pointer, the keyboard and screen readers.
namespace summit::win {
namespace {
constexpr int kWidest = 190;
constexpr unsigned kEntries = BarEntryEnd - BarEntry;

std::wstring named(const BookmarkNode& node)
{
    if (node.separator) return L"Separator";
    if (!node.title.empty()) return wide(DisplayText(node.title, 140));
    return node.folder ? L"Untitled Folder" : wide(DisplayText(ShortAddress(node.url), 140));
}
bool opensMenu(const BookmarkNode& node) { return node.folder || IsBookmarkQueryURL(node.url); }
}

int Window::bookmarksRow() const
{
    return app.profile.showBookmarksBar && !compact && !app.profile.bookmarks.Bar().children.empty() ? px(32) : 0;
}

// What fits; the rest is behind the arrow at the end.
void Window::layoutBookmarks(const RECT& row, const std::function<void(Button)>& place)
{
    barTexts.clear();
    barCount = 0;
    bookmarksRect = row;
    if (IsRectEmpty(&row)) return;
    const auto& all = app.profile.bookmarks.Bar().children;
    auto dc = GetDC(hwnd);
    const Painter painter { dc };
    const int top = row.top + px(2), bottom = row.bottom - px(3), end = row.right - px(8);
    int x = row.left + px(9);
    std::vector<RECT> areas;
    for (size_t i = 0; i < all.size() && i < kEntries; ++i) {
        const auto& node = all[i];
        const int wide = node.separator ? px(11)
            : std::min(px(kWidest), px(8) + px(16) + px(6) + painter.width(smallFont, named(node)) + (opensMenu(node) ? px(16) : 0) + px(9));
        // Room for the arrow, unless this is the last.
        if (x + wide > end - (i + 1 < all.size() ? px(34) : 0)) break;
        areas.push_back({ x, top, x + wide, bottom });
        x += wide + px(2);
    }
    ReleaseDC(hwnd, dc);
    barCount = areas.size();
    // The buttons point into it.
    barTexts.reserve(barCount);
    for (size_t i = 0; i < barCount; ++i) {
        const auto& node = all[i];
        auto text = named(node);
        if (node.folder) text += L", folder";
        else if (opensMenu(node)) text += L", smart folder";
        else if (!node.separator) text += L"\n" + wide(DisplayText(node.url, 300));
        barTexts.push_back(std::move(text));
        place({ BarEntry + unsigned(i), areas[i], nullptr, barTexts.back().c_str(), !node.separator });
    }
    if (barCount < all.size()) place({ BarMore, { end - px(30), top, end, bottom }, L"\uE76C", L"More bookmarks" });
}

void Window::paintBookmark(const Painter& painter, const Colors& color, const Button& button) const
{
    const auto& all = app.profile.bookmarks.Bar().children;
    const size_t index = button.id - BarEntry;
    if (index >= all.size()) return;
    const auto& node = all[index];
    const auto& area = button.rect;
    if (node.separator) {
        const int middle = (area.left + area.right) / 2;
        painter.fill({ middle, area.top + px(5), middle + std::max(1, px(1)), area.bottom - px(5) }, color.faint);
        return;
    }
    const bool into = barDrag.moving && barDrag.into == node.id;
    if (into || (hover == button.id && !barDrag.moving)) painter.fill(area, into ? mix(color.over, color.accent, 40) : color.over, px(5));
    const int side = px(16), y = (area.top + area.bottom - side) / 2;
    int left = area.left + px(8), right = area.right - px(7);
    if (opensMenu(node)) painter.text({ left - px(2), area.top, left + side + px(2), area.bottom }, icons, color.soft, node.folder ? L"\uE8B7" : L"\uE721");
    else if (IsBookmarkletURL(node.url)) painter.text({ left - px(2), area.top, left + side + px(2), area.bottom }, icons, color.soft, L"\uE756");
    else if (const auto bitmap = pageIcon(node.url, side, privateMode)) painter.icon(bitmap, side, left, y);
    else painter.text({ left - px(2), area.top, left + side + px(2), area.bottom }, icons, color.soft, L"\uE774");
    if (opensMenu(node)) {
        painter.text({ right - px(12), area.top, right, area.bottom }, tinyIcons, color.soft, L"\uE70D");
        right -= px(14);
    }
    painter.text({ left + side + px(6), area.top, right + px(2), area.bottom }, smallFont, color.ink, named(node).c_str(), DT_LEFT);
}

void Window::paintBarMark(const Painter& painter, const Colors& color) const
{
    if (!IsRectEmpty(&barDrag.marker)) painter.fill(barDrag.marker, color.accent, px(1));
}

// Below the entry, the window's own menu of the folder.
void Window::popBookmarks(const BookmarkNode& folder, RECT from)
{
    dismiss();
    menuURLs.clear();
    auto root = CreatePopupMenu();
    bookmarkItems(root, folder);
    POINT point { from.left, from.bottom };
    ClientToScreen(hwnd, &point);
    const auto choice = TrackPopupMenuEx(root, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, hwnd, nullptr);
    DestroyMenu(root);
    if (choice) command(unsigned(choice));
    menuURLs.clear();
}

void Window::openBarEntry(unsigned id, bool behind)
{
    const auto& bookmarks = app.profile.bookmarks;
    const auto& all = bookmarks.Bar().children;
    const auto button = std::ranges::find_if(buttons, [id](const auto& one) { return one.id == id; });
    if (button == buttons.end()) return;
    if (id == BarMore) {
        BookmarkNode rest;
        rest.folder = true;
        for (size_t i = barCount; i < all.size(); ++i) rest.children.push_back(all[i]);
        popBookmarks(BookmarkMenuFolder(rest, bookmarks, app.profile.history), button->rect);
        return;
    }
    const size_t index = id - BarEntry;
    if (index >= all.size() || all[index].separator) return;
    const auto& node = all[index];
    if (!opensMenu(node)) openBookmark(node.url, behind);
    else if (behind) openBookmarkFolder(node.id);
    else popBookmarks(BookmarkMenuFolder(node, bookmarks, app.profile.history), button->rect);
}

// id 0: the bar's own, over an empty part of it.
void Window::barMenu(int64_t id, POINT point)
{
    dismiss();
    auto& all = app;
    const auto* node = id ? app.profile.bookmarks.Find(id) : nullptr;
    size_t at = 0;
    const auto* parent = node ? app.profile.bookmarks.Parent(id, &at) : nullptr;
    PopupMenu menu;
    const auto move = [this, id](int64_t folder, size_t index, const wchar_t* said) {
        return [this, id, folder, index, said] { changeBookmarks(*this, [=](Bookmarks& bookmarks) { return bookmarks.Move(id, folder, index); }, said); };
    };
    if (node && parent) {
        const auto url = node->url;
        const bool folder = opensMenu(*node);
        if (folder) menu.add(L"Open all in &tabs", [this, id] { openBookmarkFolder(id); });
        else if (!node->separator) {
            menu.add(L"&Open", [this, url] { openBookmark(url); });
            if (!IsBookmarkletURL(url)) {
                menu.add(L"Open in new &tab", [this, url] { openBookmark(url, true); });
                menu.add(L"Open in new &window", [this, url] { if (auto* other = app.open(privateMode, nullptr, tor)) other->navigate(url); });
                if (!privateMode) menu.add(L"Open in &private window", [&all, url] { if (auto* other = all.open(true)) other->navigate(url); });
            }
        }
        menu.separator();
        if (!node->separator) menu.add(node->folder ? L"&Edit folder…" : L"&Edit bookmark…", [this, id] { editBookmark(*this, id); });
        if (node->folder) menu.add(L"New &folder in it…", [this, id] { makeBookmarkFolder(*this, id); });
        // Dragging, for the keyboard. Before the child at that place.
        menu.add(L"Move &left", move(parent->id, at ? at - 1 : 0, L""), at > 0);
        menu.add(L"Move &right", move(parent->id, at + 2, L""), at + 1 < parent->children.size());
        if (!node->separator) menu.add(L"Move to Ot&her Bookmarks", move(kOtherBookmarksFolder, kBookmarkEnd, L"Moved to Other Bookmarks"));
        menu.add(node->folder ? L"&Delete folder…" : node->separator ? L"&Delete separator" : L"&Delete bookmark", [this, id] { deleteBookmark(*this, id); });
        menu.separator();
    }
    menu.add(L"&New folder on the bar…", [this] { makeBookmarkFolder(*this, kBookmarksBarFolder); });
    menu.add(L"&Show all bookmarks", [this] { showBookmarks(); });
    menu.add(L"Hide the &bar", [this] { command(BookmarksBar); });
    menu.show(hwnd, point);
}

bool Window::barContextMenu(POINT client, bool keyboard)
{
    if (IsRectEmpty(&bookmarksRect) || (!keyboard && !PtInRect(&bookmarksRect, client))) return false;
    int64_t id = 0;
    const auto& all = app.profile.bookmarks.Bar().children;
    for (const auto& button : buttons) {
        if (button.id < BarEntry || button.id >= BarEntryEnd || (keyboard ? int64_t(button.id) != focusKey : !PtInRect(&button.rect, client))) continue;
        if (button.id - BarEntry < all.size()) id = all[button.id - BarEntry].id;
        if (keyboard) client = { button.rect.left, button.rect.bottom };
    }
    if (keyboard && !id) return false;
    ClientToScreen(hwnd, &client);
    barMenu(id, client);
    return true;
}

// ---- Moving entries, and what is dropped on the bar ----

// Where something held at this point would go: between two entries, or over
// the middle of a folder into it.
bool Window::barPlace(POINT point)
{
    barDrag.marker = {};
    barDrag.into = 0;
    barDrag.index = kBookmarkEnd;
    if (IsRectEmpty(&bookmarksRect) || !PtInRect(&bookmarksRect, point)) return false;
    const auto& all = app.profile.bookmarks.Bar().children;
    int line = bookmarksRect.left + px(7);
    barDrag.index = 0;
    for (const auto& button : buttons) {
        if (button.id < BarEntry || button.id >= BarEntryEnd || button.id - BarEntry >= all.size()) continue;
        const auto& node = all[button.id - BarEntry];
        const auto& area = button.rect;
        const int length = area.right - area.left;
        if (node.folder && node.id != barDrag.id && point.x >= area.left + length / 4 && point.x < area.right - length / 4) {
            barDrag.into = node.id;
            barDrag.index = kBookmarkEnd;
            return true;
        }
        if (point.x < area.left + length / 2) break;
        barDrag.index = button.id - BarEntry + 1;
        line = area.right;
    }
    barDrag.marker = { line, bookmarksRect.top + px(4), line + px(2), bookmarksRect.bottom - px(5) };
    return true;
}

bool Window::barMouse(UINT message, POINT point)
{
    if (message == WM_LBUTTONDOWN) {
        barDrag = {};
        const auto& all = app.profile.bookmarks.Bar().children;
        if (IsRectEmpty(&bookmarksRect) || !PtInRect(&bookmarksRect, point)) return false;
        for (const auto& button : buttons)
            if (button.id >= BarEntry && button.id < BarEntryEnd && button.id - BarEntry < all.size() && PtInRect(&button.rect, point)) {
                barDrag.id = all[button.id - BarEntry].id;
                barDrag.start = point;
                SetCapture(hwnd);
            }
        return false; // a click for now
    }
    if (!barDrag.id) return false;
    if (message == WM_MOUSEMOVE) {
        if (!barDrag.moving && std::abs(point.x - barDrag.start.x) < GetSystemMetricsForDpi(SM_CXDRAG, dpi) + px(2)
            && std::abs(point.y - barDrag.start.y) < GetSystemMetricsForDpi(SM_CYDRAG, dpi) + px(2)) return false;
        barDrag.moving = true;
        SetCursor(LoadCursorW(nullptr, barPlace(point) ? IDC_ARROW : IDC_NO));
        InvalidateRect(hwnd, &bookmarksRect, FALSE);
        return true;
    }
    if (message != WM_LBUTTONUP) return false;
    const auto done = std::exchange(barDrag, {});
    if (GetCapture() == hwnd) ReleaseCapture();
    if (!done.moving) return false;
    InvalidateRect(hwnd, &bookmarksRect, FALSE);
    if (done.into || done.index != kBookmarkEnd) {
        const auto* folder = done.into ? app.profile.bookmarks.Find(done.into) : nullptr;
        changeBookmarks(*this, [&](Bookmarks& all) { return all.Move(done.id, done.into ? done.into : kBookmarksBarFolder, done.index); },
            folder ? L"Moved to " + wide(DisplayText(folder->title, 60)) : std::wstring(L"Moved"));
    }
    return true;
}

void Window::endBarDrag()
{
    if (!barDrag.id && IsRectEmpty(&barDrag.marker) && !barDrag.into) return;
    barDrag = {};
    InvalidateRect(hwnd, &bookmarksRect, FALSE);
}

// A tab or a link let go over the bar; false when it was not there. A page that
// is bookmarked already moves.
bool Window::dropOnBar(POINT point, const std::vector<PageRecord>& pages)
{
    const bool there = barPlace(point);
    const auto done = std::exchange(barDrag, {});
    if (!there) return false;
    InvalidateRect(hwnd, &bookmarksRect, FALSE);
    const auto* folder = done.into ? app.profile.bookmarks.Find(done.into) : nullptr;
    size_t taken = 0;
    changeBookmarks(*this, [&](Bookmarks& all) {
        for (const auto& page : pages) {
            if (!IsBookmarkableURL(page.url)) continue;
            const auto to = done.into ? done.into : kBookmarksBarFolder;
            const auto index = done.index == kBookmarkEnd ? done.index : done.index + taken;
            if (const auto* known = all.FindURL(page.url)) taken += all.Move(known->id, to, index);
            else taken += all.Add(page, to, index, std::time(nullptr)) != 0;
        }
        return taken > 0;
    }, folder ? L"Bookmarked in " + wide(DisplayText(folder->title, 60)) : std::wstring(L"Added to the bookmarks bar"));
    if (!taken) showToast(L"This can’t be bookmarked, or it is there already.");
    return true;
}

void Application::showBookmarksBar(bool on)
{
    if (profile.showBookmarksBar == on) return;
    profile.showBookmarksBar = on;
    schedule();
    for (auto& window : windows) {
        if (window->closing) continue;
        window->layout();
        window->chrome();
        if (on && !window->compact && profile.bookmarks.Bar().children.empty() && GetActiveWindow() == window->hwnd)
            window->showToast(L"The bar shows once the folder Bookmarks Bar has something in it.", L"Bookmarks", [this, id = window->id] {
                for (auto& window : windows) if (window->id == id) window->showBookmarks();
            });
    }
}
}
