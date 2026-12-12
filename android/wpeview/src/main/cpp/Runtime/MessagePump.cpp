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

#include "MessagePump.h"

#include "Logging.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

namespace {
uint32_t glibEventsToEpollEvents(gushort events) noexcept
{
    // Errors and hang-ups are always reported by epoll.
    uint32_t epollEvents = 0;
    if ((events & G_IO_IN) != 0)
        epollEvents |= EPOLLIN;
    if ((events & G_IO_OUT) != 0)
        epollEvents |= EPOLLOUT;
    if ((events & G_IO_PRI) != 0)
        epollEvents |= EPOLLPRI;
    return epollEvents;
}
} // namespace

/*
 * Message pump implements integration between the GLib main loop
 * and the Android native ALooper run loop and events handling..
 *
 * Message pump "pumps" events and messages file descriptors from GLib context
 * and pushes them back to an Android looper for polling. When an event occurs,
 * the MessagePump is called from the Android looper and initiates GLib main
 * loop cycle steps (prepare, check, dispatch) and makes the appropriate calls
 * into GLib.
 *
 * This allows to run WPE UI on Android within the Android main UI thread.
 */
MessagePump::MessagePump()
{
    // The Android native ALooper uses epoll to poll file descriptors.
    // We use eventfd to inform GLib that it can start dispatching.
    m_dispatchFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);

    m_looper = ALooper_prepare(0);
    ALooper_acquire(m_looper);

    ALooper_addFd(
        m_looper, m_dispatchFd, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT,
        +[](int fileDesc, int /*events*/, void* userData) -> int {
            // Clear the eventfd and reset its counter to 0
            uint64_t value = 0;
            read(fileDesc, &value, sizeof(value));

            auto* pump = reinterpret_cast<MessagePump*>(userData);
            pump->m_pendingDispatch = false;
            pump->dispatch();
            pump->prepare();

            return 1; // Continue listening for events
        },
        reinterpret_cast<void*>(this));

    // The main looper's poll timeout belongs to Java's MessageQueue, GLib timers need their own fd.
    m_timerFd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (m_timerFd < 0)
        Logging::logError("MessagePump: cannot create the timer fd (errno %d), GLib timers will be late", errno);
    else {
        ALooper_addFd(
            m_looper, m_timerFd, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT,
            +[](int fileDesc, int events, void* userData) -> int {
                UNUSED_PARAM(events);
                auto* pump = reinterpret_cast<MessagePump*>(userData);

                // The read fails when the timer was re-armed since the looper saw it expire, and a
                // pending dispatch runs the expired GLib timer anyway.
                uint64_t expirations = 0;
                if (read(fileDesc, &expirations, sizeof(expirations)) == sizeof(expirations)
                    && !pump->m_pendingDispatch) {
                    pump->dispatch();
                    pump->prepare();
                }

                return 1; // Continue listening for events
            },
            reinterpret_cast<void*>(this));
    }

    m_epollFd = epoll_create1(EPOLL_CLOEXEC);
    if (m_epollFd < 0)
        Logging::logError("MessagePump: cannot create the epoll set (errno %d)", errno);
    else {
        ALooper_addFd(
            m_looper, m_epollFd, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT,
            +[](int /*fileDesc*/, int /*events*/, void* userData) -> int {
                // A GLib descriptor is ready: dispatch now, no round trip through the dispatch eventfd.
                auto* pump = reinterpret_cast<MessagePump*>(userData);
                pump->dispatch();
                pump->prepare();
                return 1; // Continue listening for events
            },
            reinterpret_cast<void*>(this));
    }

    m_context = g_main_context_ref(g_main_context_default());
    g_main_context_acquire(m_context);
    prepare();

    if (const char* trace = getenv("SUMMIT_TRACE_FRAMES"); trace && !strcmp(trace, "1")) {
        m_watchdogFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        ALooper_addFd(
            m_looper, m_watchdogFd, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT,
            +[](int fileDesc, int /*events*/, void* userData) -> int {
                uint64_t value = 0;
                read(fileDesc, &value, sizeof(value));
                auto* pump = reinterpret_cast<MessagePump*>(userData);
                // SUMMIT_COUNT_SOURCES=1 as well: the sources attached to the main context, by name, once a second
                // (each one costs every loop iteration; idle WebPageProxy timers were 1617 of them with 121 tabs).
                if (getenv("SUMMIT_COUNT_SOURCES")) {
                    GSource* probe = g_idle_source_new();
                    guint maxId = g_source_attach(probe, pump->m_context);
                    g_source_destroy(probe);
                    g_source_unref(probe);
                    std::map<std::string, std::pair<int, int>> byName;
                    int total = 0;
                    for (guint id = 1; id < maxId; ++id) {
                        GSource* source = g_main_context_find_source_by_id(pump->m_context, id);
                        if (!source)
                            continue;
                        ++total;
                        const char* name = g_source_get_name(source);
                        auto& entry = byName[name ? name : "(unnamed)"];
                        ++entry.first;
                        if (g_source_get_ready_time(source) == -1)
                            ++entry.second;
                    }
                    Logging::logDebug("MessagePump: %d sources (ids to %u)", total, maxId);
                    for (auto& [name, counts] : byName) {
                        if (counts.first >= 5)
                            Logging::logDebug("MessagePump:   %5d (%d idle) %s", counts.first, counts.second, name.c_str());
                    }
                }
                if (g_main_context_pending(pump->m_context)) {
                    Logging::logDebug("MessagePump: GLib had work ready that no wake-up dispatched (pending dispatch %d)",
                        pump->m_pendingDispatch);
                    pump->dispatch();
                    pump->prepare();
                }
                return 1;
            },
            reinterpret_cast<void*>(this));
        int fd = m_watchdogFd;
        std::thread([fd] {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                uint64_t value = 1;
                write(fd, &value, sizeof(value));
            }
        }).detach();
    }
}

MessagePump::~MessagePump()
{
    flush();

    if (m_epollFd >= 0) {
        ALooper_removeFd(m_looper, m_epollFd);
        close(m_epollFd);
        m_epollFd = -1;
    }
    m_epollFds.clear();

    m_pollFdsSize = 0;
    m_pollFdsCapacity = 0;
    if (m_pollFds != nullptr) {
        g_free(m_pollFds);
        m_pollFds = nullptr;
    }
    m_maxPriority = 0;

    g_main_context_release(m_context);
    g_main_context_unref(m_context);

    if (m_timerFd >= 0)
        ALooper_removeFd(m_looper, m_timerFd);
    ALooper_removeFd(m_looper, m_dispatchFd);
    ALooper_release(m_looper);
    m_looper = nullptr;

    if (m_timerFd >= 0)
        close(m_timerFd);
    m_timerFd = -1;
    close(m_dispatchFd);
    m_dispatchFd = -1;
}

void MessagePump::flush() const noexcept
{
    // Clear the eventfd and reset its counter to 0
    int64_t value = 0;
    read(m_dispatchFd, &value, sizeof(value));
    dispatch();
}

void MessagePump::prepare() noexcept
{
    g_main_context_prepare(m_context, &m_maxPriority);

    if (m_pollFds == nullptr) {
        m_pollFdsCapacity = 1; // There will be at least one fd in GMainContext
        m_pollFds = g_new(GPollFD, m_pollFdsCapacity);
    }

    gint timeout = 0;
    while ((m_pollFdsSize = g_main_context_query(m_context, m_maxPriority, &timeout, m_pollFds, m_pollFdsCapacity))
        > m_pollFdsCapacity) {
        g_free(m_pollFds);
        m_pollFdsCapacity = m_pollFdsSize;
        m_pollFds = g_new(GPollFD, m_pollFdsCapacity);
    }

    // GLib can list a descriptor twice (two sources on it): watch it once for both.
    m_polledFds.clear();
    for (int i = 0; i < m_pollFdsSize; ++i)
        m_polledFds.emplace_back(m_pollFds[i].fd, glibEventsToEpollEvents(m_pollFds[i].events));
    std::sort(m_polledFds.begin(), m_polledFds.end());
    size_t merged = 0;
    for (size_t i = 0; i < m_polledFds.size(); ++i) {
        if (merged && m_polledFds[merged - 1].first == m_polledFds[i].first)
            m_polledFds[merged - 1].second |= m_polledFds[i].second;
        else
            m_polledFds[merged++] = m_polledFds[i];
    }
    m_polledFds.resize(merged);

    // Each one is modified even when unchanged: epoll forgets a closed file, and a new one can
    // reuse its number (ENOENT then, and it is added).
    for (const auto& [fileDesc, events] : m_polledFds) {
        struct epoll_event event {};
        event.events = events;
        event.data.fd = fileDesc;
        if (epoll_ctl(m_epollFd, EPOLL_CTL_MOD, fileDesc, &event) == -1 && errno == ENOENT)
            epoll_ctl(m_epollFd, EPOLL_CTL_ADD, fileDesc, &event);
    }
    auto wanted = m_polledFds.begin();
    for (const auto& [fileDesc, events] : m_epollFds) {
        while (wanted != m_polledFds.end() && wanted->first < fileDesc)
            ++wanted;
        if (wanted == m_polledFds.end() || wanted->first != fileDesc)
            epoll_ctl(m_epollFd, EPOLL_CTL_DEL, fileDesc, nullptr);
    }
    std::swap(m_epollFds, m_polledFds);

    // The timeout is 0 when a source is ready already.
    if (timeout == 0)
        scheduleDispatch();
    scheduleTimer(timeout);
}

void MessagePump::scheduleTimer(gint timeout) const noexcept
{
    if (m_timerFd < 0)
        return;

    // Disarm it when GLib has no timer (-1) or a source is ready (0).
    struct itimerspec timerSpec {};
    if (timeout > 0) {
        timerSpec.it_value.tv_sec = timeout / 1000;
        timerSpec.it_value.tv_nsec = (timeout % 1000) * 1000000L;
    }
    if (timerfd_settime(m_timerFd, 0, &timerSpec, nullptr) == -1)
        Logging::logError("MessagePump: cannot set the timer fd (errno %d), GLib timers will be late", errno);
}

void MessagePump::scheduleDispatch() noexcept
{
    if (!m_pendingDispatch) {
        uint64_t value = 1;
        write(m_dispatchFd, &value, sizeof(value));
        m_pendingDispatch = true;
    }
}

void MessagePump::dispatch() const noexcept
{
    // Poll again: the looper's events can be stale, handled already by a dispatch from an earlier
    // callback of the same poll, and GLib would then block in a source that isn't ready.
    g_main_context_get_poll_func(m_context)(m_pollFds, static_cast<guint>(m_pollFdsSize), 0);

    if (g_main_context_check(m_context, m_maxPriority, m_pollFds, m_pollFdsSize) == TRUE)
        g_main_context_dispatch(m_context);
}
