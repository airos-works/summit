#pragma once
// The browser window's page area (#336): the cards of the pages, and while
// tabs are tiled, the gaps between them. The gaps are its own: it draws the
// mark around the focused tile there and lets the splitters in them be
// dragged. Pages are presented straight into the screen over the views'
// frames, so nothing can be drawn over a tile itself.
#include "core/TabTiling.h"
#include <View.h>
#include <functional>
#include <optional>
#include <vector>

namespace summit {
class TilePages : public BView {
public:
    struct Hooks {
        // The splitters of the tiling on screen, in this view's coordinates.
        std::function<std::vector<TileSplitter>()> splitters;
        // Moves splitter to position (x or y); done after the button goes up.
        std::function<void(const TileSplitter&, float position, bool done)> move;
        // The focused tile's frame while tabs are tiled.
        std::function<std::optional<BRect>()> focused;
        // A double click on splitter: its tiles get equal parts (#1369).
        std::function<void(const TileSplitter&)> equalize;
    };
    explicit TilePages(Hooks hooks);
    void Draw(BRect update) override;
    void MouseDown(BPoint where) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    void MouseUp(BPoint where) override;

private:
    std::optional<TileSplitter> SplitterAt(BPoint where) const;
    void SetCursorFor(const std::optional<TileSplitter>&);
    Hooks fHooks;
    std::optional<TileSplitter> fDragging;
    // From the pointer to the splitter's leading edge, when the drag began.
    float fGrab = 0;
    int fCursor = 0;
};
}
