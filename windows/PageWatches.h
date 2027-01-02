#pragma once

#include "Browser.h"
#include "core/PageWatch.h"
#include <WebKit/WKView.h>

namespace summit::win {

// "Notify me when this page changes" (#1376, core/PageWatch.h,
// docs/since-last-visit.md): the dialog, the time of the next check, and the
// page that is loaded out of sight for it, one at a time.
class PageWatches {
public:
    PageWatches(Application&, sincelastvisit::Store&);
    ~PageWatches();
    bool can(const Tab&) const;
    bool watched(const Tab&) const;
    void edit(Tab&);
    // For Settings: without those of locked spaces.
    std::vector<pagewatch::Watch> list() const;
    void stop(const std::string& key);
    void open(const pagewatch::Watch&);
    // The watches, or what lets them be checked, changed.
    void schedule(int64_t least = 0);

private:
    struct Visit;
    void start(Tab&, int hours, const pagewatch::Condition&);
    void check();
    void settled(uint64_t visit);
    void over(uint64_t visit, bool loaded, const std::string& value);
    void refuse(WKFramePolicyListenerRef, bool mainFrame);
    void tell(const pagewatch::News&);
    Application& app;
    pagewatch::Watches watches;
    std::unique_ptr<Visit> visit;
    uint64_t visits = 0;
    UINT_PTR timer = 0;
};

}
