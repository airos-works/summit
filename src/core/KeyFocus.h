#pragma once
// Which item the arrow keys go to in a view that draws its own items: the
// tabs, pinned tiles, bookmarks, media cards and spaces of the tab strip, the
// bookmarks bar, the downloads list (#1049). No toolkit types; tested in
// tests/KeyFocusTests.cpp.
#include <algorithm>
#include <cmath>
#include <vector>

namespace summit {
struct FocusBox {
    float left = 0, top = 0, right = 0, bottom = 0;
    float Middle() const { return (top + bottom) / 2; }
    float Centre() const { return (left + right) / 2; }
    float Height() const { return bottom - top; }
};
enum class FocusMove { Up, Down, Left, Right, PageUp, PageDown };

// In one row: they overlap by half of the lower one.
inline bool SameRow(const FocusBox& a, const FocusBox& b)
{
    return std::min(a.bottom, b.bottom) - std::max(a.top, b.top) >= std::min(a.Height(), b.Height()) / 2;
}

// The item a move from the one at `from` goes to; `from` where there is none
// that way. Left and Right stay in the row, Up and Down go to the nearest row
// and there to the item nearest across. A page is `page` high.
inline int MoveFocus(const std::vector<FocusBox>& boxes, int from, FocusMove move, float page = 0)
{
    if (from < 0 || from >= int(boxes.size())) return boxes.empty() ? -1 : 0;
    const FocusBox& at = boxes[from];
    if (move == FocusMove::PageUp || move == FocusMove::PageDown) {
        // The furthest one that is not more than a page away; at least one.
        const FocusMove step = move == FocusMove::PageUp ? FocusMove::Up : FocusMove::Down;
        int to = MoveFocus(boxes, from, step);
        for (int next = to; std::fabs(boxes[next].Middle() - at.Middle()) <= page;) {
            to = next;
            next = MoveFocus(boxes, to, step);
            if (next == to) break;
        }
        return to;
    }
    int found = from;
    if (move == FocusMove::Left || move == FocusMove::Right) {
        const float sign = move == FocusMove::Left ? -1 : 1;
        float nearest = 0;
        for (int i = 0; i < int(boxes.size()); ++i) {
            const float away = (boxes[i].Centre() - at.Centre()) * sign;
            if (i == from || away <= 0 || !SameRow(at, boxes[i]) || (found != from && away >= nearest)) continue;
            found = i;
            nearest = away;
        }
        return found;
    }
    const float sign = move == FocusMove::Up ? -1 : 1;
    int row = -1;
    for (int i = 0; i < int(boxes.size()); ++i) {
        const float away = (boxes[i].Middle() - at.Middle()) * sign;
        if (i == from || away <= 0 || SameRow(at, boxes[i])) continue;
        if (row < 0 || away < (boxes[row].Middle() - at.Middle()) * sign) row = i;
    }
    if (row < 0) return from;
    float nearest = 0;
    for (int i = 0; i < int(boxes.size()); ++i) {
        if (i == from || SameRow(at, boxes[i]) || !SameRow(boxes[row], boxes[i])) continue;
        const float across = std::max({ boxes[i].left - at.Centre(), at.Centre() - boxes[i].right, 0.0f });
        if (found != from && across >= nearest) continue;
        found = i;
        nearest = across;
    }
    return found;
}
}
