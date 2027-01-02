#pragma once

// Tab list hygiene shared by every front end (#632, #633, #645): pinned
// tabs that hold their place, unread counts in titles, the last use of
// each tab, closing long-unused and duplicate tabs, sorting, and the click
// that previews a link. Pure functions, host-tested in tests/TabHygieneTests.cpp.

#include "Spaces.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

// ---- Pinned tabs (#632) ----

// What closing a pinned tab (Command+W, a middle click, its close box) does,
// the profile's "tabs.pinnedClose": unload it and go back to its pinned
// page ("reset", the default), only unload it ("unload"), or close it
// ("close", as any tab).
enum class PinnedClose { Reset, Unload, Close };
PinnedClose ParsePinnedClose(std::string_view name);
const char* PinnedCloseName(PinnedClose);

// What one such close does to a tab. Closing a pinned tab that is already
// unloaded (and, for Reset, back at its pinned page) closes it: the pin goes.
enum class CloseAction { Close, Unload, Reset };
CloseAction DecideTabClose(bool pinned, PinnedClose policy, bool unloaded, bool atPinnedPage);

// A link followed from a pinned tab to another site (registrable domain;
// a host without one compares whole) opens beside it, so the pinned app
// stays on its own page. Only http and https pages and links.
bool LeavesPinnedSite(std::string_view page, std::string_view destination);

// ---- Unread counts in titles (#632) ----

// "(3) Inbox", "[12] Chat", "Inbox (3) - Mail", "Mail | 4 unread",
// "2 new messages - Chat": count 3, 12, 3, 4, 2, and the title without it
// ("Inbox", "Chat", "Inbox - Mail", "Mail", "Chat"). A title starting with
// "•" or "●" has unread items without a number: count kUnreadDot. Years
// (1900-2100), dates, times, versions and numbers of more than six digits
// are not counts. count 0: none (a "(0)" is still taken out of the title).
constexpr int kUnreadDot = -1;
struct UnreadTitle {
    int count = 0;
    std::string title;
};
UnreadTitle ParseUnreadTitle(std::string_view title);
// The badge's text: "3", "99+", "" for kUnreadDot (a dot) and 0.
std::string UnreadBadgeText(int count);

// ---- Last use, clean-up and duplicates (#633) ----

// When a tab was last used, in seconds since the epoch: created, selected,
// left (deselected) or brought back (Restore, Undo). Saved with the session,
// so a tab left alone for a week counts as unused across restarts. The
// front ends keep one per tab (air/OS Tab::lastUsed, Linux Tab::fLastUsed)
// and call TabUseNow() at those moments; #626's time-based unloading reads
// the same value with its own exclusions (DueTabs, NextDueTime).
int64_t TabUseNow();

// Whether Summit may write down that a tab was there. RecordOf decides it.
enum class TabRecord {
    // Not known yet, in two cases: the question whether to visit its site off
    // the record is still open, or its https site has not answered yet, and the
    // answer can ask for no record. Such a tab is never due: it stays open. This
    // is the default, so that a front end that doesn't say closes nothing.
    Undecided,
    // A private, Tor or off-the-record tab. It can be closed, and is written
    // nowhere.
    Never,
    // A tab of a container with a history of its own (#1318). Its pages stay out
    // of the profile's lists, so it is never due either: it stays open. A person
    // can close it with others (TabsToClear); then it is written nowhere, and
    // only Undo, from the front end's memory, brings it back.
    OwnHistory,
    // Every other one. Also one that loads its next page, with its last answered
    // address, and a restored one that has not been loaded since the start.
    Allowed,
};

// answered: a page of the tab was committed from its site, also before a
// restart. Not one that waits, was stopped, or never began to load. The session
// keeps it, for example with a WindowSession::lastUsed of 0. ownHistory: its
// container has a history of its own now (ContainerHistories::Has).
inline TabRecord RecordOf(bool unrecorded, bool asking, bool answered, bool ownHistory, std::string_view url)
{
    if (unrecorded)
        return TabRecord::Never;
    if (asking || (!answered && url.starts_with("https://")))
        return TabRecord::Undecided;
    return ownHistory ? TabRecord::OwnHistory : TabRecord::Allowed;
}

// A tab as the clean-up rules see it. When one goes to Allowed, from
// Undecided or because its container's own history was turned off, the front end asks NextCleanUpTime again.
struct HygieneTab {
    TabRecord record = TabRecord::Undecided;
    int64_t id = 0;
    std::string url, title;
    int64_t lastUsed = 0;
    // In a tab group, in a tiling (Split View), playing sound, using the
    // camera, microphone or screen, on screen (the selected tab or a tile
    // in sight).
    bool pinned = false, grouped = false, tiled = false, audible = false, capturing = false, shown = false;
    int64_t group = 0, tiling = 0;
    // Its space's id as the list of spaces has it (ResolveSpace).
    std::string space {};
    uint32_t container = 0; // 0 for none
};

// A tab for Profile::RecordCleanedTabs. Nothing has a default: no front end can
// forget to say what it is.
struct CleanedTab {
    CleanedTab(std::string url, std::string title, std::string space, uint32_t container, TabRecord record)
        : url(std::move(url)), title(std::move(title)), space(std::move(space)), container(container), record(record) { }
    std::string url, title;
    std::string space; // its id, or "" as in the session
    uint32_t container; // 0 for none: it opens again in it, or not at all
    TabRecord record;
};

// The choices of "Close tabs not used for", in hours (0: never, the default).
constexpr int kCloseUnusedChoices[] = { 0, 8, 12, 24, 7 * 24, 30 * 24 };
// The nearest choice to a stored value (an unknown value becomes 0).
int CloseUnusedHours(int stored);

// Tabs closed automatically: not pinned, grouped, tiled, audible,
// capturing, shown, undecided or with a history of their own, with a known last use.
bool CleanUpCandidate(const HygieneTab&);
// Of tabs a rule applies to (a predicate such as CleanUpCandidate), those
// last used maxAge seconds or more before now, oldest first.
template<typename Rule>
std::vector<int64_t> DueTabs(const std::vector<HygieneTab>&, int64_t now, int64_t maxAge, Rule rule);
// When the next of them falls due (seconds since the epoch), 0 for none: a
// one-shot timer aims at it, no polling.
template<typename Rule>
int64_t NextDueTime(const std::vector<HygieneTab>&, int64_t maxAge, Rule rule);
std::vector<int64_t> TabsToCleanUp(const std::vector<HygieneTab>&, int64_t now, int64_t maxAge);
int64_t NextCleanUpTime(const std::vector<HygieneTab>&, int64_t maxAge);
// The same with the time of each tab's space (#1361, Space::hours); hours is
// the one in Settings, for the spaces without one. Either can be 0, never: call
// them whatever Settings says.
std::vector<int64_t> TabsToCleanUp(const std::vector<HygieneTab>&, int64_t now, int hours, const SpaceMap&);
int64_t NextCleanUpTime(const std::vector<HygieneTab>&, int hours, const SpaceMap&);
// How long a front end waits for that time: at least a second, at most an
// hour (the wall clock can jump while the computer sleeps); -1 for none.
int64_t CleanUpDelay(int64_t due, int64_t now);

// Close Unpinned Tabs of This Space (#1356): all of its tabs, in their order,
// except those that are pinned, audible, capturing, shown or undecided. The front end
// hands their pages to Profile::RecordCleanedTabs and closes them in one step
// of Undo Tab Change, which takes them out of Recently Cleaned again.
std::vector<int64_t> TabsToClear(const std::vector<HygieneTab>&, const std::string& space);

// Small windows (#1371) not used for Profile::smallWindowHours close. A front
// end gives each as a HygieneTab: id is the window's, lastUsed when it last had
// the focus, shown while it has it. One that plays, records, is undecided
// or has a history of its own stays. The pages
// of ordinary ones go to Recently Cleaned, those of private and Tor ones
// nowhere. 0 hours: none, the default.
constexpr int kSmallWindowChoices[] = { 0, 6, 12, 24 };
int SmallWindowHours(int stored); // a choice, 0 for anything else
std::vector<int64_t> SmallWindowsToClose(const std::vector<HygieneTab>&, int64_t now, int hours);
int64_t NextSmallWindowClose(const std::vector<HygieneTab>&, int hours); // with CleanUpDelay

// Two tabs show the same page when these are equal: the address without
// its fragment (a "#/" or "#!/" route stays: it is the page in an app),
// with the scheme and host in lower case and without a trailing "/".
// Empty for a tab without an address.
std::string DuplicateKey(std::string_view url);
// The tabs Close Duplicate Tabs closes. Duplicates are in the same container:
// in another one a page can have another sign-in. Nor is a tab off the record
// one of an ordinary tab. Of each set of duplicates the tab
// kept is the first of: pinned, tiled, audible or capturing, shown, the
// most recently used; pinned, tiled, audible, capturing and shown tabs are
// never closed.
std::vector<int64_t> DuplicateTabs(const std::vector<HygieneTab>&);

// Sort Tabs by Site or by Title: the tabs' new order (ids, all of them).
// Pinned and tiled tabs keep their places; the other tabs of a group are
// sorted within the places the group's tabs have, ungrouped ones within
// theirs, so groups and tilings stay whole. Stable: equal keys keep their
// order. Site: registrable domain, then host, then address; Title: the
// title without case, then address.
enum class TabSort { Site, Title };
std::vector<int64_t> SortedTabs(const std::vector<HygieneTab>&, TabSort);

// Tab menu: "Copy Address" for several selected tabs, one address a line.
std::string AddressLines(const std::vector<std::string>& urls);

// ---- Link preview (#645) ----

// The click that previews a link (the profile's "tabs.linkPreviewClick"):
// Shift+click (default), Alt+click (Option-click on air/OS) or none.
enum class PreviewClick { Shift, Alt, Off };
PreviewClick ParsePreviewClick(std::string_view name);
const char* PreviewClickName(PreviewClick);

// ---- Opener (#633) ----

// "Return to the opener": closing a tab selects the tab that opened it,
// when it is still open and the user has not selected any other tab since
// it was opened (OpenerReturn::Selected clears that on every selection of
// a third tab).
struct OpenerReturn {
    int64_t child = 0, opener = 0;
    // A tab was opened from opener (in front, or selected from it later).
    void Opened(int64_t childID, int64_t openerID) { child = childID; opener = openerID; }
    // A tab was selected: the pair lasts while selection moves between the two.
    void Selected(int64_t id)
    {
        if (id != child && id != opener) child = opener = 0;
    }
    // The tab to select when closing tab, 0 for the usual neighbour.
    int64_t AfterClose(int64_t closing, bool enabled) const { return enabled && closing && closing == child ? opener : 0; }
    void Forget(int64_t id)
    {
        if (id == child || id == opener) child = opener = 0;
    }
};

template<typename Rule>
std::vector<int64_t> DueTabs(const std::vector<HygieneTab>& tabs, int64_t now, int64_t maxAge, Rule rule)
{
    std::vector<const HygieneTab*> due;
    if (maxAge <= 0) return {};
    for (const auto& tab : tabs)
        if (rule(tab) && tab.lastUsed > 0 && now - tab.lastUsed >= maxAge) due.push_back(&tab);
    std::stable_sort(due.begin(), due.end(), [](const HygieneTab* a, const HygieneTab* b) { return a->lastUsed < b->lastUsed; });
    std::vector<int64_t> ids;
    for (const auto* tab : due) ids.push_back(tab->id);
    return ids;
}

template<typename Rule>
int64_t NextDueTime(const std::vector<HygieneTab>& tabs, int64_t maxAge, Rule rule)
{
    int64_t next = 0;
    if (maxAge <= 0) return 0;
    for (const auto& tab : tabs)
        if (rule(tab) && tab.lastUsed > 0 && (!next || tab.lastUsed + maxAge < next)) next = tab.lastUsed + maxAge;
    return next;
}

} // namespace summit
