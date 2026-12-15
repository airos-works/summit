#include "common/FrameFence.h"

#include "common/FrameStats.h"

#include <cerrno>
#include <glib-unix.h>
#include <poll.h>
#include <utility>

namespace summit::desktop::frames {

void SkipFrame(WPEView* view, WPEBuffer* buffer)
{
    // A hidden, superseded or timed-out buffer may still be written by the
    // GPU. WPE takes the release fence before letting the producer reuse it.
    if (int fd = wpe_buffer_take_rendering_fence(buffer); fd >= 0)
        wpe_buffer_set_release_fence(buffer, fd);
    Delivered(view);
    Shown(view);
    wpe_view_buffer_rendered(view, buffer);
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
