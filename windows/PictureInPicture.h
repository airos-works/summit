#pragma once

#include "Browser.h"
#include <WebKit/WKFrameInfoRef.h>

namespace summit::win {

// Picture in Picture (docs/picture-in-picture.md): a video in a small window
// above all others. The engine cannot hand Windows a video's frames, so the
// page itself moves there, showing only that video (its full screen view),
// and the tab says where it is until the video goes back.
class PictureInPicture {
public:
    explicit PictureInPicture(Application&);
    ~PictureInPicture();
    // The page API and the button on videos (kPictureInPictureScript).
    static void install(WKUserContentControllerRef);

    // The page's largest video, or back when the tab's video is out.
    void toggle(Tab&);
    void enter(Tab&, const std::string& token, WKFrameInfoRef);
    // The video goes back to its page; back() shows its tab as well.
    void end();
    void back();
    bool shows(const Tab& tab) const { return fHwnd && fTab == tab.id; }
    // The tab's page or the tab goes.
    void gone(Tab&);
    // A page enters or leaves full screen: true when that was for this.
    bool fullscreen(Tab&, bool enter);
    // The video that was just right-clicked, if any.
    bool enterContext(Tab&);
    bool contextVideo(const Tab&) const;
    bool key(const MSG&);

private:
    enum Command : unsigned { Rewind = 1, Play, Skip, Mute, Back, Close };
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    static void message(WKScriptMessageRef, WKCompletionListenerRef, const void*);
    LRESULT handle(UINT, WPARAM, LPARAM);
    Tab* tab() const;
    void open(Tab&);
    void close(bool tabStays);
    void layout();
    void rescale(int dpi, const RECT&);
    void video(const char* command);
    void run(Tab&, const std::string& script, WKPageEvaluateJavaScriptFunction = nullptr);
    void paintButton(const DRAWITEMSTRUCT&);
    int px(int value) const;

    Application& fApp;
    HWND fHwnd = nullptr, fTip = nullptr;
    HWND fButtons[6] {};
    HFONT fIcons = nullptr;
    int64_t fTab = 0;
    std::string fToken;
    Owned<WKFrameInfoRef> fFrame;
    // Asked for; the page's answer comes as a request for full screen.
    ULONGLONG fAsked = 0;
    struct Context {
        int64_t tab = 0;
        std::string token;
        Owned<WKFrameInfoRef> frame;
        ULONGLONG time = 0;
    } fContext;
    bool fPaused = false, fMuted = false;
    int fDpi = 96;
    double fAspect = 16. / 9;
    // Where the window was, while Summit runs.
    RECT fPlace {};
};
}
