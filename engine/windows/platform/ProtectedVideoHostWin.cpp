/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "config.h"
#include "ProtectedVideoHostWin.h"

#include <cmath>
#include <dcomp.h>
#include <wrl/client.h>
#include <wtf/TZoneMallocInlines.h>

using Microsoft::WRL::ComPtr;

namespace WebKit {

WTF_MAKE_TZONE_ALLOCATED_IMPL(ProtectedVideoHostWin);

struct ProtectedVideoHostWin::State {
    WTF_DEPRECATED_MAKE_STRUCT_FAST_ALLOCATED(State);

    struct Video {
        uint64_t id;
        ComPtr<IDCompositionVisual2> visual;
    };

    // A visual with the surface that a handle names. The handle comes from
    // another process: one that names no surface gives nothing.
    ComPtr<IDCompositionVisual2> visual(const Win32Handle& handle)
    {
        ComPtr<IUnknown> surface;
        ComPtr<IDCompositionVisual2> visual;
        if (!handle || FAILED(device->CreateSurfaceFromHandle(handle.get(), &surface)) || !surface
            || FAILED(device->CreateVisual(&visual)) || FAILED(visual->SetContent(surface.Get())))
            return nullptr;
        return visual;
    }

    ComPtr<IDCompositionDesktopDevice> device;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual2> root;
    ComPtr<IDCompositionVisual2> page;
    Vector<Video> videos;
};

ProtectedVideoHostWin::ProtectedVideoHostWin(std::unique_ptr<State>&& state)
    : m_state(WTF::move(state))
{
}

ProtectedVideoHostWin::~ProtectedVideoHostWin()
{
    m_state->target->SetRoot(nullptr);
    m_state->device->Commit();
}

std::unique_ptr<ProtectedVideoHostWin> ProtectedVideoHostWin::create(HWND window)
{
    using CreateDevice = HRESULT(WINAPI*)(IUnknown*, REFIID, void**);
    static auto createDevice = [] {
        auto library = LoadLibraryExW(L"dcomp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return library ? reinterpret_cast<CreateDevice>(GetProcAddress(library, "DCompositionCreateDevice2")) : nullptr;
    }();
    if (!window || !createDevice)
        return nullptr;
    auto state = makeUnique<State>();
    if (FAILED(createDevice(nullptr, IID_PPV_ARGS(&state->device)))
        || FAILED(state->device->CreateTargetForHwnd(window, TRUE, &state->target))
        || FAILED(state->device->CreateVisual(&state->root))
        || FAILED(state->target->SetRoot(state->root.Get())))
        return nullptr;
    return std::unique_ptr<ProtectedVideoHostWin>(new ProtectedVideoHostWin(WTF::move(state)));
}

bool ProtectedVideoHostWin::update(ProtectedFrameWin&& frame)
{
    auto& state = *m_state;
    if (frame.surface) {
        auto page = state.visual(*frame.surface);
        if (!page)
            return false;
        if (state.page)
            state.root->RemoveVisual(state.page.Get());
        state.page = WTF::move(page);
        // "Behind none of the others", so in front of them all.
        state.root->AddVisual(state.page.Get(), FALSE, nullptr);
    }

    state.videos.removeAllMatching([&](auto& video) {
        if (frame.videos.containsIf([&](auto& other) { return other.id == video.id; }))
            return false;
        state.root->RemoveVisual(video.visual.Get());
        return true;
    });
    for (auto& changes : frame.videos) {
        auto index = state.videos.findIf([&](auto& video) { return video.id == changes.id; });
        if (index == notFound) {
            auto visual = changes.surface ? state.visual(*changes.surface) : nullptr;
            if (!visual)
                continue;
            // Directly under the page. Without one yet, "in front of
            // none" is under all others.
            state.root->AddVisual(visual.Get(), state.page ? FALSE : TRUE, state.page.Get());
            index = state.videos.size();
            state.videos.append({ changes.id, WTF::move(visual) });
        }
        if (changes.size.isEmpty() || !std::isfinite(changes.rect.x()) || !std::isfinite(changes.rect.y())
            || !std::isfinite(changes.rect.width()) || !std::isfinite(changes.rect.height()))
            continue;
        D2D_MATRIX_3X2_F matrix { };
        matrix._11 = changes.rect.width() / changes.size.width();
        matrix._22 = changes.rect.height() / changes.size.height();
        matrix._31 = changes.rect.x();
        matrix._32 = changes.rect.y();
        state.videos[index].visual->SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE_LINEAR);
        state.videos[index].visual->SetTransform(matrix);
    }
    return SUCCEEDED(state.device->Commit());
}

} // namespace WebKit
