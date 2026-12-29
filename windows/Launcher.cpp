// This stable, per-user launcher uses only Windows APIs. The installed
// runtimes are in the versioned directory alongside the actual browser.
#include "Instance.h"
#include <shellapi.h>

namespace {
constexpr DWORD capacity = 32768;
wchar_t executable[capacity];
wchar_t directory[capacity];
wchar_t command[capacity];
wchar_t version[32];
STARTUPINFOW startup;
PROCESS_INFORMATION process;

bool launch()
{
    DWORD length = GetModuleFileNameW(nullptr, directory, capacity);
    if (!length || length >= capacity) return false;
    while (length && directory[length - 1] != L'\\') --length;
    if (!length) return false;

    DWORD size = sizeof version;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\airOS\\Summit", L"Version", RRF_RT_REG_SZ, nullptr, version, &size)
        != ERROR_SUCCESS || !version[0])
        return false;
    for (auto p = version; *p; ++p)
        if (*p != L'.' && (*p < L'0' || *p > L'9')) return false;

    constexpr auto suffix = L"\\Summit.exe";
    if (length + 4 + lstrlenW(version) + lstrlenW(suffix) >= capacity) return false;
    directory[length] = 0;
    // Keep the process working directory with its DLLs and WebKit resources.
    lstrcpynW(directory + length, L"app-", capacity - length);
    length += 4;
    lstrcpynW(directory + length, version, capacity - length);
    length += lstrlenW(version);
    lstrcpynW(executable, directory, capacity);
    lstrcpynW(executable + length, suffix, capacity - length);

    // Keep the original quoting, including shell-opened URLs. CreateProcess
    // needs a writable copy even with the application path supplied separately.
    if (lstrlenW(GetCommandLineW()) >= capacity) return false;
    lstrcpynW(command, GetCommandLineW(), capacity);
    startup.cb = sizeof startup;
    if (!CreateProcessW(executable, command, nullptr, nullptr, FALSE, 0, nullptr, directory, &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
}

extern "C" __declspec(noreturn) void WINAPI SummitLaunch()
{
    // Avoid starting another copy of the engine just to pass a link to
    // an open window. The browser still handles simultaneous cold starts.
    using namespace summit::win;
    if (HANDLE running = OpenMutexW(SYNCHRONIZE, FALSE, browserMutex)) {
        CloseHandle(running);
        if (HWND window = FindWindowW(windowClass, nullptr)) {
            int count = 0;
            if (auto args = CommandLineToArgvW(GetCommandLineW(), &count)) {
                const auto answer = forwardLaunch(window, launchRequest(count, args));
                LocalFree(args);
                // Its last window closed meanwhile: a start like any other.
                if (answer != Forward::Gone) ExitProcess(answer == Forward::Taken ? 0 : 1);
            }
        }
    }
    if (launch()) ExitProcess(0);
    MessageBoxW(nullptr, L"Summit could not start. Run the installer again to repair this copy.",
        L"Summit", MB_ICONERROR);
    ExitProcess(1);
}
