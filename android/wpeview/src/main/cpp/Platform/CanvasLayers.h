/**
 * Copyright (C) 2026 Summit contributors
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

#include <android/surface_control.h>
#include <cstddef>
#include <cstdint>
#include <vector>

// The WebGL frames of an isolated renderer, which cannot hold hardware buffers: the GPU process sends them to the UI
// process, and the page has holes where they show (docs/android.md, "WebGL frames shown without the renderer"). Each
// canvas is a layer below the page's own, a child of it with a negative order, over a layer with what the page painted
// under the canvas.

// The sender of a frame's "shown" message: WebKit's AcceleratedBackingStore.cpp declares the same layout.
struct SummitFrameDone {
    void (*ref)(void*);
    void (*unref)(void*);
    void (*send)(void*);
    void* data;
};

// What the page's buffer carries as "summit-direct-canvases" while the view renders it. WebKit's
// DirectCanvasSceneSummit.h declares the same layout.
struct SummitDirectCanvas {
    uint64_t id;
    void* frame;
    AHardwareBuffer* buffer; // Its first row is the canvas's last.
    int width;
    int height;
    bool isOpaque;
    int x;
    int y;
    int displayWidth;
    int displayHeight;
    AHardwareBuffer* backdrop; // Null: nothing under the canvas.
    uint64_t backdropSerial;
};
struct SummitDirectCanvases {
    uint32_t structSize;
    uint32_t count;
    const SummitDirectCanvas* canvases; // From back to front.
    void (*refFrame)(void*);
    void (*unrefFrame)(void*);
    int (*duplicateDrawFence)(void*);
    void (*setReleaseFence)(void*, int);
    // Not null: the page's buffer is the one shown, only canvases changed.
    const SummitFrameDone* canvasesOnly;
};

class CanvasLayers {
public:
    static constexpr const char* dataName = "summit-direct-canvases";

    // A frame that a transaction takes off the screen, with the layer that showed it. It goes back once the
    // transaction completes, on SurfaceFlinger's callback thread.
    class ReplacedFrame {
    public:
        ReplacedFrame(ASurfaceControl* layer, void* frame, void (*unref)(void*), void (*setReleaseFence)(void*, int));
        ReplacedFrame(ReplacedFrame&&) noexcept;
        ReplacedFrame(const ReplacedFrame&) = delete;
        ReplacedFrame& operator=(const ReplacedFrame&) = delete;
        ReplacedFrame& operator=(ReplacedFrame&&) = delete;
        ~ReplacedFrame();

        ASurfaceControl* layer() const { return m_layer; }
        void setReleaseFence(int fence); // Takes the fence.

    private:
        ASurfaceControl* m_layer;
        void* m_frame;
        void (*m_unref)(void*);
        void (*m_setReleaseFence)(void*, int);
    };

    CanvasLayers() = default;
    CanvasLayers(const CanvasLayers&) = delete;
    CanvasLayers& operator=(const CanvasLayers&) = delete;
    ~CanvasLayers() { clear(nullptr); }

    bool isEmpty() const { return m_layers.empty(); }

    // Shows these canvases below the page's layer, and no others. Null: none.
    std::vector<ReplacedFrame> update(
        const SummitDirectCanvases* canvases, ASurfaceControl* page, float frameRate, ASurfaceTransaction* transaction);
    // Takes all canvases away, at once without a transaction.
    std::vector<ReplacedFrame> clear(ASurfaceTransaction* transaction);

private:
    struct Layer {
        uint64_t id {0};
        ASurfaceControl* canvas {nullptr};
        ASurfaceControl* backdrop {nullptr};
        void* frame {nullptr};
        uint64_t backdropSerial {0};
        void (*unrefFrame)(void*) {nullptr};
        void (*setReleaseFence)(void*, int) {nullptr};
    };
    static ReplacedFrame remove(Layer& layer, ASurfaceTransaction* transaction);

    std::vector<Layer> m_layers;
};
