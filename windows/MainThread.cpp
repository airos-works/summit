#include "MainThread.h"
#include <atomic>
#include <memory>
#include <windows.h>

namespace summit::win {
namespace {
constexpr UINT kRun = WM_APP + 1;
std::atomic<HWND> window { nullptr };

LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg != kRun) return DefWindowProcW(hwnd, msg, w, l);
    std::unique_ptr<std::function<void()>> work(reinterpret_cast<std::function<void()>*>(l));
    (*work)();
    return 0;
}
}

void startMainThread()
{
    WNDCLASSW type {};
    type.lpfnWndProc = procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"SummitMainThread";
    RegisterClassW(&type);
    window = CreateWindowExW(0, type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
}

void endMainThread()
{
    auto last = window.exchange(nullptr);
    if (!last) return;
    // Work that still waits is only freed.
    for (MSG msg; PeekMessageW(&msg, last, kRun, kRun, PM_REMOVE);) delete reinterpret_cast<std::function<void()>*>(msg.lParam);
    DestroyWindow(last);
}

void onMain(std::function<void()> work)
{
    auto* copy = new std::function<void()>(std::move(work));
    const HWND to = window;
    if (!to || !PostMessageW(to, kRun, 0, reinterpret_cast<LPARAM>(copy))) delete copy;
}
}
