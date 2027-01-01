#include "Browser.h"
#include "Downloads.h"
#include "FileDialogs.h"
#include "MainThread.h"
#include "SavePage.h"
#include <WebKit/WKData.h>
#include <WebKit/WKFrame.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKString.h>
#include <shlobj.h>
#include <thread>

// Save page as (#944): the page with its pictures, styles and frames (MHTML),
// its source or its text, in one file. Other
// kinds (a picture, a PDF) are saved as the file they are, as a download.
namespace summit::win {
void writePage(HWND owner, fs::path path, std::wstring source, std::string content)
{
    // Ended before Summit does; one at a time.
    static std::jthread worker;
    worker = std::jthread([owner, path = std::move(path), source = std::move(source), content = std::move(content)](std::stop_token) {
        auto temporary = path;
        temporary += L".new";
        FILE* file = _wfopen(temporary.c_str(), L"wb");
        bool written = file && std::fwrite(content.data(), 1, content.size(), file) == content.size();
        if (file && std::fclose(file)) written = false;
        if (written && source.empty()) written = MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING); // made here: no origin to mark
        else if (written) {
            const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
            written = saveFile(temporary, path, source, {}); // closing Summit does not stop it
            if (com) CoUninitialize();
        }
        if (file && !written) DeleteFileW(temporary.c_str());
        onMain([owner, path, written] {
            if (!Application::shared) return;
            for (const auto& window : Application::shared->windows) {
                if (window->hwnd != owner || window->closing) continue;
                if (!written) window->showToast(L"The page could not be saved there.");
                else window->showToast(L"Saved " + path.filename().wstring(), L"Show in folder", [path] {
                    if (auto* item = ILCreateFromPathW(path.c_str())) {
                        SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
                        ILFree(item);
                    }
                });
            }
        });
    });
}

std::wstring pageFileName(const std::string& title, const std::string& url, const wchar_t* extension)
{
    std::wstring name = wide(DisplayText(title.empty() ? AddressHost(url) : title, 100));
    for (auto& c : name)
        if (c < 32 || wcschr(L"\\/:*?\"<>|", c) || (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) c = L'_';
    while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back();
    return (name.empty() ? L"page" : name) + extension;
}

namespace {
struct Saving {
    HWND owner;
    fs::path path;
    std::wstring source;
};

void got(WKStringRef text, WKErrorRef, void* context)
{
    std::unique_ptr<Saving> saving(static_cast<Saving*>(context));
    // The mark says UTF-8, whatever the page's own meta element says.
    writePage(saving->owner, saving->path, saving->source, "\xEF\xBB\xBF" + (text ? utf8(string(text)) : std::string()));
}

void gotArchive(WKDataRef data, WKErrorRef, void* context)
{
    std::unique_ptr<Saving> saving(static_cast<Saving*>(context));
    if (data && WKDataGetSize(data)) return writePage(saving->owner, saving->path, saving->source, { reinterpret_cast<const char*>(WKDataGetBytes(data)), WKDataGetSize(data) });
    if (!Application::shared) return;
    for (const auto& window : Application::shared->windows)
        if (window->hwnd == saving->owner && !window->closing) window->showToast(L"The page could not be saved.");
}
}

void Window::savePage()
{
    auto* current = tab();
    if (!current || !current->page || current->failed || current->record.url.empty()) return;
    const auto kind = string(adopt(WKFrameCopyMIMEType(WKPageGetMainFrame(current->page))).get());
    if (kind != L"text/html" && kind != L"application/xhtml+xml") {
        if (tor || !current->overHttps(current->record.url).empty()) current->startFile(current->record.url);
        else app.downloads->start(current->record.url, current->record.url, current->apart(), current->offTheRecord, current->container);
        return;
    }

    auto name = pageFileName(current->record.title, current->record.url, L".mhtml");
    name.resize(32768);
    const auto folder = downloadsPlace();
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = hwnd;
    panel.lpstrInitialDir = folder.c_str();
    panel.lpstrFile = name.data();
    panel.nMaxFile = DWORD(name.size());
    panel.lpstrTitle = L"Save page as";
    panel.lpstrFilter = L"Web page, one file\0*.mhtml;*.mht\0Web page, source only\0*.html;*.htm\0Text\0*.txt\0";
    panel.lpstrDefExt = L"mhtml";
    panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;
    const auto id = current->id;
    auto saving = std::make_unique<Saving>(Saving { hwnd, {}, current->unrecorded() ? std::wstring(L"about:internet") : wide(current->record.url) });
    const auto chosen = chooseFiles(panel, Choose::Save, current->unrecorded());
    // The dialog ran the message loop: this may be gone.
    auto* saved = chosen.empty() || !Application::shared ? nullptr : tabWithID(id);
    if (!saved || !saved->page || saved->failed) return;
    saving->path = chosen.front();
    const auto suffix = saving->path.extension();
    const auto ends = [&suffix](const wchar_t* kind) { return !_wcsicmp(suffix.c_str(), kind); };
    if (ends(L".mhtml") || ends(L".mht")) WKPageGetContentsAsMHTMLData(saved->page, saving.release(), gotArchive);
    else if (ends(L".txt")) WKPageGetContentsAsString(saved->page, saving.release(), got);
    else WKPageGetSourceForFrame(saved->page, WKPageGetMainFrame(saved->page), saving.release(), got);
}
}
