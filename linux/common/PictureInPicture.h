// Summit for Linux: Picture in Picture, as air/OS's (#74, #80).
//
// The engine has the pages' API and its controls' button; a page's request
// comes as a page notice (requested()). The script air/OS uses
// (src/ui/PageScripts.cpp, StandInsForPages) offers a button over videos, in
// Summit's own world; it posts "enter", "exit" and "context" (the video under
// a right click) to the summitPip handler. The
// engine (webkit_summit_web_view_enter_picture_in_picture) sends the video's
// frames, fitted into the window, and the state its controls show; the
// interface's floating window (PictureInPictureView) shows them and sends the
// commands back. One video at a time: another one closes the window first.
#pragma once

#include <wpe/webkit.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>

namespace summit::desktop {

class Browser;
class Tab;

// What the window's controls show.
struct PictureInPictureState {
    bool paused = true;
    double time = 0, duration = 0, volume = 1;
    bool muted = false;
};

// The interface's floating window.
class PictureInPictureView {
public:
    virtual ~PictureInPictureView() = default;
    // A frame: width * height pixels, BGRA premultiplied, width * 4 a row.
    virtual void frame(int width, int height, const uint8_t* pixels, const PictureInPictureState&) = 0;
    // The picture's size in device pixels, which frames are fitted into.
    virtual void pictureSize(int& width, int& height) const = 0;

protected:
    // No frames are made for a window out of sight. The desktop says that it
    // is minimized; where a Wayland compositor does not say so (another
    // workspace), frames that are given and never painted do.
    void minimized(bool);
    void given();
    void painted();

private:
    void tell();

    int fUnpainted = 0;
    bool fMinimized = false, fUnseen = false, fHidden = false;
};

class PictureInPicture {
public:
    explicit PictureInPicture(Browser&);
    ~PictureInPicture();

    // The interface's window, shown at once; it goes when it is destroyed
    // (the person closed it: closed() first).
    std::function<std::unique_ptr<PictureInPictureView>(const std::string& title)> viewFactory;

    void pageCreated(WebKitWebView*);
    // The tab's video (the page script's token) in the window.
    // automatic: because the tab was left (#719), not asked for.
    void start(Tab&, const std::string& token, bool automatic = false);
    // A page's own request (PageNotices), in tab, or in none: answered or
    // refused.
    void requested(WebKitWebView*, Tab* tab, const std::string& token);
    // The tab is shown again: the video goes on in it, and the window closes.
    void putBack() { end(true); }
    // The tab a page's message is from: of a page and those it opened, which
    // share their user content, the one shown.
    Tab* tabFor(WebKitUserContentManager*) const;
    // The tab's largest video (the menus' Picture in Picture).
    void startLargest(Tab&);
    // The video under the tab's last right click, if just now.
    std::string contextToken(Tab&);
    bool showing(const Tab&) const;
    bool active() const { return fView != nullptr; }

    // From the window: "toggle", "play", "pause", "mute", "unmute",
    // "seek:<s>", "skip:<s>", "volume:<0-1>"; and "hidden" and "shown", as
    // it goes out of sight and comes back.
    void command(const std::string&);
    // The window's picture changed size (device pixels).
    void resized(int width, int height);
    // Back to the tab: it is selected and its window shown; the window closes.
    void back();
    // The person closed the window.
    void closed();
    // Leave it (the page's exitPictureInPicture, or a menu): the window closes.
    void stop();

    void tabRemoved(Tab&);
    void pageDestroyed(Tab&);

private:
    static void message(WebKitUserContentManager*, JSCValue*, PictureInPicture*);
    static void protectedMedia(WebKitUserContentManager*, JSCValue*, PictureInPicture*);
    static void frameArrived(WebKitWebView*, int width, int height, const guint8* pixels, gboolean paused, double time, double duration,
        double volume, gboolean muted, gpointer self);
    Tab* current() const;
    // The window goes; the page is told unless it ended it.
    void end(bool tellPage);

    Browser& fBrowser;
    std::unique_ptr<PictureInPictureView> fView;
    uint64_t fTab = 0;
    WebKitWebView* fWebView = nullptr;
    // Each tab's last right-clicked video: token and when.
    std::unordered_map<uint64_t, std::pair<std::string, int64_t>> fContext;
};

} // namespace summit::desktop
