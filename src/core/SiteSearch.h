#pragma once
// Search engines of the user's own, and searching one site from the address
// field (#721). docs/browser-ui.md, "Site search and engines of your own".
//
// How a front end uses it:
//
// Preferences › General › Search engines: the list is
// Profile::customEngines (id -> engine). Add and Edit fill a CustomEngine
// (id empty for a new one) and call Profile::SaveCustomEngine: it returns
// what is wrong with a field ("" when saved), as plain text for the dialog.
// Remove calls Profile::RemoveCustomEngine. Both, and
// Profile::ChooseSearchEngine(id) for "make default", have already told the
// address field; save the profile. The engine menus fill from
// SearchEngines() (Address.h) as before: own engines are in it, with ids that
// start with "custom:". Start up with Profile::ApplySearchSettings(), never
// SetSearchEngine alone, and call it after sync changed Preferences.
//
// A page's own engine (OpenSearch): run kOpenSearchLinksScript in the page's
// main frame when "Add Search Engine…" is asked for (never at every load);
// ParseOpenSearchLinks reads its answer. Fetch the chosen address with the
// page's own session (at most kMaxOpenSearchBytes), give the bytes to
// ParseOpenSearch and show the result in the Add dialog: nothing is added
// without the user's Save. Not from private or Tor windows' pages.
//
// The address field: one SiteSearchMode per window.
//  - While typing, Hint(text) is what Tab would do ("Search YouTube") or "";
//    text is the whole field, its inline completion included ("youtube.com/").
//  - Tab: if Enter(text) then the field is emptied and shows a chip with
//    Label() ("Search YouTube") before the text; otherwise Tab does what it
//    did before.
//  - While Active(): Enter goes to URL(text) (the site itself when the text
//    is empty); suggestions are SuggestPages() of Host() + " " + text and no
//    commands, bangs or engines.
//  - Backspace in the empty field: Backspace(textEmpty) true means it left
//    the mode (put Typed() back in the field). Escape, opening an address,
//    and showing another tab: Leave().
// Nothing here is saved, and nothing is fetched.
#include "Address.h"
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
struct CustomEngine {
    // "custom:" and 16 hexadecimal digits; made when it is first saved.
    std::string id;
    std::string name;
    // What is typed before the text to search for ("w summit"); may be empty.
    std::string keyword;
    // https or http address with one %s where the text goes.
    std::string address;
    // Optional: the address, with %s, that answers with suggestions as
    // OpenSearch's application/x-suggestions+json. Kept and synced; Summit
    // asks no engine for suggestions yet, so do not promise them in the UI.
    std::string suggestions;
    bool operator==(const CustomEngine&) const = default;
};
// By id. Synced, one record per engine (profile.json "customEngines").
using CustomEngines = std::map<std::string, CustomEngine>;

inline constexpr size_t kMaxCustomEngines = 200;
inline constexpr size_t kMaxEngineName = 60;       // characters
inline constexpr size_t kMaxEngineKeyword = 32;    // bytes
inline constexpr size_t kMaxEngineAddress = 2048;  // bytes

bool IsCustomEngineID(std::string_view id);
// Tidies the fields (spaces, "{searchTerms}" for %s, https:// where no scheme
// was typed, the keyword in lower case) and says what is wrong, "" when it
// can be used. `others`: the profile's engines, for a keyword already taken
// (the engine's own entry is skipped).
std::string CheckCustomEngine(CustomEngine&, const CustomEngines& others = {});
// The engine as Address.h has them.
SearchEngine AsSearchEngine(const CustomEngine&);

// OpenSearch description documents.
inline constexpr size_t kMaxOpenSearchBytes = 64 * 1024;
struct OpenSearchLink {
    std::string title, url;
};
// Returns a JSON string: the page's <link rel=search> elements.
extern const char* const kOpenSearchLinksScript;
// At most ten; http(s) addresses only, and https only for a page over https.
std::vector<OpenSearchLink> ParseOpenSearchLinks(std::string_view json, std::string_view pageURL);
// The engine a description document describes, without id and keyword; or
// nothing, with the reason in error. Reads only the elements it needs: a
// document type or entity declaration is refused, nothing is ever loaded.
std::optional<CustomEngine> ParseOpenSearch(std::string_view xml, std::string& error);

class SiteSearchMode {
public:
    // Whether a bookmark keyword owns the word: it then keeps it.
    using Keyword = std::function<bool(std::string_view word)>;

    std::string Hint(std::string_view text, bool privateMode, const Keyword& bookmarkKeyword = {}) const;
    bool Enter(std::string_view text, bool privateMode, const Keyword& bookmarkKeyword = {});
    bool Active() const { return fSite.has_value(); }
    // "Search YouTube", the site's host ("youtube.com"), and what was in the
    // field when Tab was pressed.
    std::string Label() const;
    std::string Host() const;
    const std::string& Typed() const { return fTyped; }
    // Where Enter goes: the search, or the site for an empty text.
    std::string URL(std::string_view text) const;
    bool Backspace(bool textEmpty);
    void Leave();

private:
    struct Site {
        std::string name, host, address; // {searchTerms} in address
        std::string trigger;             // or the bang that searches it
    };
    static std::optional<Site> Find(std::string_view text, bool privateMode, const Keyword&);
    std::optional<Site> fSite;
    std::string fTyped;
};
}
