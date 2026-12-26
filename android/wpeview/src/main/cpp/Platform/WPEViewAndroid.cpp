/**
 * Copyright (C) 2026 Igalia S.L.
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

#include "WPEViewAndroid.h"

#include "CanvasLayers.h"
#include "Logging.h"
#include "SoftwareFrameDamage.h"
#include "WPEGestureControllerAndroid.h"
#include "WPEScreenAndroid.h"

#include <algorithm>
#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <cmath>
#include <cstring>
#include <memory>
#include <poll.h>
#include <unistd.h>
#include <utility>

// Each view shows its buffers on a layer of its own, made with its first frame in a toplevel with a window, under the
// root of that toplevel. So each buffer is released by the layer that showed it. The view keeps its layer and its last
// buffer until it is destroyed: when the view leaves its toplevel, the layer stays on screen until the view that takes
// its place shows something (see WPEToplevelAndroid), and then goes out of the window with its buffer, which the view
// shows again at once when it joins a toplevel with a window of the same size.
//
// So every view that drew keeps one buffer of the size of its window, and a layer. WebKit keeps that buffer too, for
// snapshots. Before a view shows many pages in turn, a page out of the window needs a way to let it go, under memory
// pressure or beyond a number of pages, and to draw again when it comes back.
struct _WPEViewAndroid {
    WPEView parent;
    WPEToplevelAndroid* toplevel;
    ASurfaceControl* surfaceControl;
    WPEBuffer* frontBuffer;
    SoftwareFrameDamage softwareDamage;
    CanvasLayers* canvasLayers;
    // The toplevel whose root the layer is under: the one the view is in, or the one it left while its layer still
    // shows there. Null while the layer is out of the window.
    WPEToplevelAndroid* layerToplevel;
    WPEScreen* screen;
    gulong screenRefreshRateChangedID;
    bool frameRateDirty;
    // While the first page of the view loads, see wpe_view_android_set_awaits_first_page().
    bool awaitsFirstPage;
};

G_DEFINE_FINAL_TYPE(WPEViewAndroid, wpe_view_android, WPE_TYPE_VIEW)

namespace {

constexpr const char* presentationCopy = "summit-presentation-copy";

// An isolated renderer paints into shared memory. SurfaceFlinger reads
// our copy, so its fence stays here when WebKit releases the SHM buffer.
// The next draw into this slot can be several refreshes later (#477).
struct PresentationCopy {
    AHardwareBuffer* buffer;
    int releaseFence {-1};
    bool submitted {false};
    uint64_t frame {0};

    explicit PresentationCopy(AHardwareBuffer* buffer)
        : buffer(buffer)
    {
    }
    ~PresentationCopy()
    {
        if (releaseFence != -1)
            close(releaseFence);
        AHardwareBuffer_release(buffer);
    }
    PresentationCopy(const PresentationCopy&) = delete;
    PresentationCopy& operator=(const PresentationCopy&) = delete;

    bool ready()
    {
        if (releaseFence == -1)
            return true;
        pollfd fd { releaseFence, POLLIN, 0 };
        if (poll(&fd, 1, 0) != 1 || fd.revents != POLLIN)
            return false;
        close(std::exchange(releaseFence, -1));
        return true;
    }
};

static PresentationCopy* softwareCopy(WPEBuffer* buffer)
{
    return static_cast<PresentationCopy*>(g_object_get_data(G_OBJECT(buffer), presentationCopy));
}

// The callbacks of a transaction hold the view weakly: the view owns the layer that the transaction holds until it
// completes, and a view that WebKit let go has nobody to tell anymore.
struct BufferRenderedCallbackData {
    GWeakRef view;
    WPEBuffer* buffer;
    // What WebKit's AcceleratedBackingStore puts on a frame's buffer as "summit-frame-done": a sender of the frame's
    // "shown" message that works from any thread. Sent from SurfaceFlinger's callback thread when the transaction
    // commits, before the main loop hears of it.
    SummitFrameDone frameDone {};
    // Only canvases changed: WebKit has the sender alone, and the page's buffer was reported when it came.
    bool canvasesOnly {false};
    // The frame replaces another: the main loop hears that it is shown together with the release of the frame before, and
    // is woken once a frame, not twice (BufferReleasedCallbackData::rendered, which owns this).
    bool reportedWithRelease {false};

    BufferRenderedCallbackData(WPEView* view, WPEBuffer* buffer)
        : buffer(static_cast<WPEBuffer*>(g_object_ref(buffer)))
    {
        g_weak_ref_init(&this->view, view);
    }

    ~BufferRenderedCallbackData()
    {
        if (frameDone.data)
            frameDone.unref(frameDone.data);
        g_weak_ref_clear(&view);
        g_object_unref(buffer);
    }

    BufferRenderedCallbackData(const BufferRenderedCallbackData&) = delete;
    BufferRenderedCallbackData& operator=(const BufferRenderedCallbackData&) = delete;
};

struct BufferReleasedCallbackData {
    GWeakRef view;
    WPEBuffer* buffer;
    ASurfaceControl* surfaceControl;
    // Previous-buffer release fence, owned until it is handed over to wpe_buffer_set_release_fence().
    int releaseFence {-1};
    std::vector<CanvasLayers::ReplacedFrame> canvasFrames;
    // The frame that takes the buffer's place, if it is not reported on its own. Its commit callback comes before the
    // transaction completes.
    std::unique_ptr<BufferRenderedCallbackData> rendered;

    // Without a buffer only canvases release theirs.
    BufferReleasedCallbackData(WPEView* view, WPEBuffer* buffer, ASurfaceControl* surfaceControl,
        std::vector<CanvasLayers::ReplacedFrame>&& canvasFrames)
        : buffer(buffer ? static_cast<WPEBuffer*>(g_object_ref(buffer)) : nullptr)
        , surfaceControl(surfaceControl)
        , canvasFrames(std::move(canvasFrames))
    {
        g_weak_ref_init(&this->view, view);
        ASurfaceControl_acquire(surfaceControl);
    }

    ~BufferReleasedCallbackData()
    {
        if (releaseFence != -1)
            close(releaseFence);
        ASurfaceControl_release(surfaceControl);
        g_weak_ref_clear(&view);
        g_clear_object(&buffer);
    }

    BufferReleasedCallbackData(const BufferReleasedCallbackData&) = delete;
    BufferReleasedCallbackData& operator=(const BufferReleasedCallbackData&) = delete;
};

// SUMMIT_TRACE_FRAMES=1: each frame's way through SurfaceFlinger, to find where a stalled page waits.
static bool traceFrames()
{
    static const bool enabled = [] {
        const char* value = getenv("SUMMIT_TRACE_FRAMES");
        return value && !strcmp(value, "1");
    }();
    return enabled;
}

static void wpeViewAndroidOnTransactionCommitted(void* context, ASurfaceTransactionStats* stats)
{
    if (traceFrames())
        Logging::logDebug("frame: committed %p", static_cast<BufferRenderedCallbackData*>(context)->buffer);
    UNUSED_PARAM(stats);
    if (auto& frameDone = static_cast<BufferRenderedCallbackData*>(context)->frameDone; frameDone.data)
        frameDone.send(frameDone.data);
    if (static_cast<BufferRenderedCallbackData*>(context)->reportedWithRelease)
        return;
    if (static_cast<BufferRenderedCallbackData*>(context)->canvasesOnly) {
        // The view and the buffer go on the main thread, as below.
        g_main_context_invoke_full(
            nullptr, G_PRIORITY_DEFAULT, +[](gpointer) -> gboolean { return G_SOURCE_REMOVE; }, context,
            +[](gpointer userData) { delete static_cast<BufferRenderedCallbackData*>(userData); });
        return;
    }
    g_main_context_invoke_full(
        nullptr, G_PRIORITY_DEFAULT,
        +[](gpointer userData) -> gboolean {
            auto* data = static_cast<BufferRenderedCallbackData*>(userData);
            g_autoptr(GObject) view = static_cast<GObject*>(g_weak_ref_get(&data->view));
            if (traceFrames())
                Logging::logDebug("frame: rendered %p (view %p)", data->buffer, view);
            if (view)
                wpe_view_buffer_rendered(WPE_VIEW(view), data->buffer);
            return G_SOURCE_REMOVE;
        },
        context, +[](gpointer userData) { delete static_cast<BufferRenderedCallbackData*>(userData); });
}

static void wpeViewAndroidOnTransactionCompleted(void* context, ASurfaceTransactionStats* stats)
{
    auto* data = static_cast<BufferReleasedCallbackData*>(context);

    // The transaction set the new buffer on the layer, so SurfaceFlinger lists the layer in the stats. Asking for a
    // layer that it does not list aborts the process, so a layer missing from them, which no known case gives, gets
    // the present fence instead: the old buffer is off the screen once the frame of the transaction is presented.
    ASurfaceControl** surfaceControls = nullptr;
    size_t surfaceControlsSize = 0;
    ASurfaceTransactionStats_getASurfaceControls(stats, &surfaceControls, &surfaceControlsSize);
    auto isListed = [&](ASurfaceControl* surfaceControl) {
        return std::find(surfaceControls, surfaceControls + surfaceControlsSize, surfaceControl)
            != surfaceControls + surfaceControlsSize;
    };
    for (auto& frame : data->canvasFrames) {
        frame.setReleaseFence(isListed(frame.layer())
                ? ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, frame.layer())
                : ASurfaceTransactionStats_getPresentFenceFd(stats));
    }
    data->canvasFrames.clear();
    if (!data->buffer) {
        // Nothing to release here.
    } else if (isListed(data->surfaceControl)) {
        data->releaseFence = ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, data->surfaceControl);
        // When SurfaceFlinger latched the frame: frames shown per second, and the refreshes a frame missed.
        if (traceFrames())
            Logging::logDebug("frame: latched %lld", static_cast<long long>(ASurfaceTransactionStats_getLatchTime(stats)));
    } else
        data->releaseFence = ASurfaceTransactionStats_getPresentFenceFd(stats);
    ASurfaceTransactionStats_releaseASurfaceControls(surfaceControls);

    g_main_context_invoke_full(
        nullptr, G_PRIORITY_DEFAULT,
        +[](gpointer userData) -> gboolean {
            auto* data = static_cast<BufferReleasedCallbackData*>(userData);
            if (data->rendered) {
                g_autoptr(GObject) view = static_cast<GObject*>(g_weak_ref_get(&data->view));
                if (view)
                    wpe_view_buffer_rendered(WPE_VIEW(view), data->rendered->buffer);
            }
            if (!data->buffer)
                return G_SOURCE_REMOVE;
            if (WPE_IS_BUFFER_SHM(data->buffer)) {
                if (auto* copy = softwareCopy(data->buffer); copy && copy->submitted) {
                    copy->releaseFence = std::exchange(data->releaseFence, -1);
                    copy->submitted = false;
                }
            } else if (data->releaseFence != -1)
                wpe_buffer_set_release_fence(data->buffer, std::exchange(data->releaseFence, -1));
            g_autoptr(GObject) view = static_cast<GObject*>(g_weak_ref_get(&data->view));
            if (view)
                wpe_view_buffer_released(WPE_VIEW(view), data->buffer);
            return G_SOURCE_REMOVE;
        },
        context, +[](gpointer userData) { delete static_cast<BufferReleasedCallbackData*>(userData); });
}

} // namespace

// The layers of the views go above the color of the root. Android 12 keeps that color in a child layer of the root,
// which it sorts with the layers at the default order, 0, by age, so a layer at 0 that is older than the root, as one
// that comes back to the window under the root of a new window, goes below the color and does not show.
static constexpr int32_t s_layerZOrder = 1;

// Puts the layer under the root of the toplevel, or out of the window when the toplevel is null or has no window.
static void wpeViewAndroidSetLayerParent(
    WPEViewAndroid* view, WPEToplevelAndroid* toplevel, ASurfaceTransaction* transaction)
{
    ASurfaceControl* root = toplevel ? wpe_toplevel_android_get_root_surface_control(toplevel) : nullptr;
    ASurfaceTransaction_reparent(transaction, view->surfaceControl, root);
    if (root)
        ASurfaceTransaction_setZOrder(transaction, view->surfaceControl, s_layerZOrder);
    view->layerToplevel = root ? toplevel : nullptr;
}

// WebKit draws a view at its logical size times the scale, rounded down, and the view has the logical size of its
// toplevel. A last frame of another size, from before the window turned or changed size, would show the page in a
// corner, so it waits out of the window until the view draws again.
static bool wpeViewAndroidLastFrameFits(WPEViewAndroid* view, WPEToplevelAndroid* toplevel)
{
    int width = 0;
    int height = 0;
    wpe_toplevel_get_size(WPE_TOPLEVEL(toplevel), &width, &height);
    double scale = wpe_toplevel_get_scale(WPE_TOPLEVEL(toplevel));
    return view->frontBuffer && scale > 0 && std::abs((wpe_buffer_get_width(view->frontBuffer) / scale) - width) < 1
        && std::abs((wpe_buffer_get_height(view->frontBuffer) / scale) - height) < 1;
}

// Shows the last frame of the view in the toplevel if it fits there, and keeps it out of the window otherwise.
static void wpeViewAndroidShowLastFrame(
    WPEViewAndroid* view, WPEToplevelAndroid* toplevel, ASurfaceTransaction* transaction)
{
    wpeViewAndroidSetLayerParent(
        view, toplevel && wpeViewAndroidLastFrameFits(view, toplevel) ? toplevel : nullptr, transaction);
}

static void wpeViewAndroidDispose(GObject* object)
{
    auto* view = WPE_VIEW_ANDROID(object);
    // WebKit stops listening to the view before it lets it go, so the layer goes at once, and its buffer with it. A
    // layer out of the window, or on its way out in a transaction that is not applied yet, needs no transaction of
    // its own: one applied now would take the layer of a destroyed page off the screen before the page that takes
    // its place shows.
    if (view->surfaceControl) {
        if (view->layerToplevel) {
            ASurfaceTransaction* transaction = ASurfaceTransaction_create();
            ASurfaceTransaction_reparent(transaction, view->surfaceControl, nullptr);
            if (view->canvasLayers && !view->canvasLayers->isEmpty()) {
                ASurfaceTransaction_setOnComplete(transaction,
                    new BufferReleasedCallbackData {
                        WPE_VIEW(view), nullptr, view->surfaceControl, view->canvasLayers->clear(transaction)},
                    wpeViewAndroidOnTransactionCompleted);
            }
            ASurfaceTransaction_apply(transaction);
            ASurfaceTransaction_delete(transaction);
        }
        g_clear_pointer(&view->surfaceControl, ASurfaceControl_release);
    }
    delete std::exchange(view->canvasLayers, nullptr);
    g_clear_object(&view->frontBuffer);
    view->layerToplevel = nullptr;
    g_clear_object(&view->toplevel);
    if (view->screen) {
        g_clear_signal_handler(&view->screenRefreshRateChangedID, view->screen);
        g_clear_object(&view->screen);
    }
    G_OBJECT_CLASS(wpe_view_android_parent_class)->dispose(object);
}

static void wpeViewAndroidToplevelChanged(WPEViewAndroid* view)
{
    WPEToplevel* toplevel = wpe_view_get_toplevel(WPE_VIEW(view));
    auto* toplevelAndroid = WPE_IS_TOPLEVEL_ANDROID(toplevel) ? WPE_TOPLEVEL_ANDROID(toplevel) : nullptr;
    if (view->toplevel == toplevelAndroid)
        return;

    if (view->toplevel)
        wpe_toplevel_android_view_left(view->toplevel, WPE_VIEW(view), view->layerToplevel == view->toplevel);
    g_clear_object(&view->toplevel);

    if (!toplevelAndroid)
        return;
    view->toplevel = WPE_TOPLEVEL_ANDROID(g_object_ref(toplevelAndroid));
    if (!view->surfaceControl)
        return;

    // Back before its layer went: the layer is still on screen.
    if (view->layerToplevel == toplevelAndroid) {
        wpe_toplevel_android_forget_leaving_view(toplevelAndroid, WPE_VIEW(view));
        return;
    }

    // The view shows its last frame at once in the toplevel, where it takes the place of the layer that the view
    // before it left.
    if (view->layerToplevel)
        wpe_toplevel_android_forget_leaving_view(view->layerToplevel, WPE_VIEW(view));
    ASurfaceTransaction* transaction = ASurfaceTransaction_create();
    wpeViewAndroidShowLastFrame(view, toplevelAndroid, transaction);
    if (view->layerToplevel)
        wpe_toplevel_android_remove_leaving_layer(toplevelAndroid, transaction);
    ASurfaceTransaction_apply(transaction);
    ASurfaceTransaction_delete(transaction);
}

// The class closure of the notify signal runs before the handlers connected to it, so the view has its toplevel
// before WebKit renders a frame that it kept for it.
static void wpeViewAndroidNotify(GObject* object, GParamSpec* paramSpec)
{
    if (G_OBJECT_CLASS(wpe_view_android_parent_class)->notify)
        G_OBJECT_CLASS(wpe_view_android_parent_class)->notify(object, paramSpec);

    if (!std::strcmp(paramSpec->name, "toplevel"))
        wpeViewAndroidToplevelChanged(WPE_VIEW_ANDROID(object));
}

static void wpeViewAndroidRefreshRateChanged(WPEViewAndroid* view)
{
    view->frameRateDirty = true;
}

static void wpeViewAndroidEnsureScreenObserver(WPEViewAndroid* view, WPEScreen* screen)
{
    if (view->screen == screen)
        return;

    // A screen lasts as long as its display, which can go while the view still observes its screen.
    if (view->screen) {
        g_clear_signal_handler(&view->screenRefreshRateChangedID, view->screen);
        g_clear_object(&view->screen);
    }

    view->screen = screen ? WPE_SCREEN(g_object_ref(screen)) : nullptr;
    view->frameRateDirty = true;

    if (screen) {
        view->screenRefreshRateChangedID = g_signal_connect_swapped(
            screen, "notify::refresh-rate", G_CALLBACK(wpeViewAndroidRefreshRateChanged), view);
    }
}

// The display's highest rate while the page animates (WPEDisplay.java); SurfaceFlinger lowers the display again
// when nothing changes.
static float wpeViewAndroidPreferredFrameRate(WPEScreen* screen)
{
    if (!screen)
        return 0;
    guint32 preferred = WPE_IS_SCREEN_ANDROID(screen) ? wpe_screen_android_get_preferred_frame_rate(screen) : 0;
    return (preferred ? preferred : wpe_screen_get_refresh_rate(screen)) / 1000.0F;
}

static void wpeViewAndroidUpdateFrameRate(WPEViewAndroid* view, ASurfaceTransaction* transaction, WPEScreen* screen)
{
    if (!screen || !view->frameRateDirty)
        return;

    float refreshRateHz = wpeViewAndroidPreferredFrameRate(screen);
    if (refreshRateHz <= 0.0F)
        return;

    ASurfaceTransaction_setFrameRate(
        transaction, view->surfaceControl, refreshRateHz, ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT);
    view->frameRateDirty = false;
}

// A frame of a view that has no layer yet, in a toplevel with no window, goes nowhere, and neither does one drawn
// while the first page of the view loads. WebKit hears at once that it was shown and released, so that it draws the
// next one, and waits for the frame to be drawn before it draws into the buffer again.
static void wpeViewAndroidDropFrame(WPEView* view, WPEBuffer* buffer)
{
    WPE_VIEW_ANDROID(view)->softwareDamage.invalidate();
    struct DroppedFrame {
        WPEView* view;
        WPEBuffer* buffer;
        int renderingFence;
    };
    auto* frame = new DroppedFrame {static_cast<WPEView*>(g_object_ref(view)),
        static_cast<WPEBuffer*>(g_object_ref(buffer)), wpe_buffer_take_rendering_fence(buffer)};
    g_idle_add_full(
        G_PRIORITY_DEFAULT,
        +[](gpointer userData) -> gboolean {
            auto* frame = static_cast<DroppedFrame*>(userData);
            wpe_view_buffer_rendered(frame->view, frame->buffer);
            if (frame->renderingFence != -1) {
                wpe_buffer_set_release_fence(frame->buffer, frame->renderingFence);
                frame->renderingFence = -1;
            }
            wpe_view_buffer_released(frame->view, frame->buffer);
            return G_SOURCE_REMOVE;
        },
        frame,
        +[](gpointer userData) {
            auto* frame = static_cast<DroppedFrame*>(userData);
            if (frame->renderingFence != -1)
                close(frame->renderingFence);
            g_object_unref(frame->view);
            g_object_unref(frame->buffer);
            delete frame;
        });
}

static AHardwareBuffer* copySoftwareFrame(WPEBufferSHM* image, SoftwareFrameDamage& history,
    const WPERectangle* damage, guint nDamageRects)
{
    auto start = traceFrames() ? g_get_monotonic_time() : 0;
    auto* buffer = WPE_BUFFER(image);
    int w = wpe_buffer_get_width(buffer), h = wpe_buffer_get_height(buffer);
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || wpe_buffer_shm_get_format(image) != WPE_PIXEL_FORMAT_ARGB8888)
        return nullptr;
    const size_t rowBytes = static_cast<size_t>(w) * 4;
    size_t stride = wpe_buffer_shm_get_stride(image);
    gsize length = 0;
    auto* bytes = static_cast<const uint8_t*>(g_bytes_get_data(wpe_buffer_shm_get_data(image), &length));
    if (!bytes || stride < rowBytes || length / stride < static_cast<size_t>(h))
        return nullptr;
    AHardwareBuffer_Desc desc {};
    desc.width = w;
    desc.height = h;
    desc.layers = 1;
    desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
    desc.usage = AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
    auto* copy = softwareCopy(buffer);
    if (copy && copy->submitted)
        return nullptr;
    // Poll only at reuse. If the display still owns the pixels or the
    // fence failed, retire the copy without waiting on the UI thread.
    if (copy && !copy->ready()) {
        g_object_set_data(G_OBJECT(buffer), presentationCopy, nullptr);
        copy = nullptr;
    }
    auto* target = copy ? copy->buffer : nullptr;
    bool reused = copy;
    if (!target) {
        desc.usage |= AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
        if (AHardwareBuffer_allocate(&desc, &target)) {
            desc.usage &= ~AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
            if (AHardwareBuffer_allocate(&desc, &target))
                return nullptr;
        }
        copy = new PresentationCopy(target);
        g_object_set_data_full(G_OBJECT(buffer), presentationCopy, copy, [](gpointer value) {
            delete static_cast<PresentationCopy*>(value);
        });
    }
    static const bool useDamage = g_strcmp0(g_getenv("SUMMIT_SOFTWARE_FRAME_DAMAGE"), "0") != 0;
    history.record(w, h, damage, nDamageRects);
    auto bounds = history.since(useDamage ? copy->frame : 0);
    ARect rect { bounds.left, bounds.top, bounds.right, bounds.bottom };
    AHardwareBuffer_describe(target, &desc);
    void* address = nullptr;
    if (desc.stride < desc.width) {
        g_object_set_data(G_OBJECT(buffer), presentationCopy, nullptr);
        return nullptr;
    }
    // A driver that rejects a partial lock can still take the whole frame.
    const bool partial = rect.right - rect.left != w || rect.bottom - rect.top != h;
    auto lock = [&](const ARect* area) {
        return AHardwareBuffer_lock(target, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, area, &address);
    };
    int result = lock(partial ? &rect : nullptr);
    if (result && partial) {
        rect = { 0, 0, w, h };
        result = lock(nullptr);
    }
    if (result) {
        g_object_set_data(G_OBJECT(buffer), presentationCopy, nullptr);
        return nullptr;
    }
    auto locked = start ? g_get_monotonic_time() : 0;
    const size_t end = static_cast<size_t>(rect.right) * 4;
    for (int y = rect.top; y < rect.bottom; ++y) {
        uint8_t* out = static_cast<uint8_t*>(address) + size_t(y) * desc.stride * 4;
        const uint8_t* in = bytes + y * stride;
        // Convert four BGRA pixels together. Each row can have its own padding.
        using Pixels = uint8_t __attribute__((ext_vector_type(16)));
        size_t x = static_cast<size_t>(rect.left) * 4;
        for (; x + sizeof(Pixels) <= end; x += sizeof(Pixels)) {
            Pixels v;
            std::memcpy(&v, in + x, sizeof(v));
            v = __builtin_shufflevector(v, v, 2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15);
            std::memcpy(out + x, &v, sizeof(v));
        }
        for (; x < end; x += 4) {
            out[x] = in[x + 2];
            out[x + 1] = in[x + 1];
            out[x + 2] = in[x];
            out[x + 3] = in[x + 3];
        }
    }
    auto copied = start ? g_get_monotonic_time() : 0;
    if (AHardwareBuffer_unlock(target, nullptr)) {
        g_object_set_data(G_OBJECT(buffer), presentationCopy, nullptr);
        return nullptr;
    }
    copy->frame = history.frame;
    copy->submitted = true;
    if (start)
        Logging::logDebug("frame: software %dx%d %s lock %" G_GINT64_FORMAT " copy %" G_GINT64_FORMAT " unlock %" G_GINT64_FORMAT " us area %dx%d",
            w, h, reused ? "cached" : "new", locked - start, copied - locked, g_get_monotonic_time() - copied,
            rect.right - rect.left, rect.bottom - rect.top);
    return target;
}

// New frames of canvases under the page that is shown.
// No canvas shows outside of its page: the crop of the view's layer holds for the layers below too. The buffer's size is
// the renderer's word, so the view bounds it.
static void wpeViewAndroidCropToPage(WPEViewAndroid* viewAndroid, WPEBuffer* buffer, ASurfaceTransaction* transaction)
{
    auto* view = WPE_VIEW(viewAndroid);
    const double scale = wpe_view_get_scale(view);
    ASurfaceTransaction_setCrop(transaction, viewAndroid->surfaceControl,
        ARect {0, 0, std::min(wpe_buffer_get_width(buffer), static_cast<int>(std::ceil(wpe_view_get_width(view) * scale))),
            std::min(wpe_buffer_get_height(buffer), static_cast<int>(std::ceil(wpe_view_get_height(view) * scale)))});
}

static void wpeViewAndroidRenderCanvases(WPEView* view, const SummitDirectCanvases& canvases)
{
    auto* viewAndroid = WPE_VIEW_ANDROID(view);
    ASurfaceTransaction* transaction = ASurfaceTransaction_create();
    if (!viewAndroid->canvasLayers)
        viewAndroid->canvasLayers = new CanvasLayers;
    wpeViewAndroidCropToPage(viewAndroid, viewAndroid->frontBuffer, transaction);
    auto replaced = viewAndroid->canvasLayers->update(&canvases, viewAndroid->surfaceControl,
        wpeViewAndroidPreferredFrameRate(wpe_view_get_screen(view)), transaction);

    auto* renderedData = new BufferRenderedCallbackData {view, viewAndroid->frontBuffer};
    canvases.canvasesOnly->ref(canvases.canvasesOnly->data);
    renderedData->frameDone = *canvases.canvasesOnly;
    renderedData->canvasesOnly = true;
    ASurfaceTransaction_setOnCommit(transaction, renderedData, wpeViewAndroidOnTransactionCommitted);
    if (!replaced.empty()) {
        ASurfaceTransaction_setOnComplete(transaction,
            new BufferReleasedCallbackData {view, nullptr, viewAndroid->surfaceControl, std::move(replaced)},
            wpeViewAndroidOnTransactionCompleted);
    }
    ASurfaceTransaction_apply(transaction);
    ASurfaceTransaction_delete(transaction);
}

static gboolean wpeViewAndroidRenderBuffer(
    WPEView* view, WPEBuffer* buffer, const WPERectangle* damage, guint nDamageRects, GError**)
{
    auto* viewAndroid = WPE_VIEW_ANDROID(view);
    const auto* canvases = static_cast<SummitDirectCanvases*>(g_object_get_data(G_OBJECT(buffer), CanvasLayers::dataName));
    const SummitFrameDone* canvasesOnly = canvases ? canvases->canvasesOnly : nullptr;
    if (canvasesOnly && viewAndroid->surfaceControl && viewAndroid->frontBuffer == buffer) {
        wpeViewAndroidRenderCanvases(view, *canvases);
        return TRUE;
    }
    // Otherwise the page's own frame was dropped, and it is shown with its canvases now. WebKit heard of that buffer
    // already, so a second report would be one too many.
    if (canvasesOnly)
        damage = nullptr;
    auto dropFrame = [&] {
        if (canvasesOnly)
            canvasesOnly->send(canvasesOnly->data);
        else
            wpeViewAndroidDropFrame(view, buffer);
        return TRUE;
    };
    if (traceFrames())
        Logging::logDebug("frame: render %p awaitsFirstPage %d layer %p", buffer, viewAndroid->awaitsFirstPage, viewAndroid->surfaceControl);
    if (viewAndroid->awaitsFirstPage)
        return dropFrame();

    WPEToplevelAndroid* toplevel = viewAndroid->toplevel;
    ASurfaceControl* root = toplevel ? wpe_toplevel_android_get_root_surface_control(toplevel) : nullptr;
    bool newLayer = !viewAndroid->surfaceControl && root;
    if (newLayer) {
        viewAndroid->surfaceControl = ASurfaceControl_create(root, "WPEWebLayer");
        if (!viewAndroid->surfaceControl)
            Logging::logError("WPEViewAndroid: cannot create the layer of the view");
        else
            viewAndroid->layerToplevel = toplevel;
        viewAndroid->frameRateDirty = true;
    }
    if (!viewAndroid->surfaceControl)
        return dropFrame();

    bool shared = WPE_IS_BUFFER_SHM(buffer);
    if (!shared && viewAndroid->softwareDamage.width)
        viewAndroid->softwareDamage.invalidate();
    AHardwareBuffer* hardwareBuffer = shared
        ? copySoftwareFrame(WPE_BUFFER_SHM(buffer), viewAndroid->softwareDamage, damage, nDamageRects)
        : wpe_buffer_android_get_hardware_buffer(WPE_BUFFER_ANDROID(buffer));
    if (!hardwareBuffer)
        return dropFrame();
    int fenceFD = wpe_buffer_take_rendering_fence(buffer);
    WPEBuffer* previousFrontBuffer
        = viewAndroid->frontBuffer ? WPE_BUFFER(g_object_ref(viewAndroid->frontBuffer)) : nullptr;
    g_set_object(&viewAndroid->frontBuffer, buffer);
    WPEScreen* screen = wpe_view_get_screen(view);
    wpeViewAndroidEnsureScreenObserver(viewAndroid, screen);

    ASurfaceTransaction* transaction = ASurfaceTransaction_create();
    if (newLayer)
        ASurfaceTransaction_setZOrder(transaction, viewAndroid->surfaceControl, s_layerZOrder);
    ASurfaceTransaction_setBuffer(transaction, viewAndroid->surfaceControl, hardwareBuffer, fenceFD);
    std::vector<CanvasLayers::ReplacedFrame> replacedCanvasFrames;
    if (canvases || viewAndroid->canvasLayers) {
        if (!viewAndroid->canvasLayers)
            viewAndroid->canvasLayers = new CanvasLayers;
        wpeViewAndroidCropToPage(viewAndroid, buffer, transaction);
        replacedCanvasFrames = viewAndroid->canvasLayers->update(
            canvases, viewAndroid->surfaceControl, wpeViewAndroidPreferredFrameRate(screen), transaction);
    }
    wpeViewAndroidUpdateFrameRate(viewAndroid, transaction, screen);

    auto* renderedData = new BufferRenderedCallbackData {view, buffer};
    renderedData->canvasesOnly = canvasesOnly;
    if (const auto* frameDone = canvasesOnly
            ? canvasesOnly
            : static_cast<SummitFrameDone*>(g_object_get_data(G_OBJECT(buffer), "summit-frame-done"))) {
        frameDone->ref(frameDone->data);
        renderedData->frameDone = *frameDone;
    }
    ASurfaceTransaction_setOnCommit(transaction, renderedData, wpeViewAndroidOnTransactionCommitted);

    if (previousFrontBuffer || !replacedCanvasFrames.empty()) {
        auto* releasedData = new BufferReleasedCallbackData {
            view, previousFrontBuffer, viewAndroid->surfaceControl, std::move(replacedCanvasFrames)};
        // The next frame is drawn when the page's process hears of this one, from the commit callback. Without that sender
        // it is the main loop's report that says so, which cannot wait.
        if (renderedData->frameDone.data && !renderedData->canvasesOnly) {
            renderedData->reportedWithRelease = true;
            releasedData->rendered.reset(renderedData);
        }
        ASurfaceTransaction_setOnComplete(transaction, releasedData, wpeViewAndroidOnTransactionCompleted);
    }

    // A layer that waited out of the window, with a last frame of another size, comes back with the first frame that
    // fits, which WebKit draws once it has the new size. The frame takes the place of the layer that the view before
    // this one left in the toplevel, in the same transaction, so that the toplevel shows neither the old page nor its
    // background in between.
    if (root && viewAndroid->layerToplevel != toplevel && wpeViewAndroidLastFrameFits(viewAndroid, toplevel))
        wpeViewAndroidSetLayerParent(viewAndroid, toplevel, transaction);
    if (root && viewAndroid->layerToplevel == toplevel)
        wpe_toplevel_android_remove_leaving_layer(toplevel, transaction);

    if (traceFrames())
        Logging::logDebug("frame: apply %p previous %s", buffer, previousFrontBuffer ? "yes" : "no");
    ASurfaceTransaction_apply(transaction);
    ASurfaceTransaction_delete(transaction);
    g_clear_object(&previousFrontBuffer);

    return TRUE;
}

static gboolean wpeViewAndroidCanBeMapped(WPEView* view)
{
    auto* toplevel = WPE_TOPLEVEL_ANDROID(wpe_view_get_toplevel(view));
    return toplevel && wpe_toplevel_android_get_window(toplevel) != nullptr;
}

static void wpe_view_android_class_init(WPEViewAndroidClass* klass)
{
    GObjectClass* objectClass = G_OBJECT_CLASS(klass);
    objectClass->dispose = wpeViewAndroidDispose;
    objectClass->notify = wpeViewAndroidNotify;

    WPEViewClass* viewClass = WPE_VIEW_CLASS(klass);
    viewClass->render_buffer = wpeViewAndroidRenderBuffer;
    viewClass->can_be_mapped = wpeViewAndroidCanBeMapped;
}

static void wpe_view_android_init(WPEViewAndroid* view)
{
    // Taps and drags as Android finds them, also on pages that cancel touchmove.
    g_autoptr(WPEGestureController) gestureController = wpe_gesture_controller_android_new();
    wpe_view_set_gesture_controller(WPE_VIEW(view), gestureController);
}

WPEView* wpe_view_android_new(WPEDisplay* display)
{
    g_return_val_if_fail(WPE_IS_DISPLAY(display), nullptr);
    return WPE_VIEW(g_object_new(WPE_TYPE_VIEW_ANDROID, "display", display, nullptr));
}

// While the first page of a view loads, the view has nothing of its own to show, but WebKit draws a frame for it
// when it gets its size, as for a tab that a browser shows once its page has started to load. Nothing is painted in
// that frame, so it would show black until the page comes. The frames of a view that waits for its first page are
// not shown, and the toplevel keeps showing its background color meanwhile. This can go once WebKit paints its
// background color in a frame that has nothing else.
void wpe_view_android_set_awaits_first_page(WPEView* view, gboolean awaitsFirstPage)
{
    g_return_if_fail(WPE_IS_VIEW_ANDROID(view));
    WPE_VIEW_ANDROID(view)->awaitsFirstPage = awaitsFirstPage;
}

// Shows the layer of a view in the toplevel under its new root, or takes it out of the window when the toplevel loses
// its window. The layer keeps its buffer, so that the view shows its last frame again at once in the next window.
void wpe_view_android_move_layer(WPEView* view, WPEToplevelAndroid* toplevel, ASurfaceTransaction* transaction)
{
    g_return_if_fail(WPE_IS_VIEW_ANDROID(view));
    auto* viewAndroid = WPE_VIEW_ANDROID(view);
    if (viewAndroid->surfaceControl)
        wpeViewAndroidShowLastFrame(viewAndroid, toplevel, transaction);
}

// Takes the layer that a view left in the toplevel out of the window, unless the view has moved it since.
void wpe_view_android_hide_layer(WPEView* view, WPEToplevelAndroid* toplevel, ASurfaceTransaction* transaction)
{
    g_return_if_fail(WPE_IS_VIEW_ANDROID(view));
    auto* viewAndroid = WPE_VIEW_ANDROID(view);
    if (viewAndroid->surfaceControl && viewAndroid->layerToplevel == toplevel)
        wpeViewAndroidSetLayerParent(viewAndroid, nullptr, transaction);
}
