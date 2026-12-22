#include "ScrollingPanel.h"

#include <ScrollBar.h>
#include <algorithm>

namespace summit {

namespace {

class ScrollingTarget : public BView {
public:
    explicit ScrollingTarget(BView* content)
        : BView("scrolling-panel", B_WILL_DRAW | B_FRAME_EVENTS | B_SUPPORTS_LAYOUT | B_SCROLL_VIEW_AWARE | B_DRAW_ON_CHILDREN)
        , fContent(content)
    {
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        AddChild(content);
    }

    BSize MinSize() override { return BSize(240, 140); }
    BSize PreferredSize() override { return fContent->PreferredSize(); }
    BSize MaxSize() override { return BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED); }

    void FrameResized(float width, float height) override
    {
        BView::FrameResized(width, height);
        Arrange();
    }

    void DoLayout() override { Arrange(); }

    void ScrollTo(BPoint where) override
    {
        const BPoint before = Bounds().LeftTop();
        BView::ScrollTo(where);
        // Nested list views can leave stale pixels when scrolled into view.
        if (Bounds().LeftTop() != before) Invalidate();
    }

    void Highlight(BView* view)
    {
        fHighlight = view ? ConvertFromScreen(view->ConvertToScreen(view->Bounds())).InsetByCopy(-5, -4) : BRect();
        if (view) {
            // With some room around it; a list taller than the panel from its top.
            const BRect bounds = Bounds();
            float y = bounds.top;
            if (fHighlight.bottom + 24 > y + bounds.Height()) y = fHighlight.bottom + 24 - bounds.Height();
            if (fHighlight.top - 24 < y) y = fHighlight.top - 24;
            if (auto* bar = ScrollBar(B_VERTICAL)) bar->SetValue(y);
        }
        Invalidate();
    }

    void DrawAfterChildren(BRect) override
    {
        if (!fHighlight.IsValid()) return;
        PushState();
        SetDrawingMode(B_OP_ALPHA);
        SetHighColor(ui_color(B_KEYBOARD_NAVIGATION_COLOR));
        SetPenSize(2);
        StrokeRoundRect(fHighlight, 4, 4);
        PopState();
    }

private:
    void Arrange()
    {
        const BRect bounds = Bounds();
        const BSize minimum = fContent->MinSize();
        const float width = std::max(bounds.Width(), minimum.width);
        float minHeight = minimum.height;
        if (fContent->HasHeightForWidth())
            fContent->GetHeightForWidth(width, &minHeight, nullptr, nullptr);
        const float height = std::max(bounds.Height(), minHeight);
        fContent->MoveTo(0, 0);
        fContent->ResizeTo(width, height);
        UpdateBar(B_HORIZONTAL, bounds.Width(), width);
        UpdateBar(B_VERTICAL, bounds.Height(), height);
    }

    void UpdateBar(orientation direction, float visible, float extent)
    {
        if (auto* bar = ScrollBar(direction)) {
            bar->SetRange(0, extent - visible);
            bar->SetProportion(extent > 0 ? (visible + 1) / (extent + 1) : 1);
            bar->SetSteps(24, std::max(24.0f, visible - 24));
        }
    }

    BView* fContent;
    BRect fHighlight;
};

} // namespace

BScrollView* MakeScrollingPanel(BView* content)
{
    return new BScrollView("section-scroll", new ScrollingTarget(content), 0, true, true, B_NO_BORDER);
}

void HighlightInPanel(BView* content, BView* view)
{
    if (auto* panel = dynamic_cast<ScrollingTarget*>(content->Parent())) panel->Highlight(view);
}

} // namespace summit
