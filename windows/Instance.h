#pragma once

#include <windows.h>

// A development build beside an installed Summit has a name of its own
// (native-build.ps1 -Instance): both run at once, each with its profile.
#ifndef SUMMIT_INSTANCE
#define SUMMIT_INSTANCE L""
#endif

namespace summit::win {

// The per-user launcher and browser can be on different versions until
// restart. Keep the window class and WM_COPYDATA protocol compatible.
inline constexpr wchar_t browserMutex[] = L"Local\\SummitBrowser" SUMMIT_INSTANCE;
inline constexpr wchar_t windowClass[] = L"SummitBrowserWindow" SUMMIT_INSTANCE;

// What a start was asked for: an address or a file, or a window of its own
// (--new-window, --private-window), which may have an address beside it.
enum class Launch : ULONG_PTR { Ordinary = 1, NewWindow = 2, PrivateWindow = 3 };
struct LaunchRequest {
    Launch kind = Launch::Ordinary;
    const wchar_t* address = L"";
    bool safe = false; // --safe-mode; a running Summit takes no notice of it
};

inline LaunchRequest launchRequest(int count, wchar_t** arguments)
{
    LaunchRequest request;
    int skipped = 0;
    for (int i = 1; i < count; ++i) {
        if (!lstrcmpW(arguments[i], L"--safe-mode")) request.safe = true;
        else if (!lstrcmpW(arguments[i], L"--no-first-run")) ++skipped; // FirstRun.cpp
        else if (!lstrcmpW(arguments[i], L"--private-window")) request.kind = Launch::PrivateWindow;
        else if (!lstrcmpW(arguments[i], L"--new-window")) {
            if (request.kind == Launch::Ordinary) request.kind = Launch::NewWindow;
        } else if (!*request.address) request.address = arguments[i];
    }
    if (request.kind == Launch::Ordinary && count - skipped != (request.safe ? 3 : 2)) request.address = L"";
    return request;
}

// A Summit from before the windows of their own refuses those.
inline bool forwardLaunch(HWND window, const LaunchRequest& request)
{
    DWORD id = 0;
    if (!GetWindowThreadProcessId(window, &id)) return false;
    AllowSetForegroundWindow(id);
    DWORD size = static_cast<DWORD>(lstrlenW(request.address) * sizeof(wchar_t));
    COPYDATASTRUCT data { static_cast<ULONG_PTR>(request.kind), size, const_cast<wchar_t*>(request.address) };
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
        SMTO_ABORTIFHUNG, 5000, &result) && result;
}

}
