#pragma once
// Dark Pages (#739, docs/page-tweaks.md): in the dark appearance, pages of
// sites without a dark version of their own are shown dark, with Page Tweaks'
// dark style (pictures and video keep their colours). Sites that already are
// dark are left alone. Off by default (Profile::darkPages, synced, with the
// sites it is off for). Whether a site is dark is found out from its pages
// and remembered by host (Profile::darkPageSites, never synced), so from the
// second visit on it is dark from the first paint.
//
// How a front end uses it, for each group of views that share their user
// content (all ordinary windows; each private session):
//  1. Active(settings, dark appearance, Tor window) says whether to do
//     anything. Ask again when the setting or the appearance changes (the
//     system's, or the browser's own where it has one: what pages see as
//     prefers-color-scheme). When not: take the sheet and script away and
//     evaluate kStopScript in kWorldName of the open pages.
//  2. When active, in every view's user content:
//     - the user style sheet StyleSheet(), at the user level, in all frames,
//       for the URL patterns Patterns(...) only (none: no sheet; an empty
//       allow list would mean every page). A sheet that is replaced works at
//       once in open pages, without a reload.
//     - the handler kHandlerName and the user script kScript, both in the
//       isolated world kWorldName, at document start, in all frames.
//  3. Each message is text for ParseMessage(); then Learn(). When it answers
//     true, the hosts changed: replace the sheet (Patterns()), and save the
//     profile as for a visit. This is how a page seen for the first time
//     turns dark, shortly after it has loaded.
//  4. While active, the web view's own background (what shows before a page
//     paints) is kBackground, else each new page starts with a white flash.
//  5. Private windows: a Verdicts of their own in memory, that starts empty
//     and goes with the last private window: never the profile's, not even
//     to read, because a page that is dark at once would show that the site
//     was visited before. Tor windows: never active; how a page is painted
//     must be the same for everyone.
//  6. View › Dark Pages (the setting), and Dark Page on This Site in the
//     site's menu: checked is Darkens(); a change goes through SetSite(),
//     which also undoes a wrong guess: turning it on for a site taken for
//     dark is Page Tweaks' "dark" for that host.
// Clearing the history and Forget This Site remove what was remembered.
#include "PageTweaks.h"

#include <cstdint>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace summit::darkpages {

inline constexpr const char* kWorldName = "summit-dark-pages";
inline constexpr const char* kHandlerName = "summitDarkPages";
extern const char* const kScript;
extern const char* const kStopScript;
// What the dark style makes of a white page.
inline constexpr uint32_t kBackground = 0x333333;   // 0xrrggbb

struct Settings {
    bool enabled = false;
    std::set<std::string> offSites;     // hosts (PageTweakHost)
    bool operator==(const Settings&) const = default;
};
nlohmann::json ToJson(const Settings&);
Settings FromJson(const nlohmann::json&);

bool Active(const Settings&, bool darkAppearance, bool torWindow);

struct Report {
    std::string host;
    bool dark = false;          // the page is dark by itself
    bool top = false;           // not a frame
};
std::optional<Report> ParseMessage(std::string_view json);

class Verdicts {
public:
    static constexpr size_t kMaximum = 1000;
    static constexpr int64_t kKeepDays = 180;

    // now in seconds. True when the hosts to darken changed.
    bool Learn(const Report&, int64_t now);
    std::optional<bool> Dark(const std::string& host) const;
    // Something changed that is worth saving (also only a day).
    bool TakeUnsaved() { return std::exchange(fUnsaved, false); }

    void Clear() { fSites.clear(); }
    bool Forget(const std::function<bool(const std::string& host)>&);
    // Learned or seen on a day between the two (seconds).
    bool ForgetBetween(int64_t start, int64_t end, const std::function<bool(const std::string& host)>& selected = {});

    nlohmann::json Json() const;
    static Verdicts From(const nlohmann::json&);
    size_t Size() const { return fSites.size(); }
    bool operator==(const Verdicts& other) const { return fSites == other.fSites; }

private:
    friend std::vector<std::string> Hosts(const Settings&, const Verdicts&);
    struct Site {
        bool dark = false, top = false;
        int64_t day = 0;
        int turned = 0;         // reports in a row that say otherwise
        bool operator==(const Site& other) const { return dark == other.dark && top == other.top && day == other.day; }
    };
    std::map<std::string, Site> fSites;
    bool fUnsaved = false;
};

// The hosts to darken, and their URL patterns ("*://host/*").
std::vector<std::string> Hosts(const Settings&, const Verdicts&);
std::vector<std::string> Patterns(const Settings&, const Verdicts&);
std::string StyleSheet();

// For a page's host (PageTweakHost of its address).
bool Darkens(const Settings&, const Verdicts&, const std::map<std::string, PageTweak>&, const std::string& host);
// True when something changed: the setting's sites, or the tweak ("dark"),
// whose own sheet the front end then renews as for Page Tweaks.
bool SetSite(Settings&, const Verdicts&, std::map<std::string, PageTweak>&, const std::string& host, bool dark);

} // namespace summit::darkpages
