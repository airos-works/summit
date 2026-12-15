// Summit for Linux: the built-in pages air/OS has (src/core/InternalPages):
// History (summit:history), Bookmarks (summit:bookmarks, with its smart
// folders' result pages) and the Reading List (summit:reading-list, #156),
// served from memory under the summit: scheme Browser registers.
//
// The Bookmarks and Reading List pages ask for changes by following
// summit-bookmarks: and summit-reading-list: links that carry a token made
// for this run; only their own pages know it, and a link is taken only from
// the page it belongs to (pageLink).
#pragma once

#include "core/InternalPages.h"

#include <wpe/webkit.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

class Pages {
public:
    explicit Pages(Browser&);

    // The page for a summit: address (summit:history, summit:bookmarks,
    // summit:bookmarks?query=ID[&section=N], summit:reading-list), or nullopt.
    std::optional<std::string> page(const std::string& url);
    void installHistoryScript(WebKitWebView*);
    // A main-frame navigation of the tab's page to target: true when target
    // is one of the pages' own links (summit-bookmarks:, summit-reading-list:),
    // which is then acted on, or refused when it did not come from its page.
    bool pageLink(Tab&, const std::string& target);

    // A bookmark folder as menus and the bar show it, as air/OS's: its smart
    // folders (place: queries) become folders of their live results (later
    // visits and bookmark changes included), nested queries too, eight deep
    // at most and never in a circle. A query with no results (or an error)
    // holds one item with no address saying so; a visit-time result's title
    // ends with its time. Built when the menu opens.
    static summit::BookmarkNode menuFolder(const summit::BookmarkNode&, const summit::Bookmarks&,
        const std::vector<summit::PageRecord>& history);
    // Open All in Tabs of a smart folder: up to 50 of its direct page
    // results (no scripts, no nested queries), as air/OS's.
    static std::vector<std::string> smartFolderPages(const summit::BookmarkNode&, const summit::Bookmarks&,
        const std::vector<summit::PageRecord>& history);

    // Shows the page in window: its tab when one shows it (brought up to
    // date), else a new tab after the selected one.
    void show(Window&, const char* page);
    // The pages showing what changed load again (history, bookmarks, reading list).
    void refresh(const char* page);

    // Reading List (#156): the tab's page, with an offline copy saved once it
    // has loaded. Returns the message to show ("" for none). Not for private
    // windows.
    std::string addToReadingList(Tab&);
    // An address (a feed's post) without an offline copy: the item's id, ""
    // when it was not added.
    std::string addReadingListItem(const std::string& url, const std::string& title);
    // Add Link to Reading List (the page menu, as air/OS's): saved for
    // reading offline once it is first opened (openReadingListItem). The message to show; none
    // from a private window.
    std::string addLinkToReadingList(const Tab& from, const std::string& url, const std::string& title);
    // The tab finished loading: a page added to the Reading List while it was
    // loading gets its offline copy now.
    void tabLoaded(Tab&);
    // The offline copy of an item, under its own scheme (summit-reading-list-copy:ID).
    static constexpr const char* kCopyScheme = "summit-reading-list-copy";
    void serveCopy(WebKitURISchemeRequest*);
    // The unread items for a menu, newest first: title (or address) and id.
    struct Unread {
        std::string id, title;
    };
    std::vector<Unread> unread(size_t limit = 30) const;
    size_t unreadCount() const;
    // Opens an item in the tab (marked read); offline: its saved copy.
    void openReadingListItem(Tab&, const std::string& id, bool offline = false);

    // View Page Source: the tab's document as the server sent it (the main
    // resource, not the DOM scripts made), shown in a new tab as
    // summit:source?id=ID. Kept in memory, the newest few, under an
    // unguessable id. Returns the message to show ("" for none).
    static constexpr const char* kSourcePage = "summit:source";
    std::string viewSource(Tab&);

    // Bookmarks › Import (any browser's export, Firefox's places.sqlite,
    // Chrome's Bookmarks) and Export (Netscape HTML): what to tell the person.
    std::string importBookmarks(const std::filesystem::path&);
    std::string exportBookmarks(const std::filesystem::path&);

private:
    void archive(Tab&, const std::string& id);
    void readingListChanged();
    std::filesystem::path readingListFolder() const;
    void bookmarkLink(Tab&, const summit::BookmarkPageLink&);
    void readingListLink(Tab&, const summit::ReadingListPageLink&);

    std::string sourcePage(const std::string& id) const;
    void addSource(uint64_t window, uint64_t tab, const std::string& url, std::string text);

    Browser& fBrowser;
    std::string fToken;
    // View Page Source: the sources shown, newest last.
    struct Source {
        std::string id, url, text;
    };
    std::vector<Source> fSources;
    // Tabs whose page waits to load for its Reading List copy: tab id, item id.
    std::map<uint64_t, std::string> fPendingCopies;
};

} // namespace summit::desktop
