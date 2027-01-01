// The selected tab of a window restored with "Keep tabs but load none"
// (#728): instead of its page, what it is and a button that loads it. Any
// other way to load it (Reload, an address, selecting it again) does too.
// A tab whose container is missing has the same page with a question
// (MissingContainerText), and only its answer or another address loads in it.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "PageCover.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "core/Address.h"
#include "core/ContainerHistory.h"
#include "core/Wording.h"
#include <Button.h>
#include <CardLayout.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <WebKit/WebKitView.h>
#include <cmath>

namespace summit {
namespace {
BStringView* Line(const char* name, const std::string& text, uint32 truncation)
{
    auto* view = new BStringView(name, text.c_str());
    view->SetHighUIColor(B_DOCUMENT_TEXT_COLOR);
    view->SetTruncation(truncation);
    view->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    view->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
    return view;
}

class UnloadedPageView final : public BView, public PageCover {
public:
    UnloadedPageView(int64 tab, const std::string& title, const std::string& address, const std::string& question)
        : BView("unloaded-page", B_WILL_DRAW)
    {
        SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        fTitle = Line("title", title, B_TRUNCATE_END);
        BFont font(be_bold_font);
        font.SetSize(font.Size() * 1.4f);
        fTitle->SetFont(&font);
        fAddress = Line("address", address, B_TRUNCATE_MIDDLE);
        auto* load = new BMessage(kLoadHeldPage);
        load->AddInt64("tab", tab);
        fLoad = new BButton("load-page", !question.empty() ? PlatformCase(kOpenWithoutContainer).c_str() : "Load page", load);
        fLoad->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
        BLayoutBuilder::Group<> layout(this, B_VERTICAL, B_USE_DEFAULT_SPACING);
        layout.AddGlue(1).Add(fTitle).Add(fAddress);
        if (!question.empty()) {
            load->AddBool("no_container", true);
            // In two lines, for a narrow window.
            const size_t half = question.rfind(": ") + 1;
            fQuestion[0] = Line("question", question.substr(0, half), B_TRUNCATE_END);
            fQuestion[1] = Line("question", question.substr(half + 1), B_TRUNCATE_END);
            auto* close = new BMessage(kCloseTab);
            close->AddInt64("id", tab);
            fClose = new BButton("close-tab", PlatformCase(kCloseContainerTab).c_str(), close);
            fClose->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
            layout.Add(fQuestion[0]).Add(fQuestion[1]).Add(fClose);
        }
        layout.Add(fLoad).AddGlue(2).SetInsets(B_USE_WINDOW_SPACING);
        SetExplicitMinSize(BSize(160, 100));
        SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    }
    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        fLoad->SetTarget(Window());
        if (fClose) fClose->SetTarget(Window());
        // Whole pixels: the layout rounds a fractional width down, and the
        // text would lose its end.
        for (auto* line : { fTitle, fAddress, fQuestion[0], fQuestion[1] }) {
            if (!line) continue;
            const float width = std::ceil(line->StringWidth(line->Text())) + 2;
            line->SetExplicitPreferredSize(BSize(width, B_SIZE_UNSET));
            line->SetExplicitMaxSize(BSize(width, B_SIZE_UNSET));
        }
    }
    void FocusButton() override { (fClose ? fClose : fLoad)->MakeFocus(); }
    bool HasFocus(BView* focus) const
    {
        for (; focus; focus = focus->Parent()) if (focus == this) return true;
        return false;
    }

private:
    BStringView* fTitle;
    BStringView* fAddress;
    BStringView* fQuestion[2] { };
    BButton* fLoad;
    BButton* fClose = nullptr;
};
}

// Whether the tab's page waits for the person rather than loading now.
bool BrowserWindow::HoldPage(Tab& tab)
{
    if (const auto pin = fPins.find(tab.pinID); GoneContainer(tab.container) && pin != fPins.end() && PinsOn()) {
        const uint32 container = ContainerOfPinTab(tab.container, true, pin->second, PinContainer(pin->first));
        // Answered for the pin in another window.
        if (!container) tab.container = 0;
        else if (!GoneContainer(container)) {
            // It is there again: a page made in it takes the tab's place.
            BMessage reopen(kReopenInContainer);
            reopen.AddInt64("id", tab.id);
            reopen.AddUInt32("container", container);
            PostMessage(&reopen);
        }
    }
    const bool missing = GoneContainer(tab.container);
    if (tab.unloadedView) return fHoldPages || missing;
    // Summit's own pages cost nothing to show.
    if (!(fHoldPages || missing) || tab.deferredURL.empty() || tab.deferredURL.starts_with("summit:") || WebActionURL(tab.url).empty()) return false;
    const auto pin = fPins.find(tab.pinID);
    auto* view = new UnloadedPageView(tab.id, tab.title.empty() ? DisplayURL(tab.url) : tab.title, DisplayURL(tab.url),
        missing ? MissingContainerText(pin == fPins.end() ? std::string() : pin->second.container) : std::string());
    fCards->AddView(view);
    tab.unloadedView = view;
    return true;
}

void BrowserWindow::ShowUnloadedPage(Tab& tab)
{
    if (!tab.unloadedView || !TabOnScreen(tab.id)) return;
    ShowCard(tab.unloadedView);
    if (tab.id == fSelected) static_cast<UnloadedPageView*>(tab.unloadedView)->FocusButton();
}

// The page loads now, or the tab went somewhere else.
void BrowserWindow::RemoveUnloadedPage(Tab& tab)
{
    if (!tab.unloadedView) return;
    auto* view = static_cast<UnloadedPageView*>(std::exchange(tab.unloadedView, nullptr));
    const bool focused = view->HasFocus(CurrentFocus());
    if (TabOnScreen(tab.id)) ShowCard(tab.view);
    view->RemoveSelf();
    delete view;
    if (focused && tab.id == fSelected) FocusShown(tab);
}

bool BrowserWindow::LeaveMissingContainer(Tab& tab, const std::string& url)
{
    if (!GoneContainer(tab.container)) return true;
    if (url == tab.url || LoadableURL(url) == tab.deferredURL) return false;
    // A pin keeps its question, so that it never goes back to its page unasked.
    if (tab.pinned) {
        BMessage open(kNewTab);
        open.AddString("url", url.c_str());
        open.AddUInt32("container", 0);
        PostMessage(&open);
        return false;
    }
    tab.container = 0;
    tab.sessionState.clear();
    tab.deferredURL.clear();
    RemoveUnloadedPage(tab);
    fWebKitContext->SetBrowserTabDiscarded(tab.view, false);
    return true;
}

void BrowserWindow::LoadHeldPage(int64 id, bool withoutContainer)
{
    Tab* tab = FindTabByID(id);
    if (!tab || !tab->unloadedView || (!withoutContainer && GoneContainer(tab->container)) || !PrepareTabNavigation(*tab)) return;
    if (GoneContainer(tab->container)) {
        tab->container = 0;
        if (const std::string pin = tab->pinID; !pin.empty() && PinsOn() && !tab->offTheRecord) KeepPinAnswer(pin, true);
        SaveSession();
    }
    LoadDeferredTab(*tab);
    fWebKitContext->SetBrowserTabDiscarded(tab->view, false);
    RefreshChrome();
}

// A load that didn't come from the button: the address field, a bookmark.
void BrowserWindow::NoteHeldPageLoad(Tab& tab)
{
    if (!tab.unloadedView || !tab.loading) return;
    if (GoneContainer(tab.container)) tab.container = 0;
    tab.deferredURL.clear();
    RemoveUnloadedPage(tab);
    fWebKitContext->SetBrowserTabDiscarded(tab.view, false);
}

} // namespace summit
#endif
