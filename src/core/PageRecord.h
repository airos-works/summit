#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace summit {
// What a closed tab was in, for Reopen Closed Tab (#818): its place among the
// tabs is ClosedSession::index.
struct ClosedPlace {
    bool pinned = false;
    // A pin's own address and name (WindowSession::pinTargets, pinTitles) and
    // the folder of pins it was in (WindowSession::PinFolder).
    std::string pinTarget {}, pinTitle {};
    struct Folder {
        std::string title, icon, color;
        bool operator==(const Folder&) const = default;
    };
    std::optional<Folder> pinFolder {};
    // The groups around it (WindowSession::TabGroup), the outermost first and
    // its own last; empty for none. A group has no lasting number: an open one
    // with the same title and color in the same place is the same.
    struct Group {
        std::string title, color;
        bool operator==(const Group&) const = default;
    };
    std::vector<Group> groups {};
    // Its container, 0 for none.
    uint32_t container = 0;
    // Its space's id (Spaces.h); empty when that is not known. A front end
    // with spaces opens it in that one if it is still there (HasSpace), else
    // in the space on show.
    std::string space {};
    // In a closed window: the tab it showed.
    bool selected = false;
    bool operator==(const ClosedPlace&) const = default;
};
// A page in history, a tab or a bookmark (Profile).
struct PageRecord {
    std::string url;
    std::string title;
    // History: when the page was last visited, in seconds since the epoch
    // (0 for entries saved before visits were timed).
    int64_t visited = 0;
    // Bookmarks: shown on the bookmarks bar under the toolbar.
    bool bar = false;
    // History: how many times the page was visited (0 for older entries,
    // which count as one). Address field type-ahead ranks pages by it.
    int visits = 0;
    // History: the last visit of each earlier day the page was visited on,
    // newest first (kMaxEarlierVisits at most), so that History lists it
    // under each of those days.
    std::vector<int64_t> earlier {};
    // History: retained individual visits, in microseconds since the epoch.
    // Newest first; older profiles have only the second-resolution summaries.
    std::vector<int64_t> visitTimes {};
    // Known Firefox transition types (1..9), paired with retained visit times.
    // An absent pair means unknown, not a link visit. Equal times can have
    // several types after merging sources; no Firefox visit IDs are retained.
    std::vector<std::pair<int64_t, uint32_t>> visitTransitions {};
    // The visit (its time, microseconds) a retained visit came from, when
    // known: a link followed in the same tab (history's referringVisitId).
    std::vector<std::pair<int64_t, int64_t>> visitReferrers {};
    // Firefox excludes downloads/reloads from visit_count. Distinguish its
    // real zero from the unknown zero in older Summit profiles.
    bool visitCountKnown = false;
    // Session identifier for a tab within a closed window.
    uint64_t closedWindowTabID = 0;
    // A tab (the window session, closed tabs and windows): its back/forward
    // list with each entry's scroll position, as the engine's opaque blob
    // (#627; BWebKitView::SessionState, WPE's serialized session state).
    // Empty when unknown; never kept for history or bookmarks.
    std::string sessionState {};
    // A tab: the name and the icon the user gave it (#712, TabOrganizer.h);
    // empty for the page's own.
    std::string tabName {}, tabIcon {};
    // An open tab of the window session: Forget This Site loads or loaded its
    // page (forgetting::LoadedByForgetting), and the person has not gone
    // anywhere in it since.
    bool byForgetting = false;
    // A closed tab (ClosedSession): set before Profile::RecordClosedSession,
    // which keeps it in the profile file; null for none.
    std::shared_ptr<const ClosedPlace> closedPlace {};
    bool operator==(const PageRecord&) const = default;
};
// A closed or cleaned tab's container, 0 for none.
inline uint32_t ContainerOf(const PageRecord& page) { return page.closedPlace ? page.closedPlace->container : 0; }
constexpr size_t kMaxEarlierVisits = 60;
// The largest sessionState kept for a tab (the engine drops the oldest
// entries to stay within it on air/OS), and for all tabs of a profile file
// together (5.3 MiB as base64, well within the file's 16 MiB): beyond that,
// tabs are kept with their address only.
constexpr size_t kMaxTabSessionState = 256 * 1024;
constexpr size_t kMaxSessionStateTotal = 4 * 1024 * 1024;
}
