#include "common/Pages.h"

#include "common/Browser.h"
#include "core/Address.h"
#include "core/BookmarkIO.h"
#include "core/Bookmarks.h"
#include "core/ReadingList.h"

#include <algorithm>
#include <cstring>
#include <ctime>
#include <fstream>
#include <gio/gio.h>

namespace summit::desktop {

namespace {

// The built-in pages show no site icons yet: the engine's icons are kept
// for open tabs only.
std::string NoIcon(const std::string&)
{
    return {};
}

std::string Count(size_t count, const char* one, const char* many)
{
    return std::to_string(count) + " " + (count == 1 ? one : many);
}

// "summit:bookmarks?query=12&section=1": the smart folder's id and section.
std::optional<std::pair<int64_t, unsigned>> BookmarkQuery(const std::string& url)
{
    const std::string prefix = std::string(summit::kBookmarksPage) + "?query=";
    if (url.rfind(prefix, 0) != 0)
        return std::nullopt;
    char* end = nullptr;
    const long long id = strtoll(url.c_str() + prefix.size(), &end, 10);
    if (id <= 0 || end == url.c_str() + prefix.size())
        return std::nullopt;
    unsigned section = 0;
    if (!strncmp(end, "&section=", 9))
        section = static_cast<unsigned>(strtoul(end + 9, &end, 10));
    if (*end)
        return std::nullopt;
    return std::make_pair(static_cast<int64_t>(id), section);
}

std::string BookmarkQueryURL(int64_t id, unsigned section)
{
    if (!id)
        return summit::kBookmarksPage;
    return std::string(summit::kBookmarksPage) + "?query=" + std::to_string(id) + (section ? "&section=" + std::to_string(section) : "");
}

bool IsBookmarksPage(const std::string& url)
{
    return url == summit::kBookmarksPage || BookmarkQuery(url);
}

// Whether the tab shows the page (an address of it).
bool Shows(const Tab& tab, const char* page)
{
    const char* current = tab.view() ? webkit_web_view_get_uri(tab.view()) : nullptr;
    const std::string url = current ? current : tab.url();
    return !strcmp(page, summit::kBookmarksPage) ? IsBookmarksPage(url) : url == page;
}

} // namespace

Pages::Pages(Browser& browser)
    : fBrowser(browser)
{
    // This run's secret for the pages' own links.
    guint8 random[16];
    for (auto& byte : random)
        byte = static_cast<guint8>(g_random_int_range(0, 256));
    static const char hex[] = "0123456789abcdef";
    for (auto byte : random) {
        fToken += hex[byte >> 4];
        fToken += hex[byte & 15];
    }
}

std::optional<std::string> Pages::page(const std::string& url)
{
    auto& profile = fBrowser.profile();
    if (url == summit::kHistoryPage)
        return summit::RenderHistoryPage(profile.history, std::time(nullptr), NoIcon);
    if (url == summit::kBookmarksPage)
        return summit::RenderBookmarksPage(profile.bookmarks, NoIcon, summit::BookmarkPageToken(fToken));
    if (auto query = BookmarkQuery(url))
        return summit::RenderBookmarkQueryPage(profile.bookmarks, profile.history, query->first, NoIcon,
            summit::BookmarkPageToken(fToken), query->second);
    if (url == summit::kReadingListPage)
        return summit::RenderReadingListPage(profile.readingList, std::time(nullptr), NoIcon, fToken);
    return std::nullopt;
}

bool Pages::pageLink(Tab& tab, const std::string& target)
{
    auto hasScheme = [&](const char* scheme) {
        const size_t length = strlen(scheme);
        return target.size() > length && !g_ascii_strncasecmp(target.c_str(), scheme, length) && target[length] == ':';
    };
    const bool bookmarks = hasScheme(summit::kBookmarksPageScheme);
    if (!bookmarks && !hasScheme(summit::kReadingListPageScheme))
        return false;
    // Only from the page the link belongs to (the page navigating is the
    // view's current one), with this run's token; anything else is ignored.
    const char* source = tab.view() ? webkit_web_view_get_uri(tab.view()) : nullptr;
    if (!source)
        return true;
    if (bookmarks) {
        auto link = summit::ParseBookmarkPageLink(target);
        if (link && link->token == summit::BookmarkPageToken(fToken) && IsBookmarksPage(source))
            bookmarkLink(tab, *link);
    } else {
        auto link = summit::ParseReadingListPageLink(target);
        if (link && link->token == fToken && !strcmp(source, summit::kReadingListPage))
            readingListLink(tab, *link);
    }
    return true;
}

void Pages::bookmarkLink(Tab& tab, const summit::BookmarkPageLink& link)
{
    auto& bookmarks = fBrowser.profile().bookmarks;
    auto* delegate = tab.window().delegate();
    const uint64_t tabId = tab.id(), windowId = tab.window().id();
    // The tab, if it is still there when an answer comes.
    auto findTab = [this, tabId, windowId]() -> Tab* {
        for (auto& window : fBrowser.windows()) {
            if (window->id() == windowId)
                return window->find(tabId);
        }
        return nullptr;
    };
    auto edited = [this, &tab](const char* message) {
        fBrowser.saveProfile();
        fBrowser.bookmarksEdited();
        if (message && tab.window().delegate())
            tab.window().delegate()->notice(message);
    };
    const std::string& action = link.action;
    if (action == "query" || action == "edit") {
        // Smart folders are edited on the Bookmarks page itself.
        fBrowser.navigate(tab, action == "edit" ? std::string(summit::kBookmarksPage) : BookmarkQueryURL(link.id, link.section));
        return;
    }
    if (action == "import") {
        if (!delegate)
            return;
        delegate->chooseFile("Import Bookmarks", false, {}, [this, findTab](const std::string& path) {
            if (path.empty())
                return;
            std::string message = importBookmarks(path);
            if (auto* tab = findTab(); tab && tab->window().delegate())
                tab->window().delegate()->notice(message);
        });
        return;
    }
    if (action == "export") {
        if (!delegate)
            return;
        delegate->chooseFile("Export Bookmarks", true, "bookmarks.html", [this, findTab](const std::string& path) {
            if (path.empty())
                return;
            std::string message = exportBookmarks(path);
            if (auto* tab = findTab(); tab && tab->window().delegate())
                tab->window().delegate()->notice(message);
        });
        return;
    }
    if (action == "delete") {
        const auto* node = bookmarks.Find(link.id);
        if (!node || !bookmarks.Parent(link.id))
            return;
        const bool folder = node->folder, separator = node->separator;
        const size_t inside = folder ? summit::CountBookmarks(*node) : 0;
        auto remove = [this, id = link.id, folder, separator, findTab]() {
            if (!fBrowser.profile().bookmarks.Remove(id))
                return;
            fBrowser.saveProfile();
            fBrowser.bookmarksEdited();
            if (auto* tab = findTab(); tab && tab->window().delegate())
                tab->window().delegate()->notice(folder ? "Folder deleted" : separator ? "Separator deleted" : "Bookmark deleted");
        };
        if (folder && inside && delegate) {
            const std::string question = "Delete the folder “" + node->title + "” and the "
                + (inside == 1 ? std::string("bookmark") : std::to_string(inside) + " bookmarks") + " in it?";
            delegate->confirm("Delete Folder", question, "Delete", [remove](bool accepted) {
                if (accepted)
                    remove();
            });
        } else
            remove();
        return;
    }
    if (action == "move") {
        if (bookmarks.Move(link.id, link.folder, link.index))
            edited(nullptr);
        return;
    }
    if (action == "new-folder") {
        const int64_t parent = link.folder ? link.folder : summit::kOtherBookmarksFolder;
        std::string title = summit::Trim(link.title);
        if (bookmarks.AddFolder(parent, title.empty() ? "New Folder" : title, summit::kBookmarkEnd, std::time(nullptr)))
            edited("Folder added");
        return;
    }
    if (action == "save") {
        // The page's own editor: name, address, folder and the rest.
        const auto* node = bookmarks.Find(link.id);
        if (!node || !bookmarks.Parent(link.id))
            return;
        const std::string title = summit::Trim(link.title);
        const std::string address = summit::NormalizeBookmarkAddress(link.url);
        if (!node->folder && !summit::IsBookmarkableURL(address)) {
            if (delegate)
                delegate->notice("Not saved: bookmarks keep web addresses (https://…), files (file://…), bookmarklets (javascript:…) "
                                 "and smart folders (place:…).");
            return;
        }
        bool changed = bookmarks.Edit(link.id, title.empty() ? (node->folder ? "Untitled Folder" : address) : title, address);
        if (link.hasDescription || link.hasTags || link.hasKeywords) {
            auto metadata = bookmarks.Find(link.id)->metadata;
            if (link.hasDescription)
                metadata.description = link.description;
            if (link.hasTags)
                metadata.tags = summit::ParseBookmarkTags(link.tags);
            if (link.hasKeywords)
                metadata.keywords = summit::EditBookmarkKeywords(metadata.keywords, link.keywords);
            changed = bookmarks.SetMetadata(link.id, std::move(metadata)) || changed;
        }
        if (link.folder && bookmarks.Parent(link.id)->id != link.folder)
            changed = bookmarks.Move(link.id, link.folder, summit::kBookmarkEnd) || changed;
        if (changed)
            edited("Bookmark saved");
        else if (tab.view())
            webkit_web_view_reload(tab.view()); // closes its editor
    }
}

void Pages::show(Window& window, const char* page)
{
    for (auto& tab : window.tabs()) {
        if (!Shows(*tab, page))
            continue;
        window.select(*tab);
        if (tab->view())
            webkit_web_view_reload(tab->view());
        return;
    }
    window.newTab(page, true, window.selected());
}

void Pages::refresh(const char* page)
{
    for (auto& window : fBrowser.windows()) {
        for (auto& tab : window->tabs()) {
            if (tab->view() && Shows(*tab, page))
                webkit_web_view_reload(tab->view());
        }
    }
}

std::string Pages::importBookmarks(const std::filesystem::path& path)
{
    summit::BookmarkImportOptions options;
    options.sqliteLibrary = "libsqlite3.so.0";
    // Folders of bookmark files are WebPositive's (air/OS).
    options.readBookmarkFile = [](const std::filesystem::path&, std::string&, std::string&) { return false; };
    summit::ImportedBookmarks imported;
    std::string error;
    if (!summit::ReadImport(path, options, imported, error))
        return error.empty() ? "Could not read bookmarks from that file." : error;
    auto& profile = fBrowser.profile();
    const std::string folderTitle = "Imported from " + imported.source;
    const size_t found = summit::CountBookmarks(imported.bookmarks);
    auto result = profile.bookmarks.Import(imported.bookmarks, folderTitle, std::time(nullptr));
    bool historyChanged = false;
    const size_t pages = profile.ImportHistory(imported.history, &historyChanged);
    if (result.Changed() || historyChanged) {
        fBrowser.saveProfile();
        fBrowser.bookmarksEdited();
        refresh(summit::kHistoryPage);
    }
    // As air/OS words it (src/ui/BookmarkImport.cpp).
    std::string text;
    if (result.added || result.foldersAdded || result.separatorsAdded) {
        std::string items;
        auto describe = [&](size_t count, const char* singular, const char* plural) {
            if (count)
                items += (items.empty() ? "" : ", ") + Count(count, singular, plural);
        };
        describe(result.added, "bookmark", "bookmarks");
        describe(result.foldersAdded, "folder", "folders");
        describe(result.separatorsAdded, "separator", "separators");
        text = "Imported " + items + " from " + imported.source + " into the folder “" + folderTitle + "” in Other Bookmarks.";
    } else if (!result.updated && found && result.duplicates == found)
        text = "Nothing new to import: every bookmark from " + imported.source + " is bookmarked already.";
    else if (!result.updated && (found || imported.history.empty()))
        text = "There were no new bookmarks to import from " + imported.source + ".";
    if (result.updated)
        text += (text.empty() ? "" : " ") + std::string("Updated bookmark metadata on ") + Count(result.updated, "existing item", "existing items") + ".";
    if (result.Changed() && result.duplicates)
        text += " " + std::to_string(result.duplicates) + (result.duplicates == 1 ? " was already bookmarked." : " were already bookmarked.");
    if (result.unsupported)
        text += " " + Count(result.unsupported, "bookmark", "bookmarks")
            + " could not be kept: Summit bookmarks web addresses, files, javascript: bookmarklets and place: smart folders.";
    if (result.overLimit)
        text += " Some items did not fit: Summit keeps at most " + std::to_string(summit::kMaxBookmarks) + " bookmarks.";
    if (pages)
        text += (text.empty() ? "" : " ") + std::string("Added ") + Count(pages, "page", "pages") + " to History.";
    return text.empty() ? "Nothing to import." : text;
}

std::string Pages::exportBookmarks(const std::filesystem::path& path)
{
    const auto& bookmarks = fBrowser.profile().bookmarks;
    const std::string html = summit::WriteNetscapeBookmarks(bookmarks);
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << html;
        if (!file.flush()) {
            std::remove(temporary.c_str());
            return "Could not export the bookmarks: " + std::string(strerror(errno));
        }
    }
    if (std::rename(temporary.c_str(), path.c_str()) != 0) {
        std::remove(temporary.c_str());
        return "Could not export the bookmarks: " + std::string(strerror(errno));
    }
    const size_t count = bookmarks.Count();
    return "Exported " + std::to_string(count) + (count == 1 ? " bookmark to " : " bookmarks to ") + path.filename().string();
}

// ---------------------------------------------------------------- Reading List

std::filesystem::path Pages::readingListFolder() const
{
    return fBrowser.dataDirectory() / "ReadingList";
}

void Pages::readingListChanged()
{
    fBrowser.saveProfile();
    refresh(summit::kReadingListPage);
}

std::string Pages::addToReadingList(Tab& tab)
{
    // A private window's pages are not kept anywhere.
    if (tab.isPrivate())
        return {};
    if (!summit::IsReadingListURL(tab.url()))
        return "The Reading List keeps web pages (http and https addresses).";
    std::vector<std::string> dropped;
    auto& list = fBrowser.profile().readingList;
    const std::string id = summit::AddToReadingList(list, tab.url(), tab.title(), std::time(nullptr), &dropped);
    std::error_code ignored;
    for (const auto& gone : dropped) {
        if (summit::IsReadingListID(gone))
            std::filesystem::remove(readingListFolder() / summit::ReadingListArchiveName(gone), ignored);
    }
    if (id.empty())
        return {};
    readingListChanged();
    // The page as it is now; one still loading is saved once it has loaded.
    if (tab.loading() || !tab.view())
        fPendingCopies[tab.id()] = id;
    else
        archive(tab, id);
    return "Added to the Reading List";
}

void Pages::tabLoaded(Tab& tab)
{
    auto pending = fPendingCopies.find(tab.id());
    if (pending == fPendingCopies.end())
        return;
    const std::string id = pending->second;
    fPendingCopies.erase(pending);
    const auto* item = summit::FindReadingListItem(fBrowser.profile().readingList, id);
    if (item && !item->archived && !tab.crashed() && summit::SameReadingListPage(item->url, tab.url()))
        archive(tab, id);
}

void Pages::archive(Tab& tab, const std::string& id)
{
    if (!tab.view() || !summit::IsReadingListID(id))
        return;
    struct Request {
        Pages* pages;
        std::string id;
        uint64_t tab;
        uint64_t window;
    };
    auto* request = new Request { this, id, tab.id(), tab.window().id() };
    webkit_web_view_save(tab.view(), WEBKIT_SAVE_MODE_MHTML, nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
        std::unique_ptr<Request> request(static_cast<Request*>(data));
        g_autoptr(GError) error = nullptr;
        g_autoptr(GInputStream) stream = webkit_web_view_save_finish(WEBKIT_WEB_VIEW(source), result, &error);
        auto& pages = *request->pages;
        auto notice = [&](const char* text) {
            for (auto& window : pages.fBrowser.windows()) {
                if (window->id() == request->window && window->delegate())
                    window->delegate()->notice(text);
            }
        };
        if (!stream) {
            notice("The page could not be saved for reading offline.");
            return;
        }
        const auto folder = pages.readingListFolder();
        std::error_code ignored;
        std::filesystem::create_directories(folder, ignored);
        const auto path = folder / summit::ReadingListArchiveName(request->id);
        const auto temporary = path.string() + ".tmp";
        g_autoptr(GFile) file = g_file_new_for_path(temporary.c_str());
        g_autoptr(GFileOutputStream) output = g_file_replace(file, nullptr, FALSE, G_FILE_CREATE_PRIVATE, nullptr, &error);
        if (!output || g_output_stream_splice(G_OUTPUT_STREAM(output), stream,
                           static_cast<GOutputStreamSpliceFlags>(G_OUTPUT_STREAM_SPLICE_CLOSE_SOURCE | G_OUTPUT_STREAM_SPLICE_CLOSE_TARGET), nullptr, &error) <= 0
            || std::rename(temporary.c_str(), path.c_str())) {
            std::filesystem::remove(temporary, ignored);
            notice("The page could not be saved for reading offline.");
            return;
        }
        auto* item = summit::FindReadingListItem(pages.fBrowser.profile().readingList, request->id);
        // Removed while it was being saved.
        if (!item) {
            std::filesystem::remove(path, ignored);
            return;
        }
        item->archived = std::time(nullptr);
        pages.readingListChanged();
        notice("Saved in the Reading List for reading offline");
    }, request);
}

void Pages::serveCopy(WebKitURISchemeRequest* request)
{
    const char* uri = webkit_uri_scheme_request_get_uri(request);
    const std::string prefix = std::string(kCopyScheme) + ":";
    std::string id = uri && g_str_has_prefix(uri, prefix.c_str()) ? std::string(uri + prefix.size()) : std::string();
    const auto* item = summit::IsReadingListID(id) ? summit::FindReadingListItem(fBrowser.profile().readingList, id) : nullptr;
    gchar* contents = nullptr;
    gsize length = 0;
    const auto path = readingListFolder() / summit::ReadingListArchiveName(id);
    if (!item || !item->archived || !g_file_get_contents(path.c_str(), &contents, &length, nullptr)) {
        g_autoptr(GError) error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "There is no offline copy of this page.");
        webkit_uri_scheme_request_finish_error(request, error);
        return;
    }
    g_autoptr(GBytes) bytes = g_bytes_new_take(contents, length);
    g_autoptr(GInputStream) stream = g_memory_input_stream_new_from_bytes(bytes);
    webkit_uri_scheme_request_finish(request, stream, length, "multipart/related");
}

std::vector<Pages::Unread> Pages::unread(size_t limit) const
{
    std::vector<Unread> items;
    for (const auto& item : fBrowser.profile().readingList) {
        if (item.read)
            continue;
        if (items.size() >= limit)
            break;
        items.push_back({ item.id, item.title.empty() ? item.url : item.title });
    }
    return items;
}

size_t Pages::unreadCount() const
{
    return summit::CountUnread(fBrowser.profile().readingList);
}

void Pages::openReadingListItem(Tab& tab, const std::string& id, bool offline)
{
    auto* item = summit::FindReadingListItem(fBrowser.profile().readingList, id);
    if (!item)
        return;
    const std::string url = item->url;
    const bool haveCopy = item->archived != 0;
    // Opening it is reading it, as in Safari.
    if (!item->read) {
        item->read = std::time(nullptr);
        readingListChanged();
    }
    if (offline && !haveCopy) {
        if (auto* delegate = tab.window().delegate())
            delegate->notice("There is no offline copy of this page.");
        return;
    }
    fBrowser.navigate(tab, offline ? std::string(kCopyScheme) + ":" + id : url);
}

void Pages::readingListLink(Tab& tab, const summit::ReadingListPageLink& link)
{
    auto& list = fBrowser.profile().readingList;
    if (link.action == "open" || link.action == "offline") {
        openReadingListItem(tab, link.id, link.action == "offline");
        return;
    }
    std::error_code ignored;
    if (link.action == "read" || link.action == "unread") {
        auto* item = summit::FindReadingListItem(list, link.id);
        if (!item)
            return;
        item->read = link.action == "read" ? std::time(nullptr) : 0;
    } else if (link.action == "remove") {
        auto removed = std::erase_if(list, [&](const summit::ReadingListItem& item) { return item.id == link.id; });
        if (!removed)
            return;
        if (summit::IsReadingListID(link.id))
            std::filesystem::remove(readingListFolder() / summit::ReadingListArchiveName(link.id), ignored);
    } else if (link.action == "clear-read") {
        std::vector<std::string> gone;
        for (const auto& item : list) {
            if (item.read)
                gone.push_back(item.id);
        }
        if (gone.empty())
            return;
        std::erase_if(list, [](const summit::ReadingListItem& item) { return item.read != 0; });
        for (const auto& id : gone) {
            if (summit::IsReadingListID(id))
                std::filesystem::remove(readingListFolder() / summit::ReadingListArchiveName(id), ignored);
        }
    } else
        return;
    readingListChanged();
}

} // namespace summit::desktop
