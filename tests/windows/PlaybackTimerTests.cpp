/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitPlaybackTimer.h"
#include <chrono>
#include <cstdio>
#include <limits>
#include <thread>

using SummitMedia::PlaybackTimer;
using Result = PlaybackTimer::Result;

// A slightly late paint can still take the preceding picture. Never hold
// past the next picture or for timestamps that run backwards.
using SummitMedia::paintWait;
static_assert(paintWait(33333, 0) == 12000);
static_assert(paintWait(16667, 10000) == 6667);
static_assert(paintWait(8333, 2000) == 6333);
static_assert(!paintWait(16667, 17000));
static_assert(!paintWait(-1000, 0));

using SummitMedia::dropLateVideo;
static_assert(!dropLateVideo(80000, 0, 0, 1));
static_assert(dropLateVideo(95000, 15000, 120000, 1));
static_assert(dropLateVideo(95000, 120000, 15000, 1));
static_assert(!dropLateVideo(95000, 120000, 120000, 1));
static_assert(dropLateVideo(310000, 350000, 120000, 1));
static_assert(dropLateVideo(95000, 120000, 120000, 2));

// Keep showing progress during a second of 60 fps output running 120 ms
// behind the audio. A decoder catching up in one burst gets one readback.
constexpr int recoveryFrames(int frames, int initialClock, int spacing)
{
    int count = 0;
    int lastUpdate = 0;
    int lastPTS = 0;
    for (int i = 1; i <= frames; ++i) {
        int pts = i * 16667;
        int now = initialClock + i * spacing;
        if (!dropLateVideo(now - pts, now - lastUpdate, pts - lastPTS, 1)) {
            lastUpdate = now;
            lastPTS = pts;
            ++count;
        }
    }
    return count;
}
static_assert(recoveryFrames(60, 120000, 16667) == 10);
static_assert(recoveryFrames(18, 400000, 0) == 1);

int main()
{
    PlaybackTimer timer;
    if (timer.wait(0) != Result::Unavailable || timer.wait(-1) != Result::Unavailable
        || timer.wait(std::numeric_limits<double>::infinity()) != Result::Unavailable
        || timer.wait(std::numeric_limits<double>::quiet_NaN()) != Result::Unavailable)
        return 1;
    // A clock change can happen between the generation check and the
    // actual wait. One notification must wake just one wait.
    timer.wake();
    if (timer.wait(500000) != Result::Changed || timer.wait(500) != Result::Deadline)
        return 2;
    std::jthread signal([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        timer.wake();
    });
    if (timer.wait(500000) != Result::Changed)
        return 3;
    signal.join();
    if (timer.wait(1500) != Result::Deadline)
        return 4;
    if (_putenv_s("SUMMIT_PLAYBACK_TIMER", "0"))
        return 5;
    PlaybackTimer fallback;
    fallback.wake();
    if (fallback.wait(1000) != Result::Unavailable)
        return 6;
    std::puts("Playback timer expiry, interruption, reuse and fallback passed.");
}
