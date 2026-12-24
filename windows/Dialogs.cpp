#include "Browser.h"
#include <commdlg.h>
#include <WebKit/WKArray.h>
#include <WebKit/WKOpenPanelParametersRef.h>
#include <WebKit/WKOpenPanelResultListener.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <WebKit/WKURL.h>

namespace summit::win {
namespace {
struct Prompt {
    std::wstring title, message, value;
    static INT_PTR CALLBACK proc(HWND dialog, UINT msg, WPARAM w, LPARAM l)
    {
        if (msg == WM_INITDIALOG) {
            auto& data = *reinterpret_cast<Prompt*>(l);
            SetWindowLongPtrW(dialog, DWLP_USER, l);
            SetWindowTextW(dialog, data.title.c_str());
            SetDlgItemTextW(dialog, 201, data.message.c_str());
            SetDlgItemTextW(dialog, 202, data.value.c_str());
            return TRUE;
        }
        if (msg == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
            auto& data = *reinterpret_cast<Prompt*>(GetWindowLongPtrW(dialog, DWLP_USER));
            data.value = windowText(GetDlgItem(dialog, 202));
            EndDialog(dialog, LOWORD(w));
            return TRUE;
        }
        return FALSE;
    }
};

HWND owner(const void* info)
{
    const auto& tab = *static_cast<const Tab*>(info);
    return tab.window.tab() == &tab && !tab.window.closing ? tab.window.hwnd : nullptr;
}

std::wstring title(WKSecurityOriginRef origin)
{
    return L"Summit  •  " + string(adopt(WKSecurityOriginCopyToString(origin)).get());
}

void openPanel(HWND parent, WKOpenPanelParametersRef parameters, WKOpenPanelResultListenerRef listener)
{
    std::vector<wchar_t> paths(65536);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = parent;
    panel.lpstrFile = paths.data();
    panel.nMaxFile = static_cast<DWORD>(paths.size());
    panel.lpstrFilter = L"All files\0*.*\0";
    panel.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    auto multi = WKOpenPanelParametersGetAllowsMultipleFiles(parameters);
    if (multi) panel.Flags |= OFN_ALLOWMULTISELECT;
    if (!parent || !GetOpenFileNameW(&panel)) {
        WKOpenPanelResultListenerCancel(listener);
        return;
    }
    std::vector<WKTypeRef> urls;
    auto add = [&](const fs::path& file) {
        if (auto url = fileURL(file); !url.empty())
            urls.push_back(WKURLCreateWithUTF8CString(url.c_str()));
    };
    auto* next = paths.data() + wcslen(paths.data()) + 1;
    if (multi && next < paths.data() + paths.size() && *next) {
        while (*next) {
            add(fs::path(paths.data()) / next);
            next += wcslen(next) + 1;
        }
    } else add(paths.data());
    auto array = adopt(WKArrayCreateAdoptingValues(urls.data(), urls.size()));
    // The engine reads the list of allowed types without a check for null.
    const auto types = adopt(WKArrayCreate(nullptr, 0));
    WKOpenPanelResultListenerChooseFiles(listener, array.get(), types.get());
}
}

void Tab::configureDialogs(WKPageUIClientV13& ui)
{
    ui.runJavaScriptAlert = [](WKPageRef, WKStringRef text, WKFrameRef, WKSecurityOriginRef origin,
        WKPageRunJavaScriptAlertResultListenerRef listener, const void* info) {
        if (auto parent = owner(info)) MessageBoxW(parent, string(text).c_str(), title(origin).c_str(), MB_OK);
        WKPageRunJavaScriptAlertResultListenerCall(listener);
    };
    ui.runJavaScriptConfirm = [](WKPageRef, WKStringRef text, WKFrameRef, WKSecurityOriginRef origin,
        WKPageRunJavaScriptConfirmResultListenerRef listener, const void* info) {
        auto parent = owner(info);
        auto answer = parent && MessageBoxW(parent, string(text).c_str(), title(origin).c_str(), MB_OKCANCEL) == IDOK;
        WKPageRunJavaScriptConfirmResultListenerCall(listener, answer);
    };
    ui.runJavaScriptPrompt = [](WKPageRef, WKStringRef text, WKStringRef initial, WKFrameRef, WKSecurityOriginRef origin,
        WKPageRunJavaScriptPromptResultListenerRef listener, const void* info) {
        Prompt data { title(origin), string(text), string(initial) };
        auto parent = owner(info);
        auto ok = parent && DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), parent,
            Prompt::proc, reinterpret_cast<LPARAM>(&data)) == IDOK;
        WKPageRunJavaScriptPromptResultListenerCall(listener, ok ? wkString(data.value).get() : nullptr);
    };
    ui.runBeforeUnloadConfirmPanel = [](WKPageRef, WKStringRef, WKFrameRef,
        WKPageRunBeforeUnloadConfirmPanelResultListenerRef listener, const void* info) {
        auto parent = owner(info);
        auto ok = parent && MessageBoxW(parent, L"Leave this page? Unsaved changes may be lost.",
            L"Summit", MB_OKCANCEL | MB_ICONWARNING) == IDOK;
        WKPageRunBeforeUnloadConfirmPanelResultListenerCall(listener, ok);
    };
    ui.runOpenPanel = [](WKPageRef, WKFrameRef, WKOpenPanelParametersRef parameters,
        WKOpenPanelResultListenerRef listener, const void* info) {
        openPanel(owner(info), parameters, listener);
    };
}
}
