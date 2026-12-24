#pragma once
// Summit for Linux: what the engine tells of a page that the person may want
// to know (webkit_summit_web_view_set_page_notice_handler, #789): a window it
// refused, and protected video that Summit cannot play. Each is a bar over the
// page while its tab is shown, until the page goes or the bar is closed. The
// third, a page's own request for Picture in Picture, goes to
// PictureInPicture.
#include <wpe/webkit.h>

#include <cstdint>
#include <map>
#include <string>

namespace summit::desktop {

class Browser;
class Tab;

class PageNotices {
public:
    explicit PageNotices(Browser&);

    void pageCreated(WebKitWebView*);
    void pageCommitted(Tab&);
    // A page of the tab asked for a key system that Summit does not have.
    void protectedMedia(Tab&, const std::string& keySystem);
    // The tab is the one its window shows.
    void tabShown(Tab&);
    void tabRemoved(Tab&);

private:
    struct Notices {
        // The last refused window: empty when it has no web address of its own.
        std::string popup;
        unsigned popups = 0;
        std::string keySystem;
    };

    static void arrived(WebKitWebView*, const char* kind, const char* page, const char* detail, const char* name, gpointer self);
    void show(Tab&);
    void openPopup(uint64_t tab);

    Browser& fBrowser;
    std::map<uint64_t, Notices> fTabs;
    // The text each window's bar has from here.
    std::map<uint64_t, std::string> fShown;
};

} // namespace summit::desktop
