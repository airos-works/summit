#pragma once

#include <algorithm>
#include <cstdint>

// WPE reports changes since the last frame, but the Android display
// buffer for this SHM slot can be several frames older (#477). Keep a
// bounded history per view, without retaining buffers or their fences.
// Zero-initialized with the view. Frame zero means no previous copy.
struct SoftwareFrameDamage {
    struct Bounds {
        int left, top, right, bottom;

        void include(Bounds other)
        {
            left = std::min(left, other.left);
            top = std::min(top, other.top);
            right = std::max(right, other.right);
            bottom = std::max(bottom, other.bottom);
        }
    };

    static constexpr unsigned capacity = 8;
    Bounds history[capacity];
    uint64_t frame;
    int width, height;

    // A dropped frame, a resize or a change of buffer type breaks the
    // chain. Keep frame numbers monotonic so older slots stay invalid.
    void invalidate()
    {
        frame += capacity;
        width = height = 0;
    }

    template<typename Rectangle>
    void record(int w, int h, const Rectangle* rects, unsigned count)
    {
        if (w != width || h != height) {
            invalidate();
            width = w;
            height = h;
        }
        Bounds bounds { w, h, 0, 0 };
        // Damage comes from the renderer. Missing or invalid damage is
        // a full frame. Check before adding, including for INT_MAX.
        if (!rects || !count || count > 256)
            bounds = { 0, 0, w, h };
        else {
            for (unsigned i = 0; i < count; ++i) {
                const auto& r = rects[i];
                if (r.x < 0 || r.y < 0 || r.width <= 0 || r.height <= 0
                    || r.width > w - r.x || r.height > h - r.y) {
                    bounds = { 0, 0, w, h };
                    break;
                }
                bounds.include({ r.x, r.y, r.x + r.width, r.y + r.height });
            }
        }
        history[++frame % capacity] = bounds;
    }

    Bounds since(uint64_t previous) const
    {
        if (!previous || previous >= frame || frame - previous > capacity)
            return { 0, 0, width, height };
        auto bounds = history[frame % capacity];
        for (auto i = frame - 1; i > previous; --i)
            bounds.include(history[i % capacity]);
        return bounds;
    }
};
