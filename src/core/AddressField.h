#pragma once
// What the address field remembers and offers besides pages (#722):
// where a typed site really leads, the site of an e-mail address, open tabs
// first, and rows that hold still. docs/browser-ui.md, "Address field
// type-ahead".
//
// How a front end uses it. For the list under the field, in this order:
//
//   auto matches = MatchAddress(history, bookmarks, typed, now, limit, complete, profile.neverSuggest);
//   AddTypedRedirects(matches, profile.typedRedirects, typed, limit, complete, profile.neverSuggest);
//   AddEmailSite(matches, typed, limit);
//   AddOpenTabs(matches, tabs, typed, limit);
//   if (profile.openTabFirst) PreferOpenTab(matches, tabs, typed, limit);
//
// `tabs` without the current one, most recently used first. In private and
// Tor windows leave out AddTypedRedirects (as history is left out there).
// A row with preferred set is what Return does, as for commands: here it
// switches to the row's tab. Clicking or choosing rows is as before; the
// e-mail site's row has Kind::Site (show it as a page, with a globe).
//
// When rows arrive late for the same text (an extension's, a slow lookup),
// pass the new list through HoldRows with the rows under the pointer and the
// selected one, so neither moves. When the text changes, show the new list
// as it is.
//
// Remembering: one TypedRedirectWatch per window (or for the application,
// if tab ids are unique there).
//  - Return or a click on an address the user typed or completed in the
//    field: Typed(tab, url, now). Not for searches, bookmarks, links, history
//    rows or restored tabs, and never in a private, Tor or other window that
//    writes no history. Any other navigation started in the tab: Closed(tab).
//  - Every main-frame commit: Committed(tab, address, title, now); a later
//    title: Titled(tab, address, title, now). Give what they return to
//    Profile::RememberTypedRedirect(it, std::time(nullptr)) and save the profile when it says so.
//  - A tab closes: Closed(tab). History is cleared: Clear().
// Clearing history (Profile::ClearHistory, which every front end calls) and
// the profile's Forget… functions take care of what is kept.
//
// Preferences › General, below the search engine: a checkbox "Return goes to
// an open tab first" for Profile::openTabFirst (off by default, synced). Its
// line in SettingsIndex.cpp comes with the row.
#include "Address.h"
#include "Suggest.h"
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
inline constexpr size_t kMaxTypedRedirects = 500;
// How long after it was typed an address may still land, and how long after
// that its title may come (milliseconds).
inline constexpr int64_t kTypedIntentTime = 20000;
inline constexpr int64_t kTypedTitleTime = 10000;

// Times are milliseconds of any steady clock.
class TypedRedirectWatch {
public:
    void Typed(int64_t tab, std::string_view url, int64_t now);
    // What to remember: the typed address and where it led. With an empty
    // target it now stays on its own site, and an older memory goes.
    std::optional<TypedRedirect> Committed(int64_t tab, std::string_view url, std::string_view title, int64_t now);
    std::optional<TypedRedirect> Titled(int64_t tab, std::string_view url, std::string_view title, int64_t now);
    void Closed(int64_t tab) { fTabs.erase(tab); }
    void Clear() { fTabs.clear(); }

private:
    struct Watched {
        std::string typed, target;
        int64_t until = 0;
    };
    std::map<int64_t, Watched> fTabs;
};

// Undo and Redo of the field (#770). The toolkit's own undo knows only what
// was typed, not the completions and addresses the browser puts there, and
// mixes the two. Text is what the user left in the field, without a
// completion. One step takes back a run of typing or deleting, a paste or a
// cut.
class AddressUndo {
public:
    // The page's address, while the field is not being edited.
    void Reset(std::string text);
    void Changed(std::string text);
    bool CanUndo() const { return fAt > 0; }
    bool CanRedo() const { return fAt + 1 < fSteps.size(); }
    // The text to show; nothing when there is no such step.
    std::optional<std::string> Undo();
    std::optional<std::string> Redo();

private:
    std::vector<std::string> fSteps { std::string() };
    size_t fAt = 0;
    int fRun = 0; // 1 typing, -1 deleting
};

// Whether two addresses are of different hosts ("www." aside); false unless
// both are http(s).
bool LeavesSite(std::string_view url, std::string_view target);

// Up to two rows of where addresses that start with the text lead ("gmai" ->
// mail.google.com), before the pages, and the typed address completed in the
// field when nothing else is and `complete` says so.
void AddTypedRedirects(AddressMatches&, const std::vector<TypedRedirect>&, std::string_view typed, size_t limit, bool complete, const std::set<std::string>& never = {});

// "name@company.example" -> "https://company.example/"; empty for anything
// else, for mail services everyone uses (gmail.com) and for names that are
// not public (.local). Return still searches for the text.
std::string EmailSite(std::string_view typed);
void AddEmailSite(AddressMatches&, std::string_view typed, size_t limit);

// Marks (and puts first) the open tab Return should go to instead of loading
// its address again: the same page, or for a site's front page a tab on that
// site, in the same container. False when there is none.
bool PreferOpenTab(AddressMatches&, const std::vector<OpenTab>&, std::string_view typed, size_t limit);

// The rows to show when `next` replaces `shown` for the same text: the rows
// at the indices in `held` stay where they are, the others follow next's
// order around them.
std::vector<Suggestion> HoldRows(const std::vector<Suggestion>& shown, std::vector<Suggestion> next,
    const std::vector<size_t>& held, size_t limit);

// The rows under the field, in the order of all front ends (#1330):
//  1. what Enter does with the text as it stands, and if that is an address the
//  field has completed, the search for what was typed; 2. pages: open tabs,
//  bookmarks, history, in the order of `matches`; 3. the search engine's
//  suggestions; 4. commands and settings, before the pages if a word of the
//  name begins with what was typed (three letters or more) and no page's
//  address or title does; 5. the search one key away: of the site, with the
//  chosen engine when Enter opens a typed address, and with the others.
// Nothing is there twice. The first row and Enter are one: with no row chosen,
// Enter does rows.front(), if it has enter set, as long as the text is the one the rows were made
// for. Rows that arrive later go in at LateSearchPlace.
struct AddressRow {
    enum class What { Go, Search, Keyword, Bang, BangHint, Page, Suggested, Command, SiteSearch, Engine };
    What what;
    // Go: url, and the title of a page that is known. Keyword: likewise.
    // Page, Suggested, Command (the calculator and quick create too),
    // BangHint: the row that was given. Else the text searched for, in title.
    Suggestion item;
    // Search, Suggested and Engine: with it. The first Search can be another
    // engine's, by its word; then the title is what is searched for.
    SearchEngine engine = {};
    // Enter does this while no row is chosen: the first row, or none (text
    // that Enter only answers with a message).
    bool enter = false;
};

struct AddressListParts {
    std::string typed; // without the completion
    AddressMatches matches; // as above; the search engine's rows may be among them
    std::vector<Suggestion> commands; // commands::Suggest
    // What the front end does with the typed text on Enter, if there is no
    // completion. With an error there is no first row for it.
    Address address;
    std::optional<Suggestion> keyword; // a bookmark's keyword: its address and title
    std::vector<Suggestion> bangs; // !bangs being typed
    std::string siteSearch; // what Tab does (SiteSearchMode::Hint), or empty
    SearchEngine provider;
    std::vector<SearchEngine> engines; // SearchChoices
    // Pages leave room for the rest, but at least four are shown.
    size_t limit = 12;
};

std::vector<AddressRow> AddressRows(AddressListParts);
// Where the search engine's suggestions go when they arrive after the rows are
// shown. held: the last row that must not move (chosen, under the pointer), or
// -1. If they would move it they go to the end.
size_t LateSearchPlace(const std::vector<AddressRow>&, int held);
}
