// The selected tab of a window restored with "Keep tabs but load none"
// (#728): instead of its page, what it is and a button that loads it. Any
// other way to load it (Reload, an address, selecting it again) does too.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "PageCover.h"
#include "FeatureMessages.h"
#include "core/Address.h"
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
    UnloadedPageView(int64 tab, const std::string& title, const std::string& address)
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
        fLoad = new BButton("load-page", "Load page", load);
        fLoad->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .AddGlue(1).Add(fTitle).Add(fAddress).Add(fLoad).AddGlue(2)
            .SetInsets(B_USE_WINDOW_SPACING);
        SetExplicitMinSize(BSize(160, 100));
        SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    }
    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        fLoad->SetTarget(Window());
        // Whole pixels: the layout rounds a fractional width down, and the
        // text would lose its end.
        for (auto* line : { fTitle, fAddress }) {
            const float width = std::ceil(line->StringWidth(line->Text())) + 2;
            line->SetExplicitPreferredSize(BSize(width, B_SIZE_UNSET));
            line->SetExplicitMaxSize(BSize(width, B_SIZE_UNSET));
        }
    }
    void FocusButton() override { fLoad->MakeFocus(); }
    bool HasFocus(BView* focus) const
    {
        for (; focus; focus = focus->Parent()) if (focus == this) return true;
        return false;
    }

private:
    BStringView* fTitle;
    BStringView* fAddress;
    BButton* fLoad;
};
}

// Whether the tab's page waits for the person rather than loading now.
bool BrowserWindow::HoldPage(Tab& tab)
{
    if (tab.unloadedView) return fHoldPages;
    // Summit's own pages cost nothing to show.
    if (!fHoldPages || tab.deferredURL.empty() || tab.deferredURL.starts_with("summit:") || WebActionURL(tab.url).empty()) return false;
    auto* view = new UnloadedPageView(tab.id, tab.title.empty() ? DisplayURL(tab.url) : tab.title, DisplayURL(tab.url));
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

void BrowserWindow::LoadHeldPage(int64 id)
{
    Tab* tab = FindTabByID(id);
    if (!tab || !tab->unloadedView || !PrepareTabNavigation(*tab)) return;
    LoadDeferredTab(*tab);
    fWebKitContext->SetBrowserTabDiscarded(tab->view, false);
    RefreshChrome();
}

// A load that didn't come from the button: the address field, a bookmark.
void BrowserWindow::NoteHeldPageLoad(Tab& tab)
{
    if (!tab.unloadedView || !tab.loading) return;
    tab.deferredURL.clear();
    RemoveUnloadedPage(tab);
    fWebKitContext->SetBrowserTabDiscarded(tab.view, false);
}

} // namespace summit
#endif
