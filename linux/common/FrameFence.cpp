#include "common/FrameFence.h"

#include "common/FrameStats.h"

#include <algorithm>
#include <cerrno>
#include <glib-unix.h>
#include <poll.h>
#include <utility>

namespace summit::desktop::frames {

namespace {

// Frames of a view out of view: how many it may still draw at once, and the
// acknowledgement that waits.
struct HiddenPace {
    static constexpr int kBurst = 30;
    int left = kBurst;
    gint64 since = 0;
    WPEView* view = nullptr;
    WPEBuffer* held = nullptr;
    guint timer = 0;
    gulong mapped = 0;

    explicit HiddenPace(WPEView* view)
        : view(view)
    {
        mapped = g_signal_connect(view, "notify::mapped", G_CALLBACK(+[](WPEView* view, GParamSpec*, gpointer data) {
            if (!wpe_view_get_mapped(view))
                return;
            auto& pace = *static_cast<HiddenPace*>(data);
            pace.left = kBurst;
            pace.since = 0;
            pace.release();
        }), this);
    }

    ~HiddenPace()
    {
        if (timer)
            g_source_remove(timer);
        g_clear_object(&held);
    }

    void release()
    {
        if (timer)
            g_source_remove(std::exchange(timer, 0));
        if (auto* buffer = std::exchange(held, nullptr)) {
            wpe_view_buffer_rendered(view, buffer);
            g_object_unref(buffer);
        }
    }

    // Whether this frame may be told at once: one more each second.
    bool take()
    {
        const gint64 now = g_get_monotonic_time();
        if (!since)
            since = now;
        const gint64 more = (now - since) / G_TIME_SPAN_SECOND;
        since += more * G_TIME_SPAN_SECOND;
        left = static_cast<int>(std::min<gint64>(kBurst, left + more));
        return left > 0 && left--;
    }
};

} // namespace

void Acknowledge(WPEView* view, WPEBuffer* buffer)
{
    static constexpr char kKey[] = "summit-hidden-pace";
    auto* pace = static_cast<HiddenPace*>(g_object_get_data(G_OBJECT(view), kKey));
    if (wpe_view_get_mapped(view)) {
        if (pace)
            pace->release();
        wpe_view_buffer_rendered(view, buffer);
        return;
    }
    if (!pace) {
        pace = new HiddenPace(view);
        g_object_set_data_full(G_OBJECT(view), kKey, pace, [](gpointer data) { delete static_cast<HiddenPace*>(data); });
    }
    // One wait at a time: a frame that comes while another's is held is a new
    // page's first.
    if (pace->timer)
        g_source_remove(std::exchange(pace->timer, 0));
    g_clear_object(&pace->held);
    if (pace->take()) {
        wpe_view_buffer_rendered(view, buffer);
        return;
    }
    pace->held = WPE_BUFFER(g_object_ref(buffer));
    pace->timer = g_timeout_add(1000, [](gpointer data) -> gboolean {
        auto& pace = *static_cast<HiddenPace*>(data);
        pace.timer = 0;
        pace.left = 0;
        pace.since = g_get_monotonic_time();
        pace.release();
        return G_SOURCE_REMOVE;
    }, pace);
}

void SkipFrame(WPEView* view, WPEBuffer* buffer)
{
    // A hidden, superseded or timed-out buffer may still be written by the
    // GPU. WPE takes the release fence before letting the producer reuse it.
    if (int fd = wpe_buffer_take_rendering_fence(buffer); fd >= 0)
        wpe_buffer_set_release_fence(buffer, fd);
    Delivered(view);
    Shown(view);
    Acknowledge(view, buffer);
    wpe_view_buffer_released(view, buffer);
}

void FrameFence::cancel()
{
    if (fSource)
        g_source_remove(std::exchange(fSource, 0));
}

bool FrameFence::ready(WPEView* view, WPEBuffer* buffer, void* widget, Show show)
{
    cancel(); // A ready frame can replace a waiting one too.
    int fd = wpe_buffer_get_rendering_fence(buffer);
    if (fd < 0)
        return true;

    pollfd poller { fd, POLLIN, 0 };
    int result = poll(&poller, 1, 0);
    if (result < 0 && errno != EINTR) {
        // The wait itself failed. The producer may still be writing.
        SkipFrame(view, buffer);
        return false;
    }
    if (result > 0) {
        wpe_buffer_set_rendering_fence(buffer, -1);
        if (poller.revents == POLLIN)
            return true;
        SkipFrame(view, buffer);
        return false;
    }

    struct Pending {
        guint& source;
        WPEView* view;
        WPEBuffer* buffer;
        void* widget;
        Show show;

        ~Pending()
        {
            if (buffer) {
                SkipFrame(view, buffer);
                g_object_unref(buffer);
            }
            g_object_unref(view);
        }
    };
    auto* wait = new Pending { fSource, WPE_VIEW(g_object_ref(view)), WPE_BUFFER(g_object_ref(buffer)), widget, show };
    GSource* source = g_unix_fd_source_new(fd, G_IO_IN);
    g_source_set_priority(source, G_PRIORITY_HIGH);
    // A stuck fence must not permanently stop the page producing frames.
    // The deadline wakes this same source with no readable event.
    g_source_set_ready_time(source, g_get_monotonic_time() + G_TIME_SPAN_SECOND);
    g_source_set_callback(source, G_SOURCE_FUNC(+[](int, GIOCondition condition, gpointer data) -> gboolean {
        auto& wait = *static_cast<Pending*>(data);
        wait.source = 0;
        if (condition)
            wpe_buffer_set_rendering_fence(wait.buffer, -1);
        if (condition == G_IO_IN) {
            auto* buffer = std::exchange(wait.buffer, nullptr);
            wait.show(wait.widget, buffer);
            g_object_unref(buffer);
        }
        return G_SOURCE_REMOVE;
    }), wait, [](gpointer data) { delete static_cast<Pending*>(data); });
    fSource = g_source_attach(source, nullptr);
    g_source_unref(source);
    return false;
}

} // namespace summit::desktop::frames
