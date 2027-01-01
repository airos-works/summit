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
    const auto count = app.profile.bookmarks.Count();
    saveLinksFile(L"Export bookmarks", L"bookmarks.html", [bookmarks = app.profile.bookmarks] { return WriteNetscapeBookmarks(bookmarks); },
        L"Exported " + std::to_wstring(count) + (count == 1 ? L" bookmark to " : L" bookmarks to "));
}

// html runs beside the main thread.
void Window::saveLinksFile(const std::wstring& title, const std::wstring& proposed, std::function<std::string()> html, const std::wstring& saved)
{
    std::wstring name = proposed;
    name.resize(32768);
    PWSTR folder = nullptr;
    SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &folder);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = hwnd;
    panel.lpstrInitialDir = folder;
    panel.lpstrFile = name.data();
    panel.nMaxFile = DWORD(name.size());
    panel.lpstrTitle = title.c_str();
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
    worker = std::jthread([owner, path = fs::path(name.c_str()), write = std::move(html), saved] {
        const auto html = write();
        auto temporary = path;
        temporary += L".new";
        FILE* file = _wfopen(temporary.c_str(), L"wb");
        bool written = file && std::fwrite(html.data(), 1, html.size(), file) == html.size();
        if (file && std::fclose(file)) written = false;
        written = written && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (file && !written) DeleteFileW(temporary.c_str());
        onMain([owner, path, written, saved] {
            if (!Application::shared) return;
            for (const auto& window : Application::shared->windows) {
                if (window->hwnd != owner || window->closing) continue;
                if (!written) window->showToast(L"The file could not be saved there.");
                else window->showToast(saved + path.filename().wstring(), L"Show in folder", [path] {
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
