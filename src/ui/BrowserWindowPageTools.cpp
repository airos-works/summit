// Tools that follow what happens in the page: the Search button beside
// selected text (#720, core/SelectionSearch.h) and the toolbar that goes while the page is
// scrolled down (#732, core/ScrollChrome.h).
//
// One script cannot be taken away from a view again, so what a page says is
// ignored while its setting is off, and a view gets a script once.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Messages.h"
#include "SharedProfile.h"
#include "core/AutoPictureInPicture.h"
#include "core/DarkPages.h"
#include "core/Profile.h"
#include "core/PageMinimap.h"
#include "core/ScrollChrome.h"
#include "core/SelectionSearch.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <Window.h>
#include <WebKit/WebKitView.h>
#include <cmath>
#include <utility>

namespace summit {
namespace {
// The button is a window of its own over the page, which no page can see or
// press. It never takes the focus: the page would lose its selection.
class SearchButtonWindow final : public BWindow {
public:
    explicit SearchButtonWindow(BWindow* owner)
        : BWindow(BRect(0, 0, 60, 24), "Search selected text", B_NO_BORDER_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
            B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE | B_AVOID_FRONT | B_AVOID_FOCUS
                | B_WILL_ACCEPT_FIRST_CLICK | B_AUTO_UPDATE_SIZE_LIMITS)
    {
        AddToSubset(owner);
        fButton = new BButton("search-selection", "Search", new BMessage(kSearchSelection));
        fButton->SetTarget(owner);
        BLayoutBuilder::Group<>(this).SetInsets(0).Add(fButton);
    }
    BSize Needed() { return GetLayout()->PreferredSize(); }
    void ShowAt(BPoint where, const std::string& text, const std::string& hint)
    {
        auto* message = new BMessage(kSearchSelection);
        message->AddString("text", text.c_str());
        fButton->SetMessage(message);
        fButton->SetToolTip(hint.c_str());
        const BSize size = Needed();
        ResizeTo(size.width, size.height);
        MoveTo(where);
        if (IsHidden()) Show();
    }
    // Its owner quits it.
    bool QuitRequested() override { return false; }

private:
    BButton* fButton;
};
}

void BrowserWindow::AddPageToolScripts(Tab& tab)
{
    if (!tab.view || !tab.extensionViewOrigin.empty()) return;
    if (fSelectionSearch && !(tab.pageToolScripts & 2)) {
        tab.view->AddScriptMessageHandler(selectionsearch::kHandlerName, BMessenger(this), true);
        tab.view->AddUserScript(selectionsearch::kScript, true, true, true);
        tab.pageToolScripts |= 2;
    }
    if (fScrollHides && !(tab.pageToolScripts & 4)) {
        tab.view->AddScriptMessageHandler(scrollchrome::kHandlerName, BMessenger(this), true);
        tab.view->AddUserScript(scrollchrome::kScript, true, false, true);
        tab.pageToolScripts |= 4;
    }
    if (fAutoPip && !(tab.pageToolScripts & 8)) {
        tab.view->AddScriptMessageHandler(autopip::kHandlerName, BMessenger(this), true);
        tab.view->AddUserScript(autopip::kScript, true, true, true);
        tab.pageToolScripts |= 8;
    }
    if (fDarkPages && !tab.offTheRecord && !(tab.pageToolScripts & 16)) {
        tab.view->AddScriptMessageHandler(darkpages::kHandlerName, BMessenger(this), true);
        tab.view->AddUserScript(darkpages::kScript, true, true, true);
        tab.pageToolScripts |= 16;
    }
}

void BrowserWindow::ReadPageToolPreferences()
{
    const bool hadMinimap = fPageMinimap;
    fShared->Read([&](const Profile& profile) {
        fSelectionSearch = profile.selectionSearchButton;
        fScrollHides = profile.hideToolbarWhileScrolling;
        fPageMinimap = profile.pageMinimap;
        fAutoPip = profile.autoPictureInPicture.enabled;
        return 0;
    });
    RefreshDarkPages();
    // The minimap can also be changed in the current document.
    for (auto& tab : fTabs) {
        AddPageToolScripts(tab);
        if (hadMinimap != fPageMinimap && !fMobile) ApplyPageMinimap(tab);
    }
    if (!fSelectionSearch) HideSearchButton();
    if (!fScrollHides) ShowScrolledToolbar();
}

// Use the retained world so turning the preference off can remove the
// listener from an open page as well as prevent it on subsequent loads.
void BrowserWindow::ApplyPageMinimap(Tab& tab)
{
    if (!tab.view || tab.processExited || !tab.extensionViewOrigin.empty() || fTor) return;
    tab.view->EvaluateJavaScriptIsolated(fPageMinimap && !fMobile ? minimap::kScript : minimap::kStopScript,
        BMessenger(), 0, tab.loadGeneration, true);
}

// True when the message was one of these.
bool BrowserWindow::PageToolMessage(Tab* tab, const std::string& name, const BMessage& message)
{
    const uint64 token = message.GetUInt64("reply_token", 0);
    const char* body = message.GetString("body", "");
    if (name == selectionsearch::kHandlerName) {
        if (token) BWebKitView::ReplyToScriptMessage(token, "");
        if (!tab || tab->id != fSelected) return true;
        const auto selection = selectionsearch::ParseMessage(body);
        if (selection && fSelectionSearch && IsActive()) ShowSearchButton(*tab, *selection);
        else HideSearchButton();
        return true;
    }
    if (name == autopip::kHandlerName) {
        if (token) BWebKitView::ReplyToScriptMessage(token, "");
        if (tab && fAutoPip) fAutoPipControl.PageMessage(uint64_t(tab->id), body);
        return true;
    }
    if (name == darkpages::kHandlerName) {
        if (token) BWebKitView::ReplyToScriptMessage(token, "");
        if (tab) DarkPageMessage(*tab, body);
        return true;
    }
    if (name == scrollchrome::kHandlerName) {
        if (token) BWebKitView::ReplyToScriptMessage(token, "");
        if (!tab || tab->id != fSelected || !fScrollHides || fMobile || fPopup || fFullScreenTab || !fWebApp.empty() || fCompact || fFocus || AddressInSidebar()) return true;
        const auto position = scrollchrome::ParseMessage(body);
        if (!position) return true;
        if (!fScrollToolbar.Hidden()) fScrollToolbar.SetHeight(fToolbar->Bounds().Height() + 1);
        if (fScrollToolbar.Scrolled(*position, system_time() / 1000)) {
            // The toolbar is being used.
            if (fScrollToolbar.Hidden() && ChromeHeld()) fScrollToolbar.Show();
            else ConcealChrome();
        }
        return true;
    }
    return false;
}

void BrowserWindow::ShowSearchButton(Tab& tab, const selectionsearch::Selection& selection)
{
    if (!fSearchButton) fSearchButton = new SearchButtonWindow(this);
    if (!fSearchButton->Lock()) return;
    auto* button = static_cast<SearchButtonWindow*>(fSearchButton);
    const BRect view = tab.view->Bounds();
    const BSize size = button->Needed();
    const auto place = selectionsearch::Place(selection, view.Width() + 1, view.Height() + 1, size.width + 1, size.height + 1);
    if (place) {
        const std::string hint = "Search " + SearchEngineName() + " for “" + selectionsearch::Shortened(selection.text) + "”";
        const BPoint where = tab.view->ConvertToScreen(BPoint(view.left + std::floor(place->x), view.top + std::floor(place->y)));
        button->ShowAt(where, selection.text, hint);
        fSearchButtonShown = true;
    } else if (!button->IsHidden()) button->Hide();
    fSearchButton->Unlock();
}

void BrowserWindow::HideSearchButton()
{
    if (!fSearchButton || !std::exchange(fSearchButtonShown, false) || !fSearchButton->Lock()) return;
    if (!fSearchButton->IsHidden()) fSearchButton->Hide();
    fSearchButton->Unlock();
}

void BrowserWindow::SearchSelection(const std::string& text)
{
    HideSearchButton();
    if (text.empty()) return;
    const auto* tab = ActiveTab();
    const int64 openerID = tab ? tab->id : 0, before = fNextID;
    CreateTab(fTor ? TorSearchURL(text) : SearchURL(text, Unrecorded(tab)), true, nullptr, BackgroundTabIndex(), 0, 0, 0, tab ? tab->container : 0);
    NoteOpener(before, openerID);
}

void BrowserWindow::ShowScrolledToolbar()
{
    if (fScrollToolbar.Show()) ConcealChrome();
}

// Another page, tab or window state: what belongs to the page before goes.
void BrowserWindow::PageToolsLeavePage()
{
    HideSearchButton();
    ShowScrolledToolbar();
    StopCapture("Capture cancelled");
}

void BrowserWindow::QuitSearchButton()
{
    if (auto* button = std::exchange(fSearchButton, nullptr); button && button->Lock()) button->Quit();
}

} // namespace summit
#endif
