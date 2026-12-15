/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "SummitPlaybackTimer.h"
#include <chrono>
#include <cstdio>
#include <limits>
#include <thread>

using SummitMedia::PlaybackTimer;
using Result = PlaybackTimer::Result;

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
