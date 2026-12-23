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

#include "CanvasLayers.h"

#include "Logging.h"

#include <algorithm>
#include <android/native_window.h>
#include <unistd.h>
#include <utility>

CanvasLayers::ReplacedFrame::ReplacedFrame(
    ASurfaceControl* layer, void* frame, void (*unref)(void*), void (*setReleaseFence)(void*, int))
    : m_layer(layer)
    , m_frame(frame)
    , m_unref(unref)
    , m_setReleaseFence(setReleaseFence)
{
    ASurfaceControl_acquire(layer);
}

CanvasLayers::ReplacedFrame::ReplacedFrame(ReplacedFrame&& other) noexcept
    : m_layer(std::exchange(other.m_layer, nullptr))
    , m_frame(std::exchange(other.m_frame, nullptr))
    , m_unref(other.m_unref)
    , m_setReleaseFence(other.m_setReleaseFence)
{
}

CanvasLayers::ReplacedFrame::~ReplacedFrame()
{
    if (m_frame)
        m_unref(m_frame);
    if (m_layer)
        ASurfaceControl_release(m_layer);
}

void CanvasLayers::ReplacedFrame::setReleaseFence(int fence)
{
    if (fence == -1)
        return;
    if (m_frame)
        m_setReleaseFence(m_frame, fence);
    else
        close(fence);
}

CanvasLayers::ReplacedFrame CanvasLayers::remove(Layer& layer, ASurfaceTransaction* transaction)
{
    ReplacedFrame replaced(layer.canvas, layer.frame, layer.unrefFrame, layer.setReleaseFence);
    for (auto* surfaceControl : {layer.canvas, layer.backdrop}) {
        if (!surfaceControl)
            continue;
        if (transaction)
            ASurfaceTransaction_reparent(transaction, surfaceControl, nullptr);
        ASurfaceControl_release(surfaceControl);
    }
    return replaced;
}

// ASurfaceTransaction_setGeometry() cuts a target that starts above or left of its parent to what is inside, and scales
// the whole source into that: a canvas scrolled half out of the page was squeezed.
static void setGeometry(ASurfaceTransaction* transaction, ASurfaceControl* surfaceControl, int32_t width,
    int32_t height, const SummitDirectCanvas& canvas, int32_t transform)
{
    ASurfaceTransaction_setCrop(transaction, surfaceControl, ARect {0, 0, width, height});
    ASurfaceTransaction_setBufferTransform(transaction, surfaceControl, transform);
    ASurfaceTransaction_setPosition(transaction, surfaceControl, canvas.x, canvas.y);
    ASurfaceTransaction_setScale(transaction, surfaceControl, static_cast<float>(canvas.displayWidth) / width,
        static_cast<float>(canvas.displayHeight) / height);
}

std::vector<CanvasLayers::ReplacedFrame> CanvasLayers::clear(ASurfaceTransaction* transaction)
{
    std::vector<ReplacedFrame> replaced;
    for (auto& layer : m_layers)
        replaced.push_back(remove(layer, transaction));
    m_layers.clear();
    return replaced;
}

std::vector<CanvasLayers::ReplacedFrame> CanvasLayers::update(
    const SummitDirectCanvases* canvases, ASurfaceControl* page, float frameRate, ASurfaceTransaction* transaction)
{
    if (!canvases || canvases->structSize != sizeof(SummitDirectCanvases))
        return clear(transaction);

    std::vector<ReplacedFrame> replaced;
    std::vector<Layer> previous = std::exchange(m_layers, {});
    const auto count = static_cast<int32_t>(canvases->count);
    for (int32_t i = 0; i < count; ++i) {
        const auto& canvas = canvases->canvases[i];
        auto found = std::find_if(
            previous.begin(), previous.end(), [&canvas](const Layer& layer) { return layer.id == canvas.id; });
        Layer layer;
        if (found != previous.end()) {
            layer = *found;
            previous.erase(found);
        } else {
            layer.id = canvas.id;
            layer.canvas = ASurfaceControl_create(page, "SummitCanvas");
            if (!layer.canvas) {
                Logging::logError("CanvasLayers: cannot create the layer of a canvas");
                continue;
            }
            if (frameRate > 0) {
                ASurfaceTransaction_setFrameRate(
                    transaction, layer.canvas, frameRate, ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT);
            }
        }

        ASurfaceTransaction_setZOrder(transaction, layer.canvas, (2 * (i - count)) + 1);
        // GL draws from the bottom up.
        setGeometry(transaction, layer.canvas, canvas.width, canvas.height, canvas,
            ANATIVEWINDOW_TRANSFORM_MIRROR_VERTICAL);
        ASurfaceTransaction_setBufferTransparency(transaction, layer.canvas,
            canvas.isOpaque ? ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE
                            : ASURFACE_TRANSACTION_TRANSPARENCY_TRANSLUCENT);
        if (layer.frame != canvas.frame) {
            if (layer.frame)
                replaced.emplace_back(layer.canvas, layer.frame, layer.unrefFrame, layer.setReleaseFence);
            canvases->refFrame(canvas.frame);
            layer.frame = canvas.frame;
            layer.unrefFrame = canvases->unrefFrame;
            layer.setReleaseFence = canvases->setReleaseFence;
            ASurfaceTransaction_setBuffer(
                transaction, layer.canvas, canvas.buffer, canvases->duplicateDrawFence(canvas.frame));
        }

        if (canvas.backdrop) {
            const bool isNew = !layer.backdrop;
            if (isNew)
                layer.backdrop = ASurfaceControl_create(page, "SummitCanvasBackdrop");
            if (layer.backdrop) {
                AHardwareBuffer_Desc desc {};
                AHardwareBuffer_describe(canvas.backdrop, &desc);
                ASurfaceTransaction_setZOrder(transaction, layer.backdrop, 2 * (i - count));
                setGeometry(transaction, layer.backdrop, static_cast<int32_t>(desc.width),
                    static_cast<int32_t>(desc.height), canvas, ANATIVEWINDOW_TRANSFORM_IDENTITY);
                if (isNew || layer.backdropSerial != canvas.backdropSerial)
                    ASurfaceTransaction_setBuffer(transaction, layer.backdrop, canvas.backdrop, -1);
                layer.backdropSerial = canvas.backdropSerial;
            }
        } else if (layer.backdrop) {
            ASurfaceTransaction_reparent(transaction, layer.backdrop, nullptr);
            ASurfaceControl_release(std::exchange(layer.backdrop, nullptr));
        }
        m_layers.push_back(layer);
    }
    for (auto& layer : previous)
        replaced.push_back(remove(layer, transaction));
    return replaced;
}
