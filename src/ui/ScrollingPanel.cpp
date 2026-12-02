#include "ScrollingPanel.h"

#include <ScrollBar.h>
#include <algorithm>

namespace summit {

namespace {

// The scroll view's target: small enough for any screen, with the contents as
// its only child at their full height.
class ScrollingTarget : public BView {
public:
    ScrollingTarget(BView* content, float maxHeight)
        : BView("scrolling-panel", B_FRAME_EVENTS | B_SUPPORTS_LAYOUT)
        , fContent(content)
        , fMaxHeight(maxHeight)
    {
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        AddChild(content);
    }

    BSize MinSize() override
    {
        const BSize size = fContent->MinSize();
        return BSize(size.width, std::min(size.height, 160.0f));
    }

    BSize PreferredSize() override
    {
        const BSize size = fContent->PreferredSize();
        return BSize(size.width, std::min(std::max(size.height, fContent->MinSize().height), fMaxHeight));
    }

    BSize MaxSize() override { return BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED); }

    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        Arrange();
    }

    void FrameResized(float width, float height) override
    {
        BView::FrameResized(width, height);
        Arrange();
    }

    void DoLayout() override { Arrange(); }

private:
    void Arrange()
    {
        const BRect bounds = Bounds();
        const float visible = bounds.Height();
        const float height = std::max(visible, fContent->MinSize().height);
        // Frames are in this view's coordinates, whatever it is scrolled to.
        fContent->MoveTo(0, 0);
        fContent->ResizeTo(bounds.Width(), height);
        if (BScrollBar* bar = ScrollBar(B_VERTICAL)) {
            const float range = std::max(0.0f, height - visible);
            bar->SetRange(0, range);
            bar->SetProportion(height > 0 ? std::min(1.0f, (visible + 1) / (height + 1)) : 1);
            bar->SetSteps(24, std::max(24.0f, visible - 24));
            if (bounds.top > range) ScrollTo(bounds.left, range);
        }
    }

    BView* fContent;
    float fMaxHeight;
};

} // namespace

BScrollView* MakeScrollingPanel(BView* content, float maxHeight)
{
    auto* scroll = new BScrollView(content->Name(), new ScrollingTarget(content, maxHeight), 0, false, true, B_NO_BORDER);
    scroll->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
    return scroll;
}

} // namespace summit
