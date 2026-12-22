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
        fHighlight = view ? FrameOf(view) : BRect();
        if (view) Reveal(view);
        Invalidate();
    }

    void Reveal(BView* view)
    {
        // With some room around it; a list taller than the panel from its top.
        const BRect frame = FrameOf(view), bounds = Bounds();
        const auto scroll = [this](orientation direction, float at, float length, float low, float high) {
            if (high + 24 > at + length) at = high + 24 - length;
            if (low - 24 < at) at = low - 24;
            if (auto* bar = ScrollBar(direction)) bar->SetValue(at);
        };
        scroll(B_VERTICAL, bounds.top, bounds.Height(), frame.top, frame.bottom);
        // Sideways only for what is cut off: the page stays put otherwise.
        if (frame.left < bounds.left || frame.right > bounds.right)
            scroll(B_HORIZONTAL, bounds.left, bounds.Width(), frame.left, frame.right);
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
    BRect FrameOf(BView* view) const { return ConvertFromScreen(view->ConvertToScreen(view->Bounds())).InsetByCopy(-5, -4); }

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

void ShowInPanel(BView* view)
{
    for (auto* parent = view ? view->Parent() : nullptr; parent; parent = parent->Parent())
        if (auto* panel = dynamic_cast<ScrollingTarget*>(parent)) return panel->Reveal(view);
}

} // namespace summit
