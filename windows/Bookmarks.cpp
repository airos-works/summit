#include "Bookmarks.h"
#include "OwnPages.h"
#include "ExtensionCommands.h"
#include "Extensions.h"
#include "MainThread.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "core/BookmarkQueries.h"
#include "core/FeedPages.h"
#include "core/PrivacyStats.h"
#include "core/ExternalLinks.h"
#include "core/LinkPrivacy.h"
#include "core/Tor.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKURLRequest.h>
#include <charconv>
#include <ctime>
#include <fstream>
#include <system_error>
#include <windowsx.h>

// Bookmarks in folders (#936): the shared page, the menu and the dialogs.
namespace summit::win {
namespace {
constexpr size_t kInMenu = 300, kInTabs = 100;

std::wstring lines(const std::string& text)
{
    std::wstring result;
    for (wchar_t c : wide(text)) {
        if (c == L'\r') continue;
        if (c == L'\n') result += L'\r';
        result += c;
    }
    return result;
}

std::string plainLines(std::wstring text)
{
    std::erase(text, L'\r');
    return utf8(text);
}

// Text fields and, last, the folder.
class BookmarkDialog final : public PanelDialog {
public:
    struct Field { std::wstring label, value; bool tall = false; };
    std::wstring accept = L"&Save";
    std::vector<Field> fields;
    std::vector<BookmarkFolderChoice> folders;
    int64_t folder = kOtherBookmarksFolder;
    // The field that is wrong and why, or an empty text.
    std::function<std::pair<size_t, std::wstring>(const std::vector<Field>&)> check;

    bool ask(HWND owner, const std::wstring& title)
    {
        int height = 14 + 58 + 30 + 16;
        for (const auto& field : fields) height += field.tall ? 104 : 58;
        return run(owner, title, 440, height) == IDOK;
    }

private:
    enum { Folder = 90, Said, First = 100 };

    HWND create() override
    {
        for (size_t i = 0; i < fields.size(); ++i) {
            add(L"STATIC", fields[i].label, 0, -1);
            add(L"EDIT", fields[i].value, fields[i].tall ? WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN : WS_TABSTOP | ES_AUTOHSCROLL,
                First + int(i), WS_EX_CLIENTEDGE);
            SendMessageW(item(First + int(i)), EM_SETLIMITTEXT, 65536, 0);
        }
        add(L"STATIC", L"&Folder", 0, -1);
        add(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, Folder);
        for (size_t i = 0; i < folders.size(); ++i) {
            ComboBox_AddString(item(Folder), (std::wstring(folders[i].depth * 4, L' ') + wide(DisplayText(folders[i].title, 120))).c_str());
            if (folders[i].id == folder) ComboBox_SetCurSel(item(Folder), int(i));
        }
        add(L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS, Said);
        add(L"BUTTON", accept, WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        SendMessageW(item(First), EM_SETSEL, 0, -1);
        return item(First);
    }

    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin;
        int y = px(14);
        for (size_t i = 0; i < fields.size(); ++i) {
            const auto edit = item(First + int(i));
            const int tall = px(fields[i].tall ? 72 : 26);
            place(GetWindow(edit, GW_HWNDPREV), margin, y, inside, px(20));
            place(edit, margin, y + px(21), inside, tall);
            y += px(32) + tall;
        }
        place(GetWindow(item(Folder), GW_HWNDPREV), margin, y, inside, px(20));
        place(Folder, margin, y + px(21), inside, px(300));
        int right = width - margin;
        for (int id : { int(IDCANCEL), int(IDOK) }) {
            const int w = buttonWidth(id);
            place(id, right - w, height - px(46), w, px(30));
            right -= w + px(8);
        }
        place(Said, margin, height - px(40), right - margin, px(20));
    }

    void command(int id, int) override
    {
        if (id != IDOK) return;
        for (size_t i = 0; i < fields.size(); ++i) fields[i].value = windowText(item(First + int(i)));
        if (const int at = ComboBox_GetCurSel(item(Folder)); at >= 0 && size_t(at) < folders.size()) folder = folders[size_t(at)].id;
        if (check)
            if (const auto [field, wrong] = check(fields); !wrong.empty()) {
                SetWindowTextW(item(Said), wrong.c_str());
                SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(First + int(field))), TRUE);
                sayProblem(item(Said), wrong);
                return;
            }
        finish(IDOK);
    }
};

// The dialogs run the message loop: the window may be gone after one.
Window* still(Application& app, int64_t id)
{
    for (auto& window : app.windows) if (window->id == id && !window->closing) return window.get();
    return nullptr;
}

bool sameBookmarks(const Bookmarks& a, const Bookmarks& b) { return a.Bar() == b.Bar() && a.Other() == b.Other(); }

constexpr wchar_t kNotAnAddress[] = L"Bookmarks keep web addresses, files, bookmarklets and smart folders.";
}

// ---- The page ----

BookmarkPages::BookmarkPages(Application& app)
    : fApp(app), fFolder(app.path.parent_path() / L"Pages"), fRoot(fileURL(fFolder) + "/"), fToken(BookmarkPageToken(summit::tor::NewSecret())) { }

BookmarkPages::~BookmarkPages()
{
    // They hold what the profile holds, and no smart folder's results stay.
    std::error_code ignored;
    for (const auto& entry : fs::directory_iterator(fFolder, ignored)) {
        const auto name = utf8(entry.path().filename().wstring());
        if (name == "bookmarks.html" || ParseBookmarkQueryPageName(name) || std::ranges::any_of(fOthers, [&](auto* page) { return !page->address(name).empty(); })) DeleteFileW(entry.path().c_str());
    }
    RemoveDirectoryW(fFolder.c_str());
}

std::string BookmarkPages::queryURL(int64_t id, unsigned section)
{
    if (!id) return kBookmarksPage;
    return std::string(kBookmarksPage) + "?query=" + std::to_string(id) + (section ? "&section=" + std::to_string(section) : "");
}

std::optional<BookmarkPages::Place> BookmarkPages::place(const std::string& url)
{
    if (url == kBookmarksPage) return Place {};
    const auto prefix = std::string(kBookmarksPage) + "?query=";
    if (!url.starts_with(prefix)) return std::nullopt;
    Place place;
    const auto* end = url.data() + url.size();
    auto [at, error] = std::from_chars(url.data() + prefix.size(), end, place.id);
    if (error != std::errc() || place.id <= 0) return std::nullopt;
    constexpr std::string_view section = "&section=";
    if (std::string_view(at, size_t(end - at)).starts_with(section)) {
        const auto read = std::from_chars(at + section.size(), end, place.section);
        if (read.ec != std::errc()) return std::nullopt;
        at = read.ptr;
    }
    return at == end ? std::optional(place) : std::nullopt;
}

bool BookmarkPages::is(const std::string& url)
{
    return place(url) || url == kReadingListPage || url == kArchivePage || url == kFeedsPage || url == kPrivacyReportPage || OfflineCopies::shows(url) || !FeedPreviewTarget(url).empty();
}

std::string BookmarkPages::render(const Place& place) const
{
    const auto none = [](const std::string&) { return std::string(); };
    if (!place.id) return RenderBookmarksPage(fApp.profile.bookmarks, none, fToken);
    return RenderBookmarkQueryPage(fApp.profile.bookmarks, fApp.profile.history, place.id, none, fToken, place.section);
}

// Several tabs show one file, and may be reading it: it is never seen empty or
// half written.
static bool writePage(const fs::path& path, const std::string& html)
{
    {
        std::ifstream there(path, std::ios::binary);
        if (there && std::string(std::istreambuf_iterator<char>(there), {}) == html) return true;
    }
    auto next = path;
    next += L".new";
    std::ofstream out(next, std::ios::binary | std::ios::trunc);
    out.write(html.data(), std::streamsize(html.size()));
    out.close();
    if (!out) return false;
    for (int i = 0; i < 20; ++i, Sleep(5)) // the engine reads it at this moment
        if (MoveFileExW(next.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(next.c_str());
    std::error_code ignored;
    return fs::exists(path, ignored); // the one before
}

std::string BookmarkPages::file(const std::string& url) const
{
    const auto at = place(url);
    const auto other = std::ranges::find_if(fOthers, [&](auto* page) { return page->is(url); });
    if (!at && other == fOthers.end()) return {};
    const auto name = !at ? (*other)->name(url) : at->id ? BookmarkQueryPageName(at->id, at->section) : "bookmarks.html";
    std::error_code ignored;
    fs::create_directories(fFolder, ignored);
    return writePage(fFolder / wide(name), at ? render(*at) : (*other)->render(url)) ? fRoot + name : std::string();
}

std::string BookmarkPages::address(std::string url) const
{
    if (url.size() <= fRoot.size() || _strnicmp(url.c_str(), fRoot.c_str(), fRoot.size())) return url;
    const auto name = std::string_view(url).substr(fRoot.size(), url.find_first_of("?#", fRoot.size()) - fRoot.size());
    if (name == "bookmarks.html") return kBookmarksPage;
    if (const auto query = ParseBookmarkQueryPageName(name)) return queryURL(query->id, query->section);
    for (const auto* page : fOthers)
        if (auto known = page->address(name); !known.empty()) return known;
    return url;
}

bool BookmarkPages::navigation(Tab& tab, WKNavigationActionRef action, WKFramePolicyListenerRef listener)
{
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    if (URLScheme(url) == kBookmarksPageScheme) {
        // Only from the page itself, which alone knows the word.
        const auto link = ParseBookmarkPageLink(url);
        const bool ours = is(tab.arrivedURL()) && link && link->token == fToken;
        tab.window.lastClick = {};
        tab.refuse(action, listener);
        // Not from inside the engine's call.
        if (ours) onMain([id = tab.id, link = *link] {
            auto* app = Application::shared;
            if (auto* tab = app ? app->findTab(id) : nullptr; tab && app->bookmarkPages) app->bookmarkPages->act(*tab, link);
        });
        return true;
    }
    for (auto* page : fOthers) {
        if (URLScheme(url) != page->scheme()) continue;
        // Each looks for its word itself, in the page that has it.
        const bool ours = page->is(tab.arrivedURL());
        tab.window.lastClick = {};
        tab.refuse(action, listener);
        if (ours) onMain([id = tab.id, page, url] {
            auto* app = Application::shared;
            if (auto* tab = app ? app->findTab(id) : nullptr; tab && page->is(tab->arrivedURL())) page->act(*tab, url);
        });
        return true;
    }
    const auto known = address(url);
    const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    if (!is(known) || !frame || !WKFrameInfoGetIsMainFrame(frame.get())) return false;
    file(known);
    // The engine may show the page it kept instead of the new file.
    if (WKNavigationActionGetNavigationType(action) == kWKFrameNavigationTypeBackForward) fStale.insert(tab.id);
    return false;
}

void BookmarkPages::finished(Tab& tab)
{
    if (fStale.erase(tab.id) && tab.page && is(tab.arrivedURL())) WKPageReload(tab.page);
}

void BookmarkPages::changed()
{
    for (auto& window : fApp.windows)
        for (auto& tab : window->tabs)
            if (tab->page && !tab->loading && place(tab->arrivedURL())) WKPageReload(tab->page);
}

void BookmarkPages::reload(std::string_view url)
{
    for (auto& window : fApp.windows)
        for (auto& tab : window->tabs)
            if (tab->page && !tab->loading && tab->arrivedURL().starts_with(url)) WKPageReload(tab->page);
}

void BookmarkPages::show(Window& window, const std::string& url)
{
    for (const auto& item : window.tabs)
        if (item->record.url == url) return window.selectTab(item->id);
    if (!window.tab()->page && !window.tab()->failed && (window.tab()->record.url.empty() || window.tab()->record.url == "summit:home")) return window.navigate(url);
    window.open({ url });
}

// The page has its own editor and asks for each change with a link.
void BookmarkPages::act(Tab& tab, const BookmarkPageLink& link)
{
    auto& window = tab.window;
    auto& bookmarks = fApp.profile.bookmarks;
    const auto& action = link.action;
    if (action == "query" || action == "edit") tab.navigate(action == "edit" ? std::string(kBookmarksPage) : queryURL(link.id, link.section));
    else if (action == "import") window.command(ImportBrowser);
    else if (action == "export") window.command(ExportBookmarksFile);
    else if (action == "delete") deleteBookmark(window, link.id);
    else if (action == "move") {
        const auto* node = bookmarks.Find(link.id);
        const auto* to = bookmarks.Find(link.folder);
        if (!node || !to) return;
        const auto* from = bookmarks.Parent(link.id);
        const auto said = from && from->id != link.folder ? L"Moved to " + wide(DisplayText(to->title, 60)) : std::wstring(L"Moved");
        changeBookmarks(window, [&](Bookmarks& all) { return all.Move(link.id, link.folder, link.index); }, said);
    } else if (action == "new-folder") {
        const auto title = Trim(link.title);
        changeBookmarks(window, [&](Bookmarks& all) {
            return all.AddFolder(link.folder ? link.folder : kOtherBookmarksFolder, title.empty() ? "New Folder" : title, kBookmarkEnd, std::time(nullptr)) != 0;
        }, L"Folder added");
    } else if (action == "save") {
        const auto* node = bookmarks.Find(link.id);
        if (!node || !bookmarks.Parent(link.id)) return;
        const auto title = Trim(link.title), address = NormalizeBookmarkAddress(link.url);
        if (!node->folder && !IsBookmarkableURL(address)) return window.showToast(std::wstring(L"Not saved: ") + kNotAnAddress);
        const bool folder = node->folder;
        bool changed = false;
        changeBookmarks(window, [&](Bookmarks& all) {
            changed = all.Edit(link.id, title.empty() ? (folder ? "Untitled folder" : address) : title, address);
            if (link.hasDescription || link.hasTags || link.hasKeywords) {
                auto metadata = all.Find(link.id)->metadata;
                if (link.hasDescription) metadata.description = link.description;
                if (link.hasTags) metadata.tags = ParseBookmarkTags(link.tags);
                if (link.hasKeywords) metadata.keywords = EditBookmarkKeywords(metadata.keywords, link.keywords);
                changed = all.SetMetadata(link.id, std::move(metadata)) || changed;
            }
            if (link.folder && all.Parent(link.id)->id != link.folder) changed = all.Move(link.id, link.folder, kBookmarkEnd) || changed;
            return changed;
        }, folder ? L"Folder saved" : L"Bookmark saved");
        if (!changed && tab.page) WKPageReload(tab.page); // closes its editor
    }
}

// ---- Changes ----

void Application::bookmarksChanged()
{
    schedule();
    applyHardened(); // a bookmarked site is familiar
    for (auto& window : windows) {
        if (window->closing) continue;
        window->endBarDrag();
        window->layout();
        window->chrome();
    }
    if (bookmarkPages) bookmarkPages->changed();
    if (auto* commands = extensions ? extensions->commands() : nullptr) commands->bookmarksChanged();
}

void changeBookmarks(Window& window, const std::function<bool(Bookmarks&)>& change, const std::wstring& said, bool undo)
{
    auto& app = window.app;
    auto before = std::make_shared<Bookmarks>(app.profile.bookmarks);
    if (!change(app.profile.bookmarks)) return;
    app.bookmarksChanged();
    if (said.empty()) return;
    if (!undo) return window.showToast(said);
    window.showToast(said, L"Undo", [&app, id = window.id, before, after = std::make_shared<Bookmarks>(app.profile.bookmarks)] {
        if (!sameBookmarks(app.profile.bookmarks, *after)) {
            if (auto* window = still(app, id)) window->showToast(L"The bookmarks changed since then.");
            return;
        }
        app.profile.bookmarks = *before;
        app.bookmarksChanged();
    });
}

void deleteBookmark(Window& window, int64_t id)
{
    auto& app = window.app;
    const auto* node = app.profile.bookmarks.Find(id);
    if (!node || !app.profile.bookmarks.Parent(id)) return;
    const std::wstring said = node->folder ? L"Folder deleted" : node->separator ? L"Separator deleted" : L"Bookmark deleted";
    if (const auto inside = node->folder ? CountBookmarks(*node) : 0) {
        const auto owner = window.id;
        if (!askQuestion(window.hwnd, L"Delete folder", L"Delete the folder “" + wide(DisplayText(node->title, 80)) + L"” and the "
                + (inside == 1 ? std::wstring(L"bookmark") : std::to_wstring(inside) + L" bookmarks") + L" in it?", L"Delete")) return;
        if (!still(app, owner)) return;
    }
    changeBookmarks(window, [id](Bookmarks& all) { return all.Remove(id); }, said);
}

void editBookmark(Window& window, int64_t id)
{
    auto& app = window.app;
    const auto* node = app.profile.bookmarks.Find(id);
    const auto* parent = app.profile.bookmarks.Parent(id);
    if (!node || !parent || node->separator) return;
    const bool folder = node->folder;
    BookmarkDialog dialog;
    dialog.fields.push_back({ L"&Name", wide(node->title) });
    if (!folder) {
        dialog.fields.push_back({ L"&Address", wide(node->url) });
        dialog.fields.push_back({ L"&Tags, with commas between them", wide(BookmarkTagsText(node->metadata.tags)) });
        dialog.fields.push_back({ L"&Keywords for the address field", wide(BookmarkKeywordsText(node->metadata.keywords)) });
        dialog.fields.push_back({ L"&Description", lines(node->metadata.description), true });
        dialog.check = [](const auto& fields) -> std::pair<size_t, std::wstring> {
            if (IsBookmarkableURL(NormalizeBookmarkAddress(utf8(fields[1].value)))) return {};
            return { 1, L"This address can’t be bookmarked." };
        };
    }
    dialog.folders = app.profile.bookmarks.Folders(folder ? id : 0);
    dialog.folder = parent->id;
    const auto owner = window.id;
    if (!dialog.ask(window.hwnd, folder ? L"Edit folder" : L"Edit bookmark") || !still(app, owner)) return;
    changeBookmarks(window, [&](Bookmarks& all) {
        const auto* now = all.Find(id);
        if (!now) return false;
        auto title = Trim(utf8(dialog.fields[0].value));
        const auto address = folder ? std::string() : NormalizeBookmarkAddress(utf8(dialog.fields[1].value));
        if (title.empty()) title = folder ? "Untitled folder" : address;
        auto metadata = now->metadata;
        bool changed = all.Edit(id, title, address);
        if (!folder) {
            metadata.tags = ParseBookmarkTags(utf8(dialog.fields[2].value));
            metadata.keywords = EditBookmarkKeywords(metadata.keywords, utf8(dialog.fields[3].value));
            metadata.description = plainLines(dialog.fields[4].value);
            changed = all.SetMetadata(id, std::move(metadata)) || changed;
        }
        if (const auto* in = all.Parent(id); in && in->id != dialog.folder) changed = all.Move(id, dialog.folder, kBookmarkEnd) || changed;
        return changed;
    }, folder ? L"Folder saved" : L"Bookmark saved");
}

void bookmarkTabs(Window& window)
{
    auto& app = window.app;
    std::vector<PageRecord> pages;
    for (const auto& tab : window.tabs)
        if (IsBookmarkableURL(tab->record.url)) pages.push_back(tab->savedPage());
    if (pages.empty()) return window.showToast(L"None of these tabs can be bookmarked.");
    char name[64] = "Tabs";
    const auto now = std::time(nullptr);
    if (std::tm local; !localtime_s(&local, &now)) std::strftime(name, sizeof name, "Tabs %Y-%m-%d %H:%M", &local);
    BookmarkDialog dialog;
    dialog.accept = L"&Add";
    dialog.fields = { { L"&Name of the new folder", wide(name) } };
    dialog.folders = app.profile.bookmarks.Folders();
    const auto owner = window.id;
    if (!dialog.ask(window.hwnd, L"Bookmark " + std::to_wstring(pages.size()) + (pages.size() == 1 ? L" tab" : L" tabs")) || !still(app, owner)) return;
    size_t added = 0;
    auto title = Trim(utf8(dialog.fields[0].value));
    if (title.empty()) title = name;
    changeBookmarks(window, [&](Bookmarks& all) {
        const auto folder = all.AddFolder(dialog.folder, title, kBookmarkEnd, now);
        if (!folder) return false;
        for (const auto& page : pages) added += all.Add(page, folder, kBookmarkEnd, now) != 0;
        if (!added) all.Remove(folder);
        return added > 0;
    }, std::to_wstring(pages.size()) + (pages.size() == 1 ? L" tab" : L" tabs") + L" bookmarked in " + wide(DisplayText(title, 60)));
    if (added < pages.size()) window.showToast(added ? L"Only " + std::to_wstring(added) + L" tabs were bookmarked: Summit’s bookmarks are full." : std::wstring(L"Summit’s bookmarks are full."));
}

void makeBookmarkFolder(Window& window, int64_t parent)
{
    auto& app = window.app;
    BookmarkDialog dialog;
    dialog.accept = L"&Add";
    dialog.fields = { { L"&Name", L"New folder" } };
    dialog.folders = app.profile.bookmarks.Folders();
    if (parent) dialog.folder = parent;
    const auto owner = window.id;
    if (!dialog.ask(window.hwnd, L"New bookmark folder") || !still(app, owner)) return;
    const auto title = Trim(utf8(dialog.fields[0].value));
    bool added = false;
    changeBookmarks(window, [&](Bookmarks& all) {
        return added = all.AddFolder(dialog.folder, title.empty() ? "New Folder" : title, kBookmarkEnd, std::time(nullptr)) != 0;
    }, L"Folder added");
    if (!added) window.showToast(L"Summit’s bookmarks are full.");
}

// ---- The menu ----

// The items of a folder, its folders as submenus. Those past the limit are on
// the page.
void Window::bookmarkItems(HMENU menu, const BookmarkNode& folder)
{
    size_t shown = 0, pages = 0;
    for (const auto& node : folder.children) {
        if (shown++ >= kInMenu || menuURLs.size() >= 5000) {
            AppendMenuW(menu, MF_STRING, ShowBookmarks, L"More on the bookmarks page");
            break;
        }
        if (node.separator) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            continue;
        }
        const auto name = PopupMenu::plain(wide(DisplayText(node.title.empty() ? node.url : node.title, 140)));
        if (node.folder) {
            auto inside = CreatePopupMenu();
            bookmarkItems(inside, node);
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(inside), name.c_str());
            continue;
        }
        if (node.url.empty()) { // what a smart folder says
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, name.c_str());
            continue;
        }
        const auto id = ChoosePage + unsigned(menuURLs.size());
        const bool query = IsBookmarkQueryURL(node.url);
        pages += !query && !IsBookmarkletURL(node.url);
        menuURLs.push_back(query ? BookmarkPages::queryURL(node.id) : node.url);
        AppendMenuW(menu, MF_STRING, id, name.c_str());
        MENUITEMINFOW item { sizeof(item) };
        item.fMask = MIIM_BITMAP;
        item.hbmpItem = pageIcon(node.url, px(16), privateMode);
        if (item.hbmpItem) SetMenuItemInfoW(menu, id, FALSE, &item);
    }
    if (!shown) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Empty");
    if (pages > 1 && folder.id && folder.id != kBookmarksBarFolder && folder.id != kOtherBookmarksFolder) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ChoosePage + unsigned(menuURLs.size()), L"Open all in &tabs");
        menuURLs.push_back(std::string(kBookmarkFolderScheme) + std::to_string(folder.id));
    }
}

void Window::openBookmark(const std::string& url, bool behind)
{
    if (url.starts_with(kBookmarkFolderScheme)) return openBookmarkFolder(std::atoll(url.c_str() + kBookmarkFolderScheme.size()));
    if (IsBookmarkletURL(url)) {
        // In the page that is shown, and not in Summit's own.
        auto* target = tab();
        const auto page = target->arrivedURL();
        if (!target->page || target->failed || target->loading || target->readerActive || !(page.starts_with("http:") || page.starts_with("https:") || page.starts_with("file:")))
            return showToast(L"Open a web page first: this bookmark is a script for one.");
        WKPageEvaluateJavaScriptInMainFrame(target->page, wkString(wide(linkprivacy::PercentDecode(url.substr(url.find(':') + 1)))).get(), nullptr, nullptr);
        return;
    }
    if (behind) open({ url }, false, nullptr, tab());
    else navigate(url);
}

void Window::openBookmarkFolder(int64_t id)
{
    const auto* node = app.profile.bookmarks.Find(id);
    if (!node) return;
    std::vector<std::string> urls;
    if (IsBookmarkQueryURL(node->url)) urls = SmartFolderPages(*node, app.profile.bookmarks, app.profile.history);
    std::function<void(const BookmarkNode&)> collect = [&](const BookmarkNode& from) {
        for (const auto& child : from.children) {
            if (child.folder) collect(child);
            else if (urls.size() < kInTabs && !child.separator && !child.url.empty() && !IsBookmarkletURL(child.url) && !IsBookmarkQueryURL(child.url)) urls.push_back(child.url);
        }
    };
    collect(*node);
    if (urls.size() > 15) {
        const auto owner = this->id;
        auto& all = app;
        if (!askQuestion(hwnd, L"Open all in tabs", L"This opens " + std::to_wstring(urls.size()) + L" tabs.", L"Open") || !still(all, owner)) return;
    }
    for (const auto& url : urls) open({ url }, false, nullptr, tab());
}

// The tab that shows the page, or a new one.
void Window::showBookmarks()
{
    const bool open = std::ranges::any_of(tabs, [](const auto& item) { return item->record.url == kBookmarksPage; });
    // From a smart folder's results to the whole page.
    if (!open && tab()->record.url.starts_with(std::string(kBookmarksPage) + "?")) return navigate(kBookmarksPage);
    BookmarkPages::show(*this, kBookmarksPage);
}
}
