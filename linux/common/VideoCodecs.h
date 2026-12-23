#pragma once
// Summit for Linux: which video codecs this computer has, what is said where
// one is missing, and installing them (core/VideoCodecHelp.h, docs/linux.md
// "Video codecs"). GStreamer is asked in a process of its own (this program
// with --video-codecs), so its plug-ins are not loaded into the browser and
// an installation is seen without starting Summit again.
#include "core/VideoCodecHelp.h"

#include <wpe/webkit.h>

#include <functional>
#include <map>
#include <optional>
#include <string>

namespace summit::desktop {

class Browser;
class WindowDelegate;

// --video-codecs: prints videocodecs::ToLine.
int PrintVideoCodecs();

class VideoCodecs {
public:
    explicit VideoCodecs(Browser&);

    // A normal window opened, or the first-run setup is done: looks once per
    // start, a moment later, and says so in a bar when H.264 is missing.
    void start();
    // A page's user content (PageTools::apply).
    void apply(WebKitWebView*);

    // Unknown until the helper process has answered.
    const std::optional<summit::videocodecs::Codecs>& codecs() const { return fCodecs; }
    std::string status() const;
    bool canInstall() const;
    // Asks for the password with the system's own dialog (polkit).
    void install();
    void openHelp();

    // Preferences: called when any of the above changes.
    int watch(std::function<void()>);
    void unwatch(int);
    // Asks again (Preferences open: the person may have used a terminal).
    void check(std::function<void()> done = {});

private:
    static void pageMessage(WebKitUserContentManager*, const std::string&);
    void changed();
    void setPhase(summit::videocodecs::Phase);
    void showNotice();
    void installed(int status);

    Browser& fBrowser;
    const summit::videocodecs::System fSystem;
    // In Phase::Restart still what was missing before.
    std::optional<summit::videocodecs::Codecs> fCodecs;
    summit::videocodecs::Phase fPhase = summit::videocodecs::Phase::Idle;
    bool fStarted = false, fAsked = false;
    // The script in pages is of this state; user contents keep theirs.
    unsigned fGeneration = 1;
    std::map<int, std::function<void()>> fWatchers;
    int fNextWatcher = 1;
};

} // namespace summit::desktop
