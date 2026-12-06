#include "ScrollingPanel.h"

#include <ScrollBar.h>
#include <algorithm>

namespace summit {

namespace {

class ScrollingTarget : public BView {
public:
    explicit ScrollingTarget(BView* content)
        : BView("scrolling-panel", B_FRAME_EVENTS | B_SUPPORTS_LAYOUT | B_SCROLL_VIEW_AWARE | B_DRAW_ON_CHILDREN)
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
};

} // namespace

BScrollView* MakeScrollingPanel(BView* content)
{
    return new BScrollView("section-scroll", new ScrollingTarget(content), 0, true, true, B_NO_BORDER);
}

} // namespace summit
