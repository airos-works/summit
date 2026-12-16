/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

#include <algorithm>
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace SummitMedia {

// All times are in microseconds on the media clock. Give an outstanding
// paint up to one more refresh at 60 Hz, or less for higher frame rates.
// Even when the two threads wake together, leave time for the next decode.
constexpr double paintWait(double interval, double late)
{
    double deadline = std::min<double>(interval, 16667.);
    return std::clamp(deadline - std::max<double>(late, 0.), 0., 12000.);
}

// Skip expensive readback while catching up. If the worker stays a few
// frames behind for a long time, occasionally advance the frozen picture
// instead of discarding the entire sequence. Bound both the cost and age
// of these updates. A burst of queued output should still be cheap to skip.
constexpr bool dropLateVideo(double late, double sinceUpdate, double progress, double rate)
{
    return late > 80000 && (rate != 1 || late > 300000 || sinceUpdate < 100000 || progress < 100000);
}

// Windows condition waits truncate the timeout to whole milliseconds.
// Rechecking the clock for the last fraction of every picture and audio
// packet can keep a core busy. Sleep until the deadline or a player change,
// without changing the system timer resolution.
class PlaybackTimer {
public:
    enum class Result { Deadline, Changed, Unavailable };

    PlaybackTimer()
    {
        auto* mode = std::getenv("SUMMIT_PLAYBACK_TIMER");
        if (mode && !std::strcmp(mode, "0"))
            return;
        m_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
            SYNCHRONIZE | TIMER_MODIFY_STATE);
        if (m_timer)
            m_change = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }

    PlaybackTimer(const PlaybackTimer&) = delete;
    PlaybackTimer& operator=(const PlaybackTimer&) = delete;
    ~PlaybackTimer()
    {
        if (m_timer) CloseHandle(m_timer);
        if (m_change) CloseHandle(m_change);
    }

    void wake()
    {
        if (m_change)
            SetEvent(m_change);
    }

    // Single consumer. A seek, pause or shutdown can signal the event
    // before the worker enters wait(), so never reset it on entry.
    Result wait(double microseconds)
    {
        if (!m_change || !(microseconds > 0 && microseconds <= 500000))
            return Result::Unavailable;
        LARGE_INTEGER due;
        due.QuadPart = -static_cast<LONGLONG>(std::ceil(microseconds * 10));
        if (!SetWaitableTimer(m_timer, &due, 0, nullptr, nullptr, FALSE))
            return Result::Unavailable;
        HANDLE handles[] { m_change, m_timer };
        DWORD result = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (result == WAIT_OBJECT_0 + 1)
            return Result::Deadline;
        CancelWaitableTimer(m_timer);
        return result == WAIT_OBJECT_0 ? Result::Changed : Result::Unavailable;
    }

private:
    HANDLE m_timer { nullptr };
    HANDLE m_change { nullptr };
};

} // namespace SummitMedia
