#pragma once

#include "Browser.h"
#include "core/InternalPages.h"
#include <set>

namespace summit::win {
// Another of Summit's own pages, kept as Bookmarks is: Reading List, Feeds,
// Privacy Report.
class OwnPage {
public:
    virtual ~OwnPage() = default;
    virtual bool is(const std::string& url) const = 0;
    // Of the links that its page asks for things with.
    virtual const char* scheme() const = 0;
    // Of the file for this address, and the address of such a name, or empty.
    virtual std::string name(const std::string& url) const = 0;
    virtual std::string address(std::string_view name) const = 0;
    virtual std::string render(const std::string& url) = 0;
    virtual void act(Tab&, const std::string& link) = 0;
};
// Bookmarks (src/core/InternalPages) in a tab, with the pages of its smart
// folders (#936). The engine's C API has no schemes of an application's own:
// the page is a file in the profile, written again for every load of it. Tabs
// call it by its summit: address.
class BookmarkPages {
public:
    explicit BookmarkPages(Application&);
    ~BookmarkPages();
    static bool is(const std::string& url); // summit:bookmarks, summit:bookmarks?query=…, or another page's
    void add(OwnPage& page) { fOthers.push_back(&page); }
    // Shows a page: the tab that has it, this one when it is empty, or a new one.
    static void show(Window&, const std::string& url);
    // Loads the open pages again whose address begins so.
    void reload(std::string_view url);
    static std::string queryURL(int64_t id, unsigned section = 0);
    // The file for the page at this address, as the bookmarks are now; empty
    // when it is not one of these or cannot be written.
    std::string file(const std::string& url) const;
    // What a tab calls the address the engine gives.
    std::string address(std::string url) const;
    // Before a page goes somewhere: writes the page it goes to, and takes the
    // requests of the page itself (summit-bookmarks:). True when nothing is to
    // be loaded.
    bool navigation(Tab&, WKNavigationActionRef, WKFramePolicyListenerRef);
    void finished(Tab&);
    // The bookmarks are other ones: the pages that show them load again.
    void changed();
private:
    struct Place { int64_t id = 0; unsigned section = 0; };
    static std::optional<Place> place(const std::string& url);
    std::string render(const Place&) const;
    void act(Tab&, const BookmarkPageLink&);

    Application& fApp;
    const fs::path fFolder;
    std::string fRoot; // its file: address, with the last slash
    const std::string fToken;
    std::vector<OwnPage*> fOthers;
    std::set<int64_t> fStale; // tabs that went back to the page as it was
};

// Bookmarks.cpp. Each says what happened in the window, with Undo.
void editBookmark(Window&, int64_t id);
void bookmarkTabs(Window&);
// parent 0: Other Bookmarks is offered first.
void makeBookmarkFolder(Window&, int64_t parent = 0);
void deleteBookmark(Window&, int64_t id);
// A change of the bookmarks; `said` is empty for none that needs words.
void changeBookmarks(Window&, const std::function<bool(Bookmarks&)>& change, const std::wstring& said, bool undo = true);
}
