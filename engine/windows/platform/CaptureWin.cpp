/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// Cameras, microphones, screens and windows for getUserMedia() and
// getDisplayMedia() on Windows (#606): Media Foundation for cameras, WASAPI
// for microphones and the computer's sound (#962), GDI for screens and windows. The pictures and samples go
// out as air/OS's do (VideoFrameHaiku I420, HaikuAudioData float), so the
// stream player, WebRTC and voice processing are the same code. Capture runs
// in the web process; the UI process asks it for the devices.
#include "config.h"

#if ENABLE(MEDIA_STREAM) && USE(SUMMIT)

#include "CaptureDevice.h"
#include "CaptureDeviceManager.h"
#include "DisplayCaptureManager.h"
#include "HaikuAudioData.h"
#if USE(LIBWEBRTC)
#include "HaikuVoiceProcessing.h"
#endif
#include "MediaConstraints.h"
#include "RealtimeMediaSource.h"
#include "RealtimeMediaSourceCapabilities.h"
#include "RealtimeMediaSourceCenter.h"
#include "RealtimeMediaSourceFactory.h"
#include "RealtimeMediaSourceSettings.h"
#include "RealtimeVideoCaptureSource.h"
#include "VideoFrameHaiku.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <wtf/Condition.h>
#include <wtf/HashMap.h>
#include <wtf/HexNumber.h>
#include <wtf/Lock.h>
#include <wtf/MainThread.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/RunLoop.h>
#include <wtf/Threading.h>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringHash.h>
#include <wtf/text/StringToIntegerConversion.h>

#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <audioclient.h>
#include <cfgmgr32.h>
#include <dwmapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <wrl/client.h>

#include <libyuv.h>

using Microsoft::WRL::ComPtr;

namespace WebCore {

static MediaTime currentMediaTime()
{
    return MediaTime::createWithDouble(MonotonicTime::now().secondsSinceEpoch().value());
}

// The main thread keeps a COM apartment for good: a single-threaded one, as
// OLE (the clipboard, drag and drop) wants.
static void initializeComOnMainThread()
{
    ASSERT(isMainThread());
    static bool initialized;
    if (!std::exchange(initialized, true))
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
}

static bool startMediaFoundation()
{
    static std::once_flag once;
    static bool started;
    std::call_once(once, [] {
        started = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    });
    return started;
}

// COM on a capture thread for as long as the object lives.
class ComThreadScope {
public:
    ComThreadScope()
        : m_result(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
    {
    }
    ~ComThreadScope()
    {
        if (SUCCEEDED(m_result))
            CoUninitialize();
    }

private:
    HRESULT m_result;
};

static bool environmentFlag(const char* name)
{
    const char* value = getenv(name);
    return value && *value && strcmp(value, "0");
}

static bool traceEnabled()
{
    static bool enabled = environmentFlag("SUMMIT_CAPTURE_TRACE");
    return enabled;
}

// A synthetic camera for computers without one (and virtual machines):
// SUMMIT_TEST_CAMERA=1 lists it after the real ones. It goes through the
// same device list, permission and sharing as a camera.
static constexpr auto testCameraId = "summit-test-camera"_s;
static bool testCameraEnabled()
{
    static bool enabled = environmentFlag("SUMMIT_TEST_CAMERA");
    return enabled;
}

// What a source's creation answers when Windows refuses the device.
static CaptureSourceError deviceError(HRESULT result, ASCIILiteral device)
{
    // Settings › Privacy & security › Camera (or Microphone) turned off for
    // desktop apps: the page sees NotAllowedError, as for a denied prompt.
    if (result == E_ACCESSDENIED)
        return { makeString("Windows privacy settings do not let apps use the "_s, device), MediaAccessDenialReason::PermissionDenied };
    if (result == MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED || result == MF_E_HW_MFT_FAILED_START_STREAMING || result == AUDCLNT_E_DEVICE_IN_USE)
        return { makeString("The "_s, device, " is in use by another application"_s), MediaAccessDenialReason::HardwareError };
    return { makeString("The "_s, device, " could not be started"_s), MediaAccessDenialReason::HardwareError };
}

static String stringFromWide(const wchar_t* text)
{
    return text ? String(text) : String();
}

// PKEY_Device_FriendlyName.
static constexpr PROPERTYKEY deviceFriendlyNameKey = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
// KSCATEGORY_VIDEO_CAMERA and KSCATEGORY_VIDEO: the interfaces cameras publish.
static constexpr GUID videoCameraInterface = { 0xe5323777, 0xf976, 0x4f5b, { 0x9b, 0x55, 0xb9, 0x46, 0x99, 0xc4, 0x6e, 0x44 } };
static constexpr GUID videoInterface = { 0x6994ad05, 0x93ef, 0x11d0, { 0xa3, 0xcc, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } };
// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT.
static constexpr GUID floatSubtype = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

// Device lists.

class WinCaptureDeviceManager final : public CaptureDeviceManager {
public:
    static WinCaptureDeviceManager& cameras();
    static WinCaptureDeviceManager& microphones();

    const Vector<CaptureDevice>& captureDevices() final;
    void computeCaptureDevices(CompletionHandler<void()>&&) final;

    // A capture device came or went: both lists again.
    static void mediaDevicesChanged();

private:
    friend class NeverDestroyed<WinCaptureDeviceManager>;
    explicit WinCaptureDeviceManager(CaptureDevice::DeviceType type)
        : m_type(type)
    {
    }
    void refresh();

    CaptureDevice::DeviceType m_type;
    Vector<CaptureDevice> m_devices;
    bool m_computed { false };
};

WinCaptureDeviceManager& WinCaptureDeviceManager::cameras()
{
    static NeverDestroyed<WinCaptureDeviceManager> manager(CaptureDevice::DeviceType::Camera);
    return manager;
}

WinCaptureDeviceManager& WinCaptureDeviceManager::microphones()
{
    static NeverDestroyed<WinCaptureDeviceManager> manager(CaptureDevice::DeviceType::Microphone);
    return manager;
}

// Whether two device lists name the same devices in the same order (see
// HaikuCaptureSources.cpp: WebCore's haveDevicesChanged() answers "changed"
// for equal lists).
static bool sameDevices(const Vector<CaptureDevice>& a, const Vector<CaptureDevice>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t index = 0; index < a.size(); ++index) {
        auto& x = a[index];
        auto& y = b[index];
        if (x.persistentId() != y.persistentId() || x.label() != y.label() || x.enabled() != y.enabled() || x.isDefault() != y.isDefault())
            return false;
    }
    return true;
}

// The cameras Media Foundation offers, in its order: the first is the
// default.
static Vector<CaptureDevice> enumerateCameras()
{
    Vector<CaptureDevice> devices;
    if (startMediaFoundation()) {
        ComPtr<IMFAttributes> attributes;
        IMFActivate** activates = nullptr;
        UINT32 count = 0;
        if (SUCCEEDED(MFCreateAttributes(&attributes, 1))
            && SUCCEEDED(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID))
            && SUCCEEDED(MFEnumDeviceSources(attributes.Get(), &activates, &count))) {
            for (UINT32 index = 0; index < count; ++index) {
                wchar_t* name = nullptr;
                wchar_t* link = nullptr;
                UINT32 length = 0;
                if (SUCCEEDED(activates[index]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &length))) {
                    activates[index]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &length);
                    String label = stringFromWide(name);
                    CaptureDevice device(stringFromWide(link), CaptureDevice::DeviceType::Camera, label.isEmpty() ? "Camera"_s : label);
                    device.setEnabled(true);
                    device.setIsDefault(devices.isEmpty());
                    devices.append(WTF::move(device));
                }
                CoTaskMemFree(name);
                CoTaskMemFree(link);
                activates[index]->Release();
            }
            CoTaskMemFree(activates);
        }
    }
    if (testCameraEnabled()) {
        CaptureDevice device(testCameraId, CaptureDevice::DeviceType::Camera, "Summit test camera"_s);
        device.setEnabled(true);
        device.setIsDefault(devices.isEmpty());
        devices.append(WTF::move(device));
    }
    return devices;
}

static ComPtr<IMMDeviceEnumerator> audioDeviceEnumerator()
{
    ComPtr<IMMDeviceEnumerator> enumerator;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
    return enumerator;
}

// The computer's sound, offered with a shared screen (#962): what every other
// process plays. This process is left out: it is the one that plays the call,
// and the others would hear themselves. Windows can do that since 10 version
// 2004; before, no sound is offered.
static constexpr auto computerSoundId = "win-computer-sound"_s;

static bool canRecordComputerSound()
{
    static bool available = [] {
        auto version = reinterpret_cast<LONG (WINAPI*)(OSVERSIONINFOW*)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
        OSVERSIONINFOW info { };
        info.dwOSVersionInfoSize = sizeof(info);
        return version && !version(&info) && info.dwBuildNumber >= 19041;
    }();
    return available;
}

std::optional<CaptureDevice> haikuSystemAudioCaptureDevice()
{
    if (!canRecordComputerSound())
        return std::nullopt;
    initializeComOnMainThread();
    auto enumerator = audioDeviceEnumerator();
    ComPtr<IMMDevice> device;
    if (!enumerator || FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)))
        return std::nullopt;
    CaptureDevice result(computerSoundId, CaptureDevice::DeviceType::SystemAudio, "System audio"_s);
    result.setEnabled(true);
    result.setIsDefault(true);
    return result;
}

class ComputerSoundActivation final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject {
public:
    static HRESULT activate(ComPtr<IAudioClient>& client)
    {
        using Activate = HRESULT (STDAPICALLTYPE*)(LPCWSTR, REFIID, PROPVARIANT*, IActivateAudioInterfaceCompletionHandler*, IActivateAudioInterfaceAsyncOperation**);
        static auto activateInterface = reinterpret_cast<Activate>(GetProcAddress(LoadLibraryExW(L"mmdevapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "ActivateAudioInterfaceAsync"));
        if (!activateInterface)
            return E_NOTIMPL;
        // AUDIOCLIENT_ACTIVATION_PARAMS of the newer SDK.
        struct {
            DWORD type { 1 }; // process loopback
            DWORD process { GetCurrentProcessId() };
            DWORD mode { 1 }; // everything but this process and its children
        } parameters;
        PROPVARIANT value { };
        value.vt = VT_BLOB;
        value.blob.cbSize = sizeof(parameters);
        value.blob.pBlobData = reinterpret_cast<BYTE*>(&parameters);
        ComPtr<ComputerSoundActivation> handler;
        handler.Attach(new ComputerSoundActivation);
        ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
        HRESULT result = activateInterface(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &value, handler.Get(), &operation);
        if (FAILED(result))
            return result;
        if (!handler->m_event || WaitForSingleObject(handler->m_event, 3000) != WAIT_OBJECT_0)
            return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        HRESULT activated = E_FAIL;
        ComPtr<IUnknown> object;
        result = operation->GetActivateResult(&activated, &object);
        if (SUCCEEDED(result))
            result = activated;
        return SUCCEEDED(result) && object ? object.As(&client) : FAILED(result) ? result : E_FAIL;
    }

    STDMETHODIMP QueryInterface(REFIID iid, void** object) final
    {
        if (!object)
            return E_POINTER;
        *object = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IActivateAudioInterfaceCompletionHandler))
            *object = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        else if (iid == __uuidof(IAgileObject))
            *object = static_cast<IAgileObject*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() final { return ++m_references; }
    STDMETHODIMP_(ULONG) Release() final
    {
        auto left = --m_references;
        if (!left)
            delete this;
        return left;
    }
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation*) final
    {
        SetEvent(m_event);
        return S_OK;
    }

private:
    ComputerSoundActivation() = default;
    ~ComputerSoundActivation()
    {
        if (m_event)
            CloseHandle(m_event);
    }

    std::atomic<ULONG> m_references { 1 };
    HANDLE m_event { CreateEventW(nullptr, TRUE, FALSE, nullptr) };
};

static String endpointId(IMMDevice* device)
{
    wchar_t* id = nullptr;
    if (FAILED(device->GetId(&id)))
        return { };
    String result = stringFromWide(id);
    CoTaskMemFree(id);
    return result;
}

static String endpointName(IMMDevice* device)
{
    ComPtr<IPropertyStore> properties;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &properties)))
        return { };
    PROPVARIANT value;
    PropVariantInit(&value);
    String name;
    if (SUCCEEDED(properties->GetValue(deviceFriendlyNameKey, &value)) && value.vt == VT_LPWSTR)
        name = stringFromWide(value.pwszVal);
    PropVariantClear(&value);
    return name;
}

// The active recording endpoints, the default one (for communications)
// first.
static Vector<CaptureDevice> enumerateMicrophones()
{
    Vector<CaptureDevice> devices;
    auto enumerator = audioDeviceEnumerator();
    if (!enumerator)
        return devices;
    String defaultId;
    ComPtr<IMMDevice> defaultDevice;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eCommunications, &defaultDevice))
        || SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &defaultDevice)))
        defaultId = endpointId(defaultDevice.Get());
    ComPtr<IMMDeviceCollection> collection;
    UINT count = 0;
    if (FAILED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection)) || FAILED(collection->GetCount(&count)))
        return devices;
    for (UINT index = 0; index < count; ++index) {
        ComPtr<IMMDevice> endpoint;
        if (FAILED(collection->Item(index, &endpoint)))
            continue;
        auto id = endpointId(endpoint.Get());
        if (id.isEmpty())
            continue;
        auto name = endpointName(endpoint.Get());
        CaptureDevice device(id, CaptureDevice::DeviceType::Microphone, name.isEmpty() ? "Microphone"_s : name);
        device.setEnabled(true);
        bool isDefault = id == defaultId;
        device.setIsDefault(isDefault);
        if (isDefault)
            devices.insert(0, WTF::move(device));
        else
            devices.append(WTF::move(device));
    }
    if (defaultId.isEmpty() && !devices.isEmpty())
        devices[0].setIsDefault(true);
    return devices;
}

// Windows tells of recording endpoints through IMMNotificationClient and of
// cameras through device interface notifications, both on threads of its
// own. The lists are taken again on the main thread then and once more a
// second later, for a driver that is slow to publish; only a list that
// differs is announced as devicechange. SUMMIT_MEDIA_DEVICE_WATCH=0 leaves
// it to the next time a page asks.
static void scheduleDeviceRefresh()
{
    callOnMainThread([] {
        WinCaptureDeviceManager::mediaDevicesChanged();
        RunLoop::mainSingleton().dispatchAfter(1_s, [] {
            WinCaptureDeviceManager::mediaDevicesChanged();
        });
    });
}

class AudioEndpointWatcher final : public IMMNotificationClient {
public:
    STDMETHODIMP QueryInterface(REFIID iid, void** object) final
    {
        if (!object)
            return E_POINTER;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
            *object = static_cast<IMMNotificationClient*>(this);
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    // Lives as long as the process.
    STDMETHODIMP_(ULONG) AddRef() final { return 2; }
    STDMETHODIMP_(ULONG) Release() final { return 1; }

    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) final { return changed(); }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) final { return changed(); }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) final { return changed(); }
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow flow, ERole, LPCWSTR) final { return flow == eCapture ? changed() : S_OK; }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) final { return S_OK; }

private:
    HRESULT changed()
    {
        scheduleDeviceRefresh();
        return S_OK;
    }
};

static DWORD CALLBACK cameraInterfaceChanged(HCMNOTIFICATION, PVOID, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA, DWORD)
{
    if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL)
        scheduleDeviceRefresh();
    return ERROR_SUCCESS;
}

static void startWatchingDevices()
{
    static bool started;
    if (std::exchange(started, true))
        return;
    if (const char* value = getenv("SUMMIT_MEDIA_DEVICE_WATCH"); value && !strcmp(value, "0"))
        return;
    static NeverDestroyed<AudioEndpointWatcher> audioWatcher;
    static NeverDestroyed<ComPtr<IMMDeviceEnumerator>> enumerator(audioDeviceEnumerator());
    if (enumerator.get())
        enumerator.get()->RegisterEndpointNotificationCallback(&audioWatcher.get());
    for (auto& category : { videoCameraInterface, videoInterface }) {
        CM_NOTIFY_FILTER filter { };
        filter.cbSize = sizeof(filter);
        filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
        filter.u.DeviceInterface.ClassGuid = category;
        HCMNOTIFICATION notification = nullptr;
        CM_Register_Notification(&filter, nullptr, cameraInterfaceChanged, &notification);
    }
}

void WinCaptureDeviceManager::mediaDevicesChanged()
{
    for (auto* manager : { &cameras(), &microphones() }) {
        if (manager->m_computed)
            manager->refresh();
    }
}

void WinCaptureDeviceManager::refresh()
{
    initializeComOnMainThread();
    startWatchingDevices();
    auto devices = m_type == CaptureDevice::DeviceType::Camera ? enumerateCameras() : enumerateMicrophones();
    // Only a list that differs from the last one is announced; the first
    // list is not a change.
    bool changed = m_computed && !sameDevices(m_devices, devices);
    m_computed = true;
    m_devices = WTF::move(devices);
    if (changed)
        deviceChanged();
}

const Vector<CaptureDevice>& WinCaptureDeviceManager::captureDevices()
{
    if (!m_computed)
        refresh();
    return m_devices;
}

void WinCaptureDeviceManager::computeCaptureDevices(CompletionHandler<void()>&& callback)
{
    refresh();
    callback();
}

// Screens and windows, for getDisplayMedia(): the browser asks which one the
// person wants to share, so the list is part of the request. Screens are
// "win-screen:<device name>", windows "win-window:<handle>".
static constexpr auto screenPrefix = "win-screen:"_s;
static constexpr auto windowPrefix = "win-window:"_s;

// Physical pixels whatever the process's own DPI awareness.
class PhysicalPixelsScope {
public:
    PhysicalPixelsScope()
        : m_previous(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
    {
    }
    ~PhysicalPixelsScope()
    {
        if (m_previous)
            SetThreadDpiAwarenessContext(m_previous);
    }

private:
    DPI_AWARENESS_CONTEXT m_previous;
};

struct ScreenInfo {
    String deviceName;
    RECT rect;
    bool primary;
};

static Vector<ScreenInfo> screens()
{
    PhysicalPixelsScope physicalPixels;
    Vector<ScreenInfo> result;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
        MONITORINFOEXW info { };
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info))
            reinterpret_cast<Vector<ScreenInfo>*>(data)->append({ String(info.szDevice), info.rcMonitor, !!(info.dwFlags & MONITORINFOF_PRIMARY) });
        return TRUE;
    }, reinterpret_cast<LPARAM>(&result));
    // The primary screen first.
    std::stable_sort(result.begin(), result.end(), [](auto& a, auto& b) {
        return a.primary && !b.primary;
    });
    return result;
}

static std::optional<ScreenInfo> screenNamed(const String& deviceName)
{
    for (auto& screen : screens()) {
        if (screen.deviceName == deviceName)
            return screen;
    }
    return std::nullopt;
}

// A window as Alt+Tab shows it: visible, not minimized, not cloaked (on
// another virtual desktop, or a suspended app), owned by nobody, with a
// title, and not a tool window or the desktop.
static bool isShareableWindow(HWND window)
{
    if (!IsWindowVisible(window) || IsIconic(window) || GetAncestor(window, GA_ROOT) != window || GetWindow(window, GW_OWNER))
        return false;
    if (window == GetShellWindow() || (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return false;
    if (!GetWindowTextLengthW(window))
        return false;
    RECT rect { };
    if (!GetWindowRect(window, &rect))
        return false;
    return rect.right - rect.left >= 64 && rect.bottom - rect.top >= 48;
}

static String windowTitle(HWND window)
{
    std::array<wchar_t, 256> title { };
    int length = GetWindowTextW(window, title.data(), title.size());
    return length > 0 ? String(title.data(), length) : String();
}

static HWND windowFromId(const String& id)
{
    if (!id.startsWith(windowPrefix))
        return nullptr;
    auto value = parseInteger<uint64_t>(StringView(id).substring(windowPrefix.length()), 16);
    if (!value)
        return nullptr;
    auto window = reinterpret_cast<HWND>(static_cast<uintptr_t>(*value));
    return IsWindow(window) ? window : nullptr;
}

class WinDisplayCaptureDeviceManager final : public DisplayCaptureManager {
public:
    static WinDisplayCaptureDeviceManager& singleton()
    {
        static NeverDestroyed<WinDisplayCaptureDeviceManager> manager;
        return manager;
    }

    const Vector<CaptureDevice>& captureDevices() final
    {
        refresh();
        return m_devices;
    }
    void computeCaptureDevices(CompletionHandler<void()>&& callback) final
    {
        refresh();
        callback();
    }
    bool requiresCaptureDevicesEnumeration() const final { return true; }

private:
    friend class NeverDestroyed<WinDisplayCaptureDeviceManager>;
    WinDisplayCaptureDeviceManager() = default;

    void refresh()
    {
        m_devices.clear();
        unsigned index = 0;
        for (auto& screen : screens()) {
            ++index;
            auto label = makeString("Screen "_s, index, " ("_s, int(screen.rect.right - screen.rect.left), " x "_s, int(screen.rect.bottom - screen.rect.top), ')');
            CaptureDevice device(makeString(screenPrefix, screen.deviceName), CaptureDevice::DeviceType::Screen, label);
            device.setEnabled(true);
            device.setIsDefault(index == 1);
            m_devices.append(WTF::move(device));
        }
        Vector<HWND> windows;
        EnumWindows([](HWND window, LPARAM data) -> BOOL {
            if (isShareableWindow(window))
                reinterpret_cast<Vector<HWND>*>(data)->append(window);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&windows));
        for (auto window : windows) {
            auto id = makeString(windowPrefix, hex(reinterpret_cast<uintptr_t>(window)));
            CaptureDevice device(id, CaptureDevice::DeviceType::Window, makeString("Window: "_s, windowTitle(window)));
            device.setEnabled(true);
            m_devices.append(WTF::move(device));
        }
    }

    Vector<CaptureDevice> m_devices;
};

// Camera.

class WinSharedCamera;

// A camera through Media Foundation; the sources of one camera in this
// process share it (WinSharedCamera), as on air/OS: pages ask for the same
// camera several times at once and expect every request to work.
class WinVideoCaptureSource final : public RealtimeVideoCaptureSource {
public:
    static CaptureSourceOrError create(const CaptureDevice&, MediaDeviceHashSalts&&, const MediaConstraints*, std::optional<PageIdentifier>);
    ~WinVideoCaptureSource();

    const RealtimeMediaSourceCapabilities& capabilities() final;
    const RealtimeMediaSourceSettings& settings() final;

private:
    WinVideoCaptureSource(const CaptureDevice&, MediaDeviceHashSalts&&, std::optional<PageIdentifier>);

    bool isCaptureSource() const final { return true; }
    CaptureDevice::DeviceType deviceType() const final { return CaptureDevice::DeviceType::Camera; }
    void startProducingData() final;
    void stopProducingData() final;
    void settingsDidChange(OptionSet<RealtimeMediaSourceSettings::Flag>) final;
    void generatePresets() final;
    bool canResizeVideoFrames() const final { return true; }
    void applyFrameRateAndZoomWithPreset(double, double, std::optional<VideoPreset>&&) final;
    void configurationChanged() final;

    friend class WinSharedCamera;
    void connect();
    void disconnect();
    IntSize requestedSize() const;
    // On the camera's thread: whether this source takes the next picture.
    bool wantsPicture(MonotonicTime);
    void pictureReceived(VideoFrameHaiku&, IntSize fitTo);

    bool m_connected { false };
    std::optional<RealtimeMediaSourceCapabilities> m_capabilities;
    std::optional<RealtimeMediaSourceSettings> m_currentSettings;
    MonotonicTime m_lastPicture;
};

class CameraReaderCallback;

class WinSharedCamera {
    WTF_MAKE_NONCOPYABLE(WinSharedCamera);
    WTF_DEPRECATED_MAKE_FAST_ALLOCATED(WinSharedCamera);
public:
    // Main thread, all of them.
    static WinSharedCamera& forDevice(const String& persistentId);
    static WinSharedCamera* existing(const String& persistentId);
    static void releaseIfUnused(const String& persistentId);
    // Whether the camera can be opened now; the error a page gets otherwise.
    static CaptureSourceError check(const String& persistentId);

    explicit WinSharedCamera(const String& persistentId)
        : m_persistentId(persistentId)
    {
    }
    ~WinSharedCamera() { disconnect(); }

    // False when the camera cannot be started; the source is not added.
    bool addSource(WinVideoCaptureSource&, IntSize);
    void setSourceSize(WinVideoCaptureSource&, IntSize);
    void removeSource(WinVideoCaptureSource&);

    // From the reader's callback, on a Media Foundation thread.
    void sampleReceived(IMFSample*);
    void readFailed(HRESULT);
    void formatChanged();
    void readNext();

private:
    struct Source {
        ThreadSafeWeakPtr<WinVideoCaptureSource> source;
        const WinVideoCaptureSource* identity;
        IntSize size;
    };

    bool isTestCamera() const { return m_persistentId == testCameraId; }
    bool hasSources();
    IntSize largestSize();
    bool update();
    bool connect(IntSize);
    bool openReader(IntSize);
    void disconnect();
    bool readFormat();
    void failSources();
    void deliver(Ref<VideoFrameHaiku>&&);
    void generateTestPictures();

    const String m_persistentId;
    bool m_connected { false };
    ComPtr<IMFMediaSource> m_mediaSource;
    ComPtr<IMFSourceReader> m_reader;
    ComPtr<CameraReaderCallback> m_callback;
    std::atomic<bool> m_running { false };
    // The pictures the reader gives: set before reading starts and on the
    // reader's thread after.
    GUID m_subtype { };
    IntSize m_frameSize;
    LONG m_defaultStride { 0 };
    RefPtr<Thread> m_testThread;
    Lock m_lock;
    Vector<Source> m_sources WTF_GUARDED_BY_LOCK(m_lock);
    IntSize m_connectedSize WTF_GUARDED_BY_LOCK(m_lock);
};

class CameraReaderCallback final : public IMFSourceReaderCallback {
public:
    explicit CameraReaderCallback(WinSharedCamera& camera)
        : m_camera(&camera)
        , m_flushed(CreateEventW(nullptr, FALSE, FALSE, nullptr))
    {
    }
    ~CameraReaderCallback()
    {
        if (m_flushed)
            CloseHandle(m_flushed);
    }

    STDMETHODIMP QueryInterface(REFIID iid, void** object) final
    {
        if (!object)
            return E_POINTER;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMFSourceReaderCallback)) {
            *object = static_cast<IMFSourceReaderCallback*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() final { return ++m_refCount; }
    STDMETHODIMP_(ULONG) Release() final
    {
        ULONG count = --m_refCount;
        if (!count)
            delete this;
        return count;
    }

    STDMETHODIMP OnReadSample(HRESULT status, DWORD, DWORD flags, LONGLONG, IMFSample* sample) final
    {
        Locker locker { m_lock };
        if (!m_camera)
            return S_OK;
        if (FAILED(status) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) {
            m_camera->readFailed(FAILED(status) ? status : E_FAIL);
            return S_OK;
        }
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
            m_camera->formatChanged();
        if (sample)
            m_camera->sampleReceived(sample);
        m_camera->readNext();
        return S_OK;
    }
    STDMETHODIMP OnFlush(DWORD) final
    {
        SetEvent(m_flushed);
        return S_OK;
    }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) final { return S_OK; }

    HANDLE flushed() const { return m_flushed; }
    // After this, the callback no longer calls the camera.
    void detach()
    {
        Locker locker { m_lock };
        m_camera = nullptr;
    }

private:
    std::atomic<ULONG> m_refCount { 1 };
    Lock m_lock;
    WinSharedCamera* m_camera WTF_GUARDED_BY_LOCK(m_lock);
    HANDLE m_flushed;
};

static HashMap<String, std::unique_ptr<WinSharedCamera>>& sharedCameras()
{
    ASSERT(isMainThread());
    static NeverDestroyed<HashMap<String, std::unique_ptr<WinSharedCamera>>> cameras;
    return cameras;
}

WinSharedCamera& WinSharedCamera::forDevice(const String& persistentId)
{
    return *sharedCameras().ensure(persistentId, [&] {
        return makeUnique<WinSharedCamera>(persistentId);
    }).iterator->value;
}

WinSharedCamera* WinSharedCamera::existing(const String& persistentId)
{
    return sharedCameras().get(persistentId);
}

void WinSharedCamera::releaseIfUnused(const String& persistentId)
{
    auto iterator = sharedCameras().find(persistentId);
    if (iterator != sharedCameras().end() && !iterator->value->hasSources())
        sharedCameras().remove(iterator);
}

static HRESULT createCameraSource(const String& persistentId, ComPtr<IMFMediaSource>& source)
{
    if (!startMediaFoundation())
        return E_FAIL;
    ComPtr<IMFAttributes> attributes;
    HRESULT result = MFCreateAttributes(&attributes, 2);
    if (SUCCEEDED(result))
        result = attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (SUCCEEDED(result)) {
        auto link = persistentId.wideCharacters();
        result = attributes->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.span().data());
    }
    if (SUCCEEDED(result))
        result = MFCreateDeviceSource(attributes.Get(), &source);
    return result;
}

CaptureSourceError WinSharedCamera::check(const String& persistentId)
{
    if (persistentId == testCameraId)
        return { };
    // Already open in this process: it is shared.
    if (auto* camera = existing(persistentId); camera && camera->m_connected)
        return { };
    initializeComOnMainThread();
    ComPtr<IMFMediaSource> source;
    HRESULT result = createCameraSource(persistentId, source);
    if (source)
        source->Shutdown();
    if (FAILED(result)) {
        if (traceEnabled())
            WTFLogAlways("Summit capture: camera check failed: 0x%08lx", result);
        return deviceError(result, "camera"_s);
    }
    return { };
}

bool WinSharedCamera::hasSources()
{
    Locker locker { m_lock };
    return !m_sources.isEmpty();
}

IntSize WinSharedCamera::largestSize()
{
    Locker locker { m_lock };
    IntSize largest;
    for (auto& source : m_sources) {
        if (int64_t(source.size.width()) * source.size.height() > int64_t(largest.width()) * largest.height())
            largest = source.size;
    }
    return largest;
}

bool WinSharedCamera::addSource(WinVideoCaptureSource& source, IntSize size)
{
    {
        Locker locker { m_lock };
        m_sources.append({ ThreadSafeWeakPtr { source }, &source, size });
    }
    if (update())
        return true;
    {
        Locker locker { m_lock };
        m_sources.removeFirstMatching([&](auto& entry) {
            return entry.identity == &source;
        });
    }
    failSources();
    return false;
}

void WinSharedCamera::setSourceSize(WinVideoCaptureSource& source, IntSize size)
{
    {
        Locker locker { m_lock };
        for (auto& entry : m_sources) {
            if (entry.identity == &source)
                entry.size = size;
        }
    }
    if (!update())
        failSources();
}

void WinSharedCamera::removeSource(WinVideoCaptureSource& source)
{
    {
        Locker locker { m_lock };
        m_sources.removeFirstMatching([&](auto& entry) {
            return entry.identity == &source;
        });
    }
    if (!hasSources()) {
        // The camera is released with its last track, so its light goes off.
        disconnect();
        return;
    }
    if (!update())
        failSources();
}

// The camera runs at the largest size its sources ask for; the others get
// its pictures cut and scaled to theirs. A new size opens the camera again.
bool WinSharedCamera::update()
{
    auto size = largestSize();
    if (size.isEmpty())
        return false;
    std::optional<IntSize> previous;
    {
        Locker locker { m_lock };
        if (m_connected && size == m_connectedSize)
            return true;
        if (m_connected)
            previous = m_connectedSize;
    }
    disconnect();
    if (connect(size))
        return true;
    return previous && connect(*previous);
}

bool WinSharedCamera::connect(IntSize size)
{
    {
        Locker locker { m_lock };
        m_connectedSize = size;
    }
    if (isTestCamera()) {
        m_frameSize = size;
        m_running = true;
        m_testThread = Thread::create("Summit test camera"_s, [this] {
            generateTestPictures();
        });
        m_connected = true;
        return true;
    }
    if (!openReader(size)) {
        disconnect();
        return false;
    }
    m_connected = true;
    m_running = true;
    readNext();
    return true;
}

struct CameraMode {
    ComPtr<IMFMediaType> type;
    GUID subtype;
    IntSize size;
    double frameRate;
};

// How well the camera converts from a mode: formats libyuv takes as they
// come first, then what Media Foundation decodes (MJPG).
static int subtypeRank(const GUID& subtype)
{
    if (subtype == MFVideoFormat_NV12)
        return 0;
    if (subtype == MFVideoFormat_YUY2 || subtype == MFVideoFormat_I420 || subtype == MFVideoFormat_IYUV)
        return 1;
    if (subtype == MFVideoFormat_MJPG)
        return 2;
    return 3;
}

// The mode to open the camera in for `size`: the smallest one at least that
// large (at 30 frames a second or more if there is one), else the largest.
static std::optional<CameraMode> chooseMode(IMFMediaTypeHandler* handler, IntSize size)
{
    DWORD count = 0;
    if (FAILED(handler->GetMediaTypeCount(&count)))
        return std::nullopt;
    Vector<CameraMode> modes;
    for (DWORD index = 0; index < count; ++index) {
        ComPtr<IMFMediaType> type;
        if (FAILED(handler->GetMediaTypeByIndex(index, &type)))
            continue;
        GUID subtype { };
        UINT32 width = 0, height = 0, numerator = 0, denominator = 0;
        if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) || FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height)) || !width || !height)
            continue;
        double rate = SUCCEEDED(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &numerator, &denominator)) && denominator ? double(numerator) / denominator : 30;
        modes.append({ WTF::move(type), subtype, IntSize(width, height), rate });
    }
    if (modes.isEmpty())
        return std::nullopt;
    auto area = [](IntSize size) {
        return int64_t(size.width()) * size.height();
    };
    auto better = [&](const CameraMode& a, const CameraMode& b) {
        bool aFits = a.size.width() >= size.width() && a.size.height() >= size.height();
        bool bFits = b.size.width() >= size.width() && b.size.height() >= size.height();
        if (aFits != bFits)
            return aFits;
        if (area(a.size) != area(b.size))
            return aFits ? area(a.size) < area(b.size) : area(a.size) > area(b.size);
        bool aFast = a.frameRate >= 29;
        bool bFast = b.frameRate >= 29;
        if (aFast != bFast)
            return aFast;
        return subtypeRank(a.subtype) < subtypeRank(b.subtype);
    };
    size_t best = 0;
    for (size_t index = 1; index < modes.size(); ++index) {
        if (better(modes[index], modes[best]))
            best = index;
    }
    return modes[best];
}

static bool takesAsItComes(const GUID& subtype)
{
    return subtype == MFVideoFormat_NV12 || subtype == MFVideoFormat_YUY2 || subtype == MFVideoFormat_UYVY
        || subtype == MFVideoFormat_I420 || subtype == MFVideoFormat_IYUV || subtype == MFVideoFormat_YV12
        || subtype == MFVideoFormat_RGB32 || subtype == MFVideoFormat_ARGB32 || subtype == MFVideoFormat_RGB24;
}

bool WinSharedCamera::openReader(IntSize size)
{
    initializeComOnMainThread();
    HRESULT result = createCameraSource(m_persistentId, m_mediaSource);
    if (FAILED(result)) {
        WTFLogAlways("Summit: the camera could not be opened (0x%08lx)", result);
        return false;
    }

    // The camera's mode is set on its stream; the reader converts from it.
    ComPtr<IMFPresentationDescriptor> presentation;
    ComPtr<IMFStreamDescriptor> stream;
    ComPtr<IMFMediaTypeHandler> handler;
    BOOL selected = FALSE;
    std::optional<CameraMode> mode;
    if (SUCCEEDED(m_mediaSource->CreatePresentationDescriptor(&presentation))
        && SUCCEEDED(presentation->GetStreamDescriptorByIndex(0, &selected, &stream))
        && SUCCEEDED(stream->GetMediaTypeHandler(&handler))) {
        mode = chooseMode(handler.Get(), size);
        if (mode)
            handler->SetCurrentMediaType(mode->type.Get());
    }

    m_callback.Attach(new CameraReaderCallback(*this));
    ComPtr<IMFAttributes> attributes;
    result = MFCreateAttributes(&attributes, 3);
    if (SUCCEEDED(result))
        result = attributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, m_callback.Get());
    if (SUCCEEDED(result))
        result = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    if (SUCCEEDED(result))
        result = attributes->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE);
    if (SUCCEEDED(result))
        result = MFCreateSourceReaderFromMediaSource(m_mediaSource.Get(), attributes.Get(), &m_reader);
    if (FAILED(result)) {
        WTFLogAlways("Summit: the camera's reader could not be made (0x%08lx)", result);
        return false;
    }

    // Formats libyuv converts are taken as they come; anything else (MJPG)
    // is decoded to NV12 by Media Foundation.
    if (!mode || !takesAsItComes(mode->subtype)) {
        ComPtr<IMFMediaType> output;
        result = MFCreateMediaType(&output);
        if (SUCCEEDED(result))
            result = output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (SUCCEEDED(result))
            result = output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        if (SUCCEEDED(result) && mode)
            result = MFSetAttributeSize(output.Get(), MF_MT_FRAME_SIZE, mode->size.width(), mode->size.height());
        if (SUCCEEDED(result))
            result = m_reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, output.Get());
        if (FAILED(result)) {
            WTFLogAlways("Summit: the camera gives no picture format Summit reads (0x%08lx)", result);
            return false;
        }
    }
    m_reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    m_reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE);
    if (!readFormat())
        return false;
    if (traceEnabled())
        WTFLogAlways("Summit capture: camera opened at %dx%d for %dx%d", m_frameSize.width(), m_frameSize.height(), size.width(), size.height());
    return true;
}

bool WinSharedCamera::readFormat()
{
    ComPtr<IMFMediaType> type;
    UINT32 width = 0, height = 0;
    if (FAILED(m_reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &type))
        || FAILED(type->GetGUID(MF_MT_SUBTYPE, &m_subtype))
        || FAILED(MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height)) || !width || !height)
        return false;
    m_frameSize = IntSize(width, height);
    UINT32 stride = 0;
    if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)))
        m_defaultStride = static_cast<LONG>(stride);
    else if (FAILED(MFGetStrideForBitmapInfoHeader(m_subtype.Data1, width, &m_defaultStride)))
        m_defaultStride = static_cast<LONG>(width);
    return true;
}

void WinSharedCamera::formatChanged()
{
    readFormat();
}

void WinSharedCamera::readNext()
{
    if (m_running && m_reader)
        m_reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, nullptr, nullptr, nullptr);
}

void WinSharedCamera::disconnect()
{
    m_running = false;
    m_connected = false;
    if (m_testThread) {
        m_testThread->waitForCompletion();
        m_testThread = nullptr;
    }
    if (m_reader && m_callback) {
        // Pending reads end with the flush; then the callback lets go of us.
        if (SUCCEEDED(m_reader->Flush(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS))))
            WaitForSingleObject(m_callback->flushed(), 1000);
    }
    if (m_callback)
        m_callback->detach();
    m_reader = nullptr;
    m_callback = nullptr;
    if (m_mediaSource) {
        m_mediaSource->Shutdown();
        m_mediaSource = nullptr;
    }
}

void WinSharedCamera::readFailed(HRESULT result)
{
    WTFLogAlways("Summit: the camera stopped (0x%08lx)", result);
    m_running = false;
    failSources();
}

// Ends the tracks of a camera that stopped or could not be opened again.
void WinSharedCamera::failSources()
{
    Vector<ThreadSafeWeakPtr<WinVideoCaptureSource>> sources;
    {
        Locker locker { m_lock };
        for (auto& entry : m_sources)
            sources.append(entry.source);
    }
    for (auto& source : sources) {
        callOnMainThread([source = WTF::move(source)] {
            if (RefPtr protectedSource = source.get())
                protectedSource->captureFailed();
        });
    }
}

void WinSharedCamera::sampleReceived(IMFSample* sample)
{
    int width = m_frameSize.width();
    int height = m_frameSize.height();
    if (width <= 0 || height <= 0)
        return;
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer)))
        return;

    BYTE* data = nullptr;
    LONG pitch = 0;
    DWORD length = 0;
    ComPtr<IMF2DBuffer> buffer2D;
    bool locked2D = SUCCEEDED(buffer.As(&buffer2D)) && SUCCEEDED(buffer2D->Lock2D(&data, &pitch));
    if (!locked2D) {
        DWORD maximum = 0;
        if (FAILED(buffer->Lock(&data, &maximum, &length)))
            return;
        pitch = m_defaultStride;
        // A bottom-up picture: its first row is the last in memory.
        if (pitch < 0)
            data += size_t(height - 1) * size_t(-pitch);
    }

    auto picture = VideoFrameHaiku::create(VideoFrameHaiku::Format::I420, { width, height }, currentMediaTime());
    auto& y = picture->plane(0);
    auto& u = picture->plane(1);
    auto& v = picture->plane(2);
    size_t rows = size_t(std::abs(pitch)) * height;
    // A contiguous buffer holds all the planes; a 2D one is trusted.
    auto fits = [&](size_t bytes) {
        return locked2D || length >= bytes;
    };
    int status = -1;
    auto& subtype = m_subtype;
    if (subtype == MFVideoFormat_NV12 && pitch > 0 && fits(rows + rows / 2))
        status = libyuv::NV12ToI420(data, pitch, data + rows, pitch, y.data, y.stride, u.data, u.stride, v.data, v.stride, width, height);
    else if ((subtype == MFVideoFormat_I420 || subtype == MFVideoFormat_IYUV || subtype == MFVideoFormat_YV12) && pitch > 0 && fits(rows + rows / 2)) {
        int chromaPitch = pitch / 2;
        const uint8_t* first = data + rows;
        const uint8_t* second = first + size_t(chromaPitch) * ((height + 1) / 2);
        bool swapped = subtype == MFVideoFormat_YV12;
        status = libyuv::I420Copy(data, pitch, swapped ? second : first, chromaPitch, swapped ? first : second, chromaPitch,
            y.data, y.stride, u.data, u.stride, v.data, v.stride, width, height);
    } else if (subtype == MFVideoFormat_YUY2 && fits(rows))
        status = libyuv::YUY2ToI420(data, pitch, y.data, y.stride, u.data, u.stride, v.data, v.stride, width, height);
    else if (subtype == MFVideoFormat_UYVY && fits(rows))
        status = libyuv::UYVYToI420(data, pitch, y.data, y.stride, u.data, u.stride, v.data, v.stride, width, height);
    else if ((subtype == MFVideoFormat_RGB32 || subtype == MFVideoFormat_ARGB32) && fits(rows))
        status = libyuv::ARGBToI420(data, pitch, y.data, y.stride, u.data, u.stride, v.data, v.stride, width, height);
    else if (subtype == MFVideoFormat_RGB24 && fits(rows))
        status = libyuv::RGB24ToI420(data, pitch, y.data, y.stride, u.data, u.stride, v.data, v.stride, width, height);
    if (locked2D)
        buffer2D->Unlock2D();
    else
        buffer->Unlock();
    if (!status)
        deliver(WTF::move(picture));
}

// The test camera's pictures: moving colour bars with a block that crosses
// the picture once a second, so a viewer can tell it is live.
void WinSharedCamera::generateTestPictures()
{
    auto size = m_frameSize;
    unsigned frame = 0;
    auto start = MonotonicTime::now();
    static constexpr std::array<std::array<uint8_t, 3>, 6> bars { {
        { 180, 128, 128 }, { 162, 44, 142 }, { 131, 156, 44 }, { 112, 72, 58 }, { 84, 184, 198 }, { 65, 100, 212 },
    } };
    while (m_running) {
        auto picture = VideoFrameHaiku::create(VideoFrameHaiku::Format::I420, size, currentMediaTime());
        auto& y = picture->plane(0);
        auto& u = picture->plane(1);
        auto& v = picture->plane(2);
        int width = size.width();
        int height = size.height();
        int shift = (frame * 4) % std::max(width, 1);
        for (int row = 0; row < height; ++row) {
            for (int column = 0; column < width; ++column) {
                auto& bar = bars[((column + shift) * bars.size() / std::max(width, 1)) % bars.size()];
                y.data[row * y.stride + column] = bar[0];
                if (!(row & 1) && !(column & 1)) {
                    u.data[(row / 2) * u.stride + column / 2] = bar[1];
                    v.data[(row / 2) * v.stride + column / 2] = bar[2];
                }
            }
        }
        int block = std::max(8, height / 6) & ~1;
        int left = int((frame % 30) * int64_t(std::max(width - block, 0)) / 29) & ~1;
        int top = ((height - block) / 2) & ~1;
        for (int row = top; row < top + block && row < height; ++row) {
            for (int column = left; column < left + block && column < width; ++column) {
                y.data[row * y.stride + column] = 235;
                if (!(row & 1) && !(column & 1)) {
                    u.data[(row / 2) * u.stride + column / 2] = 128;
                    v.data[(row / 2) * v.stride + column / 2] = 128;
                }
            }
        }
        deliver(WTF::move(picture));
        ++frame;
        auto next = start + Seconds(frame / 30.0);
        auto wait = next - MonotonicTime::now();
        if (wait > 0_s)
            Sleep(static_cast<DWORD>(wait.milliseconds()));
    }
}

// `picture` cut to the shape of `size` around its middle and scaled to it.
static RefPtr<VideoFrameHaiku> fitPicture(const VideoFrameHaiku& picture, IntSize size)
{
    auto from = picture.size();
    if (size.isEmpty() || from.isEmpty())
        return nullptr;
    int width = from.width();
    int height = from.height();
    if (int64_t(width) * size.height() > int64_t(height) * size.width())
        width = std::max(2, int(int64_t(height) * size.width() / size.height()) & ~1);
    else
        height = std::max(2, int(int64_t(width) * size.height() / size.width()) & ~1);
    int left = ((from.width() - width) / 2) & ~1;
    int top = ((from.height() - height) / 2) & ~1;

    auto result = VideoFrameHaiku::create(VideoFrameHaiku::Format::I420, size, picture.presentationTime());
    auto& y = picture.plane(0);
    auto& u = picture.plane(1);
    auto& v = picture.plane(2);
    auto& toY = result->plane(0);
    auto& toU = result->plane(1);
    auto& toV = result->plane(2);
    if (libyuv::I420Scale(y.data + top * y.stride + left, y.stride, u.data + (top / 2) * u.stride + left / 2, u.stride,
        v.data + (top / 2) * v.stride + left / 2, v.stride, width, height,
        toY.data, toY.stride, toU.data, toU.stride, toV.data, toV.stride, size.width(), size.height(), libyuv::kFilterBox))
        return nullptr;
    return result;
}

void WinSharedCamera::deliver(Ref<VideoFrameHaiku>&& picture)
{
    Vector<std::pair<RefPtr<WinVideoCaptureSource>, IntSize>, 4> takers;
    {
        Locker locker { m_lock };
        auto now = MonotonicTime::now();
        for (auto& entry : m_sources) {
            RefPtr source = entry.source.get();
            if (source && source->wantsPicture(now))
                takers.append({ WTF::move(source), entry.size == picture->size() ? IntSize() : entry.size });
        }
    }
    for (auto& [source, fitTo] : takers)
        source->pictureReceived(picture.get(), fitTo);
}

CaptureSourceOrError WinVideoCaptureSource::create(const CaptureDevice& device, MediaDeviceHashSalts&& hashSalts, const MediaConstraints* constraints, std::optional<PageIdentifier> pageIdentifier)
{
    // Without constraints WebCore is only choosing a device for the request:
    // a device another program holds stays a candidate, so the page gets
    // NotReadableError when the stream is created, not NotFoundError.
    if (auto error = WinSharedCamera::check(device.persistentId()); error && (constraints || error.denialReason == MediaAccessDenialReason::PermissionDenied))
        return CaptureSourceOrError(WTF::move(error));
    auto source = adoptRef(*new WinVideoCaptureSource(device, WTF::move(hashSalts), pageIdentifier));
    if (constraints) {
        if (auto error = source->applyConstraints(*constraints))
            return CaptureSourceOrError(CaptureSourceError { error->invalidConstraint });
    }
    return CaptureSourceOrError(WTF::move(source));
}

WinVideoCaptureSource::WinVideoCaptureSource(const CaptureDevice& device, MediaDeviceHashSalts&& hashSalts, std::optional<PageIdentifier> pageIdentifier)
    : RealtimeVideoCaptureSource(device, WTF::move(hashSalts), pageIdentifier)
{
    // What a page gets without asking: 640x480 at 30, as other browsers.
    setIntrinsicSize({ 640, 480 }, false);
    setFrameRate(30);
}

WinVideoCaptureSource::~WinVideoCaptureSource()
{
    disconnect();
}

void WinVideoCaptureSource::generatePresets()
{
    // The camera opens in the nearest larger mode and the pictures are cut
    // and scaled to the size asked for; these are the sizes pages ask for.
    static constexpr std::array<IntSize, 11> sizes { {
        { 160, 120 }, { 320, 180 }, { 320, 240 }, { 424, 240 }, { 640, 360 }, { 640, 480 },
        { 848, 480 }, { 960, 540 }, { 1280, 720 }, { 1600, 900 }, { 1920, 1080 },
    } };
    Vector<VideoPreset> presets;
    for (auto& size : sizes)
        presets.append(VideoPreset { { size, { { 1, 30 } } } });
    setSupportedPresets(WTF::move(presets));
}

void WinVideoCaptureSource::applyFrameRateAndZoomWithPreset(double, double, std::optional<VideoPreset>&& preset)
{
    if (preset)
        setIntrinsicSize(preset->size());
}

const RealtimeMediaSourceCapabilities& WinVideoCaptureSource::capabilities()
{
    if (!m_capabilities) {
        RealtimeMediaSourceCapabilities capabilities(settings().supportedConstraints());
        capabilities.setDeviceId(hashedId());
        updateCapabilities(capabilities);
        capabilities.addFacingMode(VideoFacingMode::Unknown);
        m_capabilities = WTF::move(capabilities);
    }
    return *m_capabilities;
}

const RealtimeMediaSourceSettings& WinVideoCaptureSource::settings()
{
    if (!m_currentSettings) {
        RealtimeMediaSourceSettings settings;
        settings.setDeviceId(hashedId());
        RealtimeMediaSourceSupportedConstraints supportedConstraints;
        supportedConstraints.setSupportsDeviceId(true);
        supportedConstraints.setSupportsFacingMode(true);
        supportedConstraints.setSupportsWidth(true);
        supportedConstraints.setSupportsHeight(true);
        supportedConstraints.setSupportsAspectRatio(true);
        supportedConstraints.setSupportsFrameRate(true);
        settings.setSupportedConstraints(supportedConstraints);
        m_currentSettings = WTF::move(settings);
    }
    m_currentSettings->setWidth(size().width());
    m_currentSettings->setHeight(size().height());
    m_currentSettings->setFrameRate(frameRate());
    m_currentSettings->setFacingMode(facingMode());
    return *m_currentSettings;
}

void WinVideoCaptureSource::configurationChanged()
{
    m_currentSettings = std::nullopt;
    m_capabilities = std::nullopt;
    RealtimeMediaSource::configurationChanged();
}

void WinVideoCaptureSource::settingsDidChange(OptionSet<RealtimeMediaSourceSettings::Flag> flags)
{
    m_currentSettings = std::nullopt;
    if (!flags.containsAny({ RealtimeMediaSourceSettings::Flag::Width, RealtimeMediaSourceSettings::Flag::Height }) || !m_connected)
        return;
    if (auto* camera = WinSharedCamera::existing(persistentID()))
        camera->setSourceSize(*this, requestedSize());
}

IntSize WinVideoCaptureSource::requestedSize() const
{
    auto size = this->size();
    if (size.isEmpty())
        size = { 640, 480 };
    return size;
}

void WinVideoCaptureSource::connect()
{
    if (m_connected)
        return;
    auto& camera = WinSharedCamera::forDevice(persistentID());
    if (!camera.addSource(*this, requestedSize())) {
        WinSharedCamera::releaseIfUnused(persistentID());
        captureFailed();
        return;
    }
    m_connected = true;
}

void WinVideoCaptureSource::disconnect()
{
    if (!m_connected)
        return;
    m_connected = false;
    if (auto* camera = WinSharedCamera::existing(persistentID())) {
        camera->removeSource(*this);
        WinSharedCamera::releaseIfUnused(persistentID());
    }
}

void WinVideoCaptureSource::startProducingData()
{
    m_lastPicture = { };
    connect();
}

void WinVideoCaptureSource::stopProducingData()
{
    disconnect();
}

bool WinVideoCaptureSource::wantsPicture(MonotonicTime now)
{
    if (!isProducingData() || muted())
        return false;
    double rate = frameRate();
    if (rate > 0 && rate < 29 && now - m_lastPicture < Seconds(0.9 / rate))
        return false;
    m_lastPicture = now;
    return true;
}

void WinVideoCaptureSource::pictureReceived(VideoFrameHaiku& picture, IntSize fitTo)
{
    if (!fitTo.isEmpty()) {
        if (auto fitted = fitPicture(picture, fitTo))
            dispatchVideoFrameToObservers(*fitted, { });
        return;
    }
    auto size = picture.size();
    if (size != intrinsicSize()) {
        callOnMainThread([weakThis = ThreadSafeWeakPtr { *this }, size] {
            if (RefPtr protectedThis = weakThis.get())
                protectedThis->setIntrinsicSize(size);
        });
    }
    dispatchVideoFrameToObservers(picture, { });
}

// Screens and windows.

// A screen (GDI's copy of what it shows) or a window (PrintWindow, which
// draws it whole even when covered), read on a thread of its own at the
// frame rate asked for, the pointer drawn in.
class WinDisplayCaptureSource final : public RealtimeVideoCaptureSource {
public:
    static CaptureSourceOrError create(const CaptureDevice&, MediaDeviceHashSalts&&, const MediaConstraints*, std::optional<PageIdentifier>);
    ~WinDisplayCaptureSource();

    const RealtimeMediaSourceCapabilities& capabilities() final;
    const RealtimeMediaSourceSettings& settings() final;

private:
    WinDisplayCaptureSource(const CaptureDevice&, const String& screenName, HWND, IntSize, MediaDeviceHashSalts&&, std::optional<PageIdentifier>);

    bool isCaptureSource() const final { return true; }
    CaptureDevice::DeviceType deviceType() const final { return m_window ? CaptureDevice::DeviceType::Window : CaptureDevice::DeviceType::Screen; }
    void startProducingData() final;
    void stopProducingData() final;
    void generatePresets() final;
    bool canResizeVideoFrames() const final { return true; }
    void configurationChanged() final;
    void settingsDidChange(OptionSet<RealtimeMediaSourceSettings::Flag>) final;

    void captureLoop();

    const String m_screenName;
    const HWND m_window;
    const IntSize m_screenSize;
    RefPtr<Thread> m_thread;
    Lock m_lock;
    Condition m_condition;
    bool m_running WTF_GUARDED_BY_LOCK(m_lock) { false };
    std::atomic<double> m_captureFrameRate { 30 };
    std::atomic<int> m_outputWidth { 0 };
    std::atomic<int> m_outputHeight { 0 };
    std::optional<RealtimeMediaSourceCapabilities> m_capabilities;
    std::optional<RealtimeMediaSourceSettings> m_currentSettings;
};

CaptureSourceOrError WinDisplayCaptureSource::create(const CaptureDevice& device, MediaDeviceHashSalts&& hashSalts, const MediaConstraints* constraints, std::optional<PageIdentifier> pageIdentifier)
{
    auto& id = device.persistentId();
    String screenName;
    HWND window = nullptr;
    IntSize size;
    if (id.startsWith(screenPrefix)) {
        screenName = id.substring(screenPrefix.length());
        auto screen = screenNamed(screenName);
        if (!screen)
            return CaptureSourceOrError(CaptureSourceError { "The screen is gone"_s, MediaAccessDenialReason::HardwareError });
        size = IntSize(screen->rect.right - screen->rect.left, screen->rect.bottom - screen->rect.top);
    } else if (id.startsWith(windowPrefix)) {
        window = windowFromId(id);
        PhysicalPixelsScope physicalPixels;
        RECT rect { };
        if (!window || !GetWindowRect(window, &rect))
            return CaptureSourceOrError(CaptureSourceError { "The window is gone"_s, MediaAccessDenialReason::HardwareError });
        size = IntSize(rect.right - rect.left, rect.bottom - rect.top);
    } else
        return CaptureSourceOrError(CaptureSourceError { "Unknown screen"_s, MediaAccessDenialReason::PermissionDenied });
    if (size.isEmpty())
        return CaptureSourceOrError(CaptureSourceError { "The screen is empty"_s, MediaAccessDenialReason::HardwareError });

    auto source = adoptRef(*new WinDisplayCaptureSource(device, screenName, window, size, WTF::move(hashSalts), pageIdentifier));
    if (constraints) {
        if (auto error = source->applyConstraints(*constraints))
            return CaptureSourceOrError(CaptureSourceError { error->invalidConstraint });
    }
    return CaptureSourceOrError(WTF::move(source));
}

WinDisplayCaptureSource::WinDisplayCaptureSource(const CaptureDevice& device, const String& screenName, HWND window, IntSize size, MediaDeviceHashSalts&& hashSalts, std::optional<PageIdentifier> pageIdentifier)
    : RealtimeVideoCaptureSource(device, WTF::move(hashSalts), pageIdentifier)
    , m_screenName(screenName)
    , m_window(window)
    , m_screenSize(size)
{
    setIntrinsicSize(size, false);
    // Chrome and Firefox share screens at 30 by default.
    setFrameRate(30);
}

WinDisplayCaptureSource::~WinDisplayCaptureSource()
{
    stopProducingData();
}

void WinDisplayCaptureSource::generatePresets()
{
    Vector<VideoPreset> presets;
    presets.append(VideoPreset { { m_screenSize, { { 1, 30 } } } });
    setSupportedPresets(WTF::move(presets));
}

const RealtimeMediaSourceCapabilities& WinDisplayCaptureSource::capabilities()
{
    if (!m_capabilities) {
        RealtimeMediaSourceCapabilities capabilities(settings().supportedConstraints());
        capabilities.setDeviceId(hashedId());
        capabilities.setWidth({ 1, m_screenSize.width() });
        capabilities.setHeight({ 1, m_screenSize.height() });
        capabilities.setFrameRate({ 1, 30 });
        m_capabilities = WTF::move(capabilities);
    }
    return *m_capabilities;
}

const RealtimeMediaSourceSettings& WinDisplayCaptureSource::settings()
{
    if (!m_currentSettings) {
        RealtimeMediaSourceSettings settings;
        settings.setDeviceId(hashedId());
        settings.setLabel(name());
        settings.setDisplaySurface(m_window ? DisplaySurfaceType::Window : DisplaySurfaceType::Monitor);
        settings.setLogicalSurface(false);
        RealtimeMediaSourceSupportedConstraints supportedConstraints;
        supportedConstraints.setSupportsDeviceId(true);
        supportedConstraints.setSupportsWidth(true);
        supportedConstraints.setSupportsHeight(true);
        supportedConstraints.setSupportsAspectRatio(true);
        supportedConstraints.setSupportsFrameRate(true);
        supportedConstraints.setSupportsDisplaySurface(true);
        supportedConstraints.setSupportsLogicalSurface(true);
        settings.setSupportedConstraints(supportedConstraints);
        m_currentSettings = WTF::move(settings);
    }
    m_currentSettings->setWidth(size().width());
    m_currentSettings->setHeight(size().height());
    m_currentSettings->setFrameRate(frameRate());
    return *m_currentSettings;
}

void WinDisplayCaptureSource::configurationChanged()
{
    m_currentSettings = std::nullopt;
    m_capabilities = std::nullopt;
    RealtimeMediaSource::configurationChanged();
}

void WinDisplayCaptureSource::startProducingData()
{
    {
        Locker locker { m_lock };
        if (m_running)
            return;
        m_running = true;
    }
    m_captureFrameRate = frameRate() > 0 ? frameRate() : 30;
    auto outputSize = size();
    m_outputWidth = outputSize.width();
    m_outputHeight = outputSize.height();
    m_thread = Thread::create("Summit screen capture"_s, [protectedThis = Ref { *this }] {
        protectedThis->captureLoop();
    });
}

void WinDisplayCaptureSource::stopProducingData()
{
    {
        Locker locker { m_lock };
        if (!m_running)
            return;
        m_running = false;
        m_condition.notifyAll();
    }
    if (m_thread) {
        if (&Thread::currentSingleton() != m_thread.get())
            m_thread->waitForCompletion();
        m_thread = nullptr;
    }
}

void WinDisplayCaptureSource::settingsDidChange(OptionSet<RealtimeMediaSourceSettings::Flag> flags)
{
    m_currentSettings = std::nullopt;
    if (flags.containsAny({ RealtimeMediaSourceSettings::Flag::Width, RealtimeMediaSourceSettings::Flag::Height })) {
        auto outputSize = size();
        m_outputWidth = outputSize.width();
        m_outputHeight = outputSize.height();
    }
    if (flags.contains(RealtimeMediaSourceSettings::Flag::FrameRate) && frameRate() > 0)
        m_captureFrameRate = frameRate();
}

// The largest size of `size`'s shape that fits `box` (no larger than `size`),
// even, as encoders want.
static IntSize fitWithin(IntSize size, IntSize box)
{
    if (box.isEmpty() || (size.width() <= box.width() && size.height() <= box.height()))
        return { std::max(2, size.width() & ~1), std::max(2, size.height() & ~1) };
    double scale = std::min(double(box.width()) / size.width(), double(box.height()) / size.height());
    return { std::max(2, int(size.width() * scale) & ~1), std::max(2, int(size.height() * scale) & ~1) };
}

// A 32-bit top-down DIB to read the screen or a window into.
class CaptureBitmap {
public:
    ~CaptureBitmap() { release(); }

    bool ensure(HDC reference, IntSize size)
    {
        if (m_bitmap && size == m_size)
            return true;
        release();
        BITMAPINFO info { };
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size.width();
        info.bmiHeader.biHeight = -size.height();
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        m_dc = CreateCompatibleDC(reference);
        if (!m_dc)
            return false;
        m_bitmap = CreateDIBSection(m_dc, &info, DIB_RGB_COLORS, &m_pixels, nullptr, 0);
        if (!m_bitmap || !m_pixels) {
            release();
            return false;
        }
        m_previous = SelectObject(m_dc, m_bitmap);
        m_size = size;
        return true;
    }

    HDC dc() const { return m_dc; }
    const uint8_t* pixels() const { return static_cast<const uint8_t*>(m_pixels); }
    int stride() const { return m_size.width() * 4; }
    IntSize size() const { return m_size; }

private:
    void release()
    {
        if (m_dc && m_previous)
            SelectObject(m_dc, m_previous);
        if (m_bitmap)
            DeleteObject(m_bitmap);
        if (m_dc)
            DeleteDC(m_dc);
        m_dc = nullptr;
        m_bitmap = nullptr;
        m_previous = nullptr;
        m_pixels = nullptr;
        m_size = { };
    }

    HDC m_dc { nullptr };
    HBITMAP m_bitmap { nullptr };
    HGDIOBJ m_previous { nullptr };
    void* m_pixels { nullptr };
    IntSize m_size;
};

// Draws the pointer where it is, for a picture whose top left is `origin`
// on the screen.
static void drawCursor(HDC dc, POINT origin)
{
    CURSORINFO cursor { };
    cursor.cbSize = sizeof(cursor);
    if (!GetCursorInfo(&cursor) || !(cursor.flags & CURSOR_SHOWING) || !cursor.hCursor)
        return;
    ICONINFO icon { };
    if (!GetIconInfo(cursor.hCursor, &icon))
        return;
    DrawIconEx(dc, cursor.ptScreenPos.x - int(icon.xHotspot) - origin.x, cursor.ptScreenPos.y - int(icon.yHotspot) - origin.y, cursor.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
    if (icon.hbmMask)
        DeleteObject(icon.hbmMask);
    if (icon.hbmColor)
        DeleteObject(icon.hbmColor);
}

void WinDisplayCaptureSource::captureLoop()
{
    PhysicalPixelsScope physicalPixels;
    CaptureBitmap bitmap;
    HDC screenDC = GetDC(nullptr);
    auto next = MonotonicTime::now();
    bool failed = false;
    while (true) {
        {
            Locker locker { m_lock };
            if (!m_running)
                break;
            auto now = MonotonicTime::now();
            if (next > now) {
                m_condition.waitFor(m_lock, next - now);
                if (!m_running)
                    break;
            }
        }
        double rate = std::clamp(m_captureFrameRate.load(), 1.0, 60.0);
        next = std::max(next + Seconds(1 / rate), MonotonicTime::now());

        IntSize captureSize;
        POINT origin { };
        if (m_window) {
            RECT rect { };
            if (!IsWindow(m_window) || !GetWindowRect(m_window, &rect)) {
                failed = true;
                break;
            }
            // A minimized window keeps its last picture.
            if (IsIconic(m_window))
                continue;
            captureSize = IntSize(rect.right - rect.left, rect.bottom - rect.top);
            origin = { rect.left, rect.top };
        } else {
            auto screen = screenNamed(m_screenName);
            if (!screen) {
                failed = true;
                break;
            }
            captureSize = IntSize(screen->rect.right - screen->rect.left, screen->rect.bottom - screen->rect.top);
            origin = { screen->rect.left, screen->rect.top };
        }
        if (captureSize.width() < 2 || captureSize.height() < 2 || !bitmap.ensure(screenDC, captureSize))
            continue;

        if (m_window) {
            if (!PrintWindow(m_window, bitmap.dc(), PW_RENDERFULLCONTENT))
                continue;
        } else if (!BitBlt(bitmap.dc(), 0, 0, captureSize.width(), captureSize.height(), screenDC, origin.x, origin.y, SRCCOPY))
            continue;
        drawCursor(bitmap.dc(), origin);
        GdiFlush();

        auto outputSize = fitWithin(captureSize, { m_outputWidth.load(), m_outputHeight.load() });
        auto time = currentMediaTime();
        auto picture = VideoFrameHaiku::create(VideoFrameHaiku::Format::I420, outputSize, time);
        auto& y = picture->plane(0);
        auto& u = picture->plane(1);
        auto& v = picture->plane(2);
        int status;
        if (outputSize == captureSize)
            status = libyuv::ARGBToI420(bitmap.pixels(), bitmap.stride(), y.data, y.stride, u.data, u.stride, v.data, v.stride, captureSize.width(), captureSize.height());
        else {
            auto full = VideoFrameHaiku::create(VideoFrameHaiku::Format::I420, captureSize, time);
            auto& fullY = full->plane(0);
            auto& fullU = full->plane(1);
            auto& fullV = full->plane(2);
            status = libyuv::ARGBToI420(bitmap.pixels(), bitmap.stride(), fullY.data, fullY.stride, fullU.data, fullU.stride, fullV.data, fullV.stride, captureSize.width(), captureSize.height());
            if (!status)
                status = libyuv::I420Scale(fullY.data, fullY.stride, fullU.data, fullU.stride, fullV.data, fullV.stride, captureSize.width(), captureSize.height(),
                    y.data, y.stride, u.data, u.stride, v.data, v.stride, outputSize.width(), outputSize.height(), libyuv::kFilterBox);
        }
        if (status)
            continue;
        if (outputSize != intrinsicSize()) {
            callOnMainThread([weakThis = ThreadSafeWeakPtr { *this }, outputSize] {
                if (RefPtr protectedThis = weakThis.get())
                    protectedThis->setIntrinsicSize(outputSize);
            });
        }
        if (!muted())
            dispatchVideoFrameToObservers(picture.get(), { });
    }
    ReleaseDC(nullptr, screenDC);
    if (failed) {
        // The window closed or the screen went away: the track ends.
        callOnMainThread([weakThis = ThreadSafeWeakPtr { *this }] {
            if (RefPtr protectedThis = weakThis.get())
                protectedThis->captureFailed();
        });
    }
}

// Microphone.

class WinAudioCaptureSource;

// A recording endpoint through WASAPI in shared mode, 32-bit float at
// 48 kHz (Windows converts), read on a thread of its own. The sources of one
// endpoint in this process share it.
class WinSharedMicrophone {
    WTF_MAKE_NONCOPYABLE(WinSharedMicrophone);
    WTF_DEPRECATED_MAKE_FAST_ALLOCATED(WinSharedMicrophone);
public:
    // Main thread, all of them.
    static WinSharedMicrophone& forDevice(const String& persistentId);
    static WinSharedMicrophone* existing(const String& persistentId);
    static void releaseIfUnused(const String& persistentId);
    // Whether the endpoint can be recorded now; the error a page gets
    // otherwise.
    static CaptureSourceError check(const String& persistentId);

    explicit WinSharedMicrophone(const String& persistentId)
        : m_persistentId(persistentId)
    {
    }
    ~WinSharedMicrophone() { stop(); }

    bool addSource(WinAudioCaptureSource&);
    void removeSource(WinAudioCaptureSource&);
    double sampleRate() const { return m_sampleRate; }

private:
    struct Source {
        ThreadSafeWeakPtr<WinAudioCaptureSource> source;
        const WinAudioCaptureSource* identity;
    };

    bool hasSources();
    bool start();
    void stop();
    void captureLoop();
    void samplesReceived(std::span<const float>, unsigned channels, double rate);
    void failSources();

    const String m_persistentId;
    RefPtr<Thread> m_thread;
    std::atomic<bool> m_running { false };
    std::atomic<double> m_sampleRate { 0 };
    Lock m_lock;
    Vector<Source> m_sources WTF_GUARDED_BY_LOCK(m_lock);
    // On the capture thread only.
    Vector<float> m_pending;
    Vector<float> m_unprocessed;
};

class WinAudioCaptureSource final : public RealtimeMediaSource, public ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr<WinAudioCaptureSource, WTF::DestructionThread::MainRunLoop> {
public:
    static CaptureSourceOrError create(const CaptureDevice&, MediaDeviceHashSalts&&, const MediaConstraints*, std::optional<PageIdentifier>);
    ~WinAudioCaptureSource();

    WTF_ABSTRACT_THREAD_SAFE_REF_COUNTED_AND_CAN_MAKE_WEAK_PTR_IMPL;

    const RealtimeMediaSourceCapabilities& capabilities() final;
    const RealtimeMediaSourceSettings& settings() final;

private:
    WinAudioCaptureSource(const CaptureDevice&, MediaDeviceHashSalts&&, std::optional<PageIdentifier>);

    bool isCaptureSource() const final { return true; }
    CaptureDevice::DeviceType deviceType() const final { return m_isComputerSound ? CaptureDevice::DeviceType::SystemAudio : CaptureDevice::DeviceType::Microphone; }
    void startProducingData() final;
    void stopProducingData() final;
    void settingsDidChange(OptionSet<RealtimeMediaSourceSettings::Flag>) final;
    void configurationChanged() final;

    friend class WinSharedMicrophone;
    void disconnect();
    bool wantsVoiceProcessing() const { return m_voiceProcessing; }
    void samplesReceived(std::span<const float>, unsigned channels, double rate);

    const bool m_isComputerSound;
    bool m_connected { false };
    Vector<float> m_samples;
    std::atomic<bool> m_voiceProcessing { false };
    uint64_t m_framesSent { 0 };
    MediaTime m_baseTime { MediaTime::invalidTime() };
    std::atomic<float> m_gain { 1 };
    std::optional<RealtimeMediaSourceCapabilities> m_capabilities;
    std::optional<RealtimeMediaSourceSettings> m_currentSettings;
};

static bool voiceProcessingAvailable()
{
#if USE(LIBWEBRTC)
    return HaikuVoiceProcessing::isAvailable();
#else
    return false;
#endif
}

static HashMap<String, std::unique_ptr<WinSharedMicrophone>>& sharedMicrophones()
{
    ASSERT(isMainThread());
    static NeverDestroyed<HashMap<String, std::unique_ptr<WinSharedMicrophone>>> microphones;
    return microphones;
}

WinSharedMicrophone& WinSharedMicrophone::forDevice(const String& persistentId)
{
    return *sharedMicrophones().ensure(persistentId, [&] {
        return makeUnique<WinSharedMicrophone>(persistentId);
    }).iterator->value;
}

WinSharedMicrophone* WinSharedMicrophone::existing(const String& persistentId)
{
    return sharedMicrophones().get(persistentId);
}

void WinSharedMicrophone::releaseIfUnused(const String& persistentId)
{
    auto iterator = sharedMicrophones().find(persistentId);
    if (iterator != sharedMicrophones().end() && !iterator->value->hasSources())
        sharedMicrophones().remove(iterator);
}

bool WinSharedMicrophone::hasSources()
{
    Locker locker { m_lock };
    return !m_sources.isEmpty();
}

// An initialized client for the endpoint in the format captureLoop() reads.
static HRESULT openAudioClient(const String& persistentId, ComPtr<IAudioClient>& client, WAVEFORMATEXTENSIBLE& format, HANDLE event)
{
    const bool computerSound = persistentId == computerSoundId;
    unsigned channels = 2;
    HRESULT result;
    if (computerSound) {
        // It has no format of its own.
        result = ComputerSoundActivation::activate(client);
        if (FAILED(result))
            return result;
    } else {
        auto enumerator = audioDeviceEnumerator();
        if (!enumerator)
            return E_FAIL;
        ComPtr<IMMDevice> device;
        auto id = persistentId.wideCharacters();
        result = enumerator->GetDevice(id.span().data(), &device);
        if (SUCCEEDED(result))
            result = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.ReleaseAndGetAddressOf()));
        WAVEFORMATEX* mix = nullptr;
        if (SUCCEEDED(result))
            result = client->GetMixFormat(&mix);
        if (FAILED(result))
            return result;
        channels = std::clamp<unsigned>(mix->nChannels, 1, 2);
        CoTaskMemFree(mix);
    }

    format = { };
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = static_cast<WORD>(channels);
    format.Format.nSamplesPerSec = 48000;
    format.Format.wBitsPerSample = 32;
    format.Format.nBlockAlign = static_cast<WORD>(channels * sizeof(float));
    format.Format.nAvgBytesPerSec = 48000 * format.Format.nBlockAlign;
    format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    format.Samples.wValidBitsPerSample = 32;
    format.dwChannelMask = channels == 1 ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
    format.SubFormat = floatSubtype;
    // 20 ms of buffer; Windows converts the endpoint's format to this one.
    DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY | (event ? AUDCLNT_STREAMFLAGS_EVENTCALLBACK : 0)
        | (computerSound ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0);
    result = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 200000, 0, &format.Format, nullptr);
    if (SUCCEEDED(result) && event)
        result = client->SetEventHandle(event);
    return result;
}

CaptureSourceError WinSharedMicrophone::check(const String& persistentId)
{
    if (auto* microphone = existing(persistentId); microphone && microphone->m_running)
        return { };
    initializeComOnMainThread();
    ComPtr<IAudioClient> client;
    WAVEFORMATEXTENSIBLE format { };
    HRESULT result = openAudioClient(persistentId, client, format, nullptr);
    if (FAILED(result)) {
        if (traceEnabled())
            WTFLogAlways("Summit capture: microphone check failed: 0x%08lx", result);
        return deviceError(result, persistentId == computerSoundId ? "computer's sound"_s : "microphone"_s);
    }
    return { };
}

bool WinSharedMicrophone::addSource(WinAudioCaptureSource& source)
{
    if (!m_running && !start())
        return false;
    Locker locker { m_lock };
    m_sources.append({ ThreadSafeWeakPtr { source }, &source });
    return true;
}

void WinSharedMicrophone::removeSource(WinAudioCaptureSource& source)
{
    {
        Locker locker { m_lock };
        m_sources.removeFirstMatching([&](auto& entry) {
            return entry.identity == &source;
        });
    }
    if (!hasSources())
        stop();
}

bool WinSharedMicrophone::start()
{
    // The capture thread opens the endpoint (in its own apartment) and says
    // how that went before it reads.
    struct Start {
        Lock lock;
        Condition condition;
        std::optional<bool> opened;
    };
    auto startup = std::make_shared<Start>();
    m_running = true;
    m_thread = Thread::create("Summit microphone"_s, [this, startup] {
        ComThreadScope com;
        HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        WAVEFORMATEXTENSIBLE format { };
        HRESULT result = event ? openAudioClient(m_persistentId, client, format, event) : E_FAIL;
        if (SUCCEEDED(result))
            result = client->GetService(IID_PPV_ARGS(&capture));
        if (SUCCEEDED(result))
            result = client->Start();
        if (FAILED(result))
            WTFLogAlways("Summit: the microphone could not be started (0x%08lx)", result);
        unsigned channels = format.Format.nChannels;
        double rate = format.Format.nSamplesPerSec;
        m_sampleRate = rate;
        {
            Locker locker { startup->lock };
            startup->opened = SUCCEEDED(result);
            startup->condition.notifyAll();
        }
        bool failed = false;
        Vector<float> samples;
        // While nothing plays the computer's sound may send nothing. The
        // pause is filled, or what comes after it would be too early.
        const bool computerSound = m_persistentId == computerSoundId;
        const auto began = MonotonicTime::now();
        auto lastPacket = began;
        uint64_t sent = 0;
        while (SUCCEEDED(result) && m_running) {
            WaitForSingleObject(event, computerSound ? 20 : 100);
            UINT32 packet = 0;
            while (m_running && SUCCEEDED(result = capture->GetNextPacketSize(&packet)) && packet) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(result = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr)))
                    break;
                samples.resize(size_t(frames) * channels);
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
                    samples.fill(0);
                else
                    memcpy(samples.mutableSpan().data(), data, samples.size() * sizeof(float));
                capture->ReleaseBuffer(frames);
                samplesReceived(samples.span(), channels, rate);
                sent += frames;
                lastPacket = MonotonicTime::now();
            }
            if (computerSound && SUCCEEDED(result) && MonotonicTime::now() - lastPacket > 100_ms) {
                auto due = static_cast<uint64_t>((MonotonicTime::now() - began - 20_ms).seconds() * rate);
                if (due > sent) {
                    auto frames = std::min<uint64_t>(due - sent, rate / 4);
                    samples.fill(0, frames * channels);
                    samplesReceived(samples.span(), channels, rate);
                    sent += frames;
                }
            }
            if (FAILED(result))
                failed = true;
        }
        if (client)
            client->Stop();
        if (event)
            CloseHandle(event);
        if (failed && m_running) {
            // Unplugged, or taken for exclusive use: the tracks end.
            WTFLogAlways("Summit: the microphone stopped (0x%08lx)", result);
            failSources();
        }
    }, ThreadType::Audio, Thread::QOS::UserInteractive);

    Locker locker { startup->lock };
    startup->condition.waitFor(startup->lock, 5_s, [&] {
        return startup->opened.has_value();
    });
    if (startup->opened.value_or(false))
        return true;
    stop();
    return false;
}

void WinSharedMicrophone::stop()
{
    m_running = false;
    if (m_thread) {
        m_thread->waitForCompletion();
        m_thread = nullptr;
    }
    m_pending.clear();
}

void WinSharedMicrophone::failSources()
{
    Vector<ThreadSafeWeakPtr<WinAudioCaptureSource>> sources;
    {
        Locker locker { m_lock };
        for (auto& entry : m_sources)
            sources.append(entry.source);
    }
    for (auto& source : sources) {
        callOnMainThread([source = WTF::move(source)] {
            if (RefPtr protectedSource = source.get())
                protectedSource->captureFailed();
        });
    }
}

void WinSharedMicrophone::samplesReceived(std::span<const float> samples, unsigned channels, double rate)
{
    Locker locker { m_lock };
    Vector<std::pair<RefPtr<WinAudioCaptureSource>, bool>, 4> takers;
    bool anyProcessed = false;
    bool anyUnprocessed = false;
    for (auto& entry : m_sources) {
        RefPtr source = entry.source.get();
        if (!source || !source->isProducingData())
            continue;
        bool processed = source->wantsVoiceProcessing();
        (processed ? anyProcessed : anyUnprocessed) = true;
        takers.append({ WTF::move(source), processed });
    }

#if USE(LIBWEBRTC)
    // Voice processing keeps the state of one stream: the samples go through
    // it once, whatever the number of sources that want it, 10 ms at a time.
    if (anyProcessed) {
        m_pending.append(samples);
        size_t chunk = static_cast<size_t>(rate / 100) * channels;
        size_t offset = 0;
        while (m_pending.size() - offset >= chunk) {
            auto block = m_pending.mutableSpan().subspan(offset, chunk);
            if (anyUnprocessed) {
                m_unprocessed.clear();
                m_unprocessed.append(block);
            }
            HaikuVoiceProcessing::singleton().processCapture(block, channels, static_cast<unsigned>(rate), true, true, true);
            for (auto& [source, processed] : takers)
                source->samplesReceived(processed ? std::span<const float> { block } : std::span<const float> { m_unprocessed.span() }, channels, rate);
            offset += chunk;
        }
        if (offset)
            m_pending.removeAt(0, offset);
        return;
    }
#else
    UNUSED_VARIABLE(anyProcessed);
    UNUSED_VARIABLE(anyUnprocessed);
#endif
    m_pending.clear();
    for (auto& [source, processed] : takers)
        source->samplesReceived(samples, channels, rate);
}

CaptureSourceOrError WinAudioCaptureSource::create(const CaptureDevice& device, MediaDeviceHashSalts&& hashSalts, const MediaConstraints* constraints, std::optional<PageIdentifier> pageIdentifier)
{
    // Without constraints WebCore is only choosing a device for the request:
    // a device another program holds stays a candidate, so the page gets
    // NotReadableError when the stream is created, not NotFoundError.
    if (auto error = WinSharedMicrophone::check(device.persistentId()); error && (constraints || error.denialReason == MediaAccessDenialReason::PermissionDenied))
        return CaptureSourceOrError(WTF::move(error));
    auto source = adoptRef(*new WinAudioCaptureSource(device, WTF::move(hashSalts), pageIdentifier));
    if (constraints) {
        if (auto error = source->applyConstraints(*constraints))
            return CaptureSourceOrError(CaptureSourceError { error->invalidConstraint });
    }
    return CaptureSourceOrError(WTF::move(source));
}

WinAudioCaptureSource::WinAudioCaptureSource(const CaptureDevice& device, MediaDeviceHashSalts&& hashSalts, std::optional<PageIdentifier> pageIdentifier)
    : RealtimeMediaSource(device, WTF::move(hashSalts), pageIdentifier)
    , m_isComputerSound(device.type() == CaptureDevice::DeviceType::SystemAudio)
{
    initializeSampleRate(48000);
    initializeVolume(1);
    // Echo cancellation, noise suppression and gain control (libwebrtc's
    // audio processing) are on unless the page turns them off. The
    // computer's sound is no voice next to a loudspeaker: never.
    initializeEchoCancellation(!m_isComputerSound && voiceProcessingAvailable());
    m_voiceProcessing = echoCancellation();
}

WinAudioCaptureSource::~WinAudioCaptureSource()
{
    disconnect();
}

const RealtimeMediaSourceCapabilities& WinAudioCaptureSource::capabilities()
{
    if (!m_capabilities) {
        RealtimeMediaSourceCapabilities capabilities(settings().supportedConstraints());
        capabilities.setDeviceId(hashedId());
        capabilities.setGroupId(hashedGroupId());
        capabilities.setVolume({ 0.0, 1.0 });
        capabilities.setSampleRate({ 8000, 192000 });
        capabilities.setEchoCancellation(!m_isComputerSound && voiceProcessingAvailable() ? RealtimeMediaSourceCapabilities::EchoCancellation::OnOrOff : RealtimeMediaSourceCapabilities::EchoCancellation::Off);
        m_capabilities = WTF::move(capabilities);
    }
    return *m_capabilities;
}

const RealtimeMediaSourceSettings& WinAudioCaptureSource::settings()
{
    if (!m_currentSettings) {
        RealtimeMediaSourceSettings settings;
        settings.setDeviceId(hashedId());
        settings.setGroupId(hashedGroupId());
        settings.setLabel(name());
        RealtimeMediaSourceSupportedConstraints supportedConstraints;
        supportedConstraints.setSupportsDeviceId(true);
        supportedConstraints.setSupportsGroupId(true);
        supportedConstraints.setSupportsEchoCancellation(true);
        supportedConstraints.setSupportsVolume(true);
        supportedConstraints.setSupportsSampleRate(true);
        settings.setSupportedConstraints(supportedConstraints);
        m_currentSettings = WTF::move(settings);
    }
    m_currentSettings->setVolume(volume());
    m_currentSettings->setSampleRate(sampleRate());
    m_currentSettings->setEchoCancellation(echoCancellation());
    return *m_currentSettings;
}

void WinAudioCaptureSource::configurationChanged()
{
    m_currentSettings = std::nullopt;
    m_capabilities = std::nullopt;
    RealtimeMediaSource::configurationChanged();
}

void WinAudioCaptureSource::settingsDidChange(OptionSet<RealtimeMediaSourceSettings::Flag> flags)
{
    m_currentSettings = std::nullopt;
    if (flags.contains(RealtimeMediaSourceSettings::Flag::Volume))
        m_gain = volume();
    if (flags.contains(RealtimeMediaSourceSettings::Flag::EchoCancellation))
        m_voiceProcessing = echoCancellation() && !m_isComputerSound && voiceProcessingAvailable();
}

void WinAudioCaptureSource::startProducingData()
{
    if (m_connected)
        return;
    m_framesSent = 0;
    m_baseTime = MediaTime::invalidTime();
    m_gain = volume();
    auto& microphone = WinSharedMicrophone::forDevice(persistentID());
    if (!microphone.addSource(*this)) {
        WinSharedMicrophone::releaseIfUnused(persistentID());
        captureFailed();
        return;
    }
    m_connected = true;
    auto rate = microphone.sampleRate();
    if (rate > 0 && rate != sampleRate()) {
        callOnMainThread([weakThis = ThreadSafeWeakPtr { *this }, rate] {
            if (RefPtr protectedThis = weakThis.get())
                protectedThis->setSampleRate(rate);
        });
    }
}

void WinAudioCaptureSource::stopProducingData()
{
    disconnect();
}

void WinAudioCaptureSource::disconnect()
{
    if (!m_connected)
        return;
    m_connected = false;
    if (auto* microphone = WinSharedMicrophone::existing(persistentID())) {
        microphone->removeSource(*this);
        WinSharedMicrophone::releaseIfUnused(persistentID());
    }
}

void WinAudioCaptureSource::samplesReceived(std::span<const float> samples, unsigned channels, double rate)
{
    if (!isProducingData() || !channels)
        return;
    float gain = m_gain;
    m_samples.resize(samples.size());
    for (size_t i = 0; i < samples.size(); ++i)
        m_samples[i] = samples[i] * gain;
    size_t frames = m_samples.size() / channels;
    if (m_baseTime.isInvalid())
        m_baseTime = currentMediaTime();
    auto time = m_baseTime + MediaTime(m_framesSent * 1000000 / uint64_t(rate), 1000000);
    m_framesSent += frames;
    HaikuAudioData audioData(m_samples.span(), channels, MonotonicTime::fromRawSeconds(time.toDouble()));
    HaikuAudioStreamDescription description(rate, channels);
    audioSamplesAvailable(time, audioData, description, frames);
}

// Factories.

class WinAudioCaptureFactory final : public AudioCaptureFactory {
public:
    static WinAudioCaptureFactory& singleton()
    {
        static NeverDestroyed<WinAudioCaptureFactory> factory;
        return factory;
    }

private:
    CaptureSourceOrError createAudioCaptureSource(const CaptureDevice& device, MediaDeviceHashSalts&& hashSalts, const MediaConstraints* constraints, std::optional<PageIdentifier> pageIdentifier) final
    {
        // Only by its name, never as a microphone.
        if ((device.type() == CaptureDevice::DeviceType::SystemAudio) != (device.persistentId() == computerSoundId))
            return CaptureSourceOrError(CaptureSourceError { "No such device"_s, MediaAccessDenialReason::PermissionDenied });
        return WinAudioCaptureSource::create(device, WTF::move(hashSalts), constraints, pageIdentifier);
    }
    CaptureDeviceManager& audioCaptureDeviceManager() final { return WinCaptureDeviceManager::microphones(); }
    const Vector<CaptureDevice>& speakerDevices() const final { return m_speakers; }
    Vector<CaptureDevice> m_speakers;
};

class WinVideoCaptureFactory final : public VideoCaptureFactory {
public:
    static WinVideoCaptureFactory& singleton()
    {
        static NeverDestroyed<WinVideoCaptureFactory> factory;
        return factory;
    }

private:
    CaptureSourceOrError createVideoCaptureSource(const CaptureDevice& device, MediaDeviceHashSalts&& hashSalts, const MediaConstraints* constraints, std::optional<PageIdentifier> pageIdentifier) final
    {
        return WinVideoCaptureSource::create(device, WTF::move(hashSalts), constraints, pageIdentifier);
    }
    CaptureDeviceManager& videoCaptureDeviceManager() final { return WinCaptureDeviceManager::cameras(); }
};

class WinDisplayCaptureFactory final : public DisplayCaptureFactory {
public:
    static WinDisplayCaptureFactory& singleton()
    {
        static NeverDestroyed<WinDisplayCaptureFactory> factory;
        return factory;
    }

private:
    CaptureSourceOrError createDisplayCaptureSource(const CaptureDevice& device, MediaDeviceHashSalts&& hashSalts, const MediaConstraints* constraints, std::optional<PageIdentifier> pageIdentifier) final
    {
        return WinDisplayCaptureSource::create(device, WTF::move(hashSalts), constraints, pageIdentifier);
    }
    DisplayCaptureManager& displayCaptureDeviceManager() final { return WinDisplayCaptureDeviceManager::singleton(); }
};

AudioCaptureFactory& RealtimeMediaSourceCenter::defaultAudioCaptureFactory()
{
    return WinAudioCaptureFactory::singleton();
}

VideoCaptureFactory& RealtimeMediaSourceCenter::defaultVideoCaptureFactory()
{
    return WinVideoCaptureFactory::singleton();
}

DisplayCaptureFactory& RealtimeMediaSourceCenter::defaultDisplayCaptureFactory()
{
    return WinDisplayCaptureFactory::singleton();
}

} // namespace WebCore

#endif // ENABLE(MEDIA_STREAM) && USE(SUMMIT)
