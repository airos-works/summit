#pragma once

#include "Browser.h"
#include "core/DarkPages.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKUserContentControllerRef.h>

namespace summit::win {

// Which windows share what their pages get.
enum class PageKind { Ordinary, Private, Tor };
PageKind pageKind(const Tab&);

// The browser's own tools for pages: the toolbar that goes while scrolling
// (#732, core/ScrollChrome.h), the Search button at selected text (#720,
// core/SelectionSearch.h) and dark pages (#739, core/DarkPages.h). A script
// runs in a world of its own, which the page cannot see
// (engine/windows/page-tools.patch), and only while its setting is on.
class PageTools {
public:
    explicit PageTools(Application&);
    ~PageTools();
    // What the pages of these windows get from now on. Again after all
    // scripts of the controller were taken away (Sync.cpp).
    void install(WKUserContentControllerRef, PageKind);
    // Settings or the system's appearance changed.
    void changed();
    void appearanceChanged();

    void created(Tab&);
    void starting(Tab&); // a navigation
    void committed(Tab&);
    void gone(Tab&); // its page ends

    bool darkPages(const Tab&) const;
    // Its page shows dark, or will.
    bool darkens(const Tab&) const;
    void setDarkens(Tab&, bool);
    // What shows of it before it has painted.
    COLORREF background(const Tab&) const;

private:
    struct Script {
        const char *world, *handler, *source, *stop;
        bool allFrames;
        void (PageTools::*said)(Tab&, const std::string&, WKFrameInfoRef);
    };
    static const Script scripts[3];
    static void message(WKScriptMessageRef, WKCompletionListenerRef, const void*);
    bool on(size_t script, PageKind) const;
    struct Controller {
        WKUserContentControllerRef ref;
        PageKind kind;
        bool on[3] {}; // which scripts its pages get
    };
    void update(Controller&, bool again = false);
    void sheets(const Controller&);
    void applySheets(PageKind);
    void applyBackground(Tab&);
    darkpages::Verdicts& verdicts(PageKind);
    template<typename Call> void eachPage(Call);

    void scrolled(Tab&, const std::string&, WKFrameInfoRef);
    void selected(Tab&, const std::string&, WKFrameInfoRef);
    void looked(Tab&, const std::string&, WKFrameInfoRef);

    Application& fApp;
    std::vector<Controller> fControllers;
    bool fDark = false;
    // Private windows' own, in memory, gone with the last of them.
    darkpages::Verdicts fPrivate;
};
}
