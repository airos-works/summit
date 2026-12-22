// Linux frame fence ownership and callback ordering (#593).
#include "common/FrameFence.h"

#include <wpe/headless/wpe-headless.h>

#include <cerrno>
#include <fcntl.h>
#include <initializer_list>
#include <unistd.h>

using namespace summit::desktop::frames;

namespace {

struct Frame {
    WPEBuffer* buffer;
    int reader = -1, writer = -1;
    bool sampled = false, rendered = false, released = false, forwarded = false;

    explicit Frame(WPEDisplay* display, bool fenced = true)
    {
        auto* bytes = g_bytes_new_take(g_malloc0(16), 16);
        buffer = WPE_BUFFER(wpe_buffer_shm_new(display, 2, 2, WPE_PIXEL_FORMAT_ARGB8888, bytes, 8));
        g_bytes_unref(bytes);
        g_object_set_data(G_OBJECT(buffer), "test-frame", this);
        if (fenced) {
            int pipeFDs[2];
            g_assert_cmpint(pipe2(pipeFDs, O_CLOEXEC | O_NONBLOCK), ==, 0);
            reader = pipeFDs[0];
            writer = pipeFDs[1];
            wpe_buffer_set_rendering_fence(buffer, reader);
        }
    }

    ~Frame()
    {
        g_assert_true(rendered);
        g_assert_true(released);
        g_assert_cmpint(wpe_buffer_get_rendering_fence(buffer), ==, -1);
        if (reader >= 0) {
            g_assert_cmpint(fcntl(reader, F_GETFD), ==, -1);
            g_assert_cmpint(errno, ==, EBADF);
        }
        if (writer >= 0)
            close(writer);
        g_object_unref(buffer);
    }

    void signal() { g_assert_cmpint(write(writer, "x", 1), ==, 1); }

    static Frame& get(WPEBuffer* buffer)
    {
        return *static_cast<Frame*>(g_object_get_data(G_OBJECT(buffer), "test-frame"));
    }

    static void show(void* data, WPEBuffer* buffer)
    {
        auto& frame = get(buffer);
        g_assert_false(frame.rendered);
        g_assert_cmpint(wpe_buffer_get_rendering_fence(buffer), ==, -1);
        frame.sampled = true;
        wpe_view_buffer_rendered(WPE_VIEW(data), buffer);
        wpe_view_buffer_released(WPE_VIEW(data), buffer);
    }

    void submit(WPEView* view, FrameFence& wait)
    {
        if (wait.ready(view, buffer, view, show))
            show(view, buffer);
    }

    void dispatch()
    {
        const auto deadline = g_get_monotonic_time() + 3 * G_TIME_SPAN_SECOND;
        while (!released && g_get_monotonic_time() < deadline) {
            g_main_context_iteration(nullptr, FALSE);
            g_usleep(1000);
        }
        g_assert_true(released);
    }
};

} // namespace

int main()
{
    auto* display = wpe_display_headless_new();
    g_assert_true(wpe_display_connect(display, nullptr));
    auto* view = wpe_view_new(display);
    g_signal_connect(view, "buffer-rendered", G_CALLBACK(+[](WPEView*, WPEBuffer* buffer, gpointer) {
        auto& frame = Frame::get(buffer);
        g_assert_false(frame.rendered);
        frame.rendered = true;
    }), nullptr);
    g_signal_connect(view, "buffer-released", G_CALLBACK(+[](WPEView* view, WPEBuffer* buffer, gpointer) {
        auto& frame = Frame::get(buffer);
        // A hidden view's frame may be told as shown later.
        g_assert_true(frame.rendered || !wpe_view_get_mapped(view));
        g_assert_false(frame.released);
        frame.released = true;
        if (int fd = wpe_buffer_take_release_fence(buffer); fd >= 0) {
            g_assert_cmpint(fd, ==, frame.reader);
            frame.forwarded = true;
            close(fd);
        }
    }), nullptr);

    // In view, as the frames of the first tests are.
    wpe_view_map(view);
    g_assert_true(wpe_view_get_mapped(view));
    FrameFence wait {};
    {
        Frame delayed(display);
        delayed.submit(view, wait);
        g_assert_false(delayed.rendered);
        delayed.signal();
        delayed.dispatch();
        g_assert_true(delayed.sampled);
    }
    for (int i = 0; i < 400; ++i) {
        Frame first(display);
        Frame next(display, i % 2);
        first.submit(view, wait);
        if (next.writer >= 0)
            next.signal();
        next.submit(view, wait);
        g_assert_true(first.forwarded);
        g_assert_false(first.sampled);
        g_assert_true(next.sampled);
    }
    for (int i = 0; i < 400; ++i) {
        Frame pending(display);
        pending.submit(view, wait);
        wait.cancel();
        wait.cancel();
        g_assert_true(pending.forwarded);
        g_assert_false(pending.sampled);
    }
    for (bool before : { true, false }) {
        Frame broken(display);
        if (!before)
            broken.submit(view, wait);
        close(broken.writer);
        broken.writer = -1;
        if (before)
            broken.submit(view, wait);
        broken.dispatch();
        g_assert_false(broken.sampled);
        g_assert_false(broken.forwarded);
    }
    {
        Frame hidden(display);
        SkipFrame(view, hidden.buffer);
        g_assert_true(hidden.forwarded);
        Frame stuck(display);
        stuck.submit(view, wait);
        stuck.dispatch();
        g_assert_false(stuck.sampled);
        g_assert_true(stuck.forwarded);
    }
    {
        // Out of view: the first frames are told at once, then one waits for
        // its second; shown again, at once (#697).
        wpe_view_unmap(view);
        auto skip = [&](Frame& frame) { SkipFrame(view, frame.buffer); g_assert_true(frame.released); return frame.rendered; };
        int told = 0;
        for (; told < 100; ++told) {
            Frame frame(display);
            if (!skip(frame)) {
                const auto start = g_get_monotonic_time();
                while (!frame.rendered && g_get_monotonic_time() - start < 3 * G_TIME_SPAN_SECOND) {
                    g_main_context_iteration(nullptr, FALSE);
                    g_usleep(1000);
                }
                g_assert_true(frame.rendered);
                g_assert_cmpint(g_get_monotonic_time() - start, >, 900000);
                break;
            }
        }
        g_assert_cmpint(told, ==, 30);
        Frame held(display);
        g_assert_false(skip(held));
        wpe_view_map(view);
        g_assert_true(held.rendered);
        for (int i = 0; i < 100; ++i) {
            Frame frame(display);
            g_assert_true(skip(frame));
        }
    }
    g_object_unref(view);
    g_object_unref(display);
}
