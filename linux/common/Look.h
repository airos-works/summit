// Summit for Linux: a page's look in the window and the page, as air/OS's
// (docs/dark-mode.md, docs/page-tweaks.md, docs/browser-ui.md):
//
// - Website colours (#643): with Preferences' "Use website colours" on, the
//   selected tab's theme-color (else its background) tints the toolbar and
//   the selected tab, as extensions' themes do (ExtensionTheme keys). Not in
//   private or Tor windows. The last colour is kept while a page loads.
// - Page Tweaks (#637, core/PageTweaks.h): each host's tweaks as a user
//   style sheet and a user script whose allow list is the host's pages, so
//   they apply from the first paint and only there; a text size as the
//   tab's zoom. Kept in the profile (synced), never from private windows.
// - Media and call cards (#646): the window's most recent tab that plays
//   sound (for a second or more) and is not on screen, read once a second
//   while it plays, and a tab on a call. The interfaces show them at the
//   vertical sidebar's foot, or as a toolbar button's menu.
#pragma once

#include "common/Extensions.h"
#include "core/PageTweaks.h"

#include <wpe/webkit.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

struct MediaCard {
    uint64_t tab = 0;
    // A call (the camera or microphone in use), else something playing.
    bool call = false;
    std::string title, artist;
    // The page's artwork as PNG (64 pixels square), or empty: the tab's icon.
    std::string artwork;
    bool playing = false, muted = false;
    // The page has Media Session metadata: Previous and Next.
    bool session = false;
    // One video Picture in Picture can show.
    bool video = false;
    // Played so far, 0 to 1; negative: none (unknown, or a live stream).
    double position = -1;
    bool camera = false, cameraMuted = false, microphone = false, microphoneMuted = false;
    bool operator==(const MediaCard&) const = default;
};

// Page Tweaks' hidden elements (Block Element…'s rules in My filters for the
// host): the rule's line, its selector and how many elements it matched on
// the page when last counted (-1: not valid there; -2: not counted).
struct HiddenElementRow {
    size_t line = 0;
    std::string selector;
    int count = -2;
};

// The sliders of Page Tweaks (#1362).
struct TweakScale {
    const char* label;
    int summit::PageTweak::*part;
    int least, most;
};
inline constexpr TweakScale kTweakScales[] = {
    { "Strength of the tint", &summit::PageTweak::tintStrength, summit::kMinimumTweakTint, summit::kMaximumTweakTint },
    { "Contrast", &summit::PageTweak::contrast, summit::kMinimumTweakColor, summit::kMaximumTweakColor },
    { "Brightness", &summit::PageTweak::brightness, summit::kMinimumTweakColor, summit::kMaximumTweakColor },
    { "Saturation", &summit::PageTweak::saturation, 0, summit::kMaximumTweakColor },
};
// The choices of Capitals, with what is kept of each.
inline constexpr std::pair<const char*, const char*> kLetterCases[] = { { "As the page has it", "" }, { "Upper case", "upper" }, { "Lower case", "lower" } };

class Look {
public:
    explicit Look(Browser&);
    ~Look();

    // A page was made for the tab: its tweaks, and its colour watched.
    void pageCreated(Tab&);
    // From Browser::changed, enter/leave-fullscreen and applySettings.
    void tabChanged(Tab&, unsigned changes);
    void fullscreenChanged(Tab&, bool fullscreen);
    void settingsChanged();
    void pictureInPictureChanged();

    // Website colours: the window's tint (0xRRGGBBAA), or none.
    std::optional<uint32_t> websiteColor(const Window&) const;
    // An extension's theme with the tint's keys put in (unchanged for none).
    static ExtensionTheme withWebsiteColor(ExtensionTheme, std::optional<uint32_t>);

    // Page Tweaks.
    summit::PageTweak tweak(const std::string& host) const;
    // Changes the tab's host's tweaks; false when they are not kept (a
    // private window, an off-the-record visit, not a web page).
    bool changeTweak(Tab&, const std::function<void(summit::PageTweak&)>&);
    // For a slider: the last one of a part counts, a moment after it.
    void changeTweakSoon(Tab&, int summit::PageTweak::*part, int value);
    // Export… and Import… (#1362): one site's tweaks in a file. Importing can
    // be undone; a script from a file is off until the user applies it.
    void exportTweak(Tab&);
    void importTweak(Tab&);
    // Reset Site: all of them go, which can be undone for a while.
    void resetTweak(Tab&);
    void saveSiteScript(Tab&, const std::string& host, const std::string& source, bool enabled, bool inPrivate);
    void runSiteScript(Tab&);
    std::string scriptError(const Tab&) const;
    // The text size the tab's page gets (1 for none), multiplied into its zoom.
    double textFactor(const std::string& url) const;
    // Edit Text: the page's designMode on or off (this page only).
    void toggleEditText(Tab&);
    bool editingText(const Tab&) const;
    std::vector<HiddenElementRow> hiddenElements(const Tab&) const;
    // Counts them on the page; the window hears pageTweaksChanged.
    void countHiddenElements(Tab&);
    void removeHiddenElement(Tab&, size_t line);

    // Media and call cards for the window, at most one of each.
    std::vector<MediaCard> mediaCards(const Window&);
    // "show", "close", "toggle", "previous", "next", "mute", "pip",
    // "microphone", "camera".
    void mediaCommand(Tab&, const std::string& command);
    // What the page plays, for the tab's card (#1367): read at once and then
    // each second while that tab is watched (0: none). Known until then from
    // its sound: the card keeps the room.
    struct Playing {
        bool any = false, paused = true, seekable = false;
        double time = -1, duration = -1;
        bool operator==(const Playing&) const = default;
    };
    Playing playing(const Tab&) const;
    void watch(uint64_t tab);
    void seek(Tab&, double seconds);

private:
    void flushTweaks();
    bool changeTweak(const std::string& host, const std::function<void(summit::PageTweak&)>&);
    struct TabState {
        // Website colours: the colour shown, and whether the page gave it.
        std::optional<uint32_t> color;
        // Media: when it started playing (ms) and in what order.
        int64_t audibleSince = 0;
        uint64_t audibleOrder = 0;
        bool wasPlaying = false;
        std::string title, artist, artSource, artwork;
        double time = -1, duration = -1;
        bool paused = true, session = false, video = false;
        Playing plays; // its card's
        bool editing = false;
        uint64_t scriptRequest = 0;
        std::string scriptError, scriptURL;
        std::string editingURL;
        std::string counts, countsURL;
    };
    struct WindowState {
        uint64_t card = 0, dismissed = 0, fullscreen = 0;
        guint wait = 0, poll = 0;
    };

    Tab* findTab(uint64_t id) const;
    TabState& state(const Tab&);
    void rebuildHosts();
    void applyTweaksToAll();
    void applyTweaks(WebKitWebView*);
    void colorChanged(Tab&);
    void readBackground(Tab&);
    void setColor(Tab&, std::optional<uint32_t>);
    void notifyMedia(Window&);
    void poll(uint64_t tab);
    void readPlaying();
    void pollResult(uint64_t tab, const std::string& json);

    Browser& fBrowser;
    std::map<uint64_t, TabState> fTabs;
    std::map<uint64_t, WindowState> fWindows;
    uint64_t fAudibleOrder = 0;
    uint64_t fWatched = 0;
    guint fWatchSource = 0;
    // changeTweakSoon's.
    std::string fSoonHost;
    std::vector<std::pair<int summit::PageTweak::*, int>> fSoon;
    guint fSoonSource = 0;
    // Each host's sheet and script now (shared by every page's manager)
    // and their sources.
    struct HostContent {
        std::string sheetSource;
        summit::PageTweakScriptParts scriptSources;
        WebKitUserStyleSheet* sheet = nullptr;
        WebKitUserScript *own = nullptr, *page = nullptr; // Summit's world, the page's
    };
    std::map<std::string, HostContent> fHosts;
    bool fHostsBuilt = false;
    bool fUsedWebsiteColors = false;
    std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
};

} // namespace summit::desktop
