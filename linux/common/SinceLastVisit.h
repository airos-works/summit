// Summit for Linux: Since Last Visit (docs/since-last-visit.md), as air/OS's
// (src/ui/BrowserWindowSinceLastVisit.cpp). The page script
// (core/SinceLastVisitScript.cpp) runs in the top frame of recorded tabs,
// in a world of Summit's own; it sends hashes of the page's text blocks and
// marks what it is told is new. The hashes are kept in since-last-visit/
// beside the profile, read and written on a thread of their own.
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
    // The pages are site data too (a page's scripts see the marks): what
    // clearing the sites' cookies clears. The sites given, else those
    // visited since (seconds; 0 for all), but not the kept sites'.
    void forgetSiteData(std::vector<std::string> sites, int64_t since, std::vector<std::string> kept = {});
    // The pages remembered, counted on the worker; done on the main thread.
    void count(std::function<void(size_t)> done);

private:
    static gboolean message(WebKitUserContentManager*, JSCValue*, WebKitScriptMessageReply*, gpointer);
    Tab* tabFor(WebKitUserContentManager*, const std::string& url) const;
    // Runs job on the worker thread, in order.
    void post(std::function<void()> job);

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
