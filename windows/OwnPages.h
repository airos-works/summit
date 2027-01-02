#pragma once

#include "Bookmarks.h"
#include "core/FeedPages.h"
#include "core/PrivacyStats.h"

// Reading List, Feeds and Privacy Report (#945): the shared pages in tabs, and
// what fills them.
namespace summit::win {

// The profile's list, which Sync keeps on every device.
class ReadingList final : public OwnPage {
public:
    explicit ReadingList(Application&);
    bool is(const std::string& url) const override { return url == kReadingListPage; }
    const char* scheme() const override { return kReadingListPageScheme; }
    std::string name(const std::string&) const override { return "reading-list.html"; }
    std::string address(std::string_view name) const override { return name == "reading-list.html" ? kReadingListPage : std::string(); }
    std::string render(const std::string&) override;
    void act(Tab&, const std::string& link) override;
    // Says so in the window. Pages of private windows are not kept.
    void add(Window&, const std::string& url, const std::string& title);
    // The item's id, or empty.
    std::string keep(const std::string& url, const std::string& title);
    // Saves the tab's page as the item's copy for reading offline.
    void copy(Tab&, const std::string& id);
    // The tab's page has loaded: the copy that waited for it.
    void loaded(Tab&);
    void removed(int64_t tab) { fWaiting.erase(tab); }
    // Also after Sync.
    void changed();

private:
    void remove(const std::function<bool(const ReadingListItem&)>&);
    Application& fApp;
    const std::string fToken;
    std::map<int64_t, std::string> fWaiting; // a tab, and the item whose page it loads
};

// Recently Cleaned (#1355, RecentlyCleaned.cpp): the tabs that were closed for
// the person, by day.
class CleanedPage final : public OwnPage {
public:
    explicit CleanedPage(Application&);
    bool is(const std::string& url) const override { return url == kArchivePage; }
    const char* scheme() const override { return kArchivePageScheme; }
    std::string name(const std::string&) const override { return "archive.html"; }
    std::string address(std::string_view name) const override { return name == "archive.html" ? kArchivePage : std::string(); }
    std::string render(const std::string&) override;
    void act(Tab&, const std::string& link) override;
    // After every change of the list.
    void changed();
    void clear();

private:
    Application& fApp;
    const std::string fToken;
};

// The copies for reading offline (OfflineCopies.cpp), which ask nothing.
class OfflineCopies final : public OwnPage {
public:
    explicit OfflineCopies(Application&);
    static std::string link(const std::string& id);
    static bool shows(const std::string& url);
    bool is(const std::string& url) const override { return shows(url); }
    const char* scheme() const override { return "summit-reading-list-copy"; }
    std::string name(const std::string&) const override;
    std::string address(std::string_view name) const override;
    std::string render(const std::string&) override;
    void act(Tab&, const std::string&) override { }

private:
    const fs::path fFolder;
};

// What the blocker and the warnings did in ordinary windows (#342).
class PrivacyReport final : public OwnPage {
public:
    explicit PrivacyReport(Application&);
    ~PrivacyReport();
    bool is(const std::string& url) const override { return url == kPrivacyReportPage; }
    const char* scheme() const override { return kPrivacyPageScheme; }
    std::string name(const std::string&) const override { return "privacy-report.html"; }
    std::string address(std::string_view name) const override { return name == "privacy-report.html" ? kPrivacyReportPage : std::string(); }
    std::string render(const std::string&) override;
    void act(Tab&, const std::string&) override { }
    void dangerousBlocked();
    // WKPageNavigationClient's: what the lists did to a request of the page.
    static void listed(WKPageRef, WKURLRef, WKArrayRef lists, WKArrayRef notes, const void*);
    // Since a time, 0: all of it. At once: the counts say which sites were visited.
    void forget(int64_t since);
    void forgetSite(const std::string& site);

private:
    static void happened(uint64_t page, const char* kind, const char* url, const char* list, const char* type, const char* alias, const char* pageURL, void*);
    void changed();
    void save();
    PrivacyStats fStats;
    const fs::path fPath;
    bool fKeep = false, fUnsaved = false;
    UINT_PTR fTimer = 0;
};

// The feeds a person follows (#335): their page, the preview of one, the
// button in the address field, and what fetches them.
class Feeds final : public OwnPage {
public:
    explicit Feeds(Application&);
    ~Feeds();
    bool is(const std::string& url) const override;
    const char* scheme() const override { return kFeedsPageScheme; }
    std::string name(const std::string&) const override;
    std::string address(std::string_view name) const override;
    std::string render(const std::string&) override;
    void act(Tab&, const std::string& link) override;

    // The tab's page has loaded: the feeds it lists, or the feed it is.
    void loaded(Tab&);
    void removed(int64_t tab);
    // For the live folders of a feed (#1368).
    const FeedStore& store() const { return *fStore; }
    void refresh(const std::string& id) { tick(true, id); }
    // The address field's button: its text, empty when there is none.
    std::wstring button(const Tab&) const;
    bool follows(const Tab&) const;
    void press(Window&, RECT button);

private:
    struct Response {
        long status = 0;
        int maxAge = 0;
        std::string body, etag, lastModified, error, url;
    };
    struct Link {
        std::string url, title;
    };
    struct Preview {
        FeedPreview preview;
        bool fetching = false;
        ULONGLONG fetched = 0;
    };
    static Response get(const std::string& url, const std::string& etag, const std::string& lastModified);
    static void fetch(const std::string& url, const std::string& etag, const std::string& lastModified, std::function<void(Feeds&, Response&)>);
    std::vector<Link> links(const Tab&) const;
    void preview(Tab&, const std::string& feed);
    void previewed(const std::string& url, Response&);
    void tick(bool now, const std::string& only = {});
    void fetched(const std::string& id, Response&);
    void changed(bool posts);
    void unfollow(Window&, const std::string& id);
    void import(Window&);
    void write(Window&);

    Application& fApp;
    std::shared_ptr<FeedStore> fStore;
    const std::string fToken;
    FeedsPageView fView;
    UINT_PTR fTimer = 0;
    std::set<std::string> fFetching;
    // By tab: what its page lists, and the feeds shown as they are.
    std::map<int64_t, std::pair<std::string, std::vector<Link>>> fListed;
    std::map<int64_t, std::set<std::string>> fShownRaw;
    std::map<std::string, Preview> fPreviews;
    // Of names that are too long to have their address in them.
    mutable std::map<std::string, std::string> fNames;
};
}
