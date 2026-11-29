/**
 * Copyright (C) 2022 Igalia S.L. <info@igalia.com>
 *   Author: Jani Hautakangas <jani@igalia.com>
 *   Author: Loïc Le Page <llepage@igalia.com>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#pragma once

#include <android/looper.h>
#include <glib.h>
#include <cstdint>
#include <utility>
#include <vector>

class MessagePump final {
public:
    MessagePump();

    MessagePump(MessagePump&&) = delete;
    MessagePump& operator=(MessagePump&&) = delete;
    MessagePump(const MessagePump&) = delete;
    MessagePump& operator=(const MessagePump&) = delete;

    ~MessagePump();

private:
    void flush() const noexcept;
    void prepare() noexcept;
    void scheduleDispatch() noexcept;
    void scheduleTimer(gint timeout) const noexcept;
    void dispatch() const noexcept;

    int m_dispatchFd = -1;
    int m_timerFd = -1;
    // SUMMIT_TRACE_FRAMES=1: an eventfd a helper thread writes once a second, to find GLib work that no wake-up
    // made the looper dispatch (summit#310).
    int m_watchdogFd = -1;
    bool m_pendingDispatch = false;
    ALooper* m_looper = nullptr;

    GMainContext* m_context = nullptr;
    gint m_maxPriority = 0;
    GPollFD* m_pollFds = nullptr;
    gint m_pollFdsSize = 0;
    gint m_pollFdsCapacity = 0;

    // GLib's file descriptors are watched by an epoll set of the pump's own, which is the one
    // file descriptor the looper watches for them: prepare() updates the set with one epoll_ctl()
    // per descriptor instead of re-adding each to the looper (its bookkeeping, a callback object
    // per call, and one looper callback per ready descriptor), and a ready set dispatches at once.
    int m_epollFd = -1;
    std::vector<std::pair<int, uint32_t>> m_epollFds {}; // Registered (fd, epoll events), sorted by fd
    std::vector<std::pair<int, uint32_t>> m_polledFds {}; // Reused by prepare() to avoid allocating on every iteration
};
