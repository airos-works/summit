// Summit for Linux: Block Element… (#320), as air/OS's element picker.
//
// The page context menu's Block Element… runs the content blocker's picker
// (resources/content-blocker/picker.js) in the page's isolated world
// "summit-picker", where the page's scripts never see it: an overlay
// outlines what is under the pointer; a click picks it, the arrows choose a
// larger or smaller element, Escape cancels. Once picked, the window's
// interface asks for the rule (WindowDelegate::showBlockElement): the
// candidates, most specific first, as "host##selector" rules to choose from
// or edit, a preview that hides what the rule matches, and Create, which
// adds the rule to My filters (core/ContentBlockerService). A rule for the
// page's site keeps its elements hidden on the page until the lists are
// converted again.
#pragma once

#include <wpe/webkit.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;

class ElementPicker {
public:
    explicit ElementPicker(Browser&);
    ~ElementPicker();

    // What the interface asks about once an element is picked.
    struct Request {
        uint64_t session = 0;
        std::string host;
        // Selectors, most specific (fewest matches) first, with how many
        // elements of the page each matches.
        std::vector<std::pair<std::string, int>> candidates;
    };

    // A page was made: the picker's world is kept for it.
    void pageCreated(WebKitWebView*);
    // Starts picking on the tab's page, from the menu's point (view pixels).
    void start(Tab&, double x, double y);
    // The page went (another page, the tab closed): picking stops, and the
    // interface's question goes.
    void tabLoadStarted(Tab&);
    void tabRemoved(Tab&);

    // The interface's side, for the request's session: hide what the
    // selector matches ("" shows it again; done gets the count, -1 for a
    // selector the page does not understand); finish, with the rule to add
    // ("" when cancelled).
    void preview(uint64_t session, const std::string& selector, std::function<void(int)> done);
    void finish(uint64_t session, const std::string& rule);

    // Why Summit cannot apply a rule ("" when it can), and a note when
    // blocking is off.
    static std::string problem(const std::string& rule);
    static std::string idleNote();
    // The selector of a "domains##selector" rule.
    static std::string selector(const std::string& rule);

private:
    void script(Tab&, const char* action, const std::string& source, std::function<void(const std::string&, bool)> done = {});
    void stop(bool finishInPage, const std::string& keep = {});
    void poll();
    Tab* tab() const;

    Browser& fBrowser;
    std::shared_ptr<bool> fAlive;
    uint64_t fTab = 0, fSession = 0, fNextSession = 0;
    std::string fURL;
    bool fAsked = false, fWaiting = false;
    unsigned fTicks = 0;
    guint fTimer = 0;
};

} // namespace summit::desktop
