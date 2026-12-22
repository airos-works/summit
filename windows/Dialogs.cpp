#include "Browser.h"
#include <commdlg.h>
#include <shlobj.h>
#include <atomic>
#include <deque>
#include <system_error>
#include <thread>
#include <utility>
#include <WebKit/WKArray.h>
#include <WebKit/WKDownloadClient.h>
#include <WebKit/WKDownloadRef.h>
#include <WebKit/WKErrorRef.h>
#include <WebKit/WKOpenPanelParametersRef.h>
#include <WebKit/WKOpenPanelResultListener.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLResponse.h>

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
    WKOpenPanelResultListenerChooseFiles(listener, array.get(), nullptr);
}

struct Download {
    fs::path partial, target;
    std::wstring source;
};

struct Transfer {
    Owned<WKDownloadRef> handle;
    Download file;
};

std::map<WKDownloadRef, Transfer> downloads;
bool quitting;
size_t cancellations;

WKStringRef chooseDestination(WKDownloadRef key, WKURLResponseRef response, WKStringRef suggested, const void*)
{
    if (quitting) return nullptr;
    std::wstring name = string(suggested).substr(0, 200);
    for (auto& c : name)
        if (c < 32 || wcschr(L"\\/:*?\"<>|", c) || (c >= 0x202a && c <= 0x202e)
            || (c >= 0x2066 && c <= 0x2069)) c = L'_';
    if (name.empty() || name == L"." || name == L"..") name = L"Download";
    name.resize(32768);
    PWSTR folder = nullptr;
    SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &folder);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = GetActiveWindow();
    panel.lpstrInitialDir = folder;
    panel.lpstrFile = name.data();
    panel.nMaxFile = static_cast<DWORD>(name.size());
    panel.lpstrFilter = L"All files\0*.*\0";
    panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;
    auto ok = GetSaveFileNameW(&panel);
    CoTaskMemFree(folder);
    if (!ok || quitting) return nullptr;
    auto& transfer = downloads[key];
    WKRetain(key);
    transfer.handle.reset(key);
    auto& item = transfer.file;
    item.target = name.c_str();
    item.source = wide(urlString(adopt(WKURLResponseCopyURL(response)).get()));
    GUID id {};
    wchar_t unique[40] {};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, unique, std::size(unique))) {
        downloads.erase(key);
        return nullptr;
    }
    item.partial = item.target.parent_path() / (std::wstring(unique) + L".download");
    return wkString(item.partial.wstring()).release();
}

bool finishDownload(const Download& item, const std::stop_token& stop = {})
{
    // Use Windows Attachment Services before making the finished file visible.
    // The name supplied to policy includes the final extension.
    IAttachmentExecute* attachment = nullptr;
    if (FAILED(CoCreateInstance(CLSID_AttachmentServices, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&attachment))))
        return false;
    bool ok = SUCCEEDED(attachment->SetLocalPath(item.partial.c_str()))
        && SUCCEEDED(attachment->SetFileName(item.target.filename().c_str()))
        && SUCCEEDED(attachment->SetSource(item.source.c_str()))
        && SUCCEEDED(attachment->Save());
    attachment->Release();
    return ok && !stop.stop_requested()
        && MoveFileExW(item.partial.c_str(), item.target.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// Attachment Services can take seconds even after the last byte arrives.
// Keep checks in order and run just one at a time. Only the UI thread
// touches the queue and WebKit. The worker owns a copy of the paths.
std::deque<Download> saves;
std::jthread worker;
enum class SaveStatus { Checking, Saved, Failed };
std::atomic<SaveStatus> status;
UINT_PTR saveTimer;

void handleSaves()
{
    bool failed = false;
    while (!saves.empty()) {
        auto& item = saves.front();
        bool saved = false;
        if (worker.joinable()) {
            if (status == SaveStatus::Checking) return;
            worker.join();
            saved = status == SaveStatus::Saved;
        } else {
            if (!saveTimer)
                saveTimer = SetTimer(nullptr, 0, 200, [](HWND, UINT, UINT_PTR timer, DWORD) {
                    if (timer == saveTimer) handleSaves();
                });
            if (saveTimer) {
                try {
                    status = SaveStatus::Checking;
                    worker = std::jthread([item](std::stop_token stop) {
                        bool ok = false;
                        if (SUCCEEDED(OleInitialize(nullptr))) {
                            ok = finishDownload(item, stop);
                            OleUninitialize();
                        }
                        status = ok ? SaveStatus::Saved : SaveStatus::Failed;
                    });
                    break;
                } catch (const std::system_error&) {
                    // Use the calling apartment if no thread is available.
                }
            }
            saved = finishDownload(item);
        }
        if (!saved) {
            DeleteFileW(item.partial.c_str());
            failed = true;
        }
        saves.pop_front();
    }
    if (saves.empty() && saveTimer)
        KillTimer(nullptr, std::exchange(saveTimer, 0));
    if (failed)
        MessageBoxW(GetActiveWindow(), L"Windows could not save the downloaded file.", L"Summit", MB_ICONWARNING);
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

bool downloading() { return !downloads.empty() || !saves.empty(); }
size_t runningDownloads() { return downloads.size() + saves.size(); }

void quitAfterDownloads()
{
    quitting = true;
    if (saveTimer)
        KillTimer(nullptr, std::exchange(saveTimer, 0));
    if (worker.joinable()) worker.request_stop();
    if (downloads.empty()) {
        PostQuitMessage(0);
        return;
    }

    // Keep WebKit's run loop alive until the network process has closed
    // its file handles. Do not wait indefinitely if that process failed.
    auto timeout = SetTimer(nullptr, 0, 5000, [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        PostQuitMessage(0);
    });
    cancellations = downloads.size();
    for (auto& [key, transfer] : downloads) {
        WKDownloadClientV0 empty {};
        WKDownloadSetClient(key, &empty.base);
        WKDownloadCancel(key, nullptr, [](WKDataRef, const void*) {
            if (!--cancellations) PostQuitMessage(0);
        });
    }
    if (!timeout) PostQuitMessage(0);
}

void cleanUpDownloads()
{
    if (worker.joinable()) {
        worker.request_stop();
        worker.join();
    }
    for (auto& [key, transfer] : downloads)
        DeleteFileW(transfer.file.partial.c_str());
    downloads.clear();
    for (auto& item : saves)
        DeleteFileW(item.partial.c_str());
    saves.clear();
}

void startDownload(WKDownloadRef download)
{
    WKDownloadClientV0 client {};
    client.decideDestinationWithResponse = chooseDestination;
    client.didFinish = [](WKDownloadRef key, const void*) {
        auto entry = downloads.extract(key);
        if (entry.empty()) return;
        saves.push_back(std::move(entry.mapped().file));
        handleSaves();
    };
    client.didFailWithError = [](WKDownloadRef key, WKErrorRef error, WKDataRef, const void*) {
        auto entry = downloads.extract(key);
        if (entry.empty()) return;
        DeleteFileW(entry.mapped().file.partial.c_str());
        auto message = string(adopt(WKErrorCopyLocalizedDescription(error)).get());
        MessageBoxW(GetActiveWindow(), message.c_str(), L"Download failed", MB_ICONWARNING);
    };
    WKDownloadSetClient(download, &client.base);
}
}
