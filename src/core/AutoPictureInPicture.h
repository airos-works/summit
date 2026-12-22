#pragma once
// Automatic Picture in Picture (#719, docs/picture-in-picture.md): leaving
// the tab of a playing video with sound, or of a video call, moves the video
// to the Picture in Picture window; showing the tab again puts it back. Off by
// default (Profile::autoPictureInPicture, synced, with the sites it is off for).
//
// How a front end uses it, only while the setting is on:
//  1. In every view's user content: the handler kHandlerName and the user
//     script kScript, both in the isolated world kWorldName, at document
//     start, in all frames. Remove both when the setting is turned off and
//     evaluate kStopScript in that world of the open pages.
//  2. One Controller for the whole browser (there is one Picture in Picture
//     window). Tabs are named by the front end's own ids, never 0.
//       PageMessage   every message of a tab's page;
//       PageGone      its page navigated away (committed), crashed, was
//                     unloaded, or the tab was closed;
//       OpenedByHand  Picture in Picture was opened in any other way: the
//                     page's button, the button on the video, the menu;
//       Closed        the Picture in Picture window went away, however. Say
//                     whether the person closed it with its own button.
//  3. A tab is left: TabLeft(), BEFORE the other tab is shown. When it answers
//     a token, open the Picture in Picture window for it exactly as for the
//     page script's "enter" message, start the engine's Picture in Picture and
//     then show the other tab. A window that already shows another tab's
//     video closes first, without calling Closed().
//     Left means that another tab was selected in its window, by the person or
//     by a link. Not left: a tab that is still seen beside the other one
//     (tiles, split view), one that is moved to another window, dragged or
//     being closed, a window that is covered or minimised, and a tab whose
//     page is in full screen. On Android the app going to the background with
//     the tab shown is leaving too.
//  4. A tab is shown: TabShown(). When it answers true, end Picture in
//     Picture (the video goes on in the page). Do not call Closed() for it.
//  5. View › Automatic Picture in Picture on This Site, or the site's
//     settings: AllowedOn() and SetAllowedOn().
// Videos in shadow trees are not found (nor by View › Picture in Picture).
// Private and Tor tabs work the same; nothing about pages is stored.
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace summit::autopip {

inline constexpr const char* kWorldName = "summit-auto-pip";
inline constexpr const char* kHandlerName = "summitAutoPip";
extern const char* const kScript;
extern const char* const kStopScript;

struct Settings {
    bool enabled = false;
    // Hosts without "www." (SiteDefaults.h, MuteSiteName).
    std::set<std::string> offSites;
    bool operator==(const Settings&) const = default;
};
bool AllowedOn(const Settings&, std::string_view url);
// False when url has no site.
bool SetAllowedOn(Settings&, std::string_view url, bool allowed);
nlohmann::json ToJson(const Settings&);
Settings FromJson(const nlohmann::json&);

// What the browser knows of a tab.
struct TabState {
    std::string url;
    bool audible = false;       // the engine says that the page plays sound
    bool muted = false;         // the person muted the tab or its site
    bool capturing = false;     // its microphone or camera is in use
    bool fullscreen = false;    // an element of the page is in full screen
};

struct Video {
    std::string token;          // for the engine's Picture in Picture
    bool playing = false;
    bool sound = false;         // not muted, and not known to be silent
    bool stream = false;        // from another person or a live capture
    bool own = false;           // a stream of this computer's own camera
    bool live = false;          // without a length
    double seconds = 0;
    double width = 0, height = 0;   // in the page
};
inline constexpr double kMinimumSeconds = 15, kMinimumWidth = 200, kMinimumHeight = 110;
bool Qualifies(const Video&, const TabState&);

class Controller {
public:
    void PageMessage(uint64_t tab, std::string_view json);
    void PageGone(uint64_t tab);
    // The token of the video to show, when it is to be shown.
    std::optional<std::string> TabLeft(uint64_t tab, const TabState&, const Settings&);
    bool TabShown(uint64_t tab);
    void OpenedByHand(uint64_t tab);
    void Closed(bool byPerson);

    // The tab whose video is in the window (0: none), and how it got there.
    uint64_t Tab() const { return fTab; }
    bool Automatic() const { return fTab && fAutomatic; }

private:
    struct Page {
        std::map<std::string, Video> frames;
        // Closed by the person: not again for this page.
        bool refused = false;
    };
    std::map<uint64_t, Page> fPages;
    uint64_t fTab = 0;
    bool fAutomatic = false;
};

} // namespace summit::autopip
