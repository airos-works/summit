// Summit for Linux: "Notify Me When This Page Changes…" (#1376,
// docs/since-last-visit.md). core/PageWatch.h decides what is due and what is
// news; here the page is loaded out of sight, in the tab's container: no sound,
// no questions, no windows, no downloads, with the blocker and the site's
// settings. Only while Summit runs, and nothing at all while no page is watched.
#pragma once

#include "core/PageWatch.h"

#include <wpe/webkit.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

class PageWatches {
public:
    explicit PageWatches(Browser&);
    ~PageWatches();

    bool canWatch(const Tab&) const;
    std::optional<pagewatch::Watch> watched(const Tab&) const;
    // What came of it is the window's notice().
    void start(Tab&, int hours, const pagewatch::Condition&);
    void stop(const std::string& key);
    // Those that Preferences may list now, and what they say.
    std::vector<pagewatch::Watch> list() const;
    static std::string title(const pagewatch::Watch&);
    static std::string detail(const pagewatch::Watch&); // "Every 6 hours · When “in stock” appears · No change, 5 minutes ago"
    // Something ended a watch, or settings changed: when is the next one?
    void schedule();
    // A hidden page's download is refused, the network went, Summit quits.
    bool isHidden(WebKitWebView* view) const { return view && view == fView; }
    void interrupted();
    // Changes of the list, for Preferences; gone with its owner.
    void onChange(std::weak_ptr<void> owner, std::function<void()> changed);

private:
    void next();
    void load(const pagewatch::Watch&);
    void settled();
    void finish(pagewatch::Answer);
    void close();
    void tell(const pagewatch::News&);
    void open(const pagewatch::Watch&);
    void changed();

    Browser& fBrowser;
    pagewatch::Watches fWatches;
    WebKitWebView* fView = nullptr;
    std::optional<pagewatch::Watch> fWatch;
    bool fLoaded = false, fOnce = false;
    guint fTimer = 0, fWait = 0;
    std::vector<std::pair<std::weak_ptr<void>, std::function<void()>>> fListeners;
    std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
};

} // namespace summit::desktop
