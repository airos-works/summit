// Summit for Linux: Since Last Visit (docs/since-last-visit.md), as air/OS's
// (src/ui/BrowserWindowSinceLastVisit.cpp). The page menus' Track Changes
// reads the page's text blocks (core TrackScript()); the page script
// (core/SinceLastVisitScript.cpp) runs in the top frame of recorded tabs, in
// a world of Summit's own, and on a tracked page sends the hashes of its
// blocks and marks what it is told is new. The hashes are kept in
// since-last-visit/ beside the profile, read and written on a thread of
// their own.
#pragma once

#include "core/SinceLastVisit.h"

#include <wpe/webkit.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <thread>

namespace summit::desktop {

class Browser;
class Tab;

class SinceLastVisit {
public:
    explicit SinceLastVisit(Browser&);
    ~SinceLastVisit();

    // A page got made: recorded tabs get the script and its handler.
    void pageCreated(Tab&);
    sincelastvisit::Store& store() { return fStore; }
    // Clearing: all of it, the visits from since on (seconds), a site's pages.
    void forgetAll();
    void forgetSince(int64_t since);
    void forgetSite(const std::string& site);
    void forgetContainer(uint32_t container);
    // The pages are site data too (a page's scripts see the marks): what
    // clearing the sites' cookies clears. The sites given, else those
    // visited since (seconds; 0 for all), but not the kept sites'.
    void forgetSiteData(std::vector<std::string> sites, int64_t since, std::vector<std::string> kept = {});
    // The page menus' Track Changes and Stop Tracking Changes: whether the
    // tab's page can be tracked, whether it is (from memory), and tracking
    // it or not (the outcome is the tab's window's notice()).
    bool canTrack(Tab&) const;
    bool tracked(Tab&) const;
    void track(Tab&);
    void untrack(Tab&);
    // The tracked pages, read on the worker (done on the main thread), the
    // last visited first; and one of them (a store key) no longer tracked.
    void pages(std::function<void(std::vector<sincelastvisit::Store::Page>)> done);
    void untrackKey(const std::string& key, std::function<void()> done);
    // Pages not visited for days (a new setting) stop being tracked; then done.
    void prune(int days, std::function<void()> done);
    // A row's label for a store key: the address, and its container.
    static std::string label(const std::string& key);

private:
    static gboolean message(WebKitUserContentManager*, JSCValue*, WebKitScriptMessageReply*, gpointer);
    Tab* tabFor(WebKitUserContentManager*, const std::string& url) const;
    // Runs job on the worker thread, in order.
    void post(std::function<void()> job);
    // Tells the person, in the window with that id if it is still open.
    void notice(uint64_t window, const std::string& text);

    Browser& fBrowser;
    sincelastvisit::Store fStore;
    std::mutex fLock;
    std::condition_variable fWake;
    std::deque<std::function<void()>> fJobs;
    bool fStopping = false;
    std::thread fWorker;
    guint fPruneSource = 0;
    // Main-thread callbacks from the worker check it is still there.
    std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
};

} // namespace summit::desktop
