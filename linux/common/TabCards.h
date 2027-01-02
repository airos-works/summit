// Summit for Linux: the card of the tab under the pointer (#713) and the
// cards shown while Ctrl+Tab is held (#714), docs/browser-ui.md: what they
// say, the small pictures of pages both show and the memory of a tab's web
// process. GNOME's and KDE's windows draw them. Main loop only.
//
// Pictures are taken when a card needs one, not when a tab is left, so
// going from tab to tab costs nothing. They are in memory only, at most
// kPictureBudget bytes, go with the history, and are never taken of private
// or Tor windows or off-the-record visits.
#pragma once

#include "Browser.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace summit::desktop {

struct TabCard {
    uint64_t tab = 0;
    std::string title, address;
    // "Unloaded · Muted", "Playing sound · Memory: 210 MB with 1 other tab".
    std::string state;
    bool pinned = false, muted = false, canPin = true;
    std::shared_ptr<const Icon> picture; // null: none (yet)
    // It plays something (#1367): Play or Pause, how far it is in seconds
    // ("1:23 / 4:56", empty when unknown), and whether that can be moved.
    bool media = false, paused = false, seekable = false;
    double time = 0, duration = 0;
    std::string played;
    bool pictured = false;               // has a picture, or one comes: its place is kept
};

class TabCards {
public:
    explicit TabCards(Browser& browser) : fBrowser(browser) { }
    ~TabCards();

    // What a card says now, from what is known already.
    TabCard card(const Tab&) const;
    // Looks again: a new picture (when wanted and the last one is old) and
    // the process's memory. Each answer that changes the card tells the tab's
    // window (WindowDelegate::tabCardChanged).
    void refresh(Tab&, bool picture, bool memory);
    // The tab whose card shows, whose memory is read every other second; 0:
    // none.
    void watch(uint64_t tab);
    void forOtherWindow(Tab& tab) { if (allowed(tab)) takePicture(tab); }
    // Forgets the pictures (the history was cleared, a site forgotten, the
    // cards turned off).
    void forget() { fPictures.clear(); }
    void forget(uint64_t tab) { fPictures.erase(tab); }

    // The rest over a tab before its card shows, and how long the pointer
    // may be off both before the card goes (ms).
    static constexpr unsigned kHoverDelay = 450, kLeaveDelay = 250;
    // Ctrl+Tab held this long shows the cards (ms).
    static constexpr unsigned kSwitcherDelay = 180;
    // Pictures' size, in pixels: the page's top left part of this shape.
    static constexpr int kPictureWidth = 320, kPictureHeight = 200;
    static constexpr size_t kPictureBudget = 8 * 1024 * 1024;

private:
    struct Picture {
        std::string url;
        std::shared_ptr<const Icon> image;
        int64_t taken = 0, asked = 0; // g_get_monotonic_time
    };
    struct Memory {
        int64_t bytes = 0, read = 0;
        bool reading = false;
    };
    bool allowed(const Tab&) const;
    Tab* find(uint64_t id) const;
    void takePicture(Tab&);
    void readMemory(Tab&);
    void pictureTaken(uint64_t tab, const std::string& url, std::shared_ptr<const Icon>);
    static void changed(Tab&);

    Browser& fBrowser;
    std::map<uint64_t, Picture> fPictures;
    std::map<int, Memory> fMemory; // by process
    uint64_t fWatched = 0;
    guint fWatchSource = 0;
};

} // namespace summit::desktop
