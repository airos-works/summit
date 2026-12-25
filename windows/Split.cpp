#include "Browser.h"
#include "DialogLook.h"
#include "Menu.h"
#include <windowsx.h>
#include <set>

// Split view: several tabs of a window on screen at once. The shapes and the
// splitters are core/TabTiling.h's; this keeps a window's tilings, puts the
// pages where the tiles are, and handles splitters and dropped tabs.
namespace summit::win {
namespace {
constexpr wchar_t kDropClass[] = L"SummitDropPanel";
constexpr BYTE kDropAlpha = 150;

RECT rectOf(const TileRect& r) { return { LONG(r.left), LONG(r.top), LONG(r.right) + 1, LONG(r.bottom) + 1 }; }

LRESULT CALLBACK dropProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps {};
        auto dc = BeginPaint(hwnd, &ps);
        RECT client;
        GetClientRect(hwnd, &client);
        const auto accent = COLORREF(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        const Painter paint { dc };
        paint.fill(client, accent);
        paint.frame(client, mix(accent, RGB(255, 255, 255), 40), MulDiv(2, GetDpiForWindow(hwnd), 96));
        SetBkMode(dc, TRANSPARENT);
        auto font = CreateFontW(-MulDiv(16, GetDpiForWindow(hwnd), 96), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        auto old = SelectObject(dc, font);
        paint.text(client, font, inkOn(accent), L"Drop to split");
        SelectObject(dc, old);
        DeleteObject(font);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(hwnd, msg, w, l);
}
}

TabTiling* Window::tilingOf(int64_t id)
{
    for (auto& tiling : tilings) if (tiling.Contains(id)) return &tiling;
    return nullptr;
}

const TabTiling* Window::tilingOf(int64_t id) const { return const_cast<Window*>(this)->tilingOf(id); }

const TabTiling* Window::shownTiling() const
{
    // A page in full screen has the screen alone.
    return tab() && !fullscreenTab ? tilingOf(tab()->id) : nullptr;
}

bool Window::onScreen(const Tab& item) const
{
    if (preview.tab.get() == &item) return true;
    const auto* shown = shownTiling();
    return tab() == &item || (shown && shown->Contains(item.id));
}

TileRect Window::tileArea() const
{
    const int margin = px(int(kTileMargin));
    return { float(pageRect.left + margin), float(pageRect.top + margin), float(pageRect.right - margin - 1), float(pageRect.bottom - margin - 1) };
}

RECT Window::frameOf(const Tab& item) const
{
    if (preview.tab.get() == &item) return previewPage();
    const auto* shown = shownTiling();
    if (!shown) return pageRect;
    const auto ids = shown->Tabs();
    const auto frames = TileFrames(*shown, tileArea(), float(px(int(kTileGap))));
    for (size_t i = 0; i < ids.size() && i < frames.size(); ++i)
        if (ids[i] == item.id) return rectOf(frames[i]);
    return pageRect;
}

void Window::showPages()
{
    for (auto& item : tabs) {
        if (!item->page && !item->visible) continue;
        const bool wanted = !minimized && onScreen(*item);
        if (wanted != item->visible) item->show(wanted);
        else if (wanted) item->resized(frameOf(*item));
    }
    if (preview.tab && preview.tab->page) preview.tab->show(!minimized);
}

// ---- Changing ----

void Window::tilingsChanged()
{
    std::erase_if(tilings, [&](auto& tiling) {
        for (auto id : tiling.Tabs()) if (!strip.Find(id)) RemoveTile(tiling, id);
        NormalizeTiling(tiling);
        return tiling.Count() < 2;
    });
    // The tiles are next to each other in the strip, in their order.
    std::vector<int64_t> order;
    for (const auto& item : strip.tabs) order.push_back(item.id);
    for (const auto& tiling : tilings) {
        const auto ids = tiling.Tabs();
        const auto* first = strip.Find(ids.front());
        std::vector<int64_t> together;
        for (auto id : ids) {
            const auto* entry = strip.Find(id);
            if (entry->pinned == first->pinned && entry->group == first->group) together.push_back(id);
        }
        size_t place = order.size();
        for (auto id : together) place = std::min(place, size_t(std::ranges::find(order, id) - order.begin()));
        std::erase_if(order, [&](int64_t id) { return std::ranges::find(together, id) != together.end(); });
        order.insert(order.begin() + std::ptrdiff_t(std::min(place, order.size())), together.begin(), together.end());
    }
    strip.SetOrder(order);
    if (const auto* shown = shownTiling())
        for (auto id : shown->Tabs())
            if (auto* tile = findTab(id)) {
                tile->lastUsed = TabUseNow();
                if (tile->unloaded()) tile->load();
            }
    follow();
    showPages();
}

bool Window::dropTile(int64_t id)
{
    auto* tiling = tilingOf(id);
    if (!tiling) return false;
    RemoveTile(*tiling, id);
    if (tiling->Count() < 2) std::erase_if(tilings, [&](auto& each) { return &each == tiling; });
    return true;
}

void Window::tile(Tab& item, Tab& anchor, TileSide side)
{
    if (&item == &anchor) return;
    auto next = tilingOf(anchor.id) ? *tilingOf(anchor.id) : TabTiling();
    if (!next.id) next.id = nextTiling++;
    RemoveTile(next, item.id);
    if (next.Count() >= kMaxTiles) return showToast(L"A split view has at most 16 tabs: four rows of four.");
    if (!AddTile(next, item.id, anchor.id, side)) return showToast(L"The tab does not fit there.");
    changing("Split view");
    dropTile(item.id);
    joinSpace(item, anchor);
    if (auto* old = tilingOf(anchor.id)) *old = std::move(next);
    else tilings.push_back(std::move(next));
    const auto id = item.id;
    tilingsChanged();
    selectTab(id);
}

void Window::join(Tab& item, Tab& anchor)
{
    if (&item == &anchor) return;
    auto* own = tilingOf(anchor.id);
    if (own && own->Contains(item.id)) {
        changing("Swap split view");
        SwapTiles(*own, item.id, anchor.id);
        return tilingsChanged();
    }
    auto next = own ? *own : TabTiling();
    if (!next.id) next.id = nextTiling++;
    if (!JoinTiles(next, item.id, anchor.id)) return showToast(L"A split view has at most 16 tabs: four rows of four.");
    changing("Split view");
    dropTile(item.id);
    joinSpace(item, anchor);
    if (auto* old = tilingOf(anchor.id)) *old = std::move(next);
    else tilings.push_back(std::move(next));
    const auto id = item.id;
    tilingsChanged();
    selectTab(id);
}

void Window::untile(Tab& item)
{
    if (!tilingOf(item.id)) return;
    changing("Separate from split view");
    dropTile(item.id);
    tilingsChanged();
}

void Window::endTiling(Tab& item)
{
    auto* tiling = tilingOf(item.id);
    if (!tiling) return;
    changing("End split view");
    std::erase_if(tilings, [&](auto& each) { return &each == tiling; });
    tilingsChanged();
}

void Window::arrange(Tab& item, TileArrangement arrangement)
{
    if (auto* tiling = tilingOf(item.id)) {
        changing("Arrange split view");
        SetTileArrangement(*tiling, arrangement);
        tilingsChanged();
    }
}

void Window::setFollower(Tab& leader, bool on)
{
    if (auto* tiling = tilingOf(leader.id)) {
        tiling->leader = on ? leader.id : 0;
        tiling->follower = on ? NextTile(*tiling, leader.id) : 0;
        tilingsChanged();
        if (on) showToast(L"Links clicked in this pane open in the next one.");
    }
}

void Window::stepTile(int by)
{
    if (const auto* tiling = tab() ? tilingOf(tab()->id) : nullptr) selectTab(NextTile(*tiling, tab()->id, by));
}

// The command: this tab with the one before it, or an end to it.
void Window::toggleSplit()
{
    auto* current = tab();
    if (!current) return;
    if (tilingOf(current->id)) return endTiling(*current);
    const auto shown = stripTabs();
    const auto at = std::ranges::find(shown, current) - shown.begin();
    for (int by : { -1, 1 }) {
        const auto index = at + by;
        if (index < 0 || index >= std::ssize(shown)) continue;
        auto& other = *shown[size_t(index)];
        if (tilingOf(other.id)) continue;
        const auto id = current->id;
        tile(by < 0 ? *current : other, by < 0 ? other : *current, TileSide::Right);
        selectTab(id);
        return;
    }
    const auto id = current->id;
    open();
    if (auto* before = findTab(id)) tile(*tab(), *before, TileSide::Right);
    focusAddress();
}

void Window::openBeside(Tab& source, const std::string& url)
{
    const auto id = source.id;
    open({ url }, false, nullptr, &source);
    // open() may have moved the tabs' list, not the tabs.
    Tab* added = nullptr;
    for (auto& item : tabs) if (item->opener == id && (!added || item->id > added->id)) added = item.get();
    auto* from = findTab(id);
    if (added && from) tile(*added, *from, TileSide::Right);
}

void Window::splitMenu(PopupMenu& menu, Tab& target)
{
    const auto id = target.id;
    auto on = [this, id](auto action) { return [this, id, action] { if (auto* chosen = findTab(id)) action(*chosen); }; };
    const auto* tiling = tilingOf(id);
    const auto count = tiling ? tiling->Count() : 0;
    auto with = menu.sub(tiling ? L"&Add a tab" : L"Split &with", tabs.size() > 1 && count < kMaxTiles);
    with.add(L"&New tab", on([this](Tab& t) {
        const auto id = t.id;
        open();
        if (auto* from = findTab(id)) tile(*tab(), *from, TileSide::Right);
        focusAddress();
    }));
    with.separator();
    size_t listed = 0;
    for (const auto& item : tabs) {
        if (item->id == id || !inStrip(*item) || (tiling && tiling->Contains(item->id)) || ++listed > 40) continue;
        with.add(PopupMenu::plain(label(*item)), on([this, other = item->id](Tab& t) { if (auto* chosen = findTab(other)) tile(*chosen, t, TileSide::Right); }));
    }
    if (!tiling) return;
    menu.separator();
    for (auto [arrangement, name] : { std::pair { TileArrangement::SideBySide, L"&Side by side" }, { TileArrangement::Stacked, L"S&tacked" }, { TileArrangement::Grid, L"&Grid" } })
        menu.add(name, on([this, arrangement](Tab& t) { arrange(t, arrangement); }), TileArrangementFits(arrangement, count), tiling->arrangement == arrangement, true);
    menu.separator();
    menu.add(L"Open &links in the other pane", on([this, off = tiling->leader == id](Tab& t) { setFollower(t, !off); }), count == 2, tiling->leader == id);
    menu.add(L"Se&parate this tab", on([this](Tab& t) { untile(t); }));
    menu.add(L"&End split view", on([this](Tab& t) { endTiling(t); }));
}

// ---- The session ----

std::vector<WindowSession::Tiling> Window::sessionTilings() const
{
    std::vector<WindowSession::Tiling> saved;
    auto index = [&](int64_t id) { const auto at = indexOf(id); return at < tabs.size() ? int32_t(at) : -1; };
    for (const auto& tiling : tilings) {
        WindowSession::Tiling entry;
        entry.columns = tiling.columns;
        entry.arrangement = TileArrangementName(tiling.arrangement);
        entry.lineShares = tiling.lineShares;
        entry.tileShares = tiling.tileShares;
        for (const auto& line : tiling.lines) {
            auto& indices = entry.lines.emplace_back();
            for (auto id : line) if (const auto at = index(id); at >= 0) indices.push_back(uint32_t(at));
        }
        entry.leader = tiling.leader ? index(tiling.leader) : -1;
        entry.follower = tiling.follower ? index(tiling.follower) : -1;
        saved.push_back(std::move(entry));
    }
    return saved;
}

void Window::restoreTilings(const std::vector<WindowSession::Tiling>& saved)
{
    std::set<int64_t> used;
    for (const auto& entry : saved) {
        TabTiling tiling;
        tiling.id = nextTiling++;
        tiling.columns = entry.columns;
        tiling.arrangement = ParseTileArrangement(entry.arrangement).value_or(TileArrangement::Custom);
        tiling.lineShares = entry.lineShares;
        tiling.tileShares = entry.tileShares;
        for (const auto& line : entry.lines) {
            auto& ids = tiling.lines.emplace_back();
            for (auto at : line) if (at < tabs.size() && used.insert(tabs[at]->id).second) ids.push_back(tabs[at]->id);
        }
        auto idAt = [&](int32_t at) { return at >= 0 && size_t(at) < tabs.size() ? tabs[size_t(at)]->id : 0; };
        tiling.leader = idAt(entry.leader);
        tiling.follower = idAt(entry.follower);
        // Shares that no longer fit the lines become equal ones.
        NormalizeTiling(tiling);
        if (tiling.Count() >= 2 && tiling.Count() <= kMaxTiles) tilings.push_back(std::move(tiling));
    }
}

// ---- The pointer ----

bool Window::splitMouse(UINT msg, POINT point)
{
    const auto gap = float(px(int(kTileGap)));
    auto* tiling = const_cast<TabTiling*>(shownTiling());
    if (msg == WM_MOUSEMOVE && splitter) {
        if (tiling && MoveTileSplitter(*tiling, *splitter, float((splitter->horizontal ? point.y : point.x)) - splitterGrip, tileArea(), gap, float(px(int(kTileMinimum))))) {
            showPages();
            InvalidateRect(hwnd, &pageRect, FALSE);
            UpdateWindow(hwnd);
        }
        SetCursor(LoadCursorW(nullptr, splitter->horizontal ? IDC_SIZENS : IDC_SIZEWE));
        return true;
    }
    if (msg == WM_LBUTTONUP && splitter) {
        endSplitter();
        return true;
    }
    if (!tiling || !PtInRect(&pageRect, point)) return false;
    const auto under = TileSplitterAt(*tiling, tileArea(), gap, float(point.x), float(point.y));
    if (!under) return false;
    SetCursor(LoadCursorW(nullptr, under->horizontal ? IDC_SIZENS : IDC_SIZEWE));
    if (msg == WM_LBUTTONDOWN) {
        splitter = *under;
        splitterGrip = under->horizontal ? point.y - under->rect.top : point.x - under->rect.left;
        SetCapture(hwnd);
    } else if (msg == WM_LBUTTONDBLCLK) {
        // Equal parts again.
        tiling->lineShares.clear();
        tiling->tileShares.clear();
        tilingsChanged();
    }
    return true;
}

void Window::endSplitter()
{
    if (!splitter) return;
    splitter.reset();
    if (GetCapture() == hwnd) ReleaseCapture();
    if (!privateMode) app.schedule();
}

// A tab dragged from the strip over the page: which pane it would split.
void Window::dragOverPage(POINT point)
{
    drag.tile = 0;
    const auto* moving = drag.key > 0 ? strip.Find(drag.key) : nullptr;
    RECT panel {};
    // The tab came forward when it was pressed: its own pane, when it is
    // the only one, takes the tab that was shown before.
    if (moving && PtInRect(&pageRect, point)) {
        const auto* shown = shownTiling();
        const Tab* under = nullptr;
        RECT frame {};
        if (shown) {
            for (auto id : shown->Tabs()) {
                auto* item = findTab(id);
                const auto area = item ? frameOf(*item) : RECT {};
                if (item && id != drag.key && PtInRect(&area, point)) { under = item; frame = area; }
            }
        } else if (auto* before = findTab(drag.before); before && before->id != drag.key) {
            under = before;
            frame = pageRect;
        }
        if (under) {
            const TileRect area { float(frame.left), float(frame.top), float(frame.right - 1), float(frame.bottom - 1) };
            const auto side = TileDropSide(area, float(point.x), float(point.y));
            auto copy = tilingOf(under->id) ? *tilingOf(under->id) : TabTiling();
            RemoveTile(copy, drag.key);
            if (AddTile(copy, drag.key, under->id, side)) {
                drag.tile = under->id;
                drag.side = side;
                panel = rectOf(TileDropRect(area, side));
            }
        }
    }
    if (!drag.tile) {
        if (dropPanel) ShowWindow(dropPanel, SW_HIDE);
        return;
    }
    if (!dropPanel) {
        static const bool registered = [] {
            WNDCLASSW type {};
            type.lpfnWndProc = dropProc;
            type.hInstance = GetModuleHandleW(nullptr);
            type.lpszClassName = kDropClass;
            type.style = CS_HREDRAW | CS_VREDRAW;
            return RegisterClassW(&type) != 0;
        }();
        if (!registered) return;
        dropPanel = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kDropClass, L"", WS_POPUP,
            0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!dropPanel) return;
        SetLayeredWindowAttributes(dropPanel, 0, kDropAlpha, LWA_ALPHA);
        SetWindowLongPtrW(dropPanel, GWLP_USERDATA, LONG_PTR(colors().accent));
    }
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&panel), 2);
    SetWindowPos(dropPanel, HWND_TOP, panel.left, panel.top, panel.right - panel.left, panel.bottom - panel.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Window::hideDropPanel()
{
    if (dropPanel) DestroyWindow(std::exchange(dropPanel, nullptr));
}
}
