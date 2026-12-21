#pragma once
// Names and icons of tabs (#712), Tidy Tabs and suggested group names
// (#723), and the open tab that already shows a link (#731). Pure rules;
// the front ends own the tabs. docs/tabs-and-links.md.
#include "TabHygiene.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

// ---- Names and icons (#712) ------------------------------------------
// Kept with the session (WindowSession::tabNames, tabIcons) and carried by
// the tab through navigation, moves, unloading and Reopen Closed Tab.

constexpr size_t kMaxTabName = 128, kMaxTabIcon = 32; // bytes

// What a typed name becomes: one line, trimmed, cut at a character; empty
// means "use the page's title again".
std::string CleanTabName(std::string_view typed);
// What a typed or picked icon becomes: its first emoji, whole (skin tones,
// flags, joined emoji), or one or two letters or digits; empty for none.
std::string CleanTabIcon(std::string_view typed);
// The label a tab shows: its own name, else the page's title, else the
// address.
std::string TabLabel(std::string_view name, std::string_view title, std::string_view url);

// ---- Tidy Tabs (#723) --------------------------------------------------

struct TidyTab {
    int64_t id = 0;
    std::string url, title;
    // The group it is in (0: none; the front end's own ids).
    int64_t group = 0;
    // Pinned, tiled, playing, capturing, or in another space: not moved.
    bool fixed = false;
};
struct TidyGroup {
    int64_t id = 0;          // an existing group, or 0 for a new one
    std::string name, color; // of a new group (SuggestGroupName; the first free colours)
    std::vector<int64_t> tabs; // the loose tabs to add, in their order
    bool operator==(const TidyGroup&) const = default;
};
// Sorts the loose tabs into groups by site: a site whose tabs already sit
// in one group (more of them there than in any other) adds to it, and a
// site with at least two loose tabs gets a new group. Everything else
// stays. usedColors: the colours of the groups there are. Empty when there
// is nothing to do. The front end applies the plan as one change (undone
// by one Undo, ChangeStack.h).
std::vector<TidyGroup> PlanTidy(const std::vector<TidyTab>&, const std::vector<std::string>& usedColors);

// A name for a group of these tabs: what all their titles share (a site
// name, a project), else their site's name, else "" (sites differ and
// nothing is shared). On the device, from titles and addresses only.
std::string SuggestGroupName(const std::vector<TidyTab>&);
// "docs.example.co.uk" -> "Example"; an IP address or a local name as it is.
std::string SiteName(std::string_view url);

// ---- The tab that already shows a link (#731) --------------------------

enum class SwitchToOpen { Off, Window, Everywhere };
SwitchToOpen ParseSwitchToOpen(std::string_view name); // "off", "window", "all"
const char* SwitchToOpenName(SwitchToOpen);

struct LoadedTab {
    int64_t id = 0;
    std::string url;       // where it is, or would load (an unloaded tab)
    uint32_t container = 0;
    bool thisWindow = false;
    int64_t lastUsed = 0;
};
// The tab to select instead of opening url, or 0. Only http, https and file
// addresses; the front end passes only tabs of the same profile, never
// private or Tor ones, and doesn't ask for middle clicks, "Open in New Tab",
// form submissions or links with an opener that waits for the window.
// Same page: equal addresses without the fragment, except "#/" and "#!"
// routes, which are pages of their own. This window first, then the one at
// the same fragment, then the last used.
int64_t FindOpenTab(const std::vector<LoadedTab>&, std::string_view url, uint32_t container, SwitchToOpen);

} // namespace summit
