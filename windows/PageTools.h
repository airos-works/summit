#pragma once

#include "Browser.h"
#include "core/AutoPictureInPicture.h"
#include "core/DarkPages.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKUserContentControllerRef.h>

namespace summit::win {

// Which windows share what their pages get.
enum class PageKind { Ordinary, Private, Tor };
PageKind pageKind(const Tab&);

// A script for all frames from document start, with one message handler, in a
// world of the browser's own (engine/windows/page-tools.patch): the page sees
// neither. It takes the place of the world's scripts; other handlers stay.
void setWorldScript(WKUserContentControllerRef, const char* world, const char* handler, const std::string& source, WKScriptMessageHandlerCallback, const void* context = nullptr);
// In a frame's page (null: the main one), with a user gesture the page does
// not keep. False without an engine that can.
bool runInWorld(WKPageRef, WKFrameInfoRef, const char* world, const std::string& script, void* context, WKPageEvaluateJavaScriptFunction);
// The page API of Picture in Picture, the button on videos and the answer to
// protected media (StandInsForPages in ui/PageScripts.h), with automatic
// Picture in Picture. The page has the APIs only, no name of Summit's (#789).
inline constexpr const char* kPageWorld = autopip::kWorldName;
void protectedMedia(WKScriptMessageRef, WKCompletionListenerRef, const void*); // Browser.cpp

// The browser's own tools for pages: the toolbar that goes while scrolling
// (#732), the Search button at selected text (#720), dark pages (#739) and
// automatic Picture in Picture (#719). The rules and the pages' scripts are
// core's (ScrollChrome.h, SelectionSearch.h, DarkPages.h,
// AutoPictureInPicture.h). A script runs in a world of its own, which the
// page cannot see (engine/windows/page-tools.patch), and only while its
// setting is on.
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

    // Another tab of its window takes its place, and the other way round.
    void left(Tab&);
    void shown(Tab&);
    // Picture in Picture opened in any other way; its window went away.
    void pictureByHand(const Tab&);
    void pictureClosed(bool byPerson);
    bool pictureAllowed(const Tab&) const;
    void allowPicture(Tab&, bool);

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
    static const Script scripts[5];
    static void message(WKScriptMessageRef, WKCompletionListenerRef, const void*);
    bool on(size_t script, PageKind) const;
    struct Controller {
        WKUserContentControllerRef ref;
        PageKind kind;
        bool on[5] {}; // which scripts its pages get
        std::string channel; // of the stand-ins for page APIs
        std::map<std::string, std::string> tweaked; // the sheets of Page Tweaks, by host
    };
    void update(Controller&, bool again = false);
    void standIns(const Controller&);
    void sheets(Controller&);
    void applySheets(PageKind);
    void applyBackground(Tab&);
    darkpages::Verdicts& verdicts(PageKind);
    template<typename Call> void eachPage(Call);

    void scrolled(Tab&, const std::string&, WKFrameInfoRef);
    void coloured(Tab&, const std::string&, WKFrameInfoRef);
    void selected(Tab&, const std::string&, WKFrameInfoRef);
    void looked(Tab&, const std::string&, WKFrameInfoRef);
    void video(Tab&, const std::string&, WKFrameInfoRef);

    Application& fApp;
    std::vector<Controller> fControllers;
    bool fDark = false;
    // Private windows' own, in memory, gone with the last of them.
    darkpages::Verdicts fPrivate;
    autopip::Controller fPictures;
    // The frames with videos: a video is asked for in its own.
    std::map<int64_t, std::map<std::string, Owned<WKFrameInfoRef>>> fFrames;
};
}
