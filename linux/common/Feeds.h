// Summit for Linux: feeds (#335), as air/OS has them (src/ui/FeedService,
// src/ui/BrowserWindowFeeds): the feeds a page lists (the address field's
// feed button), the preview of a feed before it is followed
// (summit:feed?url=), the Feeds page (summit:feeds) and the refresher that
// fetches the followed feeds in the background and notifies of new posts.
// The store, the parser and the pages are the shared core's
// (core/Feeds.h, core/FeedPages.h).
//
// The pages ask for changes by following summit-feeds: links carrying this
// run's token, taken only from the page they belong to (pageLink).
#pragma once

#include "core/FeedPages.h"
#include "core/Feeds.h"

#include <gio/gio.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

class Feeds {
public:
    explicit Feeds(Browser&);
    ~Feeds();

    // summit:feeds or a feed's preview (summit:feed?url=), else nullopt.
    std::optional<std::string> page(const std::string& url);
    // A main-frame navigation to target: true when it is one of the pages'
    // own links (summit-feeds:), then acted on, or refused when it did not
    // come from its page.
    bool pageLink(Tab&, const std::string& target);

    // The tab finished loading: the feeds its page lists, and whether it is
    // a feed document (shown as its preview).
    void tabLoaded(Tab&);
    void tabRemoved(Tab&);

    // The feeds the tab's page lists, for the feed button (none while it loads).
    struct Link {
        std::string url, title;
    };
    std::vector<Link> links(const Tab&) const;
    bool follows(const std::string& feedURL) const;
    // The button's tooltip ("" when the page lists none).
    std::string buttonTitle(const Tab&) const;
    // The feed's preview in the tab.
    void openPreview(Tab&, const std::string& feedURL);
    // The Feeds page in the window.
    void show(Window&);
    // For the MCP feeds tool (as air/OS's FeedService): the store, a fetch
    // now (one feed, or every feed), and telling the pages it changed.
    summit::FeedStore& store() { return *fStore; }
    void refresh(const std::string& only = {}) { tick(true, only); }
    void storeChanged(bool posts) { changed(posts); }

private:
    struct Response {
        long status = 0;
        int maxAge = 0;
        std::string body, etag, lastModified, error, finalURL;
    };
    static Response get(const std::string& url, const std::string& etag, const std::string& lastModified);
    // Runs get() on a thread; done on the main thread (unless this is gone).
    void fetch(const std::string& url, const std::string& etag, const std::string& lastModified,
        std::function<void(Response&)> done);

    void tick(bool force, const std::string& only = {});
    void fetched(const std::string& id, Response&);
    void previewFetched(const std::string& url, Response&);
    void notify(const summit::FeedSubscription&, const std::vector<summit::FeedPost>& added);
    // Every window's tabs that show what changed load again, the buttons
    // with them.
    void changed(bool posts);
    std::string previewPage(const std::string& feedURL);
    std::vector<std::string> folders() const;
    void importOPML(Tab&);
    void exportOPML(Tab&);
    void tellWindow(Tab&, const std::string& message);

    Browser& fBrowser;
    std::shared_ptr<summit::FeedStore> fStore;
    std::string fToken;
    summit::FeedsPageView fView;
    // Whether this still exists, for the fetching threads' answers.
    std::shared_ptr<bool> fAlive;
    guint fTimer = 0, fFirstTick = 0;
    std::set<std::string> fFetching;
    struct Probe {
        std::string url;
        std::vector<Link> links;
    };
    std::map<uint64_t, Probe> fProbes;
    struct Preview {
        summit::FeedPreview preview;
        bool fetching = false;
        int64_t fetched = 0; // g_get_monotonic_time, of the last answer
    };
    std::map<std::string, Preview> fPreviews;
    // Changes so far, and the count each page was made with: a page made
    // while its navigation was on its way is made again once it has loaded.
    uint64_t fRevision = 0;
    std::map<std::string, uint64_t> fRendered;
    // Feed documents shown as they are (Show the feed file, Back): per tab.
    std::map<uint64_t, std::set<std::string>> fRawShown;
    // Feed documents being fetched to see whether they are feeds: the tab.
    std::map<std::string, uint64_t> fDocuments;
    // Notifications: the session bus, the ids shown, the click signal.
    GDBusConnection* fBus = nullptr;
    guint fActionSignal = 0;
    std::set<uint32_t> fNotifications;
};

} // namespace summit::desktop
