/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// List the adapters available to D3D11, including headless and software
// devices. An advertised configuration still needs to decode a real clip.
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdio>
#include <string>

using Microsoft::WRL::ComPtr;

static std::string utf8(const wchar_t* text)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (!n)
        return {};
    std::string result(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), n, nullptr, nullptr);
    result.pop_back();
    return result;
}

static void configurations(ID3D11VideoDevice& video)
{
    struct Format {
        const char* name;
        GUID profile;
        DXGI_FORMAT format;
    };
    const Format formats[] = {
        { "H.264", D3D11_DECODER_PROFILE_H264_VLD_NOFGT, DXGI_FORMAT_NV12 },
        { "HEVC Main", D3D11_DECODER_PROFILE_HEVC_VLD_MAIN, DXGI_FORMAT_NV12 },
        { "HEVC Main 10", D3D11_DECODER_PROFILE_HEVC_VLD_MAIN10, DXGI_FORMAT_P010 },
        { "VP9 profile 0", D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0, DXGI_FORMAT_NV12 },
        { "AV1 profile 0", D3D11_DECODER_PROFILE_AV1_VLD_PROFILE0, DXGI_FORMAT_NV12 }
    };
    for (const auto& format : formats) {
        BOOL supported = FALSE;
        HRESULT result = video.CheckVideoDecoderFormat(&format.profile, format.format, &supported);
        std::printf("  %s %s", format.name, format.format == DXGI_FORMAT_NV12 ? "NV12" : "P010");
        if (FAILED(result))
            std::printf(" format query failed (0x%08lx)", static_cast<unsigned long>(result));
        else if (!supported)
            std::printf(" unsupported");
        else {
            for (UINT factor : { 1u, 2u }) {
                D3D11_VIDEO_DECODER_DESC desc { format.profile, 1920 * factor, 1080 * factor, format.format };
                UINT count = 0;
                result = video.GetVideoDecoderConfigCount(&desc, &count);
                std::printf(" %ux%u", desc.SampleWidth, desc.SampleHeight);
                if (FAILED(result))
                    std::printf(" query failed (0x%08lx)", static_cast<unsigned long>(result));
                else
                    std::printf(" configs=%u", count);
            }
        }
        std::puts("");
    }
}

static HRESULT outputs(IDXGIAdapter1& adapter)
{
    for (UINT i = 0; ; ++i) {
        ComPtr<IDXGIOutput> output;
        HRESULT result = adapter.EnumOutputs(i, &output);
        if (result == DXGI_ERROR_NOT_FOUND) {
            if (!i)
                std::puts("  No outputs");
            return S_OK;
        }
        if (FAILED(result))
            return result;
        DXGI_OUTPUT_DESC desc {};
        result = output->GetDesc(&desc);
        if (FAILED(result))
            return result;
        std::printf("  %s", utf8(desc.DeviceName).c_str());
        if (!desc.AttachedToDesktop) {
            std::puts(" detached");
            continue;
        }
        auto& rect = desc.DesktopCoordinates;
        std::printf(" attached %ldx%ld", rect.right - rect.left, rect.bottom - rect.top);
        // GetScaleFactorForMonitor can still say 100% after switching to
        // 125%. Query the DPI a new Summit window would get on this output.
        HWND probe = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", nullptr, WS_POPUP,
            rect.left + 1, rect.top + 1, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        UINT dpi = 0;
        if (probe) {
            if (MonitorFromWindow(probe, MONITOR_DEFAULTTONULL) == desc.Monitor)
                dpi = GetDpiForWindow(probe);
            DestroyWindow(probe);
        }
        if (dpi)
            std::printf(" DPI=%u scale=%d%%\n", dpi, MulDiv(dpi, 100, USER_DEFAULT_SCREEN_DPI));
        else
            std::puts(" scale unavailable");
    }
}

int listVideoAdapters()
{
    if (!SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        std::fprintf(stderr, "Could not enable per-monitor DPI awareness (%lu)\n", GetLastError());
        return 1;
    }
    std::printf("Primary display %dx%d, system DPI %u\n",
        GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), GetDpiForSystem());
    ComPtr<IDXGIFactory1> factory;
    HRESULT result = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (FAILED(result)) {
        std::fprintf(stderr, "DXGI factory failed (0x%08lx)\n", static_cast<unsigned long>(result));
        return 1;
    }
    for (UINT i = 0; ; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        result = factory->EnumAdapters1(i, &adapter);
        if (result == DXGI_ERROR_NOT_FOUND) {
            if (!i)
                std::puts("No adapters");
            return 0;
        }
        DXGI_ADAPTER_DESC1 desc {};
        if (SUCCEEDED(result))
            result = adapter->GetDesc1(&desc);
        if (FAILED(result)) {
            std::fprintf(stderr, "Adapter %u query failed (0x%08lx)\n", i, static_cast<unsigned long>(result));
            return 1;
        }
        std::printf("Adapter %u %s (%04x:%04x)%s\n", i, utf8(desc.Description).c_str(), desc.VendorId, desc.DeviceId,
            desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ? " software" : "");
        result = outputs(*adapter.Get());
        if (FAILED(result)) {
            std::fprintf(stderr, "Display query failed (0x%08lx)\n", static_cast<unsigned long>(result));
            return 1;
        }
        ComPtr<ID3D11Device> device;
        result = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
            nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr);
        ComPtr<ID3D11VideoDevice> video;
        if (SUCCEEDED(result))
            result = device.As(&video);
        if (FAILED(result)) {
            std::printf("  D3D11 video device unavailable (0x%08lx)\n", static_cast<unsigned long>(result));
            continue;
        }
        std::printf("  D3D11 decoder profiles=%u\n", video->GetVideoDecoderProfileCount());
        configurations(*video.Get());
    }
}
