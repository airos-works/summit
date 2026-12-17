#include "common/Pages.h"

#include "common/Browser.h"
#include "core/TestingSwitches.h"
#include "core/Address.h"
#include "core/BookmarkIO.h"
#include "core/BookmarkQueries.h"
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

summit::BookmarkNode ExpandForMenu(const summit::BookmarkNode& node, const summit::Bookmarks& bookmarks,
    const std::vector<summit::PageRecord>& history, std::vector<std::string>& ancestors, bool expandQueries)
{
    summit::BookmarkNode shown = node;
    shown.children.clear();
    if (summit::IsBookmarkQueryURL(node.url) && (expandQueries || summit::IsBookmarkFolderQueryURL(node.url))) {
        shown.folder = true;
        auto note = [&shown](const std::string& text) {
            summit::BookmarkNode item;
            item.title = text;
            shown.children.push_back(std::move(item));
        };
        const std::string identity = node.url + "\n" + node.origin.scope;
        if (ancestors.size() >= 8 || std::find(ancestors.begin(), ancestors.end(), identity) != ancestors.end()) {
            note("This smart folder contains a circular query.");
            return shown;
        }
        auto result = summit::QueryBookmarks(node.url, bookmarks, history, node.origin);
        ancestors.push_back(identity);
        for (size_t index = 0; index < result.items.size(); ++index) {
            auto child = ExpandForMenu(result.items[index], bookmarks, history, ancestors, expandQueries && result.expandQueries);
            if (result.visitTimes.size() == result.items.size())
                child.title = (child.title.empty() ? child.url : child.title) + " — " + summit::FormatBookmarkVisitTime(result.visitTimes[index]);
            shown.children.push_back(std::move(child));
        }
        ancestors.pop_back();
        if (shown.children.empty())
            note(result.error.empty() ? "No results" : result.error);
        return shown;
    }
    for (const auto& child : node.children)
        shown.children.push_back(ExpandForMenu(child, bookmarks, history, ancestors, expandQueries));
    return shown;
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

// Random hex digits, two a byte, from the system's random source.
std::string RandomHex(size_t bytes)
{
    std::vector<guint8> random(bytes);
    FILE* source = fopen("/dev/urandom", "rb");
    if (!source || fread(random.data(), 1, bytes, source) != bytes) {
        for (auto& byte : random)
            byte = static_cast<guint8>(g_random_int_range(0, 256));
    }
    if (source)
        fclose(source);
    static const char hex[] = "0123456789abcdef";
    std::string text;
    for (auto byte : random) {
        text += hex[byte >> 4];
        text += hex[byte & 15];
    }
    return text;
}

// View Page Source keeps this many sources, and at most this much text.
constexpr size_t kMaxSources = 20;
constexpr size_t kMaxSourceBytes = 64 * 1024 * 1024;

} // namespace

summit::BookmarkNode Pages::menuFolder(const summit::BookmarkNode& folder, const summit::Bookmarks& bookmarks,
    const std::vector<summit::PageRecord>& history)
{
    std::vector<std::string> ancestors;
    return ExpandForMenu(folder, bookmarks, history, ancestors, true);
}

std::vector<std::string> Pages::smartFolderPages(const summit::BookmarkNode& folder, const summit::Bookmarks& bookmarks,
    const std::vector<summit::PageRecord>& history)
{
    std::vector<std::string> urls;
    if (!summit::IsBookmarkQueryURL(folder.url))
        return urls;
    for (const auto& item : summit::QueryBookmarks(folder.url, bookmarks, history, folder.origin).items) {
        if (urls.size() >= 50)
            break;
        if (item.folder || item.separator || item.url.empty() || summit::IsBookmarkQueryURL(item.url) || item.url.rfind("javascript:", 0) == 0)
            continue;
        urls.push_back(item.url);
    }
    return urls;
}

Pages::Pages(Browser& browser)
    : fBrowser(browser)
{
    // This run's secret for the pages' own links.
    fToken = RandomHex(16);
}

void Pages::installHistoryScript(WebKitWebView* view)
{
    // The handler is only visible in this isolated world. Its sole script
    // runs in the top frame and checks the History address before use.
    auto* manager = webkit_web_view_get_user_content_manager(view);
    constexpr auto world = "summit-history";
    if (!manager || g_object_get_data(G_OBJECT(manager), world)
        || !webkit_user_content_manager_register_script_message_handler_with_reply(manager, "summitHistory", world))
        return;
    g_object_set_data(G_OBJECT(manager), world, GINT_TO_POINTER(1));
    auto* script = webkit_user_script_new_for_world(kHistoryPageScript, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END, world, nullptr, nullptr);
    if (summit::testing::PageScriptEnabled("history"))
        webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
    g_signal_connect(manager, "script-message-with-reply-received::summitHistory",
        G_CALLBACK(+[](WebKitUserContentManager* manager, JSCValue* value, WebKitScriptMessageReply* reply, Pages* self) -> gboolean {
            g_autofree char* text = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            auto query = text ? ParseHistoryPageQuery(text) : std::nullopt;
            if (query) {
                for (const auto& window : self->fBrowser.windows()) {
                    for (const auto& tab : window->tabs()) {
                        if (!tab->view() || webkit_web_view_get_user_content_manager(tab->view()) != manager
                            || !Shows(*tab, kHistoryPage)) continue;
                        const auto page = SelectHistoryPage(self->fBrowser.profile().history, *query, [](const std::string& text) {
                            g_autofree char* folded = g_utf8_strdown(text.c_str(), text.size());
                            return std::string(folded);
                        });
                        const auto html = RenderHistoryResults(page, std::time(nullptr), NoIcon);
                        g_autoptr(JSCValue) answer = jsc_value_new_string(jsc_value_get_context(value), html.c_str());
                        webkit_script_message_reply_return_value(reply, answer);
                        return TRUE;
                    }
                }
            }
            webkit_script_message_reply_return_error_message(reply, "History is unavailable.");
            return TRUE;
        }), this);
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
    if (const std::string prefix = std::string(kSourcePage) + "?id="; url.rfind(prefix, 0) == 0)
        return sourcePage(url.substr(prefix.size()));
    return std::nullopt;
}

// ---------------------------------------------------------------- page source

std::string Pages::viewSource(Tab& tab)
{
    WebKitWebView* view = tab.view();
    WebKitWebResource* resource = view ? webkit_web_view_get_main_resource(view) : nullptr;
    if (!resource)
        return "This page has no source to show";
    struct Asked {
        Pages* pages;
        uint64_t window, tab;
        std::string url;
    };
    const char* uri = webkit_web_resource_get_uri(resource);
    auto* asked = new Asked { this, tab.window().id(), tab.id(), uri ? uri : "" };
    webkit_web_resource_get_data(resource, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
        std::unique_ptr<Asked> asked(static_cast<Asked*>(data));
        gsize length = 0;
        GError* error = nullptr;
        guchar* bytes = webkit_web_resource_get_data_finish(WEBKIT_WEB_RESOURCE(object), result, &length, &error);
        if (!bytes) {
            g_warning("Summit: page source of %s: %s", asked->url.c_str(), error ? error->message : "no data");
            g_clear_error(&error);
            bytes = static_cast<guchar*>(g_malloc0(1));
            length = 0;
        }
        std::string text(reinterpret_cast<const char*>(bytes), length);
        g_free(bytes);
        asked->pages->addSource(asked->window, asked->tab, asked->url, std::move(text));
    }, asked);
    return {};
}

void Pages::addSource(uint64_t windowId, uint64_t tabId, const std::string& url, std::string text)
{
    // Shown as UTF-8: a page in another encoding is read as Windows-1252
    // (what the web takes Latin-1 to mean), so that nothing is lost.
    if (!g_utf8_validate(text.data(), text.size(), nullptr)) {
        gsize written = 0;
        if (char* converted = g_convert(text.data(), text.size(), "UTF-8", "WINDOWS-1252", nullptr, &written, nullptr)) {
            text.assign(converted, written);
            g_free(converted);
        } else {
            char* valid = g_utf8_make_valid(text.data(), text.size());
            text = valid;
            g_free(valid);
        }
    }
    Source source { RandomHex(12), url, std::move(text) };
    const std::string page = std::string(kSourcePage) + "?id=" + source.id;
    fSources.push_back(std::move(source));
    size_t total = 0;
    for (auto& kept : fSources)
        total += kept.text.size();
    while (fSources.size() > 1 && (fSources.size() > kMaxSources || total > kMaxSourceBytes)) {
        total -= fSources.front().text.size();
        fSources.erase(fSources.begin());
    }
    // In the window of the tab it came from, after that tab (or wherever
    // that window now has its selection).
    for (auto& window : fBrowser.windows()) {
        if (window->id() != windowId)
            continue;
        Tab* after = window->find(tabId);
        window->newTab(page, true, after ? after : window->selected());
        return;
    }
}

std::string Pages::sourcePage(const std::string& id) const
{
    auto found = std::find_if(fSources.begin(), fSources.end(), [&](const Source& source) { return source.id == id; });
    std::string html = "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">\n<title>";
    html += found == fSources.end() ? std::string("Page Source") : "Source of " + summit::EscapeHTML(found->url);
    html += "</title>\n<style>\n"
        ":root{color-scheme:light dark}\n"
        "body{margin:0;font:13px/1.5 ui-monospace,\"DejaVu Sans Mono\",monospace;background:#fff;color:#1d2420}\n"
        "header{position:sticky;top:0;display:flex;gap:16px;align-items:center;padding:7px 14px;"
        "font:13px system-ui,sans-serif;background:#f3f6f4;border-bottom:1px solid #d9e0dc;z-index:1}\n"
        "header .url{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:#4a5a52}\n"
        "header a{color:inherit}\n"
        "ol{margin:0;padding:8px 0;list-style:none;counter-reset:line}\n"
        "li{counter-increment:line;white-space:pre;padding:0 14px 0 6em;position:relative;min-height:1.5em}\n"
        "li::before{content:counter(line);position:absolute;left:0;width:4.6em;text-align:right;color:#8a968f;user-select:none}\n"
        "body:has(#wrap:checked) li{white-space:pre-wrap;overflow-wrap:anywhere}\n"
        ".note{font:15px system-ui,sans-serif;padding:40px;max-width:40em;margin:auto;color:#4a5a52}\n"
        "@media (prefers-color-scheme:dark){body{background:#17201c;color:#dfe7e2}"
        "header{background:#1f2a25;border-color:#2e3a34}header .url{color:#a8b5ae}li::before{color:#66756d}.note{color:#a8b5ae}}\n"
        "</style></head><body>\n";
    if (found == fSources.end()) {
        html += "<p class=\"note\">This page's source is no longer kept. Open the page and choose View Page Source "
            "again.</p>\n</body></html>\n";
        return summit::WithPagePolicy(std::move(html));
    }
    const bool web = found->url.rfind("http://", 0) == 0 || found->url.rfind("https://", 0) == 0;
    html += "<header><span class=\"url\">";
    html += web ? "<a href=\"" + summit::EscapeHTML(found->url) + "\">" + summit::EscapeHTML(found->url) + "</a>" : summit::EscapeHTML(found->url);
    size_t lines = found->text.empty() ? 0 : 1 + std::count(found->text.begin(), found->text.end(), '\n');
    if (lines && found->text.back() == '\n')
        --lines;
    html += "</span><span>" + Count(lines, "line", "lines") + "</span>"
        "<label><input type=\"checkbox\" id=\"wrap\"> Wrap Lines</label></header>\n<ol>";
    html.reserve(html.size() + found->text.size() * 11 / 10 + lines * 10);
    size_t start = 0;
    for (size_t line = 0; line < lines; ++line) {
        size_t end = found->text.find('\n', start);
        if (end == std::string::npos)
            end = found->text.size();
        std::string_view text(found->text.data() + start, end - start);
        if (!text.empty() && text.back() == '\r')
            text.remove_suffix(1);
        html += "<li>";
        html += summit::EscapeHTML(text);
        html += "</li>\n";
        start = end + 1;
    }
    html += "</ol>\n</body></html>\n";
    return summit::WithPagePolicy(std::move(html));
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
    // A private window's pages are not kept anywhere, nor an off-the-record tab's.
    if (tab.unrecorded())
        return {};
    if (!summit::IsReadingListURL(tab.url()))
        return "The Reading List keeps web pages (http and https addresses).";
    const std::string id = addReadingListItem(tab.url(), tab.title());
    if (id.empty())
        return {};
    // The page as it is now; one still loading is saved once it has loaded.
    if (tab.loading() || !tab.view())
        fPendingCopies[tab.id()] = id;
    else
        archive(tab, id);
    return "Added to the Reading List";
}

std::string Pages::addLinkToReadingList(const Tab& from, const std::string& url, const std::string& title)
{
    if (from.unrecorded())
        return {};
    if (!summit::IsReadingListURL(url))
        return "The Reading List keeps web pages (http and https addresses).";
    return addReadingListItem(url, title).empty() ? std::string() : "Added to the Reading List";
}

std::string Pages::addReadingListItem(const std::string& url, const std::string& title)
{
    std::vector<std::string> dropped;
    auto& list = fBrowser.profile().readingList;
    const std::string id = summit::AddToReadingList(list, url, title, std::time(nullptr), &dropped);
    std::error_code ignored;
    for (const auto& gone : dropped) {
        if (summit::IsReadingListID(gone))
            std::filesystem::remove(readingListFolder() / summit::ReadingListArchiveName(gone), ignored);
    }
    if (!id.empty())
        readingListChanged();
    return id;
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
    // An item added without its page (a link, a feed's post) gets its
    // offline copy once it has first loaded, as air/OS's.
    if (!offline && !haveCopy && !tab.unrecorded())
        fPendingCopies[tab.id()] = id;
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
