#include "Browser.h"
#include "MainThread.h"
#include "core/BookmarkIO.h"
#include <commdlg.h>
#include <shlobj.h>
#include <thread>

namespace summit::win {
// Every bookmark as a file all browsers read (#823), written beside the main
// thread: whole, or the file that was there stays.
void Window::exportBookmarks()
{
    std::wstring name = L"bookmarks.html";
    name.resize(32768);
    PWSTR folder = nullptr;
    SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &folder);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = hwnd;
    panel.lpstrInitialDir = folder;
    panel.lpstrFile = name.data();
    panel.nMaxFile = DWORD(name.size());
    panel.lpstrTitle = L"Export bookmarks";
    panel.lpstrFilter = L"Web page with bookmarks\0*.html;*.htm\0";
    panel.lpstrDefExt = L"html";
    panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_NOREADONLYRETURN;
    auto& app = this->app;
    const auto owner = hwnd;
    const bool chosen = GetSaveFileNameW(&panel);
    CoTaskMemFree(folder);
    // The dialog ran the message loop.
    if (!chosen || std::ranges::none_of(app.windows, [owner](auto& window) { return window->hwnd == owner && !window->closing; })) return;
    // Ended before Summit does; one at a time.
    static std::jthread worker;
    worker = std::jthread([owner, path = fs::path(name.c_str()), bookmarks = app.profile.bookmarks] {
        const auto html = WriteNetscapeBookmarks(bookmarks);
        auto temporary = path;
        temporary += L".new";
        FILE* file = _wfopen(temporary.c_str(), L"wb");
        bool written = file && std::fwrite(html.data(), 1, html.size(), file) == html.size();
        if (file && std::fclose(file)) written = false;
        written = written && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (file && !written) DeleteFileW(temporary.c_str());
        onMain([owner, path, written, count = bookmarks.Count()] {
            if (!Application::shared) return;
            for (const auto& window : Application::shared->windows) {
                if (window->hwnd != owner || window->closing) continue;
                if (!written) window->showToast(L"The bookmarks could not be saved there.");
                else window->showToast(L"Exported " + std::to_wstring(count) + (count == 1 ? L" bookmark to " : L" bookmarks to ") + path.filename().wstring(), L"Show in folder", [path] {
                    if (auto* item = ILCreateFromPathW(path.c_str())) {
                        SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
                        ILFree(item);
                    }
                });
            }
        });
    });
}
}
