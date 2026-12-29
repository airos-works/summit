#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace summit {
// A rectangle on the screen, both edges included, as app_server counts.
struct ScreenRect {
    int32_t left = 0, top = 0, right = -1, bottom = -1;
    bool Valid() const { return left <= right && top <= bottom; }
    ScreenRect Intersect(const ScreenRect& other) const
    {
        return {std::max(left, other.left), std::max(top, other.top), std::min(right, other.right), std::min(bottom, other.bottom)};
    }
};

// Whether the rectangles in front leave nothing of the window visible (#619).
// The window's part of the screen is what counts: nothing is visible of one
// that is off the screen.
inline bool EntirelyCovered(const ScreenRect& window, const ScreenRect& screen, const std::vector<ScreenRect>& front)
{
    std::vector<ScreenRect> left;
    if (const auto part = window.Intersect(screen); part.Valid()) left.push_back(part);
    for (const auto& cover : front) {
        std::vector<ScreenRect> rest;
        for (const auto& part : left) {
            const auto hidden = part.Intersect(cover);
            if (!hidden.Valid()) {
                rest.push_back(part);
                continue;
            }
            // What the cover leaves: above and below it, then to its sides.
            for (const ScreenRect piece : {ScreenRect {part.left, part.top, part.right, hidden.top - 1},
                     ScreenRect {part.left, hidden.bottom + 1, part.right, part.bottom},
                     ScreenRect {part.left, hidden.top, hidden.left - 1, hidden.bottom},
                     ScreenRect {hidden.right + 1, hidden.top, part.right, hidden.bottom}})
                if (piece.Valid()) rest.push_back(piece);
        }
        left = std::move(rest);
        if (left.empty()) break;
    }
    return left.empty();
}
}
