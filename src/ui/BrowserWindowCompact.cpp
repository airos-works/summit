// Compact Mode and Focus Mode (#630): the window's chrome hides until the
// pointer rests at the window's edge, as in Zen's compact mode, Helium's
// frameless mode and Orion's Focus Mode. docs/browser-ui.md.
//
// Revealed chrome pushes the page down rather than lying over it: Haiku
// does not keep sibling views in a set order where they overlap, and
// direct present (GPU frames written straight into the screen) would draw
// over anything in the page's place. The page is laid out again on each
// reveal, as when the bookmarks bar is shown.
#include "BrowserWindow.h"
#include "PageCover.h"
#if SUMMIT_MODERN_WEBKIT
#include "AddressSuggestions.h"
#include "Chrome.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/Profile.h"
#include <Application.h>
#include <MenuBar.h>
#include <MenuItem.h>
#include <MessageFilter.h>
#include <MessageRunner.h>
#include <SplitView.h>
#include <StringView.h>
#include <TextControl.h>
#include <interface/WindowInfo.h>
#include <stdlib.h>
#include <unistd.h>
#include <algorithm>

namespace summit {

namespace {
// The pointer rests this long in an edge zone this wide before the chrome
// comes; the chrome goes this long after the pointer left it (a second when
// the pointer left the window, so overshooting the edge does not hide it).
constexpr float kEdgeZone = 6;
constexpr bigtime_t kEdgeRest = 120000, kLinger = 150000, kOutsideLinger = 1000000, kTick = 50000;

// Haiku's menus are windows of their own, of this feel (BMenuWindow).
constexpr window_feel kMenuWindowFeel = window_feel(1025);

// Sees every pointer move the window dispatches, the page's included.
class PointerFilter final : public BMessageFilter {
public:
    explicit PointerFilter(std::function<void(BPoint)> moved)
        : BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE, B_MOUSE_MOVED), fMoved(std::move(moved)) {}
    filter_result Filter(BMessage* message, BHandler**) override
    {
        BPoint screen;
        if (message->FindPoint("screen_where", &screen) == B_OK) fMoved(screen);
        return B_DISPATCH_MESSAGE;
    }
private:
    std::function<void(BPoint)> fMoved;
};

// A thin line along the top of a window in Focus Mode: the chrome is there.
class RevealStrip final : public BView {
public:
    RevealStrip() : BView("reveal-strip", B_WILL_DRAW)
    {
        SetExplicitMinSize(BSize(B_SIZE_UNSET, 3));
        SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, 3));
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR, B_DARKEN_1_TINT);
    }
};
}

void BrowserWindow::SetCompactMode(bool on)
{
    if (on == fCompact || fMobile || fPopup || fExtensionPopup) return;
    {
        ChromeLift lift(*this);
        fCompact = on;
        fRevealTop = fRevealSide = false;
    }
    if (fCompactItem) fCompactItem->SetMarked(on);
    // New windows take the last choice.
    if (!fPrivate && fWebApp.empty())
        fShared->Change([on](Profile& profile) -> uint32 {
            if (profile.compactMode == on) return 0;
            profile.compactMode = on;
            return SharedProfile::kSettingsChanged;
        }, BMessenger(this));
    SaveSession();
}

void BrowserWindow::SetFocusMode(bool on)
{
    if (on == fFocus || fMobile || fPopup || fExtensionPopup) return;
    {
        ChromeLift lift(*this);
        fFocus = on;
        fRevealTop = fRevealSide = false;
        // Focus Mode has no sidebar for it (#1036).
        PlaceAddress();
    }
    if (fFocusItem) fFocusItem->SetMarked(on);
    // A web app's windows open as its last one was (#630).
    if (!fWebApp.empty())
        fShared->Change([this, on](Profile& profile) -> uint32 {
            for (auto& app : profile.webApps)
                if (app.id == fWebApp && app.focusMode != on) {
                    app.focusMode = on;
                    return SharedProfile::kSettingsChanged;
                }
            return 0;
        }, BMessenger(this));
    SaveSession();
}

void BrowserWindow::UncoverChrome()
{
    for (auto* view : fConcealed) view->Show();
    fConcealed.clear();
    if (fRevealStrip && !fRevealStrip->IsHidden(fRevealStrip)) fRevealStrip->Hide();
    UpdateSplitters();
}

void BrowserWindow::ConcealChrome()
{
    if (fChromeLift) return;
    if (!fRevealStrip) {
        // Made the first time a mode is on; the filter watches the pointer.
        fRevealStrip = new RevealStrip();
        fLayout->AddView(0, fRevealStrip);
        fRevealStrip->Hide();
        AddCommonFilter(new PointerFilter([this](BPoint screen) { ChromePointerMoved(ConvertFromScreen(screen)); }));
    }
    const bool hides = ChromeHides();
    const bool sidebar = fTabRow->Parent() == static_cast<BView*>(fTabSplit);
    std::vector<BView*> wanted;
    if (hides && !fRevealTop) {
        for (BView* view : {static_cast<BView*>(fDesktopMenu), static_cast<BView*>(fToolbar), fBookmarksRow, static_cast<BView*>(fProgress)})
            // In the sidebar the toolbar comes and goes with it (#1036).
            if (view != fToolbar || !AddressInSidebar()) wanted.push_back(view);
        if (!sidebar) wanted.push_back(fTabRow);
    }
    // Gone while the page is scrolled down (#732).
    if (!hides && fScrollToolbar.Hidden()) wanted = {static_cast<BView*>(fToolbar), fBookmarksRow};
    // Focus Mode: the sidebar too, and the status line; Compact Mode: the
    // sidebar until its edge of the window reveals it.
    if (hides && sidebar && (fFocus || !fRevealSide)) wanted.push_back(fTabRow);
    if (hides && fFocus) wanted.push_back(fStatusLine);
    bool changed = false;
    // What is no longer wanted hidden comes back.
    for (auto it = fConcealed.begin(); it != fConcealed.end();) {
        if (std::find(wanted.begin(), wanted.end(), *it) == wanted.end()) {
            (*it)->Show();
            it = fConcealed.erase(it);
            changed = true;
        } else ++it;
    }
    // Views hidden for other reasons (a bookmarks bar turned off) are left alone.
    for (auto* view : wanted)
        if (std::find(fConcealed.begin(), fConcealed.end(), view) == fConcealed.end() && !view->IsHidden(view)) {
            view->Hide();
            fConcealed.push_back(view);
            changed = true;
        }
    // Focus Mode's strip says where the toolbar is while it is away.
    const bool strip = hides && fFocus && !fRevealTop;
    if (strip == fRevealStrip->IsHidden(fRevealStrip)) {
        if (strip) fRevealStrip->Show();
        else fRevealStrip->Hide();
    }
    if (changed) UpdateSplitters();
    // The checks run while something is revealed.
    if (!hides || (!fRevealTop && !fRevealSide)) {
        if (!fEdgeZone) fChromeTimer.reset();
    } else if (!fChromeTimer) {
        BMessage tick(kChromeTimer);
        fChromeTimer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, kTick);
    }
}

void BrowserWindow::RevealChrome(bool top, bool side)
{
    if (top) ShowScrolledToolbar();
    if (!ChromeHides()) return;
    const bool sidebar = fTabRow->Parent() == static_cast<BView*>(fTabSplit);
    // Focus Mode shows the toolbar alone.
    side = side && sidebar && !fFocus;
    if ((!top || fRevealTop) && (!side || fRevealSide)) return;
    fRevealTop |= top;
    fRevealSide |= side;
    fLeftChromeAt = 0;
    ConcealChrome();
}

bool BrowserWindow::StripKeepsFocus() const
{
    return fTabStrip->IsFocus() && system_time() < fStripFocusUntil;
}

void BrowserWindow::FocusPage()
{
    if (auto* tab = ActiveTab()) FocusShown(*tab);
}

// The focus to what the tab shows: its page or, where one of Summit's own
// pages stands in its place, that one's button. Hiding a view leaves it the
// focus, so a page that is covered would still get the keys.
void BrowserWindow::FocusShown(Tab& tab)
{
    // The mobile grid stands over the pages: closing a card leaves it the keys.
    if (FocusMobileGrid()) return;
    if (auto* cover = dynamic_cast<PageCover*>(TabCard(tab))) cover->FocusButton();
    else if (tab.view) tab.view->MakeFocus();
}

bool BrowserWindow::FocusNextPane(bool back)
{
    if (fMobile || fFullScreenTab) return false;
    const bool sidebar = fTabRow->Parent() == static_cast<BView*>(fTabSplit);
    // Shown, or it comes when it is asked for (Compact and Focus Mode, a
    // toolbar gone with the scrolling); Focus Mode has no sidebar.
    auto reachable = [&](BView* row, BView* view) {
        const bool concealed = std::find(fConcealed.begin(), fConcealed.end(), row) != fConcealed.end();
        return concealed ? view->IsHidden(view) == (view == row) && !(fFocus && sidebar && row == fTabRow) : !view->IsHidden();
    };
    const auto bookmarks = fBookmarksBar->Bookmarks();
    const bool panes[] = { AddressInSidebar() ? reachable(fTabRow, fAddressRow) : reachable(fToolbar, fToolbar), reachable(fTabRow, fTabStrip),
        reachable(fBookmarksRow, fBookmarksBar) && bookmarks && !bookmarks->children.empty(), true };
    constexpr int kPanes = 4;
    int at = 3;
    for (BView* view = CurrentFocus(); view; view = view->Parent()) {
        if (view == fToolbar || view == fAddressRow) at = 0;
        else if (view == fTabStrip) at = 1;
        else if (view == fBookmarksBar) at = 2;
    }
    int to = at;
    do to = (to + (back ? kPanes - 1 : 1)) % kPanes;
    while (to != at && !panes[to]);
    if (to == at) return false;
    switch (to) {
    case 0: PostMessage(kFocusAddress); break;
    case 1:
        RevealChrome(!sidebar, sidebar);
        fTabStrip->MakeFocus();
        break;
    case 2:
        RevealChrome(true, false);
        fBookmarksBar->MakeFocus();
        break;
    case 3: FocusPage(); break;
    }
    return true;
}

bool BrowserWindow::ChromeHeld() const
{
    // The address field has the focus (Command-L), or its suggestions show.
    if (fAddress->TextView()->IsFocus() || fSuggestions->IsShowing()) return true;
    // So have the tabs or the bookmarks bar (F6).
    if (fTabStrip->IsFocus() || fBookmarksBar->IsFocus()) return true;
    // A tab is dragged, the sidebar's edge held.
    if (fTabStrip->Dragging() || fTabStrip->Resizing()) return true;
    // A menu of the window (from its menu bar, a button, a tab), or one of
    // its sheets (naming a group or a space).
    for (int32 i = 0; auto* window = be_app->WindowAt(i); ++i) {
        if (window == this || window->IsHidden()) continue;
        if (window->Feel() == B_MODAL_SUBSET_WINDOW_FEEL && window->Look() == B_MODAL_WINDOW_LOOK) return true;
    }
    // WindowAt leaves menus out: ask app_server for the team's windows.
    bool menu = false;
    int32 count = 0;
    if (int32* tokens = get_token_list(getpid(), &count)) {
        for (int32 i = 0; i < count && !menu; ++i) {
            if (client_window_info* info = get_window_info(tokens[i])) {
                menu = info->feel == uint32(kMenuWindowFeel) && info->show_hide_level <= 0;
                free(info);
            }
        }
        free(tokens);
    }
    return menu;
}

void BrowserWindow::ChromePointerMoved(BPoint where)
{
    fChromePointer = where;
    if (!ChromeHides() && !fScrollToolbar.Hidden()) return;
    const BRect bounds = Bounds();
    const bool sidebar = fTabRow->Parent() == static_cast<BView*>(fTabSplit) && fCompact && !fFocus;
    int zone = 0;
    if (!fRevealTop && where.y >= bounds.top && where.y < bounds.top + kEdgeZone && where.x >= bounds.left && where.x <= bounds.right)
        zone = 1;
    else if (sidebar && !fRevealSide && where.x >= bounds.left && where.x <= bounds.right
        && (fSidebarRight ? where.x > bounds.right - kEdgeZone : where.x < bounds.left + kEdgeZone)
        && where.y >= bounds.top && where.y <= bounds.bottom)
        zone = 2;
    if (zone == fEdgeZone) return;
    fEdgeZone = zone;
    fEdgeSince = system_time();
    // The rest is timed by the checks.
    if (zone && !fChromeTimer) {
        BMessage tick(kChromeTimer);
        fChromeTimer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, kTick);
    }
}

void BrowserWindow::ChromeTick()
{
    const bigtime_t now = system_time();
    if (!ChromeHides()) {
        // The toolbar that went with the scrolling comes back for a pointer
        // that rests at the top, until the page is scrolled down again.
        if (fScrollToolbar.Hidden() && fEdgeZone == 1) {
            if (now - fEdgeSince < kEdgeRest) return;
            ShowScrolledToolbar();
        }
        fChromeTimer.reset();
        fEdgeZone = 0;
        return;
    }
    // A rest in an edge zone reveals its part.
    if (fEdgeZone && now - fEdgeSince >= kEdgeRest) {
        const int zone = fEdgeZone;
        // The page's scroll bar is at the right edge: not while it is held.
        BPoint at;
        uint32 held = 0;
        fPages->GetMouse(&at, &held, false);
        if (zone == 2 && held) return;
        fEdgeZone = 0;
        RevealChrome(zone == 1, zone == 2);
        return;
    }
    if (!fRevealTop && !fRevealSide) {
        if (!fEdgeZone) fChromeTimer.reset();
        return;
    }
    // Where the pointer is now, wherever it is.
    BPoint where;
    uint32 buttons = 0;
    fPages->GetMouse(&where, &buttons, false);
    where = ConvertFromScreen(fPages->ConvertToScreen(where));
    const BRect bounds = Bounds();
    const bool inWindow = bounds.Contains(where);
    // The revealed chrome's place: the top bars down to the last one shown,
    // the sidebar's column.
    bool over = false;
    if (fRevealTop) {
        float bottom = bounds.top + kEdgeZone;
        for (BView* view : {static_cast<BView*>(fDesktopMenu), static_cast<BView*>(fToolbar), fBookmarksRow, static_cast<BView*>(fProgress), fTabRow})
            if (view->Parent() != static_cast<BView*>(fTabSplit) && view->Parent() != fAddressRow && !view->IsHidden(view) && view->Window() == this)
                bottom = std::max(bottom, view->ConvertToScreen(view->Bounds()).bottom - ConvertToScreen(BPoint(0, 0)).y);
        over |= where.y <= bottom;
    }
    if (fRevealSide && fTabRow->Parent() == static_cast<BView*>(fTabSplit) && !fTabRow->IsHidden(fTabRow)) {
        const BRect column = fTabRow->ConvertToScreen(fTabRow->Bounds()).OffsetByCopy(-ConvertToScreen(BPoint(0, 0)));
        over |= (fSidebarRight ? where.x >= column.left - 2 : where.x <= column.right + 2) && where.y >= column.top;
    }
    // Pressed buttons keep it (a drag that started in it).
    if ((over && inWindow) || ChromeHeld() || (buttons && over)) {
        fLeftChromeAt = 0;
        return;
    }
    // Above the window (its tab) counts as near: the pointer overshot.
    if (!fLeftChromeAt) fLeftChromeAt = now;
    if (now - fLeftChromeAt < (inWindow ? kLinger : kOutsideLinger)) return;
    fLeftChromeAt = 0;
    fRevealTop = fRevealSide = false;
    ConcealChrome();
}

void BrowserWindow::NoticeBackgroundTab(const std::string& title)
{
    // Only when the tabs are out of sight.
    if (!ChromeHides()) return;
    const bool sidebar = fTabRow->Parent() == static_cast<BView*>(fTabSplit);
    if ((sidebar ? fRevealSide && !fFocus : fRevealTop)) return;
    std::string shown = title.empty() ? "New tab" : title;
    if (shown.size() > 80) shown = shown.substr(0, 77) + "…";
    fFullScreenNotice->SetText(("Opened in the background: " + shown).c_str());
    if (fFullScreenNotice->IsHidden(fFullScreenNotice)) fFullScreenNotice->Show();
    BMessage hide('fsnh');
    hide.AddInt32("serial", ++fFullScreenNoticeSerial);
    fFullScreenNoticeTimer = std::make_unique<BMessageRunner>(BMessenger(this), &hide, 2500000, 1);
}
}
#endif
