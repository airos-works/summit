#pragma once
// Link tracking protection (#324) and tracking-redirect skipping (#326).
//
// The rules are data in Brave's formats (brave/adblock-lists, MPL-2.0), built
// into Summit (resources/link-privacy) and updated with the filter lists:
// - query-filter.json: [{"include": [match patterns], "exclude": [...],
//   "params": [names]}]: parameters removed from navigations to another
//   site (Brave's query string filter), plus Summit's own additions;
// - clean-urls.json: the same form, for Copy Clean Link only (the sharing
//   and campaign parameters of large sites, which navigations keep);
// - debounce.json: [{"include", "exclude", "action": "redirect" |
//   "base64,redirect" | "regex-path" | "regex-path-template", "param",
//   "prepend_scheme", "redirect_url_template", "pref"}]: known tracking
//   redirectors and where their links really go.
// Match patterns are WebExtension ones ("*://*.example.com/path*"; the path
// part covers the query, so "/search?*" matches searches only).
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::linkprivacy {

struct MatchPattern {
    std::string scheme; // "*", "http" or "https"
    std::string host; // "" for "*" (any); without "*." when subdomains is set
    bool subdomains = false;
    std::string path; // glob with '*', starting with '/'
    bool Matches(std::string_view url) const;
};
std::optional<MatchPattern> ParseMatchPattern(std::string_view);

struct ParameterRule {
    std::vector<MatchPattern> include, exclude;
    std::vector<std::string> params;
    bool AppliesTo(std::string_view url) const;
};

struct DebounceRule {
    enum class Action { Redirect, Base64Redirect, RegexPath, RegexPathTemplate };
    std::vector<MatchPattern> include, exclude;
    Action action = Action::Redirect;
    std::string param; // a query parameter, or a regular expression on the path
    std::string prependScheme; // "https" or "http": the capture has no scheme
    std::string urlTemplate; // regex-path-template: "$1" replaced
    bool amp = false; // Brave's "brave.de_amp.enabled" rules: AMP pages
};

// The rules, parsed. Lists that do not parse leave the rules as they were
// (a damaged download keeps the built-in or last good copy).
class Rules {
public:
    bool AddQueryFilter(std::string_view json, std::string* error = nullptr);
    bool AddCleanURLs(std::string_view json, std::string* error = nullptr);
    bool AddDebounce(std::string_view json, std::string* error = nullptr);
    size_t QueryRuleCount() const { return fQuery.size(); }
    size_t CleanRuleCount() const { return fClean.size(); }
    size_t DebounceRuleCount() const { return fDebounce.size(); }

    // A navigation to url from sourceURL ("" for one the browser started):
    // url without the tracking parameters of query-filter, when it goes to
    // another site; nullopt when nothing is removed.
    std::optional<std::string> CleanNavigation(std::string_view url, std::string_view sourceURL) const;
    // Copy Clean Link: url without the parameters of both lists and the
    // usual campaign parameters (utm_*), whatever the site, and without a user
    // name and password. Nothing of these: url as it is, byte for byte.
    std::string CleanForSharing(std::string_view url) const;
    // A link through a known tracking redirector: where it goes (followed
    // through up to five redirectors), an http(s) address on another site
    // than the redirector. redirector is set to the first one's host.
    std::optional<std::string> Debounce(std::string_view url, bool amp, std::string* redirector = nullptr) const;

private:
    std::optional<std::string> DebounceOnce(std::string_view url, bool amp) const;
    std::vector<ParameterRule> fQuery, fClean;
    std::vector<DebounceRule> fDebounce;
};

// What a command that copies or sends an address gives (#822): Copy Address,
// Copy as Markdown, Copy Link, E-mail Page, Share and a bookmark's or history
// entry's Copy Address, on every platform. Never with a user name and password;
// without the tracking parameters where Remove Tracking Parameters is on, and
// always in private and Tor windows. An address with nothing to take away comes
// back character for character. rules may be null (not loaded yet).
// Copy Clean Link itself is ForSharing, whatever the setting.
std::string CopiedAddress(const Rules* rules, std::string_view url, bool removeTrackingParameters, bool privateOrTor);

// URL helpers (http(s) only; empty on anything else).
std::string HostOf(std::string_view url);
// Removes the query parameters whose names are in names (or start with a
// prefix entry ending in '*'); returns how many went. The fragment stays.
size_t RemoveParameters(std::string& url, const std::vector<std::string>& names);
// A query parameter's value, percent-decoded; nullopt when absent.
std::optional<std::string> QueryValue(std::string_view url, std::string_view name);
std::string PercentDecode(std::string_view);
std::optional<std::string> Base64Decode(std::string_view);
// Whether two addresses are on one site (registrable domain).
bool SameSite(std::string_view a, std::string_view b);

// Every copied or shared link that is to be clean goes through this one, also
// before there are rules (null).
std::string ForSharing(const Rules* rules, std::string_view url);

} // namespace summit::linkprivacy
