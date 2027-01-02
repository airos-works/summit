#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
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
// Summit's engine adds (#321), through actions WebKit already has:
// - scriptlets (##+js) and procedural selectors (:has-text(), :upward(),
//   :remove(), :style()...) as "notify" actions with a "summit:" payload,
//   which the web process injects into the frames of the sites they name
//   instead of reporting them; the scriptlet library and the procedural
//   engine travel in the same list (a "summit:library:" rule);
// - $redirect and $redirect-rule as redirects to data: stand-ins;
// - $csp as a Content-Security-Policy response header of documents.
// What is still left out and counted as unsupported: HTML filters (##^),
// $removeparam (#324), $header, $replace and the other request modifiers,
// $denyallow, $to, $method, $specifichide, regular expressions beyond
// WebKit's subset (alternation, counted repetition, \b, lookaround) and
// non-ASCII patterns.
namespace summit::contentblocker {

// Preferences › Privacy › Block trackers and ads, and a site's own choice
// in the shield panel (#319).
// - Off: nothing is blocked.
// - Standard: the lists' network rules apply to third-party requests only
//   (another site's scripts, images, frames...), so a site's own resources
//   are never blocked; generic element hiding follows Brave's first-party
//   rule: an element is hidden only when it holds another site's content.
// - Aggressive: network rules apply to first-party requests too, and
//   generic element hiding hides what it matches.
// The lists are the same for both: the engine applies one or the other per
// page ("content-blocker" site policy, the "summit-aggressive" list).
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
    // "! Diff-Path:" (uBlock Origin's differential updates): the patch's
    // address relative to the list's, "#name" the list's part of it.
    std::string diffPath;
    int64_t diffExpires = 0;
};
ListInfo ParseListInfo(std::string_view text);

// What scriptlets and redirects (#321) are made of: uBlock Origin's
// scriptlet library and stand-in resources
// (resources/content-blocker/scriptlets.json and redirects.json) and
// Summit's procedural filter engine (procedural.js). Parsed once.
struct Resources {
    struct Scriptlet {
        std::string fn, source, world;
        std::vector<std::string> deps;
        bool trusted = false;
        // Called before the others (proxy-apply-config.js).
        int priority = 0;
    };
    std::string prelude;
    std::map<std::string, std::string> scriptletAliases;
    std::map<std::string, Scriptlet> scriptlets;
    struct Stand {
        // An empty mime: the type of the request (an empty script...).
        std::string mime, base64;
        bool trusted = false;
    };
    std::map<std::string, std::string> redirectAliases;
    std::map<std::string, Stand> redirects;
    std::string procedural;
    // Standard's generic element hiding (generic.js, #321).
    std::string generic;
    // The canonical scriptlet or resource a filter's name means; empty
    // when it has none.
    std::string ScriptletName(std::string_view) const;
    std::string RedirectName(std::string_view) const;
    // A stand-in as a data: address.
    std::string RedirectURL(const std::string& canonical) const;
    bool empty() const { return scriptlets.empty() && redirects.empty() && procedural.empty(); }
};
// From the files' texts; missing or malformed parts stay empty (their rules
// are then counted as unsupported; without generic.js, generic hiding that
// starts with a class or an id is Aggressive's only).
Resources ParseResources(std::string_view scriptletsJSON, std::string_view redirectsJSON, std::string_view proceduralJS,
    std::string_view genericJS = { });

struct Options {
    // Off converts nothing; Standard and Aggressive convert the same (the
    // engine chooses per page).
    Level level = Level::Standard;
    // Blocks per network rule list. WebKit parses and compiles a list whole
    // in the browser's process: the default lists as one list took 380 MB
    // more at the peak (X399), as two parts 230 MB, for 11 % more compiled
    // rules (each part has every exception) and a second more.
    size_t partBlocks = 60000;
    // Generic element hiding ("##.ad-banner") on every site at every level,
    // for lists whose point it is (cookie notices, annoyances): selectors
    // that start with a class or id looked up by the page's classes and ids
    // and always hidden ("summit:generic-always"), the others by rule.
    bool genericHiding = false;
    // Plain host blocks (||host^, alone or with $third-party: three in four
    // of the default lists' network rules) as a table of host hashes in the
    // first network part instead of rules (the "summit:hosts:" rule, read by
    // the engine; HostTableHash), and the other rules for a host (||host/ad,
    // ||host^$script...) as rules for "summit-h:" and the host's hash, which
    // the engine runs only the requests to that host or its subdomains
    // through. WebKit tests every request against every DFA of a list, and
    // host rules, which may match any subdomain, made most of them. Off for
    // ConvertRule, which shows a line's rules. On every port (air/OS's
    // engine lookup checked on the X399 against the old rule shapes, #539).
    bool hostTable = true;
    // With hostTable, the network rules that hold a word of the address
    // whole (/ads/banner., ||ads.*/vast?), as uBlock Origin files them: one
    // of their words, the longest that is not a common one, in the host
    // table too, and the rules as rules for "~t:", the word's hash and ':'
    // before the address, which the engine runs a request through for each
    // word of its address in the table. They were the network list's
    // unanchored rules, which made most of its DFAs.
    bool tokenTable = true;
    // Aggressive's generic selectors that start with a class or id hidden
    // by the hiding list's lookup ("summit:generic", which the engine takes
    // at Aggressive as hiding whoever's content they are) instead of as
    // rules in the aggressive list: 13 000 style rules whose features every
    // new style resolver collected again. On every port (air/OS's engine
    // lookup at Aggressive checked on the X399 against the rules).
    bool aggressiveByLookup = true;
    // Scriptlets, stand-ins and the procedural engine; without them those
    // rules are unsupported.
    const Resources* resources = nullptr;
    // Emit ordinary WebKit triggers without Summit's request routing,
    // per-page level selection or scriptlet interpreter.
    bool systemWebKit = false;
};
// Options for a level as Summit uses them for its main lists.
Options OptionsForLevel(Level);

struct Stats {
    size_t lines = 0;
    // Rules written out, by kind.
    size_t blocks = 0, exceptions = 0, hiding = 0, pageExceptions = 0;
    size_t scriptlets = 0, procedural = 0, styles = 0, redirects = 0, csp = 0;
    // Of hiding: generic rules Standard looks up by class or id.
    size_t genericKeyed = 0;
    // Rules of the lists that were left out: what content rule lists
    // cannot express (by option or kind, "scriptlet", "procedural",
    // "regex"...) and rules that were malformed.
    size_t unsupported = 0, invalid = 0, duplicates = 0, badfiltered = 0;
    std::map<std::string, size_t> unsupportedKinds;
};

// One content rule list as WebKit's JSON (an array of rules).
struct RuleList {
    std::string json;
    size_t rules = 0;
    // Plain host blocks in the list's host table (Options::hostTable).
    size_t hosts = 0;
};

// The host table's hash of a host (lower case): 64-bit FNV-1a, shared with
// the engine (SummitContentBlocker.cpp, summitHostHash).
uint64_t HostTableHash(std::string_view host);
// A hash as the table writes it: 16 lower-case hex digits.
std::string HostTableHex(uint64_t hash);

// The lists of one conversion: network rules (blocks and their
// exceptions), in parts of at most Options::partBlocks blocks, and element
// hiding with the rest of the cosmetic filtering, kept apart because WebKit
// compiles element hiding into style sheets.
struct Converted {
    // Blocks and stand-ins, with every exception. At Standard the engine
    // skips those of a page's own requests (Brave's rule).
    std::vector<RuleList> network;
    // Element hiding for the sites rules name, generic hiding of selectors
    // that do not start with a class or id, scriptlets, procedural filters,
    // style changes, the "summit:library:" rule and Standard's generic
    // lookup ("summit:generic"). With Options::genericHiding, the lookup of
    // selectors always hidden ("summit:generic-always") and the others by
    // rule.
    RuleList hiding;
    // Aggressive: generic procedural filters ("summit-aggressive", on for
    // the pages at Aggressive), and without Options::aggressiveByLookup the
    // generic class and id selectors as rules.
    RuleList aggressive;
    // $csp: Content-Security-Policy headers added to documents, with their
    // exceptions (a list of its own, so that an exception to a header
    // cancels no block).
    RuleList csp;
    Stats stats;
    size_t NetworkRules() const;
};

// Converts the filter lists (their text, in order) for options.level;
// nothing for Off. trusted: whether each list may use the scriptlets
// uBlock Origin keeps for trusted lists (empty: none may). written: called
// with each list as soon as it is complete ("network-1", "network-2"...,
// "hiding", "aggressive", "csp"; not for one without rules), so that the caller
// can write its text to a file and free it before the next is made: all of
// them together are 340 MB with every list in use (#979).
using ListWritten = std::function<void(const std::string& name, RuleList&)>;
Converted Convert(const std::vector<std::string_view>& lists, const Options&, const std::vector<bool>& trusted = { }, const ListWritten& written = { });
// A list's page-wide exceptions ("@@" rules with $document, $elemhide,
// $generichide or $genericblock, also $badfilter ones), one per line. In
// uBlock Origin and Brave every list's apply to every other list (they are
// one engine): Summit gives those of its main lists, My filters among them,
// to its other groups as one more list ("@@||browserbench.org^$generichide"
// in EasyList keeps the cookie notice list's generic hiding off the
// benchmark too).
std::string PageExceptions(std::string_view list);

// What a list's rule becomes, for tests and the developer tools: the JSON
// of the rules it adds (none for a comment or an unsupported rule), at
// options' level. Rules that need the whole list (exceptions to element
// hiding, $badfilter) are not resolved.
std::vector<std::string> ConvertRule(std::string_view line, const Options&, bool trusted = false);

// Why a rule of My filters (#320) does nothing; empty when Summit applies
// it (or the line is a comment). "scriptlet requires a trusted list",
// "regular expression with alternation"...
std::string WhyNotApplied(std::string_view line, const Options&);

// The kinds of filter list in the catalogue (#320, #337).
enum class Category : uint8_t {
    Ads,
    Privacy,
    Unbreak,
    Security,
    Multipurpose,
    Regional,
    CookieNotices,
    Social,
    Notices, // newsletter and "open in app" pop-ups, notification prompts
    Chat,
    Annoyances,
    Custom, // added by the user by address or file
    // First-party hosts that are aliases (CNAME) of trackers' (#341):
    // blocked at Standard too.
    CloakedTrackers,
};
const char* CategoryName(Category);

// Which compiled lists a filter list's rules go into. Lists of one group
// are converted together (an exception only cancels rules of its own
// list); groups are switched per site apart from each other.
enum class Group : uint8_t {
    // Ads, privacy, unbreak, security, regional and custom lists and the
    // user's own filters: "summit-network-N", "summit-hiding",
    // "summit-aggressive", "summit-csp".
    Main,
    // Cloaked first-party trackers (#341): "summit-cname-...", which the
    // engine applies to a site's own requests at Standard too.
    Cname,
    // Preferences › Privacy › Hide cookie notices: "summit-cookies-...".
    CookieNotices,
    // The other annoyance switches: "summit-annoyances-...".
    Annoyances,
};
Group GroupOf(Category);
// "summit", "summit-cname", "summit-cookies", "summit-annoyances": the
// prefix of the group's list identifiers.
const char* GroupPrefix(Group);
// Summit's own rules for the group with this prefix, converted with the
// group's lists while any of them is on: what hiding leaves behind, such as
// a consent tool's scroll lock on a page whose notice is hidden and so never
// answered. Empty for most groups.
std::string_view SummitRules(std::string_view groupPrefix);

// Click to load (#469): the list "summit-embeds" (Preferences › Privacy ›
// "Click to load embedded videos and posts", on by default) blocks the
// players and posts of YouTube, Vimeo, X/Twitter, Facebook, Instagram and
// TikTok embedded in other sites, as Firefox's SmartBlock placeholders and
// DuckDuckGo's Click to Load do; the page script (PageScripts.h,
// kEmbedsScript) puts a placeholder in their place. The sites the user
// allowed ("Always for this site") get exceptions, and so does each frame
// address a placeholder's Load let through on its site (site, address).
// (A marker in the frame's address cannot do it: WebKit matches the rules
// against the address without its fragment.)
constexpr std::string_view kEmbedsList = "summit-embeds";
std::string EmbedRules(const std::vector<std::string>& allowedSites,
    const std::vector<std::pair<std::string, std::string>>& allowedFrames = { });
// Web fonts (#639): Summit's own rules for the fonts the user blocks, every
// site's default (global: "allow", or "third-party" for other sites' fonts)
// and the sites with a choice of their own (site -> one of those). Font
// requests from other sites only (resource-type font, load-type
// third-party), over http and https; a site's choice is an if-domain rule
// or exception. No rules when nothing is blocked.
constexpr std::string_view kFontsList = "summit-fonts";
std::string FontRules(std::string_view global, const std::map<std::string, std::string>& sites);
// Whether address can be an exception of its own (EmbedRules): a web
// address without the characters filter rules give a meaning.
bool EmbedAddressUsable(std::string_view address);

// A filter list Summit knows. Copies of the lists that are on by default
// come with Summit (resources/content-blocker/NAME.txt), so that blocking
// works offline from the first start; the updater downloads newer ones.
struct FilterList {
    std::string name;  // file and resource name: "easylist"
    std::string title; // "EasyList"
    std::vector<std::string> urls; // the list's own address first, then mirrors
    std::string licence;
    Category category = Category::Custom;
    // On unless the user turns it off (the cookie notice list: while Hide
    // cookie notices is on).
    bool defaultOn = false;
    // A copy is built into Summit.
    bool bundled = false;
    // May use uBlock Origin's trusted scriptlets (uBlock Origin's own lists).
    bool trusted = false;
    // Summit's own rules, made in code (EmbedRules): no copy, no download.
    bool generated = false;
    std::string homepage;
    // Regional lists: the languages (ISO 639-1) it is for.
    std::vector<std::string> languages;
};
// Every list Summit offers, the defaults first, in the order they are
// converted.
const std::vector<FilterList>& Catalogue();
// The lists on by default (and bundled): EasyList, EasyPrivacy, uBlock
// Origin's Ads, Privacy, Badware, Quick fixes and Unbreak lists, Brave's
// first-party CNAME list, and EasyList's cookie notice list for Hide cookie
// notices.
std::vector<FilterList> DefaultLists();
const FilterList* FindList(std::string_view name);
// The regional lists for a language ("de", "pt-BR": the part before '-').
std::vector<const FilterList*> RegionalListsFor(std::string_view language);
// The lists behind Preferences › Privacy's annoyance switches (#337):
// "cookie-notices", "social", "notices", "chat".
std::vector<const FilterList*> ListsForSwitch(std::string_view name);
// A list added by the user by address: its name ("custom-" and a digest of
// the address).
std::string CustomListName(std::string_view url);

// Whether text, downloaded as list, is a filter list and not an error page
// or a truncated file: a list header (or a hosts file) and enough rules.
// small: lists the user adds may have few rules.
bool LooksLikeFilterList(std::string_view text, bool small = false);

// uBlock Origin's differential updates (#320): a list whose header says
// "! Diff-Path: ../patches/2026.12.1.644.patch#ublock-filters" is brought up
// to date by that patch, which is published when the list next changes: an
// RCS "diff -n" per list ("diff name:NAME lines:N checksum:SHA1-PREFIX"),
// whose result names the next patch. The patched text, or nothing when the
// patch has no part for name, does not apply or gives another checksum.
std::optional<std::string> ApplyDiffPatch(std::string_view text, std::string_view patch, std::string_view name);
// When the patch a Diff-Path names can exist (seconds since 1970): the date
// and minute (UTC) in its name plus diffExpires; 0 when the name has none.
int64_t DiffPatchTime(std::string_view diffPath, int64_t diffExpires);
// A relative address ("../patches/x.patch#name", the fragment dropped)
// resolved against an absolute one; empty when either is not usable.
std::string ResolveURL(std::string_view base, std::string_view relative);

// Changes whenever converting again would give other rule lists: other
// list texts, another version of the converter (the level only matters
// for Off). The key the
// compiled lists were made from is kept beside them.
// texts: everything the conversion depends on (the group, the lists, the
// resources' versions), in order.
std::string ConversionKey(const std::vector<std::string_view>& texts);

// Whether host is site or one of its subdomains (sites the blocker is off
// for are kept as CrossSiteCookieSite() makes them, Profile.h).
bool HostInSite(std::string_view host, std::string_view site);

namespace detail {

// The two host indexes can hold hundreds of thousands of these. Store
// all 64 digest bits without padding each list number to eight bytes.
struct IndexedHost {
    IndexedHost(uint64_t, uint16_t);
    uint64_t Digest() const;
    bool operator<(const IndexedHost&) const;
    bool operator==(const IndexedHost&) const;
    unsigned char bytes[sizeof(uint64_t)];
    uint16_t list;
};
static_assert(sizeof(IndexedHost) == 10);

}

// Which list a blocked request's rule most likely came from (#319, #342),
// from the host-name rules of the lists (||host^ and hosts files): the
// shield panel says why, the privacy statistics tell ads from trackers.
// Built from the lists' texts; holds digests of host names only.
class HostIndex {
public:
    // lists: (name, text) in conversion order.
    void Build(const std::vector<std::pair<std::string, std::string_view>>& lists);
    // The first list (its name) with a block rule for host or one of its
    // parent domains that accept takes (any when none); empty when none (a
    // rule by path or pattern blocked it).
    std::string ListFor(std::string_view host, const std::function<bool(const std::string&)>& accept = { }) const;
    size_t size() const { return fEntries.size(); }
    void clear();

private:
    std::vector<detail::IndexedHost> fEntries;
    std::vector<std::string> fNames;
};

// Pages the lists block whole (#636): blocking rules with $document ($doc)
// or $all, which a content rule list cannot apply to a top-level page
// (uBlock Origin's "strict blocking"; most are uBlock's Badware risks and the
// malware URL lists), less their exceptions (@@ rules with $document or
// $all). Only rules whose options are those (and popup, important,
// subdocument) count:
// a rule with domain=, to=, parties or other conditions is left out. Main
// frames are looked up before they load; a page that matches is replaced by
// a warning. Built from the lists' texts like HostIndex; holds host digests
// and the rules' patterns.
class DocumentBlocks {
public:
    // lists: (name, text) in conversion order.
    void Build(const std::vector<std::pair<std::string, std::string_view>>& lists);
    // The list (its name) that blocks url as a page; empty when none does
    // or an exception lets it load. The first list in conversion order.
    std::string ListFor(std::string_view url) const;
    // Whole hosts (||host^$document) and the other patterns.
    size_t Hosts() const { return fHosts.size(); }
    size_t Patterns() const { return fAnchored.size() + fFree.size(); }
    void clear();

private:
    struct Pattern {
        uint32_t offset;
        uint16_t length, list; // kException for an exception
        // The longest piece without wildcards, relative to this pattern.
        // The URL must contain it, including its first and last trigrams.
        uint16_t literalOffset, literalLength;
        uint16_t firstTrigram, lastTrigram;
    };
    static_assert(sizeof(Pattern) == 16);
    // The three-letter pieces of a text, hashed to kTrigramBits bits.
    static constexpr size_t kTrigramBits = 4096;
    static uint16_t Trigram(std::string_view text, size_t at);
    bool Matches(const Pattern&, std::string_view url, const uint64_t* trigrams) const;
    // Host digest and list, sorted; exceptions' list is kException.
    std::vector<detail::IndexedHost> fHosts;
    // Patterns anchored at a host (||host/path...), by its digest, sorted,
    // and the others.
    struct AnchoredPattern {
        uint64_t digest;
        Pattern pattern;
    };
    std::vector<AnchoredPattern> fAnchored;
    std::vector<Pattern> fFree;
    std::string fText;
    std::vector<std::string> fNames;
    static constexpr uint16_t kException = 0xffff;
};

// The hosts the lists block whole (||host^ rules without options other than
// types and parties, hosts files), less those an exception (@@||host^)
// lets through, sorted: what the network process checks a request's
// canonical name against (#341).
std::vector<std::string> BlockedHosts(const std::vector<std::string_view>& lists);

// The rule of a list's text that blocks url, for the shield panel's "why";
// empty when none of the plain rules does (rules with regular expressions
// and options other than types and domains are not checked).
std::string MatchingRule(std::string_view listText, std::string_view url);
} // namespace summit::contentblocker
