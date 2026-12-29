#pragma once
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
struct Address {
    std::string url;
    std::string error;
    bool search = false;
    // A search: the text it looks for (what was typed, or a bang's site
    // search). A bang (#624): its site's name.
    std::string terms = {}, bang = {};
    // The https:// is Summit's: a name that was typed without a scheme.
    bool guessed = false;
};
std::string Trim(std::string_view text);
std::string PercentEncode(std::string_view text);
// What Ctrl+Enter makes of the text (#824): www.word.com of one word, else ""
// (the text is then what Enter makes of it): with a dot, a space, a scheme, a
// port or anything else that is not part of a name, it is left alone.
std::string WordAddress(std::string_view text);
// Convert an absolute native path to a URL, preserving directory separators.
std::string FileURL(std::string_view path);
std::string EscapeHTML(std::string_view text);
// An address, origin or host for a log line (#429): "(private)" for a page of
// a private, Tor or container tab (hidden), whose addresses stay out of
// logs (the MCP server's logs tool keeps the last lines).
std::string LogAddress(std::string_view address, bool hidden);
// What to load for an address that was typed or opened (#1016). One without a
// scheme goes over https first like an http link, with the same step back to
// http when https fails there. mayUseHttp: the engine does that for http
// addresses, and the host is not known to have https (Profile::OpenedOverHttps);
// else it stays https. A port of its own stays as well: the engine leaves such
// http addresses alone.
std::string AddressToLoad(const Address&, bool mayUseHttp);
// The address "Try Again" loads after a page failed: what was asked for
// (http), if that failed as the https address the engine tried in its place.
// Else the address that failed.
std::string AddressToTryAgain(std::string_view asked, std::string_view failed);
// Text that is not an address is searched for with the chosen engine.
struct SearchEngine {
    std::string id, name, urlTemplate, keyword;
    bool requestsDefault = false;
    // Where its suggestions come from ({searchTerms}); empty for none.
    std::string suggestTemplate = {};
    std::string URL(std::string_view terms) const;
};
// The settings UI holds a snapshot while extensions load and unload.
std::vector<SearchEngine> SearchEngines();
void SetExtensionSearchEngines(std::vector<SearchEngine>);
// The user's own engines (#721, SiteSearch.h; Profile::ApplySearchSettings
// gives them): in the list between Summit's and the extensions'.
void SetCustomSearchEngines(std::vector<SearchEngine>);
void UpdateExtensionSearchEngine(const std::string& identifier, std::optional<SearchEngine>);
void SetSearchEngine(std::string_view id, std::string_view fallback = "duckduckgo");
// Private windows' own engine (#624, Orion's): empty for the normal one.
// Summit's built-in engines and the user's own: extensions' engines are not
// used there.
void SetPrivateSearchEngine(std::string_view id);
SearchEngine CurrentSearchEngine();
SearchEngine CurrentSearchEngine(bool privateMode);
SearchEngine SuggestionSearchEngine(bool torWindow, bool privateMode = false);
// An explicit web link suitable for immediate navigation from the clipboard
// or a saved pin. Never expand keywords, local paths or search terms here.
std::string WebActionURL(std::string_view input);
// The optional "Search with" action. Recheck the provider at activation.
std::vector<SearchEngine> SearchChoices(std::string_view text, bool privateMode);
std::string SearchOnce(std::string_view id, std::string_view text, bool privateMode);
std::string SearchURL(std::string_view text);
std::string SearchURL(std::string_view text, bool privateMode);
// What Enter in the address field does with the text. A "!bang" (#624,
// Bangs.h) goes to its site; `keyword` says whether a bookmark keyword owns
// a "!word" (it then stays the keyword's: bookmark keywords and search
// engines' keywords come first).
Address ResolveAddress(std::string_view input, const std::function<bool(std::string_view)>& keyword = {});
// An address another app gave (Android's VIEW, SEND and WEB_SEARCH intents,
// #478): only http and https addresses are opened. Anything else (file:,
// extension pages, summit: pages, local paths, other schemes) is searched
// for as text, so other apps cannot make Summit open local files or an
// extension's internal pages. Bookmark keywords are not applied.
Address ResolveExternalAddress(std::string_view input);
// Text a page chose, as Summit's own interface shows it (#440): without
// control, bidi and invisible characters, whitespace runs as one space, and
// at most maxCharacters characters (an ellipsis ends a cut). UTF-8 in and out.
std::string DisplayText(std::string_view text, size_t maxCharacters);
// An address as the address field shows it while it is not edited (#434):
// without user name and password, and without bidi and invisible characters.
std::string DisplayAddress(std::string_view url);
// https://user:password@host/ as https://host/: what history keeps, so that
// no password is stored with it.
std::string WithoutUserInfo(std::string_view url);
// Whether a page's origin has a private connection: https, a file, or this
// computer (http://localhost, 127.0.0.1, [::1]). Passwords are saved and
// filled only there (#415), cards only there (AutoFill).
bool SecureOrigin(std::string_view origin);
// A page sent without encryption: http, not on this computer (#415).
bool InsecurePage(std::string_view url);
// The host of an address ("https://user@Example.com:8443/a": example.com).
std::string AddressHost(std::string_view url);
}
