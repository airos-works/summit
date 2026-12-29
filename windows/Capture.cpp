// Camera, microphone and screen sharing for pages (#606): the prompt, the
// screen picker, Windows' own privacy settings, and the notice that shows
// a page is capturing with its Stop button. Answers are kept as on air/OS
// and Linux (Profile::sitePermissions "camera" and "microphone"); screens
// are asked for every time.
#include "Browser.h"
#include "DialogLook.h"
#include "MediaPanel.h"
#include "SiteQuestions.h"
#include <commctrl.h>
#include <shellapi.h>
#include <WebKit/WKArray.h>
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <WebKit/WKString.h>
#include <WebKit/WKUserMediaPermissionRequest.h>
#include <array>
#include <ctime>

extern "C" __declspec(dllimport) void WKSummitStopMediaCapture(WKPageRef, uint32_t kinds);
extern "C" __declspec(dllimport) bool WKSummitSharesComputerSound(WKPageRef);

namespace summit::win {
namespace {
constexpr uint32_t cameraState = kWKMediaHasActiveVideoCaptureDevice | kWKMediaHasMutedVideoCaptureDevice;
constexpr uint32_t microphoneState = kWKMediaHasActiveAudioCaptureDevice | kWKMediaHasMutedAudioCaptureDevice;
constexpr uint32_t displayState = kWKMediaHasActiveScreenCaptureDevice | kWKMediaHasMutedScreenCaptureDevice
    | kWKMediaHasActiveWindowCaptureDevice | kWKMediaHasMutedWindowCaptureDevice;
// Not among WebKit's own bits (WKMediaState): the computer's sound (#962).
constexpr uint32_t computerSoundState = 1u << 31;

Tab& from(const void* info)
{
    return *static_cast<Tab*>(const_cast<void*>(info));
}

// Whether a tab is still open after a dialog: the page may close itself
// (or its window) while the person decides.
bool stillOpen(Application& app, const Tab* tab)
{
    for (const auto& window : app.windows)
        for (const auto& candidate : window->tabs)
            if (candidate.get() == tab) return !window->closing;
    return false;
}

std::vector<std::wstring> strings(WKArrayRef array)
{
    std::vector<std::wstring> result;
    for (size_t i = 0, count = array ? WKArrayGetSize(array) : 0; i < count; ++i)
        result.push_back(string(static_cast<WKStringRef>(WKArrayGetItemAtIndex(array, i))));
    return result;
}

// The screens and windows the web process offers, named as the person sees them.
std::wstring displayName(const std::wstring& id)
{
    if (id.starts_with(L"win-screen:")) {
        struct Search {
            std::wstring device;
            int index = 0, found = 0;
            RECT rect {};
        } search { id.substr(11) };
        // The primary screen is "Screen 1", as the web process numbers them.
        MONITORINFOEXW primary { };
        primary.cbSize = sizeof(primary);
        if (GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &primary) && search.device == primary.szDevice)
            return L"Entire screen" + std::wstring(GetSystemMetrics(SM_CMONITORS) > 1 ? L" 1 (main)" : L"");
        EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM data) -> BOOL {
            auto& search = *reinterpret_cast<Search*>(data);
            MONITORINFOEXW info { };
            info.cbSize = sizeof(info);
            if (!GetMonitorInfoW(monitor, &info) || (info.dwFlags & MONITORINFOF_PRIMARY)) return TRUE;
            ++search.index;
            if (search.device == info.szDevice) search.found = search.index + 1;
            return TRUE;
        }, reinterpret_cast<LPARAM>(&search));
        return L"Entire screen " + std::to_wstring(search.found ? search.found : 2);
    }
    if (id.starts_with(L"win-window:")) {
        auto window = reinterpret_cast<HWND>(static_cast<uintptr_t>(wcstoull(id.c_str() + 11, nullptr, 16)));
        auto title = IsWindow(window) ? windowText(window) : std::wstring();
        if (title.size() > 80) title = title.substr(0, 79) + L"…";
        return L"Window: " + (title.empty() ? std::wstring(L"untitled") : title);
    }
    return id;
}

// getDisplayMedia(): which screen or window, chosen in a dialog with the
// page's site in it, and whether the computer's sound goes with it when the
// page asks for sound (#962). Empty when the person cancels.
std::wstring chooseDisplay(HWND parent, int64_t tab, const std::string& origin, const std::wstring& site, const std::vector<std::wstring>& ids, bool offerSound, bool& withSound)
{
    std::vector<std::wstring> names;
    std::vector<TASKDIALOG_BUTTON> choices;
    // Screens first, then the windows front to back, as many as fit.
    for (const auto& id : ids) {
        if (names.size() == 24) break;
        names.push_back(displayName(id));
    }
    for (size_t i = 0; i < names.size(); ++i)
        choices.push_back({ static_cast<int>(1000 + i), names[i].c_str() });
    TASKDIALOG_BUTTON buttons[] = { { IDOK, L"&Share" }, { IDCANCEL, L"Cancel" } };
    auto instruction = L"Share your screen with " + site + L"?";
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = parent;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.pszWindowTitle = L"Summit";
    config.pszMainIcon = TD_INFORMATION_ICON;
    config.pszMainInstruction = instruction.c_str();
    config.pszContent = L"The site sees everything in what you choose until you stop sharing. "
                        L"Summit shows a notice with a Stop button while it lasts.";
    config.cButtons = 2;
    config.pButtons = buttons;
    config.nDefaultButton = IDCANCEL;
    config.cRadioButtons = static_cast<UINT>(choices.size());
    config.pRadioButtons = choices.data();
    config.nDefaultRadioButton = choices.empty() ? 0 : choices.front().nButtonID;
    // Off until it is chosen: it takes along what other apps play.
    config.pszVerificationText = offerSound ? L"Share the computer’s sound too, from all apps" : nullptr;
    int button = 0, choice = 0;
    BOOL sound = FALSE;
    if (choices.empty() || FAILED(askOnPage(config, tab, origin, IDOK, &button, &choice, &sound)) || button != IDOK
        || choice < 1000 || static_cast<size_t>(choice - 1000) >= names.size())
        return {};
    withSound = offerSound && sound;
    return ids[choice - 1000];
}

// Allow or not, and whether to remember it for the site.
std::pair<bool, bool> askCapture(HWND parent, int64_t tab, const std::string& origin, const std::wstring& site, bool camera, bool microphone, bool rememberable)
{
    std::wstring what = camera && microphone ? L"use your camera and microphone" : camera ? L"use your camera" : L"use your microphone";
    auto instruction = L"Allow " + site + L" to " + what + L"?";
    TASKDIALOG_BUTTON buttons[] = { { IDYES, L"&Allow" }, { IDNO, L"&Don’t allow" } };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = parent;
    // Not ticked (#485): one click must not give a site a device for ever.
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.pszWindowTitle = L"Summit";
    config.pszMainIcon = TD_INFORMATION_ICON;
    config.pszMainInstruction = instruction.c_str();
    config.pszContent = rememberable ? L"Summit shows a notice while it does."
                                     : L"Summit shows a notice while it does. This private window doesn’t keep your answer.";
    config.pszVerificationText = rememberable ? L"Remember for this site" : nullptr;
    config.cButtons = 2;
    config.pButtons = buttons;
    config.nDefaultButton = IDNO;
    int button = 0;
    BOOL remember = FALSE;
    if (FAILED(askOnPage(config, tab, origin, IDYES, &button, nullptr, &remember)))
        return { false, false };
    // Esc, or the page going, is no answer for the next time.
    return { button == IDYES, rememberable && remember && (button == IDYES || button == IDNO) };
}

void decide(Tab& tab, WKSecurityOriginRef topOrigin, WKUserMediaPermissionRequestRef request)
{
    auto& window = tab.window;
    auto& app = window.app;
    // Tor windows share no device: what a camera, a microphone or a screen
    // shows could say who the person is (#609 keeps WebRTC off there too).
    if (window.tor || window.closing) {
        WKUserMediaPermissionRequestDeny(request, kWKPermissionDenied);
        return;
    }
    auto origin = utf8(string(adopt(WKSecurityOriginCopyToString(topOrigin)).get()));
    auto host = AddressHost(origin);
    auto site = wide(host.empty() ? origin : DisplayText(host, 80));
    HWND parent = window.tab() == &tab ? window.hwnd : nullptr;
    auto videos = strings(adopt(WKUserMediaPermissionRequestVideoDeviceUIDs(request)).get());
    auto audios = strings(adopt(WKUserMediaPermissionRequestAudioDeviceUIDs(request)).get());

    if (WKUserMediaPermissionRequestRequiresDisplayCapture(request)) {
        // Only the selected tab may ask (WebKit wants focus for it too).
        WKRetain(request);
        bool withSound = false;
        auto chosen = parent ? chooseDisplay(parent, tab.id, origin, site, videos, !audios.empty(), withSound) : std::wstring();
        auto release = adopt(request);
        if (chosen.empty() || !stillOpen(app, &tab)) {
            WKUserMediaPermissionRequestDeny(request, kWKPermissionDenied);
            return;
        }
        WKUserMediaPermissionRequestAllow(request, withSound ? wkString(audios.front()).get() : nullptr, wkString(chosen).get());
        return;
    }

    bool camera = WKUserMediaPermissionRequestRequiresCameraCapture(request);
    bool microphone = WKUserMediaPermissionRequestRequiresMicrophoneCapture(request);
    if ((camera && videos.empty()) || (microphone && audios.empty())) {
        WKUserMediaPermissionRequestDeny(request, kWKNoCaptureDevices);
        return;
    }
    // Saved answers (as air/OS and Linux keep them); answers given for a
    // time lapse (#344). A private window uses a saved "no" but asks again
    // instead of using a saved "yes", and keeps nothing.
    auto& profile = app.profile;
    if (!profile.DropExpiredSitePermissions(static_cast<int64_t>(std::time(nullptr))).empty())
        app.schedule();
    std::vector<std::string> permissions;
    if (camera) permissions.push_back("camera");
    if (microphone) permissions.push_back("microphone");
    bool allAllowed = !permissions.empty(), anyDenied = false;
    const auto refuseHere = [&] {
        for (const auto& permission : permissions) refuseForPage(tab, permission, origin);
    };
    for (const auto& permission : permissions) {
        std::optional<bool> saved;
        if (auto list = profile.sitePermissions.find(permission); list != profile.sitePermissions.end())
            if (auto entry = list->second.find(origin); entry != list->second.end()) saved = entry->second;
        if (!saved || !*saved) allAllowed = false;
        // Nor does a page ask again that had a no (#1278), unless the site was
        // allowed since.
        if (saved ? !*saved : refusedForPage(tab, permission, origin)) anyDenied = true;
    }
    if (anyDenied) {
        WKUserMediaPermissionRequestDeny(request, kWKPermissionDenied);
        return;
    }
    // Windows' own settings come first: a page would only get an error.
    bool blockedCamera = camera && !windowsAllows(L"webcam");
    bool blockedMicrophone = microphone && !windowsAllows(L"microphone");
    if (blockedCamera || blockedMicrophone) {
        if (parent) {
            WKRetain(request);
            auto release = adopt(request);
            auto device = blockedCamera && blockedMicrophone ? L"camera and microphone" : blockedCamera ? L"camera" : L"microphone";
            auto text = site + L" asked to use your " + device + L", but Windows privacy settings don’t let desktop apps use it.\n\n"
                L"Open Windows Settings to change that?";
            if (showMessage(parent, text.c_str(), L"Summit", MB_YESNO | MB_ICONINFORMATION, L"&Open Settings", L"Not now") == IDYES)
                ShellExecuteW(parent, L"open", blockedCamera ? L"ms-settings:privacy-webcam" : L"ms-settings:privacy-microphone", nullptr, nullptr, SW_SHOWNORMAL);
            else if (stillOpen(app, &tab)) refuseHere();
        }
        WKUserMediaPermissionRequestDeny(request, kWKPermissionDenied);
        return;
    }

    auto allow = [&] {
        WKUserMediaPermissionRequestAllow(request, microphone ? wkString(audios.front()).get() : nullptr,
            camera ? wkString(videos.front()).get() : nullptr);
    };
    if (allAllowed && !tab.unrecorded()) {
        allow();
        return;
    }
    if (!parent) {
        WKUserMediaPermissionRequestDeny(request, kWKPermissionDenied);
        return;
    }
    bool rememberable = !tab.unrecorded() && app.writable;
    WKRetain(request);
    auto release = adopt(request);
    auto [allowed, remember] = askCapture(parent, tab.id, origin, site, camera, microphone, rememberable);
    if (remember) {
        bool changed = false;
        for (const auto& permission : permissions)
            changed |= profile.SetSitePermission(permission, origin, allowed);
        if (changed) app.schedule();
    }
    if (!stillOpen(app, &tab)) {
        WKUserMediaPermissionRequestDeny(request, kWKPermissionDenied);
        return;
    }
    if (allowed) return allow();
    if (!remember) refuseHere();
    WKUserMediaPermissionRequestDeny(request, kWKPermissionDenied);
}
}

// Settings › Privacy & security › Camera (webcam) or Microphone: off for
// the device, for this account, or for desktop apps.
bool windowsAllows(const wchar_t* capability)
{
    const std::wstring store = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\") + capability;
    auto denied = [](HKEY root, const std::wstring& key) {
        wchar_t value[16] {};
        DWORD size = sizeof(value);
        return RegGetValueW(root, key.c_str(), L"Value", RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS
            && !_wcsicmp(value, L"Deny");
    };
    return !denied(HKEY_LOCAL_MACHINE, store) && !denied(HKEY_CURRENT_USER, store) && !denied(HKEY_CURRENT_USER, store + L"\\NonPackaged");
}

void Tab::configureCapture(WKPageUIClientV16& ui)
{
    ui.decidePolicyForUserMediaPermissionRequest = [](WKPageRef, WKFrameRef, WKSecurityOriginRef, WKSecurityOriginRef topOrigin,
        WKUserMediaPermissionRequestRef request, const void* info) {
        decide(from(info), topOrigin, request);
    };
    // Called when what the page plays or captures changes.
    ui.isPlayingAudioDidChange = [](WKPageRef page, const void* info) {
        auto& tab = from(info);
        const bool audible = WKPageIsPlayingAudio(page);
        if (std::exchange(tab.audible, audible) != audible && !tab.window.closing) {
            tab.window.layoutStrip();
            if (audible) tab.media.heard = GetTickCount64();
            else tab.audibleUntil = TabUseNow();
            // Paused, or at its end: a paused player keeps its controls.
            MediaPanel::ask(tab);
            tab.window.mediaChanged();
        }
        tab.refreshCaptureState();
        if (tab.window.hwnd) SetTimer(tab.window.hwnd, Tab::captureTimer, 3500, nullptr);
        // Sound keeps a hidden tab awake (#692).
        if (!tab.window.closing) tab.window.app.updateFreezing();
    };
}

void Tab::refreshCaptureState()
{
    auto state = page ? WKPageGetMediaState(page) & (cameraState | microphoneState | displayState) : 0;
    if (page && WKSummitSharesComputerSound(page)) state |= computerSoundState;
    if (state == captureState) return;
    captureState = state;
    window.noticeChanged(*this);
    window.invalidate();
    // Capture keeps a hidden tab awake and a covered window drawn (#692).
    if (window.closing) return;
    window.app.updateFreezing();
    if (window.covered) window.app.updateCoverage(window);
}

uint32_t Tab::captureKinds() const
{
    return (captureState & microphoneState ? 1 : 0) | (captureState & cameraState ? 2 : 0) | (captureState & (displayState | computerSoundState) ? 4 : 0);
}

std::wstring Tab::captureNotice() const
{
    auto kinds = captureKinds();
    if (!kinds) return {};
    auto host = AddressHost(record.url);
    auto site = wide(host.empty() ? std::string("This site") : DisplayText(host, 80));
    if (kinds & 4) {
        const bool sound = captureState & computerSoundState;
        if (!(captureState & displayState))
            return L"You’re sharing the computer’s sound with " + site + L"." + (kinds & 3 ? L" It also uses your camera or microphone." : L"");
        std::wstring what = captureState & (kWKMediaHasActiveWindowCaptureDevice | kWKMediaHasMutedWindowCaptureDevice) ? L"a window" : L"your screen";
        if (sound) what += L" and the computer’s sound";
        return L"You’re sharing " + what + L" with " + site + L"." + (kinds & 3 ? L" It also uses your camera or microphone." : L"");
    }
    std::wstring what = (kinds & 3) == 3 ? L"camera and microphone" : kinds & 2 ? L"camera" : L"microphone";
    return site + L" is using your " + what + L".";
}

namespace {
// The page's origin, written as WebKit writes the top origin of a request.
std::string pageOrigin(const std::string& url)
{
    if (url.empty()) return {};
    auto origin = adopt(WKSecurityOriginCreateFromString(wkString(wide(url)).get()));
    return origin ? utf8(string(adopt(WKSecurityOriginCopyToString(origin.get())).get())) : std::string();
}
}

bool Tab::captureChoiceSaved() const
{
    auto origin = pageOrigin(record.url);
    if (origin.empty()) return false;
    const auto& saved = window.app.profile.sitePermissions;
    return std::ranges::any_of(std::array { "camera", "microphone" }, [&](const char* permission) {
        auto list = saved.find(permission);
        return list != saved.end() && list->second.contains(origin);
    });
}

// Revoking access: the site asks again next time, and loses the camera
// and microphone it has now.
void Tab::forgetCaptureChoice()
{
    auto origin = pageOrigin(record.url);
    bool changed = false;
    for (const char* permission : { "camera", "microphone" })
        changed |= window.app.profile.SetSitePermission(permission, origin, std::nullopt);
    if (changed) window.app.schedule();
    if (page && (captureKinds() & 3)) WKSummitStopMediaCapture(page, captureKinds() & 3);
}

void Tab::stopCapture()
{
    // Stop ends screen sharing when there is some, else the camera and
    // microphone; the page's tracks end.
    auto kinds = captureKinds();
    if (page && kinds) WKSummitStopMediaCapture(page, kinds & 4 ? 4 : kinds);
}
}
