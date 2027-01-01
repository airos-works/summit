#pragma once
// Tools for the page that are off by default and run a script of their own in
// it while they are on (core's AutoPictureInPicture.h, SelectionSearch.h,
// ScrollChrome.h, DarkPages.h): #719, #720, #732, #739. docs/linux.md.
#include "core/AutoPictureInPicture.h"
#include "core/DarkPages.h"
#include "core/SelectionSearch.h"

#include "PagePictures.h"

#include <wpe/webkit.h>

#include <cstdint>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

class PageTools {
public:
    explicit PageTools(Browser&);
    ~PageTools();

    void pageCreated(WebKitWebView*, const Tab&);
    // Preferences or the desktop's appearance changed: every open page.
    void settingsChanged();
    void setDesktopDark(bool);
    // What videos without a decoder say (VideoCodecs.h).
    void videoCodecsChanged();
    // A navigation of the tab's page began, and it shows another document.
    void pageStarting(Tab&);
    void pageCommitted(Tab&);
    // The tab's page ended, or the tab goes.
    void pageGone(Tab&);

    // Automatic Picture in Picture: another tab of the window is about to be
    // shown, and this one was.
    void tabLeft(Tab&);
    void tabShown(Tab&);
    void openedByHand(Tab&);
    void windowClosed(bool byPerson);
    bool pictureInPictureAllowed(const Tab&) const;
    void allowPictureInPicture(Tab&, bool);

    // Capture Visible Page, Full Page and Area (#711).
    PagePictures& pictures() { return fPagePictures; }

    // Dark Pages: whether they are on for the tab now, and the site's switch.
    bool darkPagesActive(const Tab&) const;
    bool darkens(const Tab&) const;
    void setDarkens(Tab&, bool);
    // Another part of the browser changed what is known of the sites
    // (history cleared, a site forgotten), or the sites with tweaks.
    void sitesChanged();
    // What a page shows before it paints, for a tab of this browser.
    bool darkBackground(const Tab&) const;
    // Whether the page's own background was made dark (applyBackground).
    static bool hasDarkBackground(WebKitWebView*);

private:
    struct DarkGroup {
        summit::darkpages::Verdicts verdicts; // private tabs' own; the ordinary ones are the profile's
        WebKitUserStyleSheet* sheet = nullptr;
        std::vector<std::string> patterns;
        bool built = false;
    };
    static void pictureMessage(WebKitUserContentManager*, const std::string&);
    static void selectionMessage(WebKitUserContentManager*, const std::string&);
    static void scrollMessage(WebKitUserContentManager*, const std::string&);
    static void darkMessage(WebKitUserContentManager*, const std::string&);
    void apply(WebKitWebView*, const Tab&);
    void applyDark(WebKitWebView*, const Tab&);
    void rebuildDark(bool unrecorded);
    void applyBackground(Tab&);
    summit::darkpages::Verdicts& verdicts(bool unrecorded);
    template<typename Call> void eachPage(Call);

    Browser& fBrowser;
    summit::autopip::Controller fPictures;
    PagePictures fPagePictures;
    DarkGroup fDark[2]; // the ordinary tabs', and those that are not recorded
    bool fDesktopDark = false;
    bool fMinimap = false;
};

} // namespace summit::desktop
