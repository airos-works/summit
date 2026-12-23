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

inline bool forwardLaunch(HWND window, const wchar_t* argument)
{
    DWORD id = 0;
    if (!GetWindowThreadProcessId(window, &id)) return false;
    AllowSetForegroundWindow(id);
    DWORD size = static_cast<DWORD>(lstrlenW(argument) * sizeof(wchar_t));
    COPYDATASTRUCT data { 1, size, const_cast<wchar_t*>(argument) };
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
        SMTO_ABORTIFHUNG, 5000, &result) && result;
}

}
