#include "MainThread.h"
#include "OwnPages.h"
#include <WebKit/WKData.h>
#include <WebKit/WKPage.h>
#include <ctime>
#include <sstream>
#include <thread>

// Pages of the Reading List for reading offline (#945): one file each
// (MHTML) in the profile's ReadingList folder, as on the other platforms. The
// engine runs no script of such a page and gives it an origin of its own.
namespace summit::win {
namespace {
constexpr std::string_view kCopyPage = "summit:reading-list-copy?id=";
constexpr std::string_view kBefore = "copy-", kAfter = ".mhtml";

struct Asked {
    std::string id;
    int64_t window = 0;
};

void tell(int64_t id, const wchar_t* text)
{
    for (auto& window : Application::shared->windows)
        if (window->id == id && !window->closing) window->showToast(text);
}

void got(WKDataRef data, WKErrorRef, void* context)
{
    std::unique_ptr<Asked> asked(static_cast<Asked*>(context));
    auto* app = Application::shared;
    if (!app || !app->readingList) return;
    std::string bytes;
    if (data) bytes.assign(reinterpret_cast<const char*>(WKDataGetBytes(data)), WKDataGetSize(data));
    if (bytes.empty()) return tell(asked->window, L"The page could not be saved for reading offline.");
    const auto folder = app->path.parent_path() / L"ReadingList";
    // Ended before Summit does; one at a time.
    static std::jthread worker;
    worker = std::jthread([asked = *asked, folder, bytes = std::move(bytes)](std::stop_token) {
        std::error_code ignored;
        fs::create_directories(folder, ignored);
        const auto file = folder / wide(ReadingListArchiveName(asked.id));
        auto temporary = file;
        temporary += L".tmp";
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.close();
        const bool written = out && MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (!written) DeleteFileW(temporary.c_str());
        onMain([asked, folder, written] {
            auto* app = Application::shared;
            if (!app || !app->readingList) return;
            if (!written) return tell(asked.window, L"The page could not be saved for reading offline.");
            auto* item = FindReadingListItem(app->profile.readingList, asked.id);
            // Removed while it was being saved.
            if (!item) return RemoveReadingListArchive(folder, asked.id);
            item->archived = std::time(nullptr);
            app->readingList->changed();
            tell(asked.window, L"Saved in the Reading List for reading offline");
        });
    });
}
}

// ---- What saves them ----

void ReadingList::copy(Tab& tab, const std::string& id)
{
    const auto* item = FindReadingListItem(fApp.profile.readingList, id);
    if (!item || !tab.page || tab.failed || tab.unrecorded() || !SameReadingListPage(item->url, tab.record.url)) return;
    WKPageGetContentsAsMHTMLData(tab.page, new Asked { id, tab.window.id }, got);
}

void ReadingList::loaded(Tab& tab)
{
    const auto waiting = fWaiting.extract(tab.id);
    if (waiting.empty()) return;
    if (const auto* item = FindReadingListItem(fApp.profile.readingList, waiting.mapped()); item && !item->archived) copy(tab, item->id);
}

// ---- What shows them ----

OfflineCopies::OfflineCopies(Application& app) : fFolder(app.path.parent_path() / L"ReadingList") { }

std::string OfflineCopies::link(const std::string& id) { return std::string(kCopyPage) + id; }

bool OfflineCopies::shows(const std::string& url) { return url.starts_with(kCopyPage) && IsReadingListID(std::string_view(url).substr(kCopyPage.size())); }

std::string OfflineCopies::name(const std::string& url) const { return std::string(kBefore) + url.substr(kCopyPage.size()) + std::string(kAfter); }

std::string OfflineCopies::address(std::string_view name) const
{
    if (!name.starts_with(kBefore) || !name.ends_with(kAfter) || name.size() <= kBefore.size() + kAfter.size()) return {};
    auto url = link(std::string(name.substr(kBefore.size(), name.size() - kBefore.size() - kAfter.size())));
    return shows(url) ? url : std::string();
}

std::string OfflineCopies::render(const std::string& url)
{
    std::ifstream in(fFolder / wide(ReadingListArchiveName(url.substr(kCopyPage.size()))), std::ios::binary);
    std::stringstream copy;
    if (in) copy << in.rdbuf();
    if (auto text = std::move(copy).str(); !text.empty()) return text;
    return "MIME-Version: 1.0\r\nContent-Type: multipart/related; type=\"text/html\"; boundary=\"none\"\r\n\r\n--none\r\n"
        "Content-Type: text/html; charset=\"utf-8\"\r\nContent-Transfer-Encoding: 8bit\r\nContent-Location: about:blank\r\n\r\n"
        "<!doctype html><title>No saved copy</title><meta name=\"color-scheme\" content=\"light dark\">"
        "<body style=\"font:16px system-ui;margin:3em\"><p>There is no copy of this page for reading offline.</p>\r\n--none--\r\n";
}
}
