#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Summit's built-in ad and tracker blocker (#318): filter lists in Adblock
// Plus / uBlock Origin syntax (EasyList, EasyPrivacy and the like) turned
// into WebKit content rule lists, the format of Safari's content blockers,
// which the engine compiles once into a bytecode file and maps into every web
// process. Requests are then matched inside the web process before they
// leave it: no extension, no round trip per request.
//
// The parts that need no engine or Haiku, so that they are tested on the
// host and shared with Android. The service that bundles, updates and
// compiles the lists is src/ui/ContentBlockerService.cpp.
//
// What content rule lists can express, and so what is converted:
// - network rules with ||, | and ^ anchors, wildcards, $third-party and
//   $first-party, resource types, $domain=, $match-case, $important,
//   $badfilter and exceptions (@@);
// - element hiding with plain CSS selectors (##, #@#), on the sites a rule
//   names or, when asked for, on every site;
// - $document, $elemhide, $generichide and $genericblock exceptions, for
//   whole pages.
// What is left for #321 and counted as unsupported: scriptlets (##+js),
// procedural selectors (:has-text and the like), HTML filters (##^),
// $redirect and $redirect-rule (their point is the stand-in script they
// answer with; blocking alone breaks what they fix), $removeparam, $csp,
// $header, $replace and the other request modifiers, $denyallow, $to,
// $method, $specifichide, regular expressions beyond WebKit's subset
// (alternation, counted repetition, \b, lookaround) and non-ASCII patterns.
namespace summit::contentblocker {

// Preferences › Privacy › Block trackers and ads.
// - Off: nothing is blocked.
// - Standard: the lists' network rules apply to third-party requests only
//   (another site's scripts, images, frames...), so a site's own resources
//   are never blocked; element hiding is limited to rules written for the
//   site shown.
// - Aggressive: network rules apply to first-party requests too, and the
//   lists' generic element hiding applies on every site.
enum class Level : uint8_t { Off = 0, Standard = 1, Aggressive = 2 };
// "off", "standard", "aggressive".
const char* LevelName(Level);
std::optional<Level> ParseLevel(std::string_view);

// A list's header comments ("! Title: EasyList", "! Expires: 4 days").
struct ListInfo {
    std::string title;
    std::string version;
    std::string homepage;
    std::string license;
    // "! Expires:" in seconds; 0 when the list does not say.
    int64_t expires = 0;
};
ListInfo ParseListInfo(std::string_view text);

struct Options {
    Level level = Level::Standard;
    // Blocks per network rule list. WebKit parses and compiles a list whole
    // in the browser's process: the default lists as one list took 380 MB
    // more at the peak (X399), as two parts 230 MB, for 11 % more compiled
    // rules (each part has every exception) and a second more.
    size_t partBlocks = 60000;
    // Element hiding rules without a site ("##.ad-banner") on every page.
    // Off at Standard: each page then carries a style sheet of some
    // fifteen thousand selectors.
    bool genericHiding = false;
};
// Options for a level as Summit uses them.
Options OptionsForLevel(Level);

struct Stats {
    size_t lines = 0;
    // Rules written out, by kind.
    size_t blocks = 0, exceptions = 0, hiding = 0, pageExceptions = 0;
    // Rules of the lists that were left out: what content rule lists
    // cannot express (by option or kind, "scriptlet", "procedural",
    // "regex"...), rules for other levels ("first-party" at Standard),
    // and rules that were malformed.
    size_t unsupported = 0, otherLevel = 0, invalid = 0, duplicates = 0, badfiltered = 0;
    std::map<std::string, size_t> unsupportedKinds;
};

// One content rule list as WebKit's JSON (an array of rules).
struct RuleList {
    std::string json;
    size_t rules = 0;
};

// The lists of one level: network rules (blocks and their exceptions), in
// parts of at most Options::partBlocks blocks, and element hiding, kept apart
// because WebKit compiles element hiding into style sheets.
struct Converted {
    std::vector<RuleList> network;
    RuleList hiding;
    Stats stats;
    size_t NetworkRules() const;
};

// Converts the filter lists (their text, in order) for options.level;
// nothing for Off.
Converted Convert(const std::vector<std::string_view>& lists, const Options&);

// What a list's rule becomes, for tests and the developer tools: the JSON
// of the rules it adds (none for a comment or an unsupported rule), at
// options' level. Rules that need the whole list (exceptions to element
// hiding, $badfilter) are not resolved.
std::vector<std::string> ConvertRule(std::string_view line, const Options&);

// The filter lists Summit uses, in the order they are converted. Copies come
// with Summit (resources/content-blocker/NAME.txt), so that blocking works
// offline from the first start; the updater downloads newer ones.
struct FilterList {
    const char* name;  // file and resource name: "easylist"
    const char* title; // "EasyList"
    std::vector<const char*> urls; // the list's own address first, then mirrors
    const char* licence;
};
const std::vector<FilterList>& DefaultLists();
// Whether text, downloaded as list, is a filter list and not an error page
// or a truncated file: a list header and enough rules.
bool LooksLikeFilterList(std::string_view text);

// Changes whenever converting again would give other rule lists: another
// level, another list text, another version of the converter. The key the
// compiled lists were made from is kept beside them.
std::string ConversionKey(Level, const std::vector<std::string_view>& lists);

// Whether host is site or one of its subdomains (sites the blocker is off
// for are kept as CrossSiteCookieSite() makes them, Profile.h).
bool HostInSite(std::string_view host, std::string_view site);
} // namespace summit::contentblocker
