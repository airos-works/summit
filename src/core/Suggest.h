#pragma once
#include "Profile.h"
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
// Address field type-ahead, as Firefox does it: the site being typed is
// completed in the field itself, and a list under the field offers matching
// pages from history and bookmarks.

// What typing forward in the address field completes to. `text` is what the
// field shows: the typed characters as typed, followed by the completion (which
// the field selects, so the next key replaces it). `url` is where Enter goes.
// Both are empty when nothing is completed.
struct Autofill {
    std::string text;
    std::string url;
    bool Empty() const { return text.empty(); }
};

// Completes a typed site ("pul" -> "pulsetasmania.com/") or, once the text
// reaches into a path, the next path segment of a visited page
// ("github.com/jm" -> "github.com/jmgasper/"). Text with spaces, a search
// term, or nothing visited that starts that way is not completed.
Autofill AutofillAddress(const std::vector<PageRecord>& history, const std::vector<PageRecord>& bookmarks,
    std::string_view typed, int64_t now, const std::set<std::string>& never = {});

// Transient snapshot of a window's tabs. The caller supplies only tabs
// visible in the current browsing context, never a profile-wide registry.
struct OpenTab {
    int64_t id;
    std::string url, title, label;
    std::string space = {}; // the tab's space id, for DropLockedTabs
    // In another container than the tab typed in, and label names it. Only a
    // row to choose: it is not what Return does, and the page's row stays.
    bool elsewhere = false;
};

struct Suggestion {
    // Command, Calculator and QuickCreate: the command palette (#631,
    // Commands.h). Site: an e-mail address's site (AddressField.h).
    // Search: from the search engine (SearchSuggest.h); title is its text.
    // Space and PinFolder: AddPlaces.
    enum class Kind { History, Bookmark, Tab, Command, Calculator, QuickCreate, Site, Search, Space, PinFolder };
    std::string url;
    std::string title;
    Kind kind = Kind::History;
    double score = 0;
    int64_t tabID = 0;
    std::string label = {};
    // Kind::Command: the command's id (commands::Command::id), and whether
    // it was chosen for this text before, so Enter runs it (first row).
    // Kind::Tab: preferred when Enter goes to the tab (PreferOpenTab).
    // Kind::Space and PinFolder: the space's or the folder's id.
    std::string command = {};
    bool preferred = false;
};

struct AddressMatches {
    Autofill fill;
    std::vector<Suggestion> pages;
};

void AddOpenTabs(AddressMatches&, const std::vector<OpenTab>&, std::string_view typed, size_t limit);
// The spaces, then the folders of pins, whose names have every word typed at
// the start of a word, kMaxPlaces at most and before the pages. Choosing one
// shows it. title is the name, command the id, url empty; label the space a
// folder is in (empty for the favorites). shown: the space on show, which is
// left out, as are the folders of a locked space (SpaceLock.h). Only an
// ordinary window calls this, never a private or Tor one.
constexpr size_t kMaxPlaces = 3;
void AddPlaces(AddressMatches&, const Profile&, std::string_view typed, size_t limit, const std::string& shown = {});
// Before AddOpenTabs and PreferOpenTab: leaves out the tabs of locked spaces.
void DropLockedTabs(std::vector<OpenTab>&, const Profile&);
bool HasOpenTab(const std::vector<OpenTab>&, int64_t id);

// never: Profile::neverSuggest. Pages of these sites are left out, bookmarks
// too; an open tab still shows.
AddressMatches MatchAddress(const std::vector<PageRecord>& history, const std::vector<PageRecord>& bookmarks,
    std::string_view typed, int64_t now, size_t limit, bool complete, const std::set<std::string>& never = {});
// host: lower case, a port may follow.
bool NeverSuggested(const std::set<std::string>& never, std::string_view host);

// Pages whose address or title contains every word typed (without case),
// best first: most visited and most recent, with sites that start with the
// text ahead of pages that only contain it.
std::vector<Suggestion> SuggestPages(const std::vector<PageRecord>& history, const std::vector<PageRecord>& bookmarks,
    std::string_view typed, int64_t now, size_t limit);

// A history entry's weight: its visits, discounted by how long ago the last one was.
double Frecency(const PageRecord& page, int64_t now);

// The address as people read it: no scheme and no "www.", for the list.
std::string ShortAddress(std::string_view url);
}
