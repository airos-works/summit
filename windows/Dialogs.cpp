#include "Browser.h"
#include "DialogLook.h"
#include "FileDialogs.h"
#include "Menu.h"
#include "core/LoadError.h"
#include <WebKit/WKArray.h>
#include <WebKit/WKFrame.h>
#include <WebKit/WKOpenPanelParametersRef.h>
#include <WebKit/WKOpenPanelResultListener.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <WebKit/WKURL.h>

namespace summit::win {
namespace {
HWND owner(const void* info)
{
    const auto& tab = *static_cast<const Tab*>(info);
    return tab.window.tab() == &tab && !tab.window.closing ? tab.window.hwnd : nullptr;
}

std::wstring title(WKSecurityOriginRef origin)
{
    return L"Summit  •  " + string(adopt(WKSecurityOriginCopyToString(origin)).get());
}

// The files a page gets with this folder, as the engine goes through it: links
// are left out. Stops after two seconds; the second value says whether it did.
std::pair<size_t, bool> filesIn(const fs::path& folder)
{
    const auto end = GetTickCount64() + 2000;
    size_t files = 0;
    std::vector<fs::path> folders { folder };
    while (!folders.empty()) {
        std::error_code error;
        fs::directory_iterator entry(folders.back(), error);
        folders.pop_back();
        for (; !error && entry != fs::directory_iterator(); entry.increment(error)) {
            std::error_code ignored;
            const auto type = entry->symlink_status(ignored).type();
            if (type == fs::file_type::directory) folders.push_back(entry->path());
            else if (type != fs::file_type::symlink && type != fs::file_type::junction) ++files;
            if (GetTickCount64() > end) return { files, true };
        }
    }
    return { files, false };
}

// A page gets all of a folder at once, so the person sees how much that is (#887).
bool agreed(HWND parent, const fs::path& folder, const std::string& url)
{
    const auto [files, more] = filesIn(folder);
    if (!files && !more) return true;
    const auto host = LoadFailureHost(url);
    auto name = folder.filename().wstring();
    if (name.empty()) name = folder.wstring(); // a drive
    return askQuestion(parent, L"Upload this folder?", L"“" + name + L"” holds " + (more ? L"more than " : L"") + std::to_wstring(files)
        + (files == 1 && !more ? L" file. " : L" files. ") + (host.empty() ? std::wstring(L"This page") : wide(host))
        + L" gets everything in it, with the names of the files and folders.", L"Upload");
}

void openPanel(HWND parent, bool ownLists, const std::string& url, WKOpenPanelParametersRef parameters, WKOpenPanelResultListenerRef listener)
{
    // The tab can close behind the dialogs.
    WKRetain(listener);
    const auto held = adopt(listener);
    std::vector<wchar_t> paths(65536);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = parent;
    panel.lpstrFile = paths.data();
    panel.nMaxFile = static_cast<DWORD>(paths.size());
    panel.lpstrFilter = L"All files\0*.*\0";
    panel.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    auto multi = WKOpenPanelParametersGetAllowsMultipleFiles(parameters);
    if (multi) panel.Flags |= OFN_ALLOWMULTISELECT;
    const bool folder = WKOpenPanelParametersGetAllowsDirectories(parameters);
    const auto files = parent ? chooseFiles(panel, folder ? Choose::Folder : Choose::Open, ownLists) : std::vector<fs::path>();
    if (files.empty() || (folder && !agreed(IsWindow(parent) ? parent : nullptr, files.front(), url))) {
        WKOpenPanelResultListenerCancel(listener);
        return;
    }
    std::vector<WKTypeRef> urls;
    for (auto& file : files)
        if (auto url = fileURL(file); !url.empty())
            urls.push_back(WKURLCreateWithUTF8CString(url.c_str()));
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
        if (auto parent = owner(info)) showMessage(parent, string(text).c_str(), title(origin).c_str(), MB_OK);
        WKPageRunJavaScriptAlertResultListenerCall(listener);
    };
    ui.runJavaScriptConfirm = [](WKPageRef, WKStringRef text, WKFrameRef, WKSecurityOriginRef origin,
        WKPageRunJavaScriptConfirmResultListenerRef listener, const void* info) {
        auto parent = owner(info);
        auto answer = parent && showMessage(parent, string(text).c_str(), title(origin).c_str(), MB_OKCANCEL) == IDOK;
        WKPageRunJavaScriptConfirmResultListenerCall(listener, answer);
    };
    ui.runJavaScriptPrompt = [](WKPageRef, WKStringRef text, WKStringRef initial, WKFrameRef, WKSecurityOriginRef origin,
        WKPageRunJavaScriptPromptResultListenerRef listener, const void* info) {
        auto parent = owner(info);
        const auto answer = parent ? askText(parent, title(origin), string(text), string(initial)) : std::nullopt;
        WKPageRunJavaScriptPromptResultListenerCall(listener, answer ? wkString(*answer).get() : nullptr);
    };
    ui.runBeforeUnloadConfirmPanel = [](WKPageRef, WKStringRef, WKFrameRef,
        WKPageRunBeforeUnloadConfirmPanelResultListenerRef listener, const void* info) {
        auto parent = owner(info);
        auto& app = static_cast<const Tab*>(info)->window.app;
        const auto id = static_cast<const Tab*>(info)->id;
        auto ok = parent && showMessage(parent, L"Leave this page? Unsaved changes may be lost.",
            L"Summit", MB_OKCANCEL | MB_ICONWARNING, L"&Leave", L"&Stay") == IDOK;
        WKPageRunBeforeUnloadConfirmPanelResultListenerCall(listener, ok);
        // The engine says nothing of an address that was asked for and is not
        // opened: the field and the loading mark are the shown page's again.
        // The tab may have gone while the question was open.
        if (auto* const tab = ok ? nullptr : app.findTab(id); tab && !tab->asked.empty() && !tab->provisional) tab->stopped();
    };
    ui.runOpenPanel = [](WKPageRef, WKFrameRef frame, WKOpenPanelParametersRef parameters,
        WKOpenPanelResultListenerRef listener, const void* info) {
        openPanel(owner(info), static_cast<const Tab*>(info)->unrecorded(), frame ? urlString(adopt(WKFrameCopyURL(frame)).get()) : std::string(), parameters, listener);
    };
}
}
