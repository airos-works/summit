/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <cstdint>
#include <mutex>

namespace SummitMedia {

// A supported stream may still miss most of its presentation deadlines
// (#1011). Use the renderer's counts, including frames replaced before
// paint. Keep only the latest observation in this web process, never on
// disk. Do not penalize a different codec, size or a slower rendition.
class PlaybackQuality {
public:
    void observe(int codec, int width, int height, int64_t pts, unsigned total, unsigned dropped, double now)
    {
        const double elapsed = (double(pts) - m_pts) / 1000000;
        if (!m_total || elapsed <= 0 || elapsed > 4 || codec != m_codec || width != m_width || height != m_height) {
            m_codec = codec;
            m_width = width;
            m_height = height;
        } else {
            if (elapsed < 2)
                return;
            unsigned frames = total - m_total;
            unsigned missed = dropped - m_dropped;
            if (frames >= 30 && missed <= frames) {
                std::lock_guard guard(s_lock);
                if (missed > frames / 5)
                    s_slow = { this, codec, width, height, frames / elapsed, now };
                else if (s_slow.owner == this)
                    s_slow = { };
            }
        }
        m_pts = pts;
        m_total = total;
        m_dropped = dropped;
    }

    void reset()
    {
        m_total = 0;
        std::lock_guard guard(s_lock);
        if (s_slow.owner == this)
            s_slow = { };
    }

    ~PlaybackQuality() { reset(); }

    static bool smooth(int codec, int width, int height, double rate, double now)
    {
        std::lock_guard guard(s_lock);
        return !s_slow.owner || s_slow.codec != codec || s_slow.width != width || s_slow.height != height
            || now - s_slow.when > 6 || rate < s_slow.rate * 0.9;
    }

private:
    int m_codec { }, m_width { }, m_height { };
    int64_t m_pts { };
    unsigned m_total { }, m_dropped { };
    struct Observation {
        const PlaybackQuality* owner;
        int codec, width, height;
        double rate, when;
    };
    static inline std::mutex s_lock;
    static inline Observation s_slow { };
};

}
