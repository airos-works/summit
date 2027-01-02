// Tab tiling (#336): tabs of a window shown side by side, stacked or in a
// grid. The shapes are core/TabTiling.h's; this is the window's part: which
// cards are shown and where, the focused tile, the splitters, the drop
// target while a tab is dragged over the page, menus, follower mode and the
// session.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "PageScripts.h"
#include "Chrome.h"
#include "FeatureMessages.h"
#include "ResponsiveDesign.h"
#include "TilePages.h"
#include <WebKit/WebKitView.h>
#include <CardLayout.h>
#include <ControlLook.h>
#include <Cursor.h>
#include <Menu.h>
#include <MenuItem.h>
#include <StringView.h>
#include <algorithm>
#include <cmath>
#include <set>

namespace summit {
namespace {
BRect ToRect(const TileRect& rect) { return BRect(rect.left, rect.top, rect.right, rect.bottom); }
TileRect ToTile(const BRect& rect) { return { rect.left, rect.top, rect.right, rect.bottom }; }

rgb_color Mix(rgb_color a, rgb_color b, float amount)
{
    auto mix = [amount](uint8 x, uint8 y) { return uint8(std::lround(x + (float(y) - float(x)) * amount)); };
    return { mix(a.red, b.red), mix(a.green, b.green), mix(a.blue, b.blue), 255 };
}

// Where a dragged tab would tile: a borderless window over that part of the
// page. Pages go into the screen directly, under nothing but other windows,
// so a view could not be drawn over them.
class TileDropView : public BView {
public:
    explicit TileDropView(BRect frame) : BView(frame, "drop", B_FOLLOW_ALL, B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE) { }
    void Draw(BRect) override
    {
        const rgb_color accent = ui_color(B_CONTROL_HIGHLIGHT_COLOR);
        const rgb_color panel = ui_color(B_PANEL_BACKGROUND_COLOR);
        SetHighColor(Mix(accent, panel, 0.78f));
        FillRect(Bounds());
        SetHighColor(accent);
        SetPenSize(3);
        StrokeRect(Bounds().InsetByCopy(1, 1));
        SetPenSize(1);
        BFont font(be_bold_font);
        font.SetSize(be_bold_font->Size() * 1.3f);
        SetFont(&font);
        font_height metrics;
        font.GetHeight(&metrics);
        const char* text = "Drop to tile";
        const BRect bounds = Bounds();
        SetHighColor(Mix(accent, rgb_color{0, 0, 0, 255}, 0.35f));
        SetLowColor(Mix(accent, panel, 0.78f));
        DrawString(text, BPoint(std::floor((bounds.Width() - font.StringWidth(text)) / 2),
            std::floor((bounds.Height() + metrics.ascent - metrics.descent) / 2)));
    }
};

class TileDropWindow : public BWindow {
public:
    explicit TileDropWindow(BWindow* owner)
        : BWindow(BRect(0, 0, 99, 99), "Drop to tile", B_NO_BORDER_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
            B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE | B_AVOID_FOCUS)
    {
        AddToSubset(owner);
        AddChild(new TileDropView(Bounds()));
    }
};
}

TilePages::TilePages(Hooks hooks)
    : BView("pages", B_WILL_DRAW), fHooks(std::move(hooks))
{
}

void TilePages::Draw(BRect)
{
    const auto focused = fHooks.focused ? fHooks.focused() : std::nullopt;
    if (!focused) return;
    // A ring of the accent colour a pixel from the focused tile, in the gap.
    SetHighColor(ui_color(B_CONTROL_HIGHLIGHT_COLOR));
    const BRect ring = focused->InsetByCopy(-kTileMargin, -kTileMargin);
    const float width = kTileMargin - 1;
    FillRect(BRect(ring.left, ring.top, ring.right, ring.top + width - 1));
    FillRect(BRect(ring.left, ring.bottom - width + 1, ring.right, ring.bottom));
    FillRect(BRect(ring.left, ring.top, ring.left + width - 1, ring.bottom));
    FillRect(BRect(ring.right - width + 1, ring.top, ring.right, ring.bottom));
}

std::optional<TileSplitter> TilePages::SplitterAt(BPoint where) const
{
    if (!fHooks.splitters) return std::nullopt;
    for (const auto& splitter : fHooks.splitters())
        if (splitter.rect.Contains(where.x, where.y)) return splitter;
    return std::nullopt;
}

void TilePages::SetCursorFor(const std::optional<TileSplitter>& splitter)
{
    const int wanted = !splitter ? 0 : splitter->Horizontal() ? 2 : 1;
    if (wanted == fCursor) return;
    fCursor = wanted;
    if (!wanted) { SetViewCursor(B_CURSOR_SYSTEM_DEFAULT); return; }
    BCursor cursor(wanted == 1 ? B_CURSOR_ID_RESIZE_EAST_WEST : B_CURSOR_ID_RESIZE_NORTH_SOUTH);
    SetViewCursor(&cursor);
}

void TilePages::MouseDown(BPoint where)
{
    fDragging = SplitterAt(where);
    if (!fDragging) return;
    if (const auto* message = Window()->CurrentMessage(); message && message->GetInt32("clicks", 1) == 2) {
        fHooks.equalize(*std::exchange(fDragging, std::nullopt));
        SetCursorFor(SplitterAt(where));
        return;
    }
    fGrab = fDragging->Horizontal() ? where.y - fDragging->rect.top : where.x - fDragging->rect.left;
    SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS | B_NO_POINTER_HISTORY);
}

void TilePages::MouseMoved(BPoint where, uint32 transit, const BMessage*)
{
    if (fDragging) {
        if (fHooks.move) fHooks.move(*fDragging, (fDragging->Horizontal() ? where.y : where.x) - fGrab, false);
        return;
    }
    SetCursorFor(transit == B_EXITED_VIEW || transit == B_OUTSIDE_VIEW ? std::nullopt : SplitterAt(where));
}

void TilePages::MouseUp(BPoint where)
{
    if (!fDragging) return;
    const auto splitter = *std::exchange(fDragging, std::nullopt);
    if (fHooks.move) fHooks.move(splitter, (splitter.Horizontal() ? where.y : where.x) - fGrab, true);
    SetCursorFor(SplitterAt(where));
}

TabTiling* BrowserWindow::TilingOf(int64 tab)
{
    for (auto& tiling : fTilings) if (tiling.Contains(tab)) return &tiling;
    return nullptr;
}

const TabTiling* BrowserWindow::TilingOf(int64 tab) const
{
    for (const auto& tiling : fTilings) if (tiling.Contains(tab)) return &tiling;
    return nullptr;
}

const TabTiling* BrowserWindow::ShownTiling() const
{
    if (fFullScreenTab || fMobile || !fSelected) return nullptr;
    return TilingOf(fSelected);
}

bool BrowserWindow::TabOnScreen(int64 tab) const
{
    if (tab == fSelected) return true;
    const auto* tiling = ShownTiling();
    return tiling && tiling->Contains(tab);
}

BView* BrowserWindow::TabCard(const Tab& tab)
{
    if (tab.sharedPicture) return tab.sharedPicture;
    // ShowCard's choice while that card is still the tab's; else what
    // SelectTab would show.
    if (tab.card && (tab.card == tab.view || tab.card == tab.crashView || tab.card == tab.errorView || tab.card == tab.safetyView
        || tab.card == tab.unloadedView))
        return tab.card;
    if (tab.safetyView) return tab.safetyView;
    if (tab.errorView) return tab.errorView;
    if (tab.crashView) return tab.crashView;
    if (tab.unloadedView) return tab.unloadedView;
    return tab.view;
}

BRect BrowserWindow::TileArea() const
{
    return fCards->LayoutArea().InsetByCopy(kTileMargin, kTileMargin);
}

std::vector<std::pair<BView*, BRect>> BrowserWindow::TileCardFrames(BRect area)
{
    std::vector<std::pair<BView*, BRect>> tiles;
    const auto* tiling = ShownTiling();
    if (!tiling || !area.IsValid()) return tiles;
    area.InsetBy(kTileMargin, kTileMargin);
    const auto frames = TileFrames(*tiling, ToTile(area), kTileGap);
    const auto tabs = tiling->Tabs();
    for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i)
        if (auto* tab = FindTabByID(tabs[i])) tiles.push_back({ TabCard(*tab), ToRect(frames[i]) });
    return tiles;
}

std::vector<TileSplitter> BrowserWindow::TileSplittersOnScreen()
{
    const auto* tiling = ShownTiling();
    if (!tiling || !fCards->LayoutArea().IsValid()) return {};
    return TileSplitters(*tiling, ToTile(TileArea()), kTileGap);
}

void BrowserWindow::MoveTileSplitterOnScreen(const TileSplitter& splitter, float position, bool done)
{
    auto* tiling = fSelected && ShownTiling() ? TilingOf(fSelected) : nullptr;
    if (!tiling) return;
    if (MoveTileSplitter(*tiling, splitter, position, ToTile(TileArea()), kTileGap, kTileMinimum)) {
        fPages->InvalidateLayout();
        fPages->Layout(false);
        fPages->Invalidate();
    }
    if (!done) return;
    // The strip's entry has the tiles' widths.
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::EqualizeTilesOnScreen(const TileSplitter& splitter)
{
    auto* tiling = fSelected && ShownTiling() ? TilingOf(fSelected) : nullptr;
    if (!tiling || !EqualizeTiles(*tiling, splitter)) return;
    fPages->InvalidateLayout();
    fPages->Layout(false);
    fPages->Invalidate();
    RefreshChrome();
    SaveSession();
}

std::optional<BRect> BrowserWindow::FocusedTileFrame()
{
    const auto* active = ActiveTab();
    if (!active || !ShownTiling()) return std::nullopt;
    for (const auto& [view, frame] : TileCardFrames(fCards->LayoutArea()))
        if (view == TabCard(*active)) return frame;
    return std::nullopt;
}

void BrowserWindow::ApplyTiling()
{
    auto* active = ActiveTab();
    BView* focusCard = active ? TabCard(*active) : fSpaceCover;
    const BRect area = fCards->LayoutArea();
    const bool laidOut = area.IsValid() && area.Width() > 1 && area.Height() > 1;
    const auto tiles = TileCardFrames(area);
    std::set<BView*> shown;
    for (const auto& [view, frame] : tiles) shown.insert(view);
    auto presize = [](BView* view, BRect frame) {
        // Moved and sized while still hidden, the page has its size before
        // the engine learns that it is shown (ShowCard).
        if (view->Frame().LeftTop() != frame.LeftTop()) view->MoveTo(frame.LeftTop());
        if (view->Frame().Size() != frame.Size()) view->ResizeTo(frame.Size());
    };
    const int32 focusIndex = focusCard ? fCards->IndexOfView(focusCard) : -1;
    if (tiles.empty()) {
        if (focusIndex >= 0 && fCards->ItemAt(focusIndex) != fCards->VisibleItem()) {
            presize(focusCard, PageCardFrame());
            fCards->SetVisibleItem(focusIndex);
        }
    } else {
        if (laidOut)
            for (const auto& [view, frame] : tiles)
                if (view->IsHidden(view)) presize(view, frame);
        // The card layout's own card is one of the tiles, so that it never
        // hides one when it changes.
        auto* visible = fCards->VisibleItem();
        if ((!visible || !shown.contains(visible->View())) && focusIndex >= 0) fCards->SetVisibleItem(focusIndex);
    }
    for (int32 i = 0; i < fCards->CountItems(); ++i) {
        auto* item = fCards->ItemAt(i);
        const bool wanted = tiles.empty() ? item == fCards->VisibleItem() : shown.contains(item->View());
        if (item->IsVisible() != wanted) item->SetVisible(wanted);
    }
    // Tiles on screen count as seen (never unloaded while shown), and a
    // restored one loads now as the selected tab does.
    if (const auto* tiling = ShownTiling()) {
        const bigtime_t now = system_time();
        for (const int64 id : tiling->Tabs()) {
            auto* tab = FindTabByID(id);
            if (!tab) continue;
            tab->lastSelected = now;
            if (!fRestoringSession && !tab->safetyView && !tab->deferredURL.empty() && !tab->unloadedView && !HoldPage(*tab)) {
                LoadDeferredTab(*tab);
                fWebKitContext->SetBrowserTabDiscarded(tab->view, false);
            }
        }
    }
    for (auto& tab : fTabs) UpdateFollowerScript(tab);
    fPages->InvalidateLayout();
    fPages->Invalidate();
}

namespace {
const char* const kTilingFull = "A tiling has at most 16 tabs: four rows of four.";
}

std::string BrowserWindow::TileTab(int64 tab, int64 anchor, TileSide side, bool focus)
{
    auto* moving = FindTabByID(tab);
    auto* base = FindTabByID(anchor);
    if (!moving || !base) return "There is no such tab.";
    if (tab == anchor) return "A tab cannot be tiled with itself.";
    if (fMobile) return "Tabs are not tiled in the mobile view.";
    // The new shape first, on a copy: a line holds at most four tiles.
    const auto* current = TilingOf(anchor);
    TabTiling shaped = current ? *current : TabTiling{};
    const bool together = current && current->Contains(tab);
    if (!together && shaped.Count() >= kMaxTiles) return kTilingFull;
    // Moved within its tiling, it keeps follower mode.
    const int64 leader = shaped.leader, follower = shaped.follower;
    if (together) RemoveTile(shaped, tab);
    if (!AddTile(shaped, tab, anchor, side)) return "There is no room for the tab there: a row or column has at most four tiles.";
    if (together) {
        shaped.leader = leader;
        shaped.follower = follower;
        NormalizeTiling(shaped);
    }
    if (fFullScreenTab) ExitPageFullScreen();
    CommitTiling(tab, anchor, std::move(shaped), together);
    if (focus) SelectTab(tab);
    else ApplyTiling();
    SyncBrowserWindow();
    RefreshChrome();
    SaveSession();
    return {};
}

void BrowserWindow::CommitTiling(int64 tab, int64 anchor, TabTiling shaped, bool together)
{
    // A drag that ends on a tab is one change, moves included (#724).
    if (!fNotedDrag || std::exchange(fNotedDrag, 0) != fJoiningDrag) NoteTabChange("Tile tabs");
    // Out of the tiling it was in, unless that is the anchor's.
    if (!together) UntileTab(tab, false);
    auto* target = TilingOf(anchor);
    if (!target) {
        fTilings.push_back({});
        target = &fTilings.back();
        target->id = fNextTilingID++;
    }
    shaped.id = target->id;
    *target = std::move(shaped);
    // Next to each other in the strip, in the tiling's order, when that takes
    // the tab out of no group and keeps pinned tabs first.
    KeepTilesTogether();
}

std::string BrowserWindow::JoinTab(int64 tab, int64 anchor)
{
    auto* moving = FindTabByID(tab);
    auto* base = FindTabByID(anchor);
    if (!moving || !base) return "There is no such tab.";
    if (tab == anchor) return "A tab cannot be tiled with itself.";
    if (fMobile) return "Tabs are not tiled in the mobile view.";
    const auto* current = TilingOf(anchor);
    TabTiling shaped = current ? *current : TabTiling{};
    if (current && current->Contains(tab)) {
        // Onto another tile of its own tiling: the two change places.
        SwapTiles(shaped, tab, anchor);
    } else {
        if (shaped.Count() >= kMaxTiles) return kTilingFull;
        if (!JoinTiles(shaped, tab, anchor)) return "The tab could not be tiled there.";
        // Dropped among a group's tabs, it is one of them (pinned tabs are
        // not dropped onto in the strip).
        if (!moving->pinned && !base->pinned && moving->group != base->group) moving->group = base->group;
    }
    if (fFullScreenTab) ExitPageFullScreen();
    CommitTiling(tab, anchor, std::move(shaped), current && current->Contains(tab));
    SelectTab(tab);
    SyncBrowserWindow();
    RefreshChrome();
    SaveSession();
    return {};
}

bool BrowserWindow::KeepTilesTogether()
{
    bool changed = false;
    for (const auto& tiling : fTilings) {
        // Where the first of its tabs is in the strip.
        size_t first = fTabs.size();
        for (size_t i = 0; i < fTabs.size() && first == fTabs.size(); ++i)
            if (tiling.Contains(fTabs[i].id)) first = i;
        if (first == fTabs.size()) continue;
        const bool pinned = fTabs[first].pinned;
        const int64 group = fTabs[first].group;
        std::vector<int64> members;
        for (const int64 id : tiling.Tabs())
            if (const auto* tab = FindTabByID(id); tab && tab->pinned == pinned && tab->group == group) members.push_back(id);
        bool inPlace = first + members.size() <= fTabs.size();
        for (size_t k = 0; inPlace && k < members.size(); ++k) inPlace = fTabs[first + k].id == members[k];
        if (inPlace) continue;
        std::vector<Tab> pulled;
        for (const int64 id : members) {
            auto at = std::find_if(fTabs.begin(), fTabs.end(), [id](const Tab& tab) { return tab.id == id; });
            pulled.push_back(std::move(*at));
            fTabs.erase(at);
        }
        fTabs.insert(fTabs.begin() + long(std::min(first, fTabs.size())), std::make_move_iterator(pulled.begin()),
            std::make_move_iterator(pulled.end()));
        changed = true;
    }
    return changed;
}

bool BrowserWindow::TabMovedInStrip(int64 id)
{
    size_t index = 0;
    while (index < fTabs.size() && fTabs[index].id != id) ++index;
    if (index == fTabs.size()) return false;
    bool changed = false;
    if (const auto* tiling = TilingOf(id)) {
        // Moved away from the rest of its tiling, a tile leaves it.
        const bool beside = (index > 0 && tiling->Contains(fTabs[index - 1].id))
            || (index + 1 < fTabs.size() && tiling->Contains(fTabs[index + 1].id));
        if (!beside) {
            UntileTab(id, false);
            ApplyTiling();
            changed = true;
        }
    } else if (index > 0 && index + 1 < fTabs.size()) {
        // Not into the middle of a tiling: after it.
        const auto* left = TilingOf(fTabs[index - 1].id);
        if (left && left->Contains(fTabs[index + 1].id)) {
            size_t end = index + 1;
            while (end + 1 < fTabs.size() && left->Contains(fTabs[end + 1].id)) ++end;
            std::rotate(fTabs.begin() + long(index), fTabs.begin() + long(index) + 1, fTabs.begin() + long(end) + 1);
            changed = true;
        }
    }
    return KeepTilesTogether() || changed;
}

int64 BrowserWindow::UntileTab(int64 tab, bool refresh)
{
    auto found = std::find_if(fTilings.begin(), fTilings.end(), [&](const TabTiling& tiling) { return tiling.Contains(tab); });
    if (found == fTilings.end()) return 0;
    const int64 next = NextTile(*found, tab);
    RemoveTile(*found, tab);
    if (found->Count() < 2) fTilings.erase(found);
    if (refresh) {
        ApplyTiling();
        RefreshChrome();
        SaveSession();
    }
    return next == tab ? 0 : next;
}

std::string BrowserWindow::TileGroup(int64 group)
{
    auto tabs = TabsInGroup(group);
    if (tabs.size() < 2) return "The group has only one tab.";
    NoteTabChange("Tile tabs");
    const bool cut = tabs.size() > kMaxTiles;
    if (cut) tabs.resize(kMaxTiles);
    for (const int64 id : tabs) UntileTab(id, false);
    TabTiling tiling;
    tiling.id = fNextTilingID++;
    tiling.lines = { tabs };
    SetTileArrangement(tiling, tabs.size() == 2 ? TileArrangement::SideBySide : TileArrangement::Grid);
    fTilings.push_back(std::move(tiling));
    KeepTilesTogether();
    // The group's tab that was selected stays focused.
    SelectTab(std::find(tabs.begin(), tabs.end(), fSelected) != tabs.end() ? fSelected : tabs.front());
    SyncBrowserWindow();
    RefreshChrome();
    SaveSession();
    return cut ? "The group's first 16 tabs are tiled: a tiling has at most 16, four rows of four." : "";
}

void BrowserWindow::SetTilingArrangement(int64 tab, TileArrangement arrangement)
{
    auto* tiling = TilingOf(tab);
    if (!tiling) return;
    NoteTabChange("Arrange tiles");
    SetTileArrangement(*tiling, arrangement);
    ApplyTiling();
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::SetTilingFollower(int64 tab, bool follower)
{
    auto* tiling = TilingOf(tab);
    if (!tiling) return;
    // Links clicked in this tile load in the next one.
    tiling->leader = follower ? tab : 0;
    tiling->follower = follower ? NextTile(*tiling, tab) : 0;
    NormalizeTiling(*tiling);
    for (auto& candidate : fTabs) UpdateFollowerScript(candidate);
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::PruneTilings()
{
    for (auto& tiling : fTilings)
        for (const int64 id : tiling.Tabs())
            if (!FindTabByID(id)) RemoveTile(tiling, id);
    std::erase_if(fTilings, [](const TabTiling& tiling) { return tiling.Count() < 2; });
    for (auto& tiling : fTilings) NormalizeTiling(tiling);
}

void BrowserWindow::FocusTile(int direction)
{
    const auto* tiling = ShownTiling();
    if (!tiling) return;
    const int64 next = NextTile(*tiling, fSelected, direction);
    if (next != fSelected) SelectTab(next);
}

void BrowserWindow::FocusTileUnder(BHandler* handler)
{
    if (!ShownTiling()) return;
    auto* view = dynamic_cast<BView*>(handler);
    while (view && view->Parent() != fPages) view = view->Parent();
    if (!view) return;
    for (const auto& tab : fTabs)
        if (tab.id != fSelected && TabOnScreen(tab.id) && TabCard(tab) == view) {
            SelectTab(tab.id);
            return;
        }
}

bool BrowserWindow::TileDropTarget(int64 tab, BPoint where, int64& anchor, TileSide& side, BRect& target)
{
    const BRect pages = fCards->LayoutArea();
    if (!pages.IsValid() || !pages.Contains(where) || fMobile || fFullScreenTab || !FindTabByID(tab)) return false;
    anchor = fSelected;
    BRect frame = pages;
    if (const auto* tiling = ShownTiling()) {
        // The tile under the pointer, or the one whose gap it is in.
        const auto frames = TileFrames(*tiling, ToTile(TileArea()), kTileGap);
        const auto tabs = tiling->Tabs();
        anchor = 0;
        for (size_t i = 0; i < frames.size() && i < tabs.size() && !anchor; ++i)
            if (ToRect(frames[i]).InsetByCopy(-kTileGap, -kTileGap).Contains(where)) {
                anchor = tabs[i];
                frame = ToRect(frames[i]);
            }
        if (!anchor || (!tiling->Contains(tab) && tiling->Count() >= kMaxTiles)) return false;
    }
    if (!anchor || anchor == tab) return false;
    side = TileDropSide(ToTile(frame), where.x, where.y);
    // Only where the tab fits: a row or column has at most four tiles.
    if (const auto* tiling = ShownTiling()) {
        TabTiling copy = *tiling;
        RemoveTile(copy, tab);
        if (!AddTile(copy, tab, anchor, side)) return false;
    }
    target = ToRect(TileDropRect(ToTile(frame), side));
    return true;
}

void BrowserWindow::TabDragHover(int64 tab, BPoint where, bool end)
{
    int64 anchor = 0;
    TileSide side = TileSide::Right;
    BRect target;
    const bool over = !end && TileDropTarget(tab, fPages->ConvertFromScreen(where), anchor, side, target);
    if (!over) {
        if (fTileDropWindow && fTileDropWindow->Lock()) {
            if (!fTileDropWindow->IsHidden()) fTileDropWindow->Hide();
            fTileDropWindow->Unlock();
        }
        return;
    }
    if (!fTileDropWindow) {
        fTileDropWindow = new TileDropWindow(this);
        fTileDropWindow->Run();
    }
    const BRect screen = fPages->ConvertToScreen(target);
    if (fTileDropWindow->Lock()) {
        fTileDropWindow->MoveTo(screen.LeftTop());
        fTileDropWindow->ResizeTo(screen.Width(), screen.Height());
        if (fTileDropWindow->IsHidden()) fTileDropWindow->Show();
        fTileDropWindow->Unlock();
    }
}

bool BrowserWindow::TabDroppedOnPage(int64 tab, BPoint where)
{
    TabDragHover(tab, where, true);
    int64 anchor = 0;
    TileSide side = TileSide::Right;
    BRect target;
    if (!TileDropTarget(tab, fPages->ConvertFromScreen(where), anchor, side, target)) return false;
    if (const auto error = TileTab(tab, anchor, side); !error.empty()) fStatus->SetText(error.c_str());
    return true;
}

void BrowserWindow::OpenLinkInTiledTab(const std::string& url, int64 id, bool follower)
{
    auto* tab = FindTabByID(id);
    if (!tab) return;
    if (auto* tiling = TilingOf(id)) {
        // Follower mode on already: the link goes to the follower.
        if (follower && FollowerOf(*tiling, id)) { FollowerLink(*tab, url); return; }
        if (tiling->Count() >= kMaxTiles) {
            CreateTab(url, false, nullptr, BackgroundTabIndex(), 0, 0, 0, tab->container);
            fStatus->SetText("A tiling has at most 16 tabs: the link opened in a new tab.");
            return;
        }
    }
    int32 index = 0;
    for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == id) index = int32(i) + 1;
    const size_t before = fTabs.size();
    const uint32 container = tab->container;
    CreateTab(url, false, nullptr, index, 0, 0, 0, container);
    if (fTabs.size() == before) return;
    const int64 opened = fNextID - 1;
    // Beside the page, or where the tiling has room.
    if (TileTab(opened, id, TileSide::Right, false).empty()) {
    } else if (const auto error = JoinTab(opened, id); !error.empty()) {
        fStatus->SetText(error.c_str());
        return;
    } else SelectTab(id);
    if (follower) {
        // This tab leads, the new one follows.
        if (auto* tiling = TilingOf(id)) {
            tiling->leader = id;
            tiling->follower = opened;
            NormalizeTiling(*tiling);
            for (auto& candidate : fTabs) UpdateFollowerScript(candidate);
            RefreshChrome();
            SaveSession();
        }
    }
}

void BrowserWindow::FollowerLink(Tab& tab, const std::string& url)
{
    if (!url.starts_with("http://") && !url.starts_with("https://")) return;
    const auto* tiling = TilingOf(tab.id);
    auto* follower = tiling ? FindTabByID(FollowerOf(*tiling, tab.id)) : nullptr;
    // Follower mode went while the click was on its way: the link opens where it was.
    auto* target = follower ? follower : &tab;
    if (!PrepareTabNavigation(*target)) return;
    target->nextTransition = 0;
    LoadForPage(*target, url);
}

// Follower mode: the first tile's page sends the links clicked in it to the
// window, which loads them in the second tile (kStandInBrowser's follow()).
// The script stays once it is there; it does nothing while the window's
// handler is not. It listens on the window last, so that a page that handles
// a click itself (a router that shows the link in the page) keeps it.
void BrowserWindow::UpdateFollowerScript(Tab& tab)
{
    const auto* tiling = TilingOf(tab.id);
    const bool wanted = tiling && FollowerOf(*tiling, tab.id) && tab.view;
    if (wanted && tab.followerScriptView != tab.view) {
        tab.view->AddUserScript(kFollowLinksScript, true, false, true);
        if (!tab.standInChannel.empty())
            tab.view->EvaluateJavaScriptIsolated(FollowLinksNowScript(tab.standInChannel).c_str(), BMessenger(), 0, tab.loadGeneration);
        tab.followerScriptView = tab.view;
    }
    if (wanted && tab.followerHandlerView != tab.view) {
        tab.view->AddScriptMessageHandler("summitFollow", BMessenger(this), true);
        tab.followerHandlerView = tab.view;
    } else if (!wanted && tab.followerHandlerView) {
        if (tab.followerHandlerView == tab.view) tab.view->RemoveScriptMessageHandler("summitFollow");
        tab.followerHandlerView = nullptr;
    }
}

std::vector<WindowSession::Tiling> BrowserWindow::SessionTilings() const
{
    std::vector<WindowSession::Tiling> tilings;
    auto indexOf = [this](int64 id) {
        for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == id) return int32(i);
        return int32(-1);
    };
    for (const auto& tiling : fTilings) {
        WindowSession::Tiling saved;
        for (const auto& line : tiling.lines) {
            auto& tiles = saved.lines.emplace_back();
            for (const int64 id : line) if (const int32 index = indexOf(id); index >= 0) tiles.push_back(uint32(index));
        }
        saved.columns = tiling.columns;
        saved.arrangement = TileArrangementName(tiling.arrangement);
        saved.lineShares = tiling.lineShares;
        saved.tileShares = tiling.tileShares;
        saved.leader = tiling.leader ? indexOf(tiling.leader) : -1;
        saved.follower = tiling.follower ? indexOf(tiling.follower) : -1;
        tilings.push_back(std::move(saved));
    }
    return tilings;
}

void BrowserWindow::RestoreTilings(const std::vector<WindowSession::Tiling>& tilings, const std::vector<int64>& ids)
{
    auto idOf = [&](int32 index) { return index >= 0 && size_t(index) < ids.size() ? ids[size_t(index)] : int64(0); };
    for (const auto& saved : tilings) {
        TabTiling tiling;
        tiling.id = fNextTilingID++;
        size_t expected = 0;
        for (const auto& line : saved.lines) {
            auto& tiles = tiling.lines.emplace_back();
            for (const uint32 index : line) {
                ++expected;
                const int64 id = idOf(int32(index));
                if (id && !TilingOf(id) && !tiling.Contains(id) && tiling.Count() < kMaxTiles) tiles.push_back(id);
            }
        }
        tiling.columns = saved.columns;
        // The shares were saved for these tiles; a tile that did not come
        // back resets them.
        if (tiling.Count() == expected) {
            tiling.lineShares = saved.lineShares;
            tiling.tileShares = saved.tileShares;
        }
        tiling.leader = idOf(saved.leader);
        tiling.follower = idOf(saved.follower);
        NormalizeTiling(tiling);
        if (tiling.Count() < 2) continue;
        tiling.arrangement = ParseTileArrangement(saved.arrangement).value_or(TileArrangement::Custom);
        if (tiling.Count() != expected) tiling.arrangement = TileArrangement::Custom;
        fTilings.push_back(std::move(tiling));
    }
    // Sessions from before Split View kept tiles apart in the strip.
    KeepTilesTogether();
}

void BrowserWindow::TilingCommand(BMessage* message)
{
    if (fPreviewPage) {
        fStatus->SetText("Open the preview as a tab before tiling.");
        return;
    }
    std::string action = message->GetString("action", "");
    const int64 id = message->GetInt64("id", fSelected);
    // Split View in the address field: on, or off again.
    if (action == "toggle") action = TilingOf(id) ? "untile-all" : "previous";
    std::string error;
    if (action == "with") {
        if (!UsePin(id)) return;
        const int64 anchor = message->GetInt64("anchor", 0);
        const int32 side = std::clamp(message->GetInt32("side", int32(TileSide::Right)), 0, 3);
        error = TileTab(id, anchor, TileSide(side), false);
        // The tab whose menu it was stays focused, its new neighbour beside it.
        if (error.empty() && message->GetBool("focus_anchor", false)) SelectTab(anchor);
        else if (error.empty()) SelectTab(id);
    } else if (action == "previous") {
        // The selected tab with the one before it in the strip (after it,
        // for the first), which goes on its left (right).
        size_t index = 0;
        for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == fSelected) index = i;
        if (fTabs.size() < 2) error = "There is no other tab to tile with.";
        else if (index > 0) error = TileTab(fTabs[index - 1].id, fSelected, TileSide::Left, false);
        else error = TileTab(fTabs[1].id, fSelected, TileSide::Right, false);
    } else if (action == "join") {
        fJoiningDrag = message->GetInt32("drag", -1);
        error = JoinTab(id, message->GetInt64("anchor", 0));
        fJoiningDrag = -1;
    }
    else if (action == "group") error = TileGroup(message->GetInt64("group", 0));
    else if (action == "untile") {
        if (TilingOf(id)) NoteTabChange("Untile tab");
        if (const int64 next = UntileTab(id); next && id == fSelected && message->GetBool("focus_next", false)) SelectTab(next);
    } else if (action == "untile-all") {
        if (const auto* tiling = TilingOf(id)) {
            const auto tabs = tiling->Tabs();
            NoteTabChange("Untile tabs");
            for (const int64 tile : tabs) UntileTab(tile, false);
            ApplyTiling();
            RefreshChrome();
            SaveSession();
        }
    } else if (action == "arrange") {
        if (const auto arrangement = ParseTileArrangement(message->GetString("arrangement", ""))) SetTilingArrangement(id, *arrangement);
    } else if (action == "follower") {
        const auto* tiling = TilingOf(id);
        SetTilingFollower(id, message->GetBool("on", !(tiling && tiling->leader)));
    } else if (action == "next-tile") FocusTile(1);
    else if (action == "previous-tile") FocusTile(-1);
    else if (action == "link") OpenLinkInTiledTab(message->GetString("url", ""), fSelected, message->GetBool("follower", false));
    if (!error.empty()) fStatus->SetText(error.c_str());
}

void BrowserWindow::AddTilingItems(BMenu* menu, int64 id)
{
    const auto* clicked = FindTabByID(id);
    if (!clicked) return;
    auto command = [id](const char* action) {
        auto* message = new BMessage(kTileCommand);
        message->AddString("action", action);
        message->AddInt64("id", id);
        return message;
    };
    const auto* tiling = TilingOf(id);
    // Tile with ▸ another tab, which goes beside this one (or this tab's tiling).
    auto* with = new BMenu("Tile with");
    for (const auto* listed : ListedTabs(false)) {
        const auto& other = *listed;
        if (other.id == id || (tiling && tiling->Contains(other.id))) continue;
        std::string label = other.ShownTitle();
        if (label.empty()) label = other.url.empty() ? "New tab" : other.url;
        if (label.size() > 60) {
            size_t cut = 60;
            while (cut && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;
            label = label.substr(0, cut) + "…";
        }
        auto* message = new BMessage(kTileCommand);
        message->AddString("action", "with");
        message->AddInt64("id", other.id);
        message->AddInt64("anchor", id);
        message->AddInt32("side", int32(TileSide::Right));
        message->AddBool("focus_anchor", true);
        with->AddItem(new BMenuItem(label.c_str(), message));
    }
    with->SetTargetForItems(this);
    auto* withItem = new BMenuItem(with);
    withItem->SetEnabled(with->CountItems() > 0 && !fMobile && !(tiling && tiling->Count() >= kMaxTiles));
    menu->AddItem(withItem);
    if (clicked->group) {
        auto* group = new BMessage(kTileCommand);
        group->AddString("action", "group");
        group->AddInt64("group", clicked->group);
        auto* item = new BMenuItem("Tile group", group);
        item->SetEnabled(!fMobile);
        menu->AddItem(item);
    }
    if (!tiling) return;
    menu->AddItem(new BMenuItem("Untile tab", command("untile")));
    auto* arrangement = new BMenu("Tiling layout");
    for (const auto& [label, value] : { std::pair{ "Side by side", TileArrangement::SideBySide },
             std::pair{ "Stacked", TileArrangement::Stacked }, std::pair{ "Grid", TileArrangement::Grid } }) {
        auto* message = command("arrange");
        message->AddString("arrangement", TileArrangementName(value));
        auto* item = new BMenuItem(label, message);
        item->SetMarked(tiling->arrangement == value);
        // More than four tiles do not fit in one row or column.
        item->SetEnabled(TileArrangementFits(value, tiling->Count()));
        arrangement->AddItem(item);
    }
    arrangement->SetTargetForItems(this);
    menu->AddItem(new BMenuItem(arrangement));
    auto* follower = new BMenuItem("Follower mode", command("follower"));
    follower->SetMarked(tiling->leader == id);
    menu->AddItem(follower);
}

void BrowserWindow::RefreshTilingMenu()
{
    if (!fTilingMenu) return;
    const auto* tiling = TilingOf(fSelected);
    for (int32 i = 0; i < fTilingMenu->CountItems(); ++i) {
        auto* item = fTilingMenu->ItemAt(i);
        const auto* message = item->Message();
        if (!message) continue;
        const std::string action = message->GetString("action", "");
        if (action == "previous") item->SetEnabled(!tiling && fTabs.size() > 1 && !fMobile);
        else if (action == "untile-all" || action == "next-tile" || action == "previous-tile") item->SetEnabled(tiling != nullptr);
        else if (action == "arrange") {
            const auto arrangement = ParseTileArrangement(message->GetString("arrangement", ""));
            item->SetEnabled(tiling && arrangement && TileArrangementFits(*arrangement, tiling->Count()));
            item->SetMarked(tiling && TileArrangementName(tiling->arrangement) == std::string(message->GetString("arrangement", "")));
        } else if (action == "follower") {
            item->SetEnabled(tiling != nullptr);
            item->SetMarked(tiling && tiling->leader == fSelected);
        }
    }
}
}
#endif
