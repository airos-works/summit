#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
struct Address {
    std::string url;
    std::string error;
    bool search = false;
};
std::string Trim(std::string_view text);
std::string PercentEncode(std::string_view text);
// Convert an absolute native path to a URL, preserving directory separators.
std::string FileURL(std::string_view path);
std::string EscapeHTML(std::string_view text);
// An address, origin or host for a log line (#429): "(private)" for a page of
// a private, Tor or container tab (hidden), whose addresses stay out of
// logs (the MCP server's logs tool keeps the last lines).
std::string LogAddress(std::string_view address, bool hidden);
// Text that is not an address is searched for with the chosen engine.
struct SearchEngine {
    std::string id, name, urlTemplate, keyword;
    bool requestsDefault = false;
    std::string URL(std::string_view terms) const;
};
// The settings UI holds a snapshot while extensions load and unload.
std::vector<SearchEngine> SearchEngines();
void SetExtensionSearchEngines(std::vector<SearchEngine>);
void UpdateExtensionSearchEngine(const std::string& identifier, std::optional<SearchEngine>);
void SetSearchEngine(std::string_view id, std::string_view fallback = "duckduckgo");
SearchEngine CurrentSearchEngine();
SearchEngine SuggestionSearchEngine(bool torWindow);
// An explicit web link suitable for immediate navigation from the clipboard
// or a saved pin. Never expand keywords, local paths or search terms here.
std::string WebActionURL(std::string_view input);
// The optional "Search with" action. Recheck the provider at activation.
std::vector<SearchEngine> SearchChoices(std::string_view text, bool privateMode);
std::string SearchOnce(std::string_view id, std::string_view text, bool privateMode);
std::string SearchURL(std::string_view text);
Address ResolveAddress(std::string_view input);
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
// Whether a page's origin has a private connection: https, a file, or this
// computer (http://localhost, 127.0.0.1, [::1]). Passwords are saved and
// filled only there (#415), cards only there (AutoFill).
bool SecureOrigin(std::string_view origin);
// A page sent without encryption: http, not on this computer (#415).
bool InsecurePage(std::string_view url);
// The host of an address ("https://user@Example.com:8443/a": example.com).
std::string AddressHost(std::string_view url);
}
