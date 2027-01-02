#include "ContentBlocker.h"
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace summit::contentblocker {
namespace {

// Request types, as bits; WebKit's resource-type names below.
enum Type : uint32_t {
    Script = 1 << 0,
    Image = 1 << 1,
    StyleSheet = 1 << 2,
    Font = 1 << 3,
    Media = 1 << 4,
    Fetch = 1 << 5,
    ChildDocument = 1 << 6,
    WebSocket = 1 << 7,
    Ping = 1 << 8,
    Other = 1 << 9,
    Popup = 1 << 10,
    SVGDocument = 1 << 11,
    TopDocument = 1 << 12,
};
// A rule without type options applies to every request but the page itself
// and pop-up windows, as in Adblock Plus and uBlock Origin. Listing them
// matters: a rule without resource-type would also block the top document.
constexpr uint32_t kDefaultTypes = Script | Image | StyleSheet | Font | Media | Fetch | ChildDocument | WebSocket | Ping | Other | SVGDocument;
// WebKit's "raw" is fetch, WebSocket, other and ping requests.
constexpr uint32_t kRaw = Fetch | WebSocket | Other | Ping;

// The rule limit of one WebKit content rule list (ContentExtensionParser).
constexpr size_t kMaxRules = 150000;
// The rules of one list that one address filter such as ".*" leads to: WebKit's
// compiler keeps their number in 16 bits and ends the whole browser when there
// are more. With every list on, 100 000 hiding rules had ".*" (#970).
constexpr size_t kMaxEverywhereRules = 65000;
// Longer patterns are not filters people write; they would only make the
// compiled automaton large.
constexpr size_t kMaxPattern = 1024;
constexpr size_t kMaxSelector = 4096;

// The ||host anchor: a scheme, then the host or one of its subdomains.
constexpr std::string_view kHostAnchor = "^[a-z][a-z0-9.+-]*:\\/\\/([^/:]*\\.)?";
// Adblock Plus's ^ separator: anything but a letter, a digit or _-.%.
constexpr std::string_view kSeparator = "[^a-zA-Z0-9_.%-]";

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n'))
        text.remove_suffix(1);
    return text;
}

bool StartsWith(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

bool EndsWith(std::string_view text, std::string_view suffix)
{
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

std::string Lower(std::string_view text)
{
    std::string out(text);
    for (auto& c : out)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

void AppendJSONString(std::string& out, std::string_view text)
{
    out += '"';
    for (unsigned char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                static const char hex[] = "0123456789abcdef";
                out += "\\u00";
                out += hex[c >> 4];
                out += hex[c & 15];
            } else
                out += char(c);
        }
    }
    out += '"';
}

void AppendJSONList(std::string& out, const std::vector<std::string>& items)
{
    out += '[';
    for (size_t i = 0; i < items.size(); ++i) {
        if (i)
            out += ',';
        AppendJSONString(out, items[i]);
    }
    out += ']';
}

// A domain of $domain= or of an element hiding rule, as WebKit's if-domain
// takes it ("*example.com": the site and its subdomains). Nothing for
// entities ("google.*"), regular expressions and non-ASCII names, which
// if-domain cannot express.
std::optional<std::string> DomainEntry(std::string_view domain)
{
    if (domain.empty() || domain.size() > 253 || domain.front() == '.' || domain.back() == '.' || domain.back() == '*')
        return std::nullopt;
    std::string out = "*";
    for (unsigned char c : domain) {
        if (std::isalnum(c) || c == '.' || c == '-' || c == '_')
            out += char(std::tolower(c));
        else
            return std::nullopt;
    }
    return out;
}

struct Domains {
    std::vector<std::string> include, exclude;
    // An include entry could not be expressed: with no include left, the
    // rule would apply everywhere, so it is dropped instead.
    bool lostInclude = false;
};

Domains ParseDomains(std::string_view text, char separator)
{
    Domains domains;
    while (!text.empty()) {
        const size_t end = text.find(separator);
        std::string_view item = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (item.empty())
            continue;
        const bool negated = item.front() == '~';
        if (negated)
            item.remove_prefix(1);
        auto entry = DomainEntry(item);
        if (!entry) {
            if (!negated)
                domains.lostInclude = true;
            continue;
        }
        (negated ? domains.exclude : domains.include).push_back(std::move(*entry));
    }
    return domains;
}

// Translates a regular expression filter (/.../) into the subset WebKit's
// URL filter parser accepts, or fails: alternation, counted repetition,
// lookaround, word boundaries, back references and other classes.
bool RegexToFilter(std::string_view body, std::string& out, std::string& kind)
{
    out.clear();
    bool inClass = false;
    for (size_t i = 0; i < body.size(); ++i) {
        const unsigned char c = body[i];
        if (c >= 0x80 || c < 0x20) {
            kind = "regex-non-ascii";
            return false;
        }
        if (c == '\\') {
            if (i + 1 >= body.size()) {
                kind = "regex";
                return false;
            }
            const unsigned char next = body[++i];
            if (next == 'd')
                out += inClass ? "0-9" : "[0-9]";
            else if (next == 'w')
                out += inClass ? "A-Za-z0-9_" : "[A-Za-z0-9_]";
            else if (next < 0x80 && !std::isalnum(next) && next >= 0x20) {
                out += '\\';
                out += char(next);
            } else {
                kind = "regex-escape";
                return false;
            }
            continue;
        }
        if (inClass) {
            if (c == ']')
                inClass = false;
            out += char(c);
            continue;
        }
        switch (c) {
        case '[':
            inClass = true;
            out += '[';
            if (i + 1 < body.size() && body[i + 1] == '^') {
                out += '^';
                ++i;
            }
            if (i + 1 < body.size() && body[i + 1] == ']') {
                kind = "regex";
                return false;
            }
            break;
        case '|':
            kind = "regex-alternation";
            return false;
        case '{':
        case '}':
            kind = "regex-repetition";
            return false;
        case '(':
            if (i + 1 < body.size() && body[i + 1] == '?') {
                kind = "regex-group";
                return false;
            }
            out += '(';
            break;
        case '^':
            if (i) {
                kind = "regex-anchor";
                return false;
            }
            out += '^';
            break;
        case '$':
            if (i + 1 != body.size()) {
                kind = "regex-anchor";
                return false;
            }
            out += '$';
            break;
        default:
            out += char(c);
        }
    }
    if (inClass || out.empty()) {
        kind = "regex";
        return false;
    }
    // Balanced, non-empty groups, and no quantifier without something to
    // repeat: YARR rejects them, and one bad filter fails the whole list.
    int depth = 0;
    char previous = 0;
    bool escaped = false, cls = false;
    for (char c : out) {
        if (escaped) {
            escaped = false;
            previous = 'a';
            continue;
        }
        if (c == '\\') {
            escaped = true;
            continue;
        }
        if (cls) {
            if (c == ']') {
                cls = false;
                previous = 'a';
            }
            continue;
        }
        if (c == '[') {
            cls = true;
            continue;
        }
        const bool quantifier = c == '*' || c == '+' || c == '?';
        if (c == '?' && (previous == '*' || previous == '+')) {
            // A lazy quantifier matches the same addresses.
            previous = 'q';
            continue;
        }
        if (quantifier && (!previous || previous == '(' || previous == '^' || previous == '*' || previous == '+' || previous == '?' || previous == 'q')) {
            kind = "regex";
            return false;
        }
        if (c == ')' && previous == '(') {
            kind = "regex";
            return false;
        }
        if (c == '(')
            ++depth;
        else if (c == ')' && --depth < 0)
            break;
        previous = c;
    }
    if (depth) {
        kind = "regex";
        return false;
    }
    return true;
}

struct Filter {
    std::string urlFilter;
    std::vector<std::string> alternatives;
    // ||host or ||host^ alone: the page exception can use if-domain.
    std::string hostOnly;
    // ||host followed by /, ^, : or ? (so the host ends there), with a
    // plain host: the host, and where its part of urlFilter (and of each
    // alternative) ends, for the host table (Options::hostTable).
    std::string routeHost;
    size_t hostEnd = 0;
};

// An Adblock Plus address pattern as WebKit URL filters.
bool PatternToFilter(std::string_view pattern, Filter& filter, std::string& kind)
{
    if (pattern.size() > kMaxPattern) {
        kind = "long";
        return false;
    }
    if (pattern.size() > 2 && pattern.front() == '/' && pattern.back() == '/')
        return RegexToFilter(pattern.substr(1, pattern.size() - 2), filter.urlFilter, kind);

    bool hostAnchor = false, startAnchor = false, endAnchor = false;
    if (StartsWith(pattern, "||")) {
        hostAnchor = true;
        pattern.remove_prefix(2);
    } else if (StartsWith(pattern, "|")) {
        startAnchor = true;
        pattern.remove_prefix(1);
    }
    if (EndsWith(pattern, "|")) {
        endAnchor = true;
        pattern.remove_suffix(1);
    }
    while (!pattern.empty() && pattern.front() == '*') {
        pattern.remove_prefix(1);
        hostAnchor = startAnchor = false;
    }
    while (!pattern.empty() && pattern.back() == '*') {
        pattern.remove_suffix(1);
        endAnchor = false;
    }
    if (pattern.empty()) {
        if (hostAnchor) {
            kind = "invalid";
            return false;
        }
        filter.urlFilter = ".*";
        return true;
    }

    std::string out;
    if (hostAnchor)
        out = kHostAnchor;
    else if (startAnchor)
        out = "^";
    bool inHost = hostAnchor;
    bool trailingSeparator = false;
    std::string host;
    for (size_t i = 0; i < pattern.size(); ++i) {
        const unsigned char c = pattern[i];
        if (c >= 0x80) {
            kind = "non-ascii";
            return false;
        }
        if (c <= 0x20) {
            kind = "invalid";
            return false;
        }
        if (inHost && (c == '/' || c == '^' || c == '*' || c == ':' || c == '?')) {
            inHost = false;
            if (c != '*' && !host.empty() && std::all_of(host.begin(), host.end(), [](char h) {
                    return (h >= 'a' && h <= 'z') || (h >= '0' && h <= '9') || h == '.' || h == '-' || h == '_';
                })) {
                filter.routeHost = host;
                filter.hostEnd = out.size();
            }
        }
        else if (inHost)
            host += char(std::tolower(c));
        switch (c) {
        case '*':
            if (!EndsWith(out, ".*"))
                out += ".*";
            break;
        case '^':
            if (hostAnchor && i + 1 == pattern.size() && host.size() + 1 == pattern.size()) {
                // ||host^: URLs always have a path or a port after the host.
                out += "[/:]";
            } else if (i + 1 == pattern.size())
                trailingSeparator = true;
            else
                out += kSeparator;
            break;
        case '.': case '?': case '+': case '(': case ')': case '[': case ']':
        case '{': case '}': case '\\': case '$': case '|':
            out += '\\';
            out += char(c);
            break;
        default:
            out += char(c);
        }
    }
    if (hostAnchor && !host.empty() && (host.size() == pattern.size() || (host.size() + 1 == pattern.size() && pattern.back() == '^')))
        filter.hostOnly = host;
    if (trailingSeparator) {
        // ^ at the end also matches the end of the address.
        filter.urlFilter = out + std::string(kSeparator);
        filter.alternatives.push_back(out + "$");
    } else {
        if (endAnchor)
            out += '$';
        filter.urlFilter = std::move(out);
    }
    return true;
}

// Evaluates uBlock Origin's "!#if" conditions. Summit is none of the
// environments they name (env_firefox, cap_html_filtering...), so every
// token is false and only negations hold.
struct Condition {
    std::string_view text;
    size_t at = 0;
    void Skip()
    {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t'))
            ++at;
    }
    bool Or()
    {
        bool value = And();
        for (Skip(); text.substr(at, 2) == "||"; Skip()) {
            at += 2;
            value = And() || value;
        }
        return value;
    }
    bool And()
    {
        bool value = Unary();
        for (Skip(); text.substr(at, 2) == "&&"; Skip()) {
            at += 2;
            value = Unary() && value;
        }
        return value;
    }
    bool Unary()
    {
        Skip();
        if (at < text.size() && text[at] == '!') {
            ++at;
            return !Unary();
        }
        if (at < text.size() && text[at] == '(') {
            ++at;
            bool value = Or();
            Skip();
            if (at < text.size() && text[at] == ')')
                ++at;
            return value;
        }
        while (at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) || text[at] == '_'))
            ++at;
        return false;
    }
};

bool EvaluateCondition(std::string_view text)
{
    Condition condition { text };
    return condition.Or();
}

// The separators of element hiding and its relatives, longest first.
struct CosmeticKind {
    std::string_view separator;
    enum { Hide, Unhide, Scriptlet, Procedural, Html, Unsupported } kind;
};
constexpr CosmeticKind kCosmeticKinds[] = {
    { "#@$?#", CosmeticKind::Unsupported },
    { "#@?#", CosmeticKind::Unhide },
    { "#@$#", CosmeticKind::Unsupported },
    { "#@%#", CosmeticKind::Unsupported },
    { "#$?#", CosmeticKind::Unsupported },
    { "##+js(", CosmeticKind::Scriptlet },
    { "#@#+js(", CosmeticKind::Scriptlet },
    { "##^", CosmeticKind::Html },
    { "#@#^", CosmeticKind::Html },
    { "#@#", CosmeticKind::Unhide },
    { "#?#", CosmeticKind::Procedural },
    { "#$#", CosmeticKind::Unsupported },
    { "#%#", CosmeticKind::Unsupported },
    { "##", CosmeticKind::Hide },
};

// Where a line's element hiding separator starts and which it is; nothing
// for a network rule. The part before it may only be a list of domains.
std::optional<std::pair<size_t, const CosmeticKind*>> FindCosmetic(std::string_view line)
{
    for (size_t at = line.find('#'); at != std::string_view::npos; at = line.find('#', at + 1)) {
        for (const auto& kind : kCosmeticKinds) {
            if (line.substr(at, kind.separator.size()) != kind.separator)
                continue;
            for (size_t i = 0; i < at; ++i) {
                const unsigned char c = line[i];
                if (!(std::isalnum(c) || c == '.' || c == '-' || c == '_' || c == ',' || c == '~' || c == '*' || c >= 0x80))
                    return std::nullopt;
            }
            return std::make_pair(at, &kind);
        }
        return std::nullopt;
    }
    return std::nullopt;
}

// A brace that would end the selector's rule in the style sheet WebKit
// builds ("div{color:red}"); inside a quoted value it is only text.
bool BraceOutsideQuotes(std::string_view selector)
{
    char quote = 0;
    for (size_t i = 0; i < selector.size(); ++i) {
        const char c = selector[i];
        if (c == '\\') {
            ++i;
            continue;
        }
        if (quote) {
            if (c == quote)
                quote = 0;
        } else if (c == '"' || c == '\'')
            quote = c;
        else if (c == '{' || c == '}')
            return true;
    }
    return quote;
}

// Selectors that only uBlock Origin or AdGuard understand.
bool ProceduralSelector(std::string_view selector)
{
    static constexpr std::string_view markers[] = {
        ":has-text(", ":-abp-", ":upward(", ":xpath(", ":remove(", ":style(", ":matches-css", ":min-text-length(",
        ":others(", ":watch-attr(", ":matches-path(", ":matches-attr(", ":matches-prop", ":matches-media(", ":if(",
        ":if-not(", ":nth-ancestor(", ":contains(", ":-ext-", ":remove-attr(", ":remove-class(", ":spath(", ":shadow(",
    };
    for (auto marker : markers) {
        if (selector.find(marker) != std::string_view::npos)
            return true;
    }
    // :has() inside :has() is not CSS, and :scope there is the element
    // tested to uBlock Origin but the root to CSS.
    for (size_t at = selector.find(":has("); at != std::string_view::npos; at = selector.find(":has(", at + 5)) {
        size_t end = at + 5;
        for (int depth = 1; end < selector.size(); ++end) {
            if (selector[end] == '\\')
                ++end;
            else if (selector[end] == '(')
                ++depth;
            else if (selector[end] == ')' && --depth == 0)
                break;
        }
        const std::string_view argument = selector.substr(at + 5, end - std::min(end, at + 5));
        if (argument.find(":has(") != std::string_view::npos || argument.find(":scope") != std::string_view::npos)
            return true;
    }
    return false;
}

constexpr std::string_view kEmbedsHeader = "! Title: Summit – Click to load embeds (#469)\n! Feeds handles Play (#355)\n";
constexpr std::string_view kYouTubePlayerRule = "||youtube-nocookie.com/embed/$subdocument,third-party";

struct NetworkRule {
    bool exception = false;
    bool exceptFeeds = false;
    bool important = false;
    bool matchCase = false;
    bool page = false;     // @@...$document: no blocking on these pages
    bool hidePage = false; // @@...$elemhide: no element hiding on these pages
    bool genericHidePage = false; // @@...$generichide: only the hiding rules for the site
    bool genericBlockPage = false; // @@...$genericblock: only the blocks for the site
    uint32_t types = 0;
    bool explicitTypes = false;
    std::optional<bool> thirdParty;
    Domains domains;
    Filter filter;
    // $redirect=NAME (block and answer with the stand-in), $redirect-rule=NAME
    // (the stand-in only when another rule blocks the request).
    std::string redirect;
    bool redirectRule = false;
    // @@...$redirect-rule: no stand-in for these requests; blocked plainly.
    bool noRedirect = false;
    // $csp=VALUE (an empty value with @@: every header of the list).
    std::optional<std::string> csp;
};

struct HidingRule {
    // Generic: on every site but the excluded ones ("*example.com"), or on
    // every site at all when one of the lists has it without exclusions.
    bool generic = false, everywhere = false;
    std::set<std::string> include, exclude;
    // Entities ("google": google.com, google.de...), which if-domain cannot
    // name: matched by the document's address instead.
    std::set<std::string> entities;
};

// A host of a cosmetic filter, as uBlock Origin takes it: a host name
// ("example.com", its subdomains too) or an entity ("google.*": any
// public suffix).
struct Host {
    std::string name;
    bool entity = false;
};

// The sites of a scriptlet, procedural filter or style change.
struct Hosts {
    std::vector<Host> include;
    std::set<std::string> exclude;
    bool lostInclude = false;
};

Hosts ParseHosts(std::string_view text)
{
    Hosts hosts;
    while (!text.empty()) {
        const size_t end = text.find(',');
        std::string_view item = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (item.empty())
            continue;
        const bool negated = item.front() == '~';
        if (negated)
            item.remove_prefix(1);
        Host host;
        if (EndsWith(item, ".*")) {
            host.entity = true;
            item.remove_suffix(2);
        }
        bool usable = !item.empty() && item.size() <= 253 && item.front() != '.' && item.back() != '.';
        for (unsigned char c : item) {
            if (!(std::isalnum(c) || c == '.' || c == '-' || c == '_'))
                usable = false;
        }
        if (!usable) {
            if (!negated)
                hosts.lostInclude = true;
            continue;
        }
        host.name = Lower(item);
        if (negated)
            hosts.exclude.insert(host.name + (host.entity ? ".*" : ""));
        else
            hosts.include.push_back(std::move(host));
    }
    return hosts;
}

// The URL filter of documents of a host and its subdomains.
std::string HostFilter(const Host& host)
{
    std::string out(kHostAnchor);
    for (char c : host.name) {
        if (c == '.')
            out += "\\.";
        else
            out += c;
    }
    if (host.entity)
        out += "\\.[^/:]+";
    out += "[/:]";
    return out;
}

// Summit's notify payloads (ContentExtensionsBackend, USE(SUMMIT)): the
// excluded hosts, a record separator, then the body, whose fields are
// separated by a unit separator.
constexpr char kRecord = '\x1e';
constexpr char kUnit = '\x1f';

// A scriptlet call, procedural filter or style change waiting for the
// exceptions of all lists.
struct Injection {
    enum Kind : uint8_t { Scriptlet, Procedural, Style } kind;
    // What #@# exceptions name: "name\x1fargs..." for scriptlets (the
    // canonical name), the selector text otherwise.
    std::string key;
    std::string body;
    Hosts hosts;
};

// Splits a scriptlet's arguments as uBlock Origin does: at commas not
// escaped by a backslash, each argument trimmed; an argument in matching
// quotes (', " or `) loses them and its escaped quotes.
std::vector<std::string> ScriptletArguments(std::string_view text)
{
    std::vector<std::string> arguments;
    size_t at = 0;
    while (true) {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t'))
            ++at;
        std::string argument;
        if (at < text.size() && (text[at] == '"' || text[at] == '\'' || text[at] == '`')) {
            const char quote = text[at];
            size_t end = at + 1;
            while (end < text.size() && !(text[end] == quote && text[end - 1] != '\\'))
                ++end;
            size_t after = end + 1;
            while (after < text.size() && (text[after] == ' ' || text[after] == '\t'))
                ++after;
            if (end < text.size() && (after >= text.size() || text[after] == ',')) {
                for (size_t i = at + 1; i < end; ++i) {
                    if (text[i] == '\\' && i + 1 < end && text[i + 1] == quote)
                        continue;
                    argument += text[i];
                }
                arguments.push_back(std::move(argument));
                if (after >= text.size())
                    break;
                at = after + 1;
                continue;
            }
        }
        size_t end = at;
        while (end < text.size() && !(text[end] == ',' && (end == 0 || text[end - 1] != '\\')))
            ++end;
        std::string_view raw = Trim(text.substr(at, end - at));
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == ',')
                continue;
            argument += raw[i];
        }
        arguments.push_back(std::move(argument));
        if (end >= text.size())
            break;
        at = end + 1;
    }
    return arguments;
}

// :style() declarations a page cannot use to load anything.
bool SafeDeclarations(std::string_view declarations)
{
    if (declarations.empty() || declarations.size() > 1024)
        return false;
    const std::string lower = Lower(declarations);
    for (std::string_view bad : { "url(", "expression(", "image-set(", "\\", "{", "}", "/*", "<" }) {
        if (lower.find(bad) != std::string::npos)
            return false;
    }
    return true;
}

// The procedural operators of a selector, when it has none but a final
// :style(): the plain selector and the declarations.
std::optional<std::pair<std::string, std::string>> PlainStyle(std::string_view selector)
{
    if (!EndsWith(selector, ")"))
        return std::nullopt;
    const size_t at = selector.rfind(":style(");
    if (at == std::string_view::npos || at == 0)
        return std::nullopt;
    std::string_view plain = Trim(selector.substr(0, at));
    std::string_view declarations = Trim(selector.substr(at + 7, selector.size() - at - 8));
    if (plain.empty() || ProceduralSelector(plain) || BraceOutsideQuotes(plain) || !SafeDeclarations(declarations))
        return std::nullopt;
    return std::make_pair(std::string(plain), std::string(declarations));
}

// The rules of one kind, as JSON: all of a filter list's, 800 000 with every
// list in use, one after the other in large blocks, as a string of its own for
// each takes nearly twice as much memory (#979).
class RuleTexts {
public:
    void push_back(std::string_view rule)
    {
        if (fBlocks.empty() || fBlocks.back().size - fBlocks.back().used < rule.size()) {
            // Most kinds have a few rules.
            const size_t next = fBlocks.empty() ? 4096 : std::min(fBlocks.back().size * 2, kLargestBlock);
            fBlocks.push_back({ std::make_unique_for_overwrite<char[]>(std::max(next, rule.size())), std::max(next, rule.size()), 0, 0 });
        }
        Block& block = fBlocks.back();
        char* text = block.text.get() + block.used;
        std::copy(rule.begin(), rule.end(), text);
        block.used += rule.size();
        block.end = fRules.size() + 1;
        fRules.emplace_back(text, rule.size());
    }
    bool empty() const { return fRules.empty(); }
    size_t size() const { return fRules.size(); }
    std::string_view operator[](size_t rule) const { return fRules[rule]; }
    // The rules before this one have been written out, and go.
    void Release(size_t before)
    {
        while (!fBlocks.empty() && fBlocks.front().end <= before)
            fBlocks.pop_front();
    }

private:
    static constexpr size_t kLargestBlock = 1 << 20;
    struct Block {
        std::unique_ptr<char[]> text;
        size_t size, used;
        size_t end; // the number of the rule after its last
    };
    std::deque<Block> fBlocks;
    std::vector<std::string_view> fRules;
};

class Converter {
public:
    explicit Converter(const Options& options, const ListWritten& written = { })
        : fOptions(options)
        , fWritten(written)
    {
        if (options.systemWebKit) {
            fOptions.hostTable = false;
            fOptions.tokenTable = false;
            fOptions.aggressiveByLookup = false;
            fOptions.resources = nullptr;
            fOptions.partBlocks = std::min<size_t>(options.partBlocks, 25000);
        }
    }
    void CollectBadfilters(std::string_view text);
    void AddList(std::string_view text, bool trusted);
    // Converts one rule; false when it was not a rule (comment, directive).
    void AddLine(std::string_view line);
    // keepAlone: write out exceptions even without blocks (for ConvertRule).
    Converted Finish(bool keepAlone = false);

    Stats fStats;
    // The kind of the last rule left out ("scriptlet-trust", "regex"...),
    // for WhyNotApplied().
    std::string fLastUnsupported;
    bool fLastInvalid = false, fLastOtherLevel = false;

private:
    void Unsupported(const std::string& kind)
    {
        ++fStats.unsupported;
        ++fStats.unsupportedKinds[kind];
        fLastUnsupported = kind;
    }
    void Invalid()
    {
        ++fStats.invalid;
        fLastInvalid = true;
    }
    void AddNetwork(std::string_view line);
    void AddCosmetic(std::string_view line, size_t at, const CosmeticKind&);
    void AddScriptlet(std::string_view domains, std::string_view call, bool exception);
    void AddProcedural(std::string_view domains, std::string_view selector, bool exception);
    bool ParseOptions(std::string_view options, NetworkRule&);
    // route: a network rule of the host table's kind (Options::hostTable).
    std::string Trigger(const NetworkRule&, bool route = false) const;
    static std::string BadfilterKey(std::string_view line);
    // The rules a list of injections becomes, exceptions applied.
    void Emit(std::vector<Injection>&, RuleTexts& specific, RuleTexts& generic, std::vector<uint64_t>& routed);
    // The URL filter of a site's documents. With the host table, "summit-h:"
    // and the site's hash ("example.*" for an entity; Trigger), which the
    // engine runs a document through when its host or a parent domain is
    // the site (or an entity's name, then any domain), with the hash added
    // to routed. As addresses, the sites of the hiding list's 12 000
    // scriptlets, procedural filters and styles and of its rules for site
    // entities made their own small DFAs, 308, which every document load
    // went through (3 ms on the POCO, 11 ms for a web process's first).
    std::string SiteFilter(const Host&, std::vector<uint64_t>& routed) const;
    // genericMap: Standard's generic selectors by leading class or id
    // ("token\x1fselector\x1fexcluded hosts" lines), empty when none.
    std::string Library(const std::string& genericMap) const;

    Options fOptions;
    ListWritten fWritten;
    bool fTrusted = false;
    bool fEmbedsList = false;
    std::unordered_set<std::string> fBadfilters;
    // The rules written so far, by hash: a list repeats rules of another.
    std::unordered_set<size_t> fSeen;
    // Element hiding, in the order the lists first name each selector.
    std::vector<std::string> fSelectors;
    std::unordered_map<std::string, HidingRule> fHiding;
    // #@# exceptions: selector -> sites ("" for every site).
    std::unordered_map<std::string, std::set<std::string>> fUnhide;
    // #@#+js(...) exceptions: "name\x1fargs" -> sites ("" for every
    // site); #@#+js() turns all of them off for its sites.
    std::unordered_map<std::string, std::set<std::string>> fScriptletUnhide;
    std::set<std::string> fNoScriptlets;
    bool fNoScriptletsAnywhere = false;
    std::vector<Injection> fInjections;
    std::set<std::string> fUsedScriptlets;
    bool fUsesProcedural = false;

    // Blocks for any site and those for some sites ($domain=), kept apart so
    // that $genericblock exceptions can come between them; likewise
    // $generichide exceptions between generic and site-specific hiding.
    struct Blocks {
        RuleTexts generic, site, important, redirects;
    } fBlocks;
    RuleTexts fExceptions, fPageExceptions, fNoRedirects;
    RuleTexts fGenericBlockPageExceptions, fGenericHidePageExceptions, fHidePageExceptions;
    RuleTexts fCsp, fCspExceptions;
    // Options::hostTable: the hashes of plain host blocks, for any request
    // and for third-party ones.
    std::vector<uint64_t> fTableAny, fTable3p;
    // And the hosts of the rules routed through it (Trigger).
    mutable std::vector<uint64_t> fRouted;
    // And the words of the rules routed by a word (Options::tokenTable).
    mutable std::vector<uint64_t> fTokens;
};

// The rule text a $badfilter rule names: the same rule without that option.
std::string Converter::BadfilterKey(std::string_view line)
{
    const size_t dollar = line.rfind('$');
    if (dollar == std::string_view::npos)
        return std::string(line);
    std::string key(line.substr(0, dollar));
    std::string_view options = line.substr(dollar + 1);
    std::vector<std::string> kept;
    while (!options.empty()) {
        const size_t comma = options.find(',');
        std::string_view option = options.substr(0, comma);
        options = comma == std::string_view::npos ? std::string_view() : options.substr(comma + 1);
        if (option != "badfilter")
            kept.emplace_back(option);
    }
    std::sort(kept.begin(), kept.end());
    for (size_t i = 0; i < kept.size(); ++i) {
        key += i ? ',' : '$';
        key += kept[i];
    }
    return key;
}

void Converter::CollectBadfilters(std::string_view text)
{
    for (size_t at = text.find("badfilter"); at != std::string_view::npos; at = text.find("badfilter", at + 1)) {
        const size_t start = text.rfind('\n', at);
        const size_t end = text.find('\n', at);
        std::string_view line = Trim(text.substr(start == std::string_view::npos ? 0 : start + 1,
            end == std::string_view::npos ? std::string_view::npos : end - (start == std::string_view::npos ? 0 : start + 1)));
        if (line.empty() || line.front() == '!' || line.rfind('$') == std::string_view::npos)
            continue;
        fBadfilters.insert(BadfilterKey(line));
    }
}

void Converter::AddList(std::string_view text, bool trusted)
{
    fTrusted = trusted;
    fEmbedsList = text.starts_with(kEmbedsHeader);
    // !#if nesting: each level is whether its lines apply.
    std::vector<bool> active;
    auto applies = [&] {
        return std::all_of(active.begin(), active.end(), [](bool value) { return value; });
    };
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (StartsWith(line, "!#if")) {
            active.push_back(EvaluateCondition(line.substr(4)));
            continue;
        }
        if (StartsWith(line, "!#else")) {
            if (!active.empty())
                active.back() = !active.back();
            continue;
        }
        if (StartsWith(line, "!#endif")) {
            if (!active.empty())
                active.pop_back();
            continue;
        }
        if (!applies())
            continue;
        AddLine(line);
    }
    fTrusted = false;
    fEmbedsList = false;
}

void Converter::AddLine(std::string_view line)
{
    line = Trim(line);
    if (line.empty() || line.front() == '!' || line.front() == '[')
        return;
    ++fStats.lines;
    if (auto cosmetic = FindCosmetic(line)) {
        AddCosmetic(line, cosmetic->first, *cosmetic->second);
        return;
    }
    // Hosts files: "0.0.0.0 example.com", "127.0.0.1 example.com".
    if (std::isdigit(static_cast<unsigned char>(line.front())) || StartsWith(line, "::")) {
        const size_t space = line.find_first_of(" \t");
        if (space != std::string_view::npos) {
            const std::string_view address = line.substr(0, space);
            std::string_view host = Trim(line.substr(space + 1));
            if (const size_t comment = host.find('#'); comment != std::string_view::npos)
                host = Trim(host.substr(0, comment));
            if (address == "0.0.0.0" || address == "127.0.0.1" || address == "::" || address == "::1") {
                if (host.empty() || host.find_first_of(" \t") != std::string_view::npos || host == "localhost"
                    || host == "localhost.localdomain" || host == "local" || host == "broadcasthost" || host == "0.0.0.0") {
                    return;
                }
                AddNetwork("||" + std::string(host) + "^");
                return;
            }
        }
    }
    if (line.front() == '#') {
        // A hosts file's comment.
        --fStats.lines;
        return;
    }
    if (line.find("##") != std::string_view::npos || line.find("#@#") != std::string_view::npos
        || line.find("#?#") != std::string_view::npos || line.find("#$#") != std::string_view::npos
        || line.find("#%#") != std::string_view::npos) {
        // Cosmetic filters for sites named by a regular expression, or with
        // uBlock's "example.com>>" or other syntax FindCosmetic does not
        // take: as network rules they would never match, and each costs the
        // engine a DFA run over every address.
        Unsupported(line.front() == '/' ? "domain-regex" : "cosmetic-domains");
        return;
    }
    AddNetwork(line);
}

bool Converter::ParseOptions(std::string_view options, NetworkRule& rule)
{
    uint32_t include = 0, exclude = 0;
    while (!options.empty()) {
        // $csp's value may hold commas? It does not in the lists; a
        // directive list is separated by semicolons.
        const size_t comma = options.find(',');
        std::string_view option = Trim(options.substr(0, comma));
        options = comma == std::string_view::npos ? std::string_view() : options.substr(comma + 1);
        if (option.empty())
            continue;
        const bool negated = option.front() == '~';
        if (negated)
            option.remove_prefix(1);
        std::string_view value;
        bool hasValue = false;
        if (const size_t equals = option.find('='); equals != std::string_view::npos) {
            value = option.substr(equals + 1);
            option = option.substr(0, equals);
            hasValue = true;
        }
        const std::string name = Lower(option);
        uint32_t type = 0;
        if (name == "script")
            type = Script;
        else if (name == "image")
            type = Image;
        else if (name == "stylesheet" || name == "css")
            type = StyleSheet;
        else if (name == "font")
            type = Font;
        else if (name == "media")
            type = Media;
        else if (name == "xmlhttprequest" || name == "xhr")
            type = Fetch;
        else if (name == "subdocument" || name == "frame")
            type = ChildDocument;
        else if (name == "websocket")
            type = WebSocket;
        else if (name == "ping" || name == "beacon")
            type = Ping;
        else if (name == "other" || name == "object")
            type = Other;
        else if (name == "popup")
            type = Popup;
        if (type) {
            (negated ? exclude : include) |= type;
            continue;
        }
        if (name == "all") {
            include |= kDefaultTypes | Popup;
            continue;
        }
        if (name == "document" || name == "doc") {
            if (!rule.exception) {
                Unsupported("document");
                return false;
            }
            rule.page = true;
            continue;
        }
        if (name == "elemhide" || name == "ehide" || name == "generichide" || name == "ghide" || name == "genericblock") {
            if (!rule.exception) {
                Unsupported(name);
                return false;
            }
            (name == "genericblock" ? rule.genericBlockPage : name == "generichide" || name == "ghide" ? rule.genericHidePage : rule.hidePage) = true;
            continue;
        }
        if (name == "specifichide" || name == "shide") {
            // Exceptions that keep part of the filtering: leaving them out
            // keeps more of it.
            Unsupported(name);
            return false;
        }
        if (name == "third-party" || name == "3p" || name == "strict3p") {
            rule.thirdParty = !negated;
            continue;
        }
        if (name == "first-party" || name == "1p" || name == "strict1p") {
            rule.thirdParty = negated;
            continue;
        }
        if (name == "domain" || name == "from") {
            rule.domains = ParseDomains(value, '|');
            if (rule.domains.lostInclude && rule.domains.include.empty()) {
                Unsupported("domain-entity");
                return false;
            }
            continue;
        }
        if (name == "match-case") {
            rule.matchCase = true;
            continue;
        }
        if (name == "important") {
            rule.important = true;
            continue;
        }
        if (name == "badfilter")
            continue;
        if (name == "redirect" || name == "rewrite" || name == "redirect-rule" || name == "empty" || name == "mp4") {
            // The point of these rules is the harmless stand-in they answer
            // with (#321): uBlock Origin's lists use them to keep a site's
            // video player working. Without the stand-in they are left out:
            // blocking alone breaks what they fix.
            if (rule.exception) {
                // uBlock Origin's lists use these where a stand-in breaks a
                // site: the request stays blocked, without it.
                rule.noRedirect = true;
                continue;
            }
            if (!fOptions.resources || fOptions.resources->redirects.empty()) {
                Unsupported(name == "redirect-rule" ? "redirect-rule" : "redirect");
                return false;
            }
            std::string resource = name == "empty" ? "empty" : name == "mp4" ? "noopmp4-1s" : std::string(value);
            if (const size_t colon = resource.find(':'); colon != std::string::npos)
                resource.resize(colon); // the priority
            if (StartsWith(resource, "abp-resource:"))
                resource = resource.substr(13);
            if (StartsWith(resource, "%"))
                resource = resource.substr(1); // "as a data: address", which all are
            const std::string canonical = fOptions.resources->RedirectName(resource);
            if (canonical.empty() || resource == "none") {
                Unsupported("redirect-resource");
                return false;
            }
            if (fOptions.resources->redirects.at(canonical).trusted && !fTrusted) {
                Unsupported("redirect-trust");
                return false;
            }
            rule.redirect = canonical;
            rule.redirectRule = name == "redirect-rule";
            continue;
        }
        if (name == "csp") {
            if (!rule.exception && (!hasValue || value.empty())) {
                Invalid();
                return false;
            }
            const std::string lower = Lower(value);
            if (lower.find("report-uri") != std::string::npos || lower.find("report-to") != std::string::npos
                || value.find_first_of("\"\\\r\n") != std::string_view::npos) {
                Unsupported("csp");
                return false;
            }
            rule.csp = std::string(value);
            continue;
        }
        if (name == "webrtc" || name == "object-subrequest") {
            // Request kinds that do not exist (any more).
            exclude |= kDefaultTypes | Popup;
            continue;
        }
        const bool word = !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; });
        Unsupported(word ? name : std::string("invalid-option"));
        return false;
    }
    rule.explicitTypes = include || exclude;
    if (include)
        rule.types = include & ~exclude;
    else
        rule.types = (kDefaultTypes | (rule.exception ? uint32_t(Popup) : 0)) & ~exclude;
    if ((include || exclude) && !rule.types && !rule.page && !rule.hidePage && !rule.genericHidePage && !rule.genericBlockPage) {
        Unsupported("type");
        return false;
    }
    return true;
}

// Words too common in addresses to route rules by: a request would be run
// through the list once more for most of them.
static bool CommonAddressWord(std::string_view word)
{
    static const std::unordered_set<std::string_view> words = {
        "http", "https", "www", "com", "net", "org", "js", "css", "html", "htm", "php", "jpg", "jpeg", "png", "gif",
        "svg", "webp", "api", "cdn", "static", "assets", "img", "images", "image", "min", "v1", "v2", "v3", "v4",
        "v5", "id", "json", "xml", "txt", "www2", "en", "us", "uk", "de", "fr", "src", "index", "default", "page",
        "cgi", "bin", "asp", "aspx", "jsp", "do", "gdpr", "consent", "sync", "media", "co", "amazon", "google",
        "googleapis", "gstatic", "facebook", "width", "height", "user", "uid", "sid", "pid", "cid", "web", "prod",
        "production", "custom", "auto", "fill", "url", "the", "app", "apps", "cb", "external", "ref", "lang",
        "locale", "size", "format", "data", "event", "events", "type", "types", "utm", "source", "medium",
        "campaign", "content", "name", "value", "version", "ver", "rev", "hash", "key", "token", "session",
        "client", "callback", "cache", "ts", "time", "timestamp", "rand", "random", "mobile", "desktop", "amp",
        "video", "videos", "player", "embed", "public", "lib", "libs", "dist", "build", "bundle", "main",
        "vendor", "common", "core", "file", "files", "upload", "uploads", "download", "wp", "includes",
        "plugins", "themes", "news", "article", "articles", "story", "stories", "post", "posts",
    };
    return words.count(word);
}

// The words a URL filter of PatternToFilter's holds whole, lower case:
// runs of letters, digits and '%' (the words of an address, as the engine
// splits it) with something that is none of them on each side (another
// character, a separator, the host anchor before or the end of the
// address after), so that any address it matches has the word as one of
// its own. None when the filter is a regular expression or anchored other
// than at the host.
static std::vector<std::string> FilterWords(std::string_view filter)
{
    enum class Kind { Literal, Boundary, Any };
    struct Atom {
        Kind kind;
        char character;
    };
    std::vector<Atom> atoms;
    size_t i = 0;
    if (StartsWith(filter, kHostAnchor)) {
        atoms.push_back({ Kind::Boundary, 0 });
        i = kHostAnchor.size();
    }
    while (i < filter.size()) {
        if (filter.substr(i, kSeparator.size()) == kSeparator) {
            atoms.push_back({ Kind::Boundary, 0 });
            i += kSeparator.size();
            continue;
        }
        if (filter.substr(i, 2) == ".*") {
            atoms.push_back({ Kind::Any, 0 });
            i += 2;
            continue;
        }
        const char c = filter[i];
        if (c == '\\' && i + 1 < filter.size()) {
            atoms.push_back({ Kind::Literal, filter[i + 1] });
            i += 2;
            continue;
        }
        if (c == '$' && i + 1 == filter.size()) {
            atoms.push_back({ Kind::Boundary, 0 });
            ++i;
            continue;
        }
        if (std::string_view("[]()|?+{}.^$*").find(c) != std::string_view::npos)
            return { };
        atoms.push_back({ Kind::Literal, c });
        ++i;
    }
    auto wordCharacter = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '%';
    };
    auto bounds = [&](size_t index) {
        return index < atoms.size() && (atoms[index].kind == Kind::Boundary || (atoms[index].kind == Kind::Literal && !wordCharacter(atoms[index].character)));
    };
    std::vector<std::string> words;
    for (size_t start = 0; start < atoms.size();) {
        if (atoms[start].kind != Kind::Literal || !wordCharacter(atoms[start].character)) {
            ++start;
            continue;
        }
        size_t end = start;
        std::string word;
        for (; end < atoms.size() && atoms[end].kind == Kind::Literal && wordCharacter(atoms[end].character); ++end)
            word += char(std::tolower(static_cast<unsigned char>(atoms[end].character)));
        if (start && bounds(start - 1) && bounds(end))
            words.push_back(std::move(word));
        start = end;
    }
    return words;
}

std::string Converter::Trigger(const NetworkRule& rule, bool route) const
{
    // A rule for a host (||host/path, ||host^$script...) through the host
    // table: its address filters as "summit-h:" and the host's hash in
    // place of the scheme and host, which the engine runs a request
    // through when its host or a parent domain is the rule's.
    const Filter* filter = &rule.filter;
    Filter routed;
    if (route && fOptions.hostTable && !rule.filter.routeHost.empty()) {
        const std::string_view prefix = std::string_view(rule.filter.urlFilter).substr(0, rule.filter.hostEnd);
        bool same = rule.filter.urlFilter.size() > rule.filter.hostEnd;
        for (const auto& alternative : rule.filter.alternatives)
            same = same && alternative.size() > rule.filter.hostEnd && StartsWith(alternative, prefix);
        if (same) {
            const uint64_t hash = HostTableHash(rule.filter.routeHost);
            const std::string head = "^summit-h:" + HostTableHex(hash);
            routed.urlFilter = head + rule.filter.urlFilter.substr(rule.filter.hostEnd);
            for (const auto& alternative : rule.filter.alternatives)
                routed.alternatives.push_back(head + alternative.substr(rule.filter.hostEnd));
            filter = &routed;
            fRouted.push_back(hash);
        }
    }
    // Otherwise one that holds a word of the address whole (FilterWords),
    // through the table by that word: "~t:", the word's hash and ':' before
    // the address, which the engine runs a request through for each word of
    // its address in the table. Every alternative has to hold the word.
    if (filter == &rule.filter && route && fOptions.hostTable && fOptions.tokenTable
        && (!StartsWith(rule.filter.urlFilter, "^") || StartsWith(rule.filter.urlFilter, kHostAnchor))) {
        std::vector<std::string> words = FilterWords(rule.filter.urlFilter);
        for (const auto& alternative : rule.filter.alternatives) {
            const std::vector<std::string> others = FilterWords(alternative);
            std::erase_if(words, [&](const std::string& word) { return std::find(others.begin(), others.end(), word) == others.end(); });
        }
        const std::string* longest = nullptr;
        for (const auto& word : words) {
            if (word.size() >= 2 && !CommonAddressWord(word) && (!longest || word.size() > longest->size()))
                longest = &word;
        }
        if (longest) {
            const uint64_t hash = HostTableHash(*longest);
            const std::string head = "^~t:" + HostTableHex(hash) + ":";
            auto routedFilter = [&](const std::string& urlFilter) {
                return StartsWith(urlFilter, "^") ? head + urlFilter.substr(1) : head + ".*" + urlFilter;
            };
            routed.urlFilter = routedFilter(rule.filter.urlFilter);
            for (const auto& alternative : rule.filter.alternatives)
                routed.alternatives.push_back(routedFilter(alternative));
            filter = &routed;
            fTokens.push_back(hash);
        }
    }
    std::string out = "{\"url-filter\":";
    AppendJSONString(out, filter->urlFilter);
    if (!filter->alternatives.empty()) {
        out += ",\"url-filter-alternatives\":";
        AppendJSONList(out, filter->alternatives);
    }
    if (rule.matchCase)
        out += ",\"url-filter-is-case-sensitive\":true";
    std::vector<std::string> types;
    uint32_t remaining = rule.types;
    if ((remaining & kRaw) == kRaw) {
        types.emplace_back("raw");
        remaining &= ~kRaw;
    }
    static constexpr std::pair<uint32_t, const char*> names[] = {
        { Script, "script" }, { Image, "image" }, { StyleSheet, "style-sheet" }, { Font, "font" },
        { Media, "media" }, { Fetch, "fetch" }, { ChildDocument, "child-document" }, { WebSocket, "websocket" },
        { Ping, "ping" }, { Other, "other" }, { Popup, "popup" }, { SVGDocument, "svg-document" },
        { TopDocument, "top-document" },
    };
    for (auto [bit, name] : names) {
        if (remaining & bit)
            types.emplace_back(name);
    }
    out += ",\"resource-type\":";
    AppendJSONList(out, types);
    if (rule.thirdParty)
        out += *rule.thirdParty ? ",\"load-type\":[\"third-party\"]" : ",\"load-type\":[\"first-party\"]";
    if (!rule.domains.include.empty()) {
        out += ",\"if-domain\":";
        AppendJSONList(out, rule.domains.include);
    } else if (!rule.domains.exclude.empty()) {
        out += ",\"unless-domain\":";
        AppendJSONList(out, rule.domains.exclude);
    } else if (rule.exceptFeeds) {
        // The reader already requires Play. Only this built-in rule
        // defers to it. Custom filters still apply to the player.
        out += R"(,"unless-top-url":["^summit:feeds$","^summit-page:///feeds\\.html$"])";
    }
    out += '}';
    return out;
}

// The request types a stand-in can answer: a rule without types gets
// those of its resource.
uint32_t TypesForMime(std::string_view mime)
{
    if (StartsWith(mime, "application/javascript") || StartsWith(mime, "text/javascript"))
        return Script;
    if (StartsWith(mime, "image/"))
        return Image;
    if (StartsWith(mime, "audio/") || StartsWith(mime, "video/"))
        return Media;
    if (StartsWith(mime, "text/html"))
        return ChildDocument;
    if (StartsWith(mime, "text/css"))
        return StyleSheet;
    return Fetch | Other;
}

void Converter::AddNetwork(std::string_view line)
{
    if (!fBadfilters.empty() && fBadfilters.count(BadfilterKey(line))) {
        ++fStats.badfiltered;
        return;
    }
    NetworkRule rule;
    rule.exceptFeeds = fEmbedsList && line == kYouTubePlayerRule;
    if (StartsWith(line, "@@")) {
        rule.exception = true;
        line.remove_prefix(2);
    }
    std::string_view pattern = line, options;
    // The options follow the last '$', except inside a regular expression.
    // A pattern is a regular expression when it starts and ends with '/'.
    const size_t regexEnd = pattern.size() > 1 && pattern.front() == '/' ? pattern.rfind("/$") : std::string_view::npos;
    if (pattern.size() > 2 && pattern.front() == '/' && pattern.back() == '/') {
        // /regex/ without options.
    } else if (regexEnd != std::string_view::npos && regexEnd > 0) {
        options = pattern.substr(regexEnd + 2);
        pattern = pattern.substr(0, regexEnd + 1);
    } else if (const size_t dollar = pattern.rfind('$'); dollar != std::string_view::npos) {
        options = pattern.substr(dollar + 1);
        pattern = pattern.substr(0, dollar);
    }
    if (options.find("badfilter") != std::string_view::npos) {
        ++fStats.badfiltered;
        return;
    }
    if (!ParseOptions(options, rule))
        return;
    std::string kind;
    if (!PatternToFilter(pattern, rule.filter, kind)) {
        if (kind == "invalid")
            Invalid();
        else
            Unsupported(kind);
        return;
    }
    if (rule.domains.lostInclude)
        ++fStats.unsupportedKinds["domain-entry"];
    if (!rule.domains.include.empty() && !rule.domains.exclude.empty())
        ++fStats.unsupportedKinds["domain-exclusion"];

    if (rule.csp) {
        // A Content-Security-Policy header for the documents it matches,
        // in a list of its own (summit-csp).
        if (fOptions.systemWebKit || rule.page || rule.hidePage || rule.genericHidePage || rule.genericBlockPage || !rule.redirect.empty()) {
            Unsupported("csp");
            return;
        }
        rule.types = ChildDocument | TopDocument;
        std::string trigger = Trigger(rule);
        // WebKit's "document": the page and its frames.
        if (const size_t at = trigger.find("\"resource-type\":"); at != std::string::npos) {
            const size_t end = trigger.find(']', at);
            trigger.replace(at, end + 1 - at, "\"resource-type\":[\"document\"]");
        }
        std::string json = "{\"trigger\":" + trigger + ",\"action\":";
        if (rule.exception)
            json += "{\"type\":\"ignore-previous-rules\"}}";
        else {
            json += "{\"type\":\"modify-headers\",\"priority\":1,\"response-headers\":[{\"operation\":\"append\",\"header\":\"Content-Security-Policy\",\"value\":";
            AppendJSONString(json, *rule.csp);
            json += "}]}}";
        }
        if (!fSeen.insert(std::hash<std::string> { }(json)).second) {
            ++fStats.duplicates;
            return;
        }
        ++fStats.csp;
        (rule.exception ? fCspExceptions : fCsp).push_back(std::move(json));
        return;
    }

    const bool block = !rule.exception;
    if (block && rule.thirdParty == false)
        fLastOtherLevel = true; // for WhyNotApplied(): Standard spares them
    // A block of the whole address space (*, $third-party and no site) would
    // block every third-party request of every page.
    if (block && rule.filter.urlFilter == ".*" && rule.domains.include.empty() && rule.types != Popup) {
        Unsupported("everything");
        return;
    }

    if (rule.page || rule.hidePage || rule.genericHidePage || rule.genericBlockPage) {
        // @@||example.com^$document: no filtering on example.com's pages.
        std::string trigger = "{\"url-filter\":\".*\"";
        if (!rule.filter.hostOnly.empty()) {
            if (auto entry = DomainEntry(rule.filter.hostOnly)) {
                trigger += ",\"if-domain\":";
                AppendJSONList(trigger, { *entry });
            } else {
                Unsupported("page-exception");
                return;
            }
        } else if (rule.filter.urlFilter != ".*") {
            std::vector<std::string> urls { rule.filter.urlFilter };
            urls.insert(urls.end(), rule.filter.alternatives.begin(), rule.filter.alternatives.end());
            trigger += ",\"if-top-url\":";
            AppendJSONList(trigger, urls);
        } else if (!rule.domains.include.empty()) {
            trigger += ",\"if-domain\":";
            AppendJSONList(trigger, rule.domains.include);
        } else {
            Unsupported("page-exception");
            return;
        }
        trigger += '}';
        std::string json = "{\"trigger\":" + trigger + ",\"action\":{\"type\":\"ignore-previous-rules\"}}";
        const std::string kinds = std::string(rule.page ? "d" : "") + (rule.hidePage ? "e" : "") + (rule.genericHidePage ? "h" : "")
            + (rule.genericBlockPage ? "b" : "");
        if (!fSeen.insert(std::hash<std::string> { }(kinds + json)).second) {
            ++fStats.duplicates;
            return;
        }
        ++fStats.pageExceptions;
        if (rule.page)
            fPageExceptions.push_back(json);
        if (rule.genericBlockPage)
            fGenericBlockPageExceptions.push_back(json);
        if (rule.genericHidePage)
            fGenericHidePageExceptions.push_back(json);
        if (rule.page || rule.hidePage)
            fHidePageExceptions.push_back(std::move(json));
        return;
    }

    if (fOptions.systemWebKit) {
        if (rule.noRedirect)
            return; // No stand-ins to cancel.
        if (!rule.exception && fOptions.level == Level::Standard) {
            if (rule.thirdParty == false)
                return;
            rule.thirdParty = true;
        }
    }
    if (rule.noRedirect) {
        // Cancels what came before (stand-ins and blocks) for these
        // requests, then blocks them again: after the stand-ins.
        const std::string trigger = Trigger(rule, true);
        if (!fSeen.insert(std::hash<std::string> { }("no-redirect" + trigger)).second) {
            ++fStats.duplicates;
            return;
        }
        ++fStats.exceptions;
        fNoRedirects.push_back("{\"trigger\":" + trigger + ",\"action\":{\"type\":\"ignore-previous-rules\"}}");
        fNoRedirects.push_back("{\"trigger\":" + trigger + ",\"action\":{\"type\":\"block\"}}");
        return;
    }
    if (rule.exception) {
        std::string json = "{\"trigger\":" + Trigger(rule, true) + ",\"action\":{\"type\":\"ignore-previous-rules\"}}";
        if (!fSeen.insert(std::hash<std::string> { }(json)).second) {
            ++fStats.duplicates;
            return;
        }
        ++fStats.exceptions;
        fExceptions.push_back(std::move(json));
        return;
    }

    // A plain host block (||host^, alone or $third-party): into the host
    // table, when its trigger is exactly that of such a rule. The engine
    // runs the table's own block rules, which have that trigger, for a
    // request whose host is in the table, so the list's exceptions and the
    // request's type and party apply to it as to the rule.
    if (fOptions.hostTable && rule.redirect.empty() && !rule.important && !rule.filter.hostOnly.empty() && !pattern.empty()
        && pattern.back() == '^' && (!rule.thirdParty || *rule.thirdParty)
        && std::all_of(rule.filter.hostOnly.begin(), rule.filter.hostOnly.end(), [](char c) {
               return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
           })) {
        NetworkRule plain;
        plain.types = kDefaultTypes;
        plain.thirdParty = rule.thirdParty;
        plain.filter = rule.filter;
        if (Trigger(plain) == Trigger(rule)) {
            if (!fSeen.insert(std::hash<std::string> { }((rule.thirdParty ? "summit-hosts:3:" : "summit-hosts:a:") + rule.filter.hostOnly)).second) {
                ++fStats.duplicates;
                return;
            }
            (rule.thirdParty ? fTable3p : fTableAny).push_back(HostTableHash(rule.filter.hostOnly));
            ++fStats.blocks;
            return;
        }
    }

    std::vector<std::pair<uint32_t, std::string>> actions;
    if (rule.redirect.empty())
        actions.emplace_back(rule.types, "{\"type\":\"block\"}");
    else {
        const auto& stand = fOptions.resources->redirects.at(rule.redirect);
        if (!rule.explicitTypes)
            rule.types = stand.mime.empty() ? (Script | StyleSheet | Fetch | Other | ChildDocument) : TypesForMime(stand.mime);
        auto redirect = [&](uint32_t types, std::string_view mime) {
            std::string action = "{\"type\":\"redirect\",\"redirect\":{\"url\":";
            AppendJSONString(action, "data:" + std::string(mime) + ";base64," + stand.base64 + (rule.redirectRule ? "#summit-redirect-rule" : ""));
            action += "}}";
            actions.emplace_back(types, std::move(action));
        };
        if (!stand.mime.empty())
            redirect(rule.types, stand.mime);
        else {
            // An empty stand-in has the type of what it stands in for: a
            // script that loads, an empty frame (emptyMimeByType).
            static constexpr std::pair<uint32_t, std::string_view> mimes[] = {
                { Script, "text/javascript" }, { StyleSheet, "text/css" }, { ChildDocument, "text/html" },
            };
            uint32_t rest = rule.types;
            for (auto [type, mime] : mimes) {
                if (rest & type)
                    redirect(type, mime);
                rest &= ~type;
            }
            if (rest)
                redirect(rest, "text/plain");
        }
    }
    bool any = false;
    const uint32_t types = rule.types;
    for (auto& [actionTypes, action] : actions) {
        rule.types = actionTypes;
        std::string json = "{\"trigger\":" + Trigger(rule, true) + ",\"action\":" + action + "}";
        if (!fSeen.insert(std::hash<std::string> { }(json)).second)
            continue;
        any = true;
        (!rule.redirect.empty() ? fBlocks.redirects : rule.important ? fBlocks.important : rule.domains.include.empty() ? fBlocks.generic : fBlocks.site)
            .push_back(std::move(json));
    }
    rule.types = types;
    if (!any) {
        ++fStats.duplicates;
        return;
    }
    ++(rule.redirect.empty() ? fStats.blocks : fStats.redirects);
}

void Converter::AddScriptlet(std::string_view domains, std::string_view call, bool exception)
{
    // "name, arg1, arg2" (without the +js( and the closing parenthesis).
    const Resources* resources = fOptions.resources;
    std::vector<std::string> arguments = ScriptletArguments(call);
    const Hosts hosts = ParseHosts(domains);
    if (exception) {
        if (arguments.empty() || (arguments.size() == 1 && arguments[0].empty())) {
            // #@#+js(): no scriptlets on these sites.
            if (hosts.include.empty())
                fNoScriptletsAnywhere = true;
            for (const auto& host : hosts.include)
                fNoScriptlets.insert(host.name + (host.entity ? ".*" : ""));
            return;
        }
        const std::string name = resources ? resources->ScriptletName(arguments[0]) : arguments[0];
        std::string key = name.empty() ? arguments[0] : name;
        for (size_t i = 1; i < arguments.size(); ++i)
            key += kUnit + arguments[i];
        auto& sites = fScriptletUnhide[key];
        if (hosts.include.empty())
            sites.insert("");
        for (const auto& host : hosts.include)
            sites.insert(host.name + (host.entity ? ".*" : ""));
        return;
    }
    if (!resources || resources->scriptlets.empty()) {
        Unsupported("scriptlet");
        return;
    }
    if (arguments.empty() || arguments[0].empty()) {
        Invalid();
        return;
    }
    const std::string name = resources->ScriptletName(arguments[0]);
    if (name.empty()) {
        Unsupported("scriptlet-unknown");
        return;
    }
    const auto& scriptlet = resources->scriptlets.at(name);
    if (scriptlet.trusted && !fTrusted) {
        // uBlock Origin keeps these for its own lists.
        Unsupported("scriptlet-trust");
        return;
    }
    if (hosts.lostInclude && hosts.include.empty()) {
        Unsupported("domain-entity");
        return;
    }
    if (hosts.include.empty()) {
        // Generic scriptlets are not allowed by uBlock Origin either.
        Unsupported("scriptlet-generic");
        return;
    }
    Injection injection { Injection::Scriptlet, name, name, hosts };
    for (size_t i = 1; i < arguments.size(); ++i) {
        injection.key += kUnit + arguments[i];
        injection.body += kUnit + arguments[i];
    }
    fInjections.push_back(std::move(injection));
}

void Converter::AddProcedural(std::string_view domains, std::string_view selector, bool exception)
{
    const Hosts hosts = ParseHosts(domains);
    if (exception) {
        auto& sites = fUnhide[std::string(selector)];
        if (hosts.include.empty())
            sites.insert("");
        for (const auto& host : hosts.include)
            sites.insert("*" + host.name);
        return;
    }
    if (hosts.lostInclude && hosts.include.empty()) {
        Unsupported("domain-entity");
        return;
    }
    if (selector.size() > kMaxSelector) {
        Invalid();
        return;
    }
    if (fOptions.systemWebKit) {
        Unsupported("procedural");
        return;
    }
    if (auto style = PlainStyle(selector)) {
        fInjections.push_back({ Injection::Style, std::string(selector), style->first + kUnit + style->second, hosts });
        return;
    }
    if (!fOptions.resources || fOptions.resources->procedural.empty()) {
        Unsupported("procedural");
        return;
    }
    if (selector.find_first_of("\r\n") != std::string_view::npos) {
        Invalid();
        return;
    }
    if (const size_t style = selector.rfind(":style("); style != std::string_view::npos) {
        // The same check as for plain :style(): nothing that loads.
        if (!EndsWith(selector, ")") || !SafeDeclarations(Trim(selector.substr(style + 7, selector.size() - style - 8)))) {
            Invalid();
            return;
        }
    }
    fInjections.push_back({ Injection::Procedural, std::string(selector), std::string(selector), hosts });
}

void Converter::AddCosmetic(std::string_view line, size_t at, const CosmeticKind& kind)
{
    const std::string_view domains = line.substr(0, at);
    switch (kind.kind) {
    case CosmeticKind::Scriptlet: {
        const bool exception = kind.separator == "#@#+js(";
        std::string_view call = line.substr(at + kind.separator.size());
        if (!EndsWith(call, ")")) {
            Invalid();
            return;
        }
        call.remove_suffix(1);
        AddScriptlet(domains, call, exception);
        return;
    }
    case CosmeticKind::Html:
        Unsupported("html");
        return;
    case CosmeticKind::Unsupported:
        Unsupported("procedural");
        return;
    case CosmeticKind::Procedural: // #?#: procedural or not, as ##
    case CosmeticKind::Hide:
    case CosmeticKind::Unhide:
        break;
    }
    const std::string_view selector = Trim(line.substr(at + kind.separator.size()));
    if (selector.empty() || selector.size() > kMaxSelector || selector.front() == '+' || selector.front() == '^') {
        Invalid();
        return;
    }
    if (ProceduralSelector(selector)) {
        AddProcedural(domains, selector, kind.kind == CosmeticKind::Unhide);
        return;
    }
    if (BraceOutsideQuotes(selector)) {
        Invalid();
        return;
    }
    const Domains parsed = ParseDomains(domains, ',');
    std::string key(selector);
    if (kind.kind == CosmeticKind::Unhide) {
        auto& sites = fUnhide[key];
        if (parsed.include.empty() && !parsed.lostInclude)
            sites.insert("");
        sites.insert(parsed.include.begin(), parsed.include.end());
        return;
    }
    std::set<std::string> entities;
    if (parsed.lostInclude) {
        for (const auto& host : ParseHosts(domains).include) {
            if (host.entity)
                entities.insert(host.name);
        }
        if (parsed.include.empty() && entities.empty()) {
            Unsupported("domain-entity");
            return;
        }
    }
    auto [entry, inserted] = fHiding.try_emplace(key);
    if (inserted)
        fSelectors.push_back(key);
    else
        ++fStats.duplicates;
    HidingRule& rule = entry->second;
    rule.entities.insert(entities.begin(), entities.end());
    if (parsed.include.empty() && !entities.empty())
        return;
    if (parsed.include.empty()) {
        // Generic, maybe with sites it is not for ("~example.com##.ad").
        rule.generic = true;
        if (parsed.exclude.empty())
            rule.everywhere = true;
        rule.exclude.insert(parsed.exclude.begin(), parsed.exclude.end());
        return;
    }
    rule.include.insert(parsed.include.begin(), parsed.include.end());
    if (!parsed.exclude.empty())
        ++fStats.unsupportedKinds["domain-exclusion"];
}

void Converter::Emit(std::vector<Injection>& injections, RuleTexts& specific, RuleTexts& generic,
    std::vector<uint64_t>& routed)
{
    for (auto& injection : injections) {
        std::set<std::string> exclude = injection.hosts.exclude;
        if (injection.kind == Injection::Scriptlet) {
            if (fNoScriptletsAnywhere)
                continue;
            exclude.insert(fNoScriptlets.begin(), fNoScriptlets.end());
            if (auto found = fScriptletUnhide.find(injection.key); found != fScriptletUnhide.end()) {
                if (found->second.count(""))
                    continue;
                exclude.insert(found->second.begin(), found->second.end());
            }
        } else if (auto found = fUnhide.find(injection.key); found != fUnhide.end()) {
            if (found->second.count(""))
                continue;
            for (const auto& site : found->second)
                exclude.insert(site.substr(1));
        }
        std::vector<std::string> filters;
        for (const auto& host : injection.hosts.include) {
            if (!exclude.count(host.name + (host.entity ? ".*" : "")))
                filters.push_back(SiteFilter(host, routed));
        }
        // Only the exclusions inside the sites it is for matter.
        if (!injection.hosts.include.empty()) {
            for (auto it = exclude.begin(); it != exclude.end();) {
                const std::string_view excluded = *it;
                const bool inside = std::any_of(injection.hosts.include.begin(), injection.hosts.include.end(), [&](const Host& host) {
                    if (host.entity)
                        return StartsWith(excluded, host.name + ".") || excluded.find("." + host.name + ".") != std::string_view::npos;
                    return HostInSite(excluded, host.name);
                });
                it = inside ? std::next(it) : exclude.erase(it);
            }
        }
        if (filters.empty() && !injection.hosts.include.empty())
            continue;
        std::string payload = injection.kind == Injection::Scriptlet ? "summit:js:" : injection.kind == Injection::Style ? "summit:css:" : "summit:proc:";
        bool first = true;
        for (const auto& host : exclude) {
            payload += first ? "" : ",";
            payload += host;
            first = false;
        }
        payload += kRecord;
        payload += injection.body;
        std::string json = "{\"trigger\":{\"url-filter\":";
        AppendJSONString(json, filters.empty() ? std::string(".*") : filters.front());
        if (filters.size() > 1) {
            json += ",\"url-filter-alternatives\":";
            AppendJSONList(json, std::vector<std::string>(filters.begin() + 1, filters.end()));
        }
        json += ",\"resource-type\":[\"document\"]},\"action\":{\"type\":\"notify\",\"notification\":";
        AppendJSONString(json, payload);
        json += "}}";
        if (!fSeen.insert(std::hash<std::string> { }(json)).second) {
            ++fStats.duplicates;
            continue;
        }
        switch (injection.kind) {
        case Injection::Scriptlet:
            ++fStats.scriptlets;
            fUsedScriptlets.insert(injection.body.substr(0, injection.body.find(kUnit)));
            break;
        case Injection::Procedural:
            ++fStats.procedural;
            fUsesProcedural = true;
            break;
        case Injection::Style:
            ++fStats.styles;
            break;
        }
        (filters.empty() ? generic : specific).push_back(std::move(json));
    }
    injections.clear();
}

std::string Converter::SiteFilter(const Host& host, std::vector<uint64_t>& routed) const
{
    if (!fOptions.hostTable)
        return HostFilter(host);
    const uint64_t hash = HostTableHash(host.entity ? host.name + ".*" : host.name);
    routed.push_back(hash);
    return "^summit-h:" + HostTableHex(hash) + "[/:]";
}

// The scriptlets the rules use (with what they need) and the procedural
// engine, as the payload of the list's "summit:library:" rule.
std::string Converter::Library(const std::string& genericMap) const
{
    if (!fOptions.resources)
        return { };
    const bool generic = !genericMap.empty() && !fOptions.resources->generic.empty();
    if (fUsedScriptlets.empty() && !fUsesProcedural && !generic)
        return { };
    const Resources& resources = *fOptions.resources;
    std::string json = "{\"prelude\":";
    AppendJSONString(json, fUsedScriptlets.empty() ? std::string() : resources.prelude);
    json += ",\"scriptlets\":{";
    std::set<std::string> names;
    for (const auto& name : fUsedScriptlets) {
        names.insert(name);
        if (auto found = resources.scriptlets.find(name); found != resources.scriptlets.end())
            names.insert(found->second.deps.begin(), found->second.deps.end());
    }
    bool first = true;
    for (const auto& name : names) {
        const auto found = resources.scriptlets.find(name);
        if (found == resources.scriptlets.end())
            continue;
        const auto& scriptlet = found->second;
        if (!first)
            json += ',';
        first = false;
        AppendJSONString(json, name);
        json += ":{\"fn\":";
        AppendJSONString(json, scriptlet.fn);
        json += ",\"world\":";
        AppendJSONString(json, scriptlet.world.empty() ? std::string("MAIN") : scriptlet.world);
        json += ",\"deps\":";
        AppendJSONList(json, scriptlet.deps);
        if (scriptlet.priority)
            json += ",\"priority\":" + std::to_string(scriptlet.priority);
        json += ",\"source\":";
        AppendJSONString(json, scriptlet.source);
        json += '}';
    }
    json += "},\"procedural\":";
    AppendJSONString(json, fUsesProcedural ? resources.procedural : std::string());
    json += ",\"generic\":";
    AppendJSONString(json, generic ? resources.generic : std::string());
    json += ",\"genericMap\":";
    AppendJSONString(json, generic ? genericMap : std::string());
    json += '}';
    // The list's first rule, which matches nothing: the engine reads its
    // action (the first one compiled) once per compiled list, instead of
    // copying a large text for every load it would match.
    std::string rule = "{\"trigger\":{\"url-filter\":\"^summit-library:\"},\"action\":{\"type\":\"notify\",\"notification\":";
    AppendJSONString(rule, "summit:library:" + json);
    rule += "}}";
    return rule;
}

// The class or id a generic selector starts with (".ad-banner" in
// ".ad-banner > iframe"), with its dot or hash; empty when it starts
// otherwise or with an escape. Standard looks generic selectors up by the
// classes and ids a page has, as Brave does.
std::string_view LeadingToken(std::string_view selector)
{
    if (selector.size() < 2 || (selector[0] != '.' && selector[0] != '#'))
        return { };
    size_t end = 1;
    while (end < selector.size()) {
        const unsigned char c = selector[end];
        if (!(std::isalnum(c) || c == '_' || c == '-'))
            break;
        ++end;
    }
    if (end == 1 || (end < selector.size() && (selector[end] == '\\' || static_cast<unsigned char>(selector[end]) >= 0x80)))
        return { };
    if (std::isdigit(static_cast<unsigned char>(selector[1])) || (selector[1] == '-' && end > 2 && std::isdigit(static_cast<unsigned char>(selector[2]))))
        return { };
    return selector.substr(0, end);
}

Converted Converter::Finish(bool keepAlone)
{
    Converted result;
    // Each list goes to the caller as soon as it is written, and what it was
    // made of goes too: the rules and the lists' texts are hundreds of
    // megabytes each with many lists (#979).
    auto written = [this](const std::string& suffix, RuleList& list) {
        if (fWritten && list.rules)
            fWritten(suffix, list);
    };
    // Element hiding. Generic rules on every site come first: WebKit
    // compiles those that apply on every site into one style sheet shared
    // by every page. Then those with sites, then the page exceptions, which
    // stop all of them.
    //
    // Generic rules that start with a class or an id are Brave's "first-
    // party element rule" at Standard: a "summit:generic:" payload the web
    // process looks the page's classes and ids up in, hiding what they match
    // only when it is another site's content (resources/content-blocker/
    // generic.js); at Aggressive, whoever's content it is (the engine's
    // SummitDocumentRequests::add). Without Options::aggressiveByLookup the
    // aggressive list hides them by rule instead.
    RuleTexts universal, genericExcept, specific, keyedUniversal, keyedExcept;
    // The sites of the hiding list's rules through its host table (SiteFilter).
    std::vector<uint64_t> routedSites;
    // Rules for sites with ".*"; past half the room the sites themselves are
    // the filter, as for entities, which costs a page of another site nothing.
    size_t siteRulesEverywhere = 0;
    std::unordered_map<std::string, size_t> routedRules; // by site
    std::string keyed;
    size_t keyedCount = 0;
    for (const auto& selector : fSelectors) {
        // It goes with its turn.
        const auto node = fHiding.extract(selector);
        const HidingRule& rule = node.mapped();
        std::set<std::string> unhidden;
        if (auto found = fUnhide.find(selector); found != fUnhide.end()) {
            if (found->second.count(""))
                continue;
            unhidden = found->second;
        }
        auto unhiddenOn = [&](const std::string& entry) {
            // Entries are "*example.com"; an exception for example.com
            // also covers its subdomains.
            for (const auto& site : unhidden) {
                if (HostInSite(std::string_view(entry).substr(1), std::string_view(site).substr(1)))
                    return true;
            }
            return false;
        };
        std::string action = ",\"action\":{\"type\":\"css-display-none\",\"selector\":";
        AppendJSONString(action, selector);
        action += "}}";
        if (rule.generic) {
            std::set<std::string> exclude;
            if (!rule.everywhere)
                exclude = rule.exclude;
            exclude.insert(unhidden.begin(), unhidden.end());
            const bool hideAll = fOptions.systemWebKit && (fOptions.genericHiding || fOptions.level == Level::Aggressive);
            const std::string_view token = hideAll ? std::string_view() : LeadingToken(selector);
            auto& sameEverywhere = token.empty() ? universal : keyedUniversal;
            auto& someSites = token.empty() ? genericExcept : keyedExcept;
            // Class and id selectors are only looked up (the "summit:generic"
            // rule), whose matches Aggressive and a list whose point is
            // generic hiding hide whoever's content they are: as style rules,
            // the cookie notice list's 15 000 made every new style resolver
            // of a page (a style sheet added or removed) a few milliseconds
            // slower (#337), and Aggressive's 13 000 cost the POCO three
            // times Standard's style work.
            if (token.empty() || (!fOptions.systemWebKit && !fOptions.genericHiding && !fOptions.aggressiveByLookup)) {
                if (exclude.empty())
                    sameEverywhere.push_back("{\"trigger\":{\"url-filter\":\".*\"}" + action);
                else {
                    std::string trigger = "{\"trigger\":{\"url-filter\":\".*\",\"unless-domain\":";
                    AppendJSONList(trigger, std::vector<std::string>(exclude.begin(), exclude.end()));
                    someSites.push_back(trigger + "}" + action);
                }
            }
            if (!fOptions.systemWebKit && !token.empty()) {
                if (!keyed.empty())
                    keyed += '\n';
                keyed += token;
                keyed += kUnit;
                keyed += selector;
                keyed += kUnit;
                bool first = true;
                for (const auto& site : exclude) {
                    keyed += first ? "" : ",";
                    keyed += std::string_view(site).substr(1);
                    first = false;
                }
                ++keyedCount;
            }
            ++fStats.hiding;
            if (rule.include.empty())
                continue;
        }
        if (!rule.entities.empty()) {
            std::vector<std::string> filters;
            for (const auto& entity : rule.entities)
                filters.push_back(SiteFilter({ entity, true }, routedSites));
            std::string trigger = "{\"trigger\":{\"url-filter\":";
            AppendJSONString(trigger, filters.front());
            if (filters.size() > 1) {
                trigger += ",\"url-filter-alternatives\":";
                AppendJSONList(trigger, std::vector<std::string>(filters.begin() + 1, filters.end()));
            }
            trigger += ",\"resource-type\":[\"document\"]}";
            specific.push_back(trigger + action);
            ++fStats.hiding;
        }
        std::vector<std::string> include;
        for (const auto& entry : rule.include) {
            if (!unhiddenOn(entry))
                include.push_back(entry);
        }
        if (include.empty())
            continue;
        std::string trigger = "{\"trigger\":{\"url-filter\":";
        const bool route = fOptions.hostTable && siteRulesEverywhere >= kMaxEverywhereRules / 2
            && std::none_of(include.begin(), include.end(), [&](const std::string& entry) {
                   const auto found = routedRules.find(entry);
                   return found != routedRules.end() && found->second >= kMaxEverywhereRules;
               });
        if (!route) {
            ++siteRulesEverywhere;
            trigger += "\".*\",\"resource-type\":[\"document\"],\"if-domain\":";
            AppendJSONList(trigger, include);
        } else {
            std::vector<std::string> filters;
            for (const auto& entry : include) {
                filters.push_back(SiteFilter({ entry.substr(1), false }, routedSites));
                ++routedRules[entry];
            }
            AppendJSONString(trigger, filters.front());
            if (filters.size() > 1) {
                trigger += ",\"url-filter-alternatives\":";
                AppendJSONList(trigger, std::vector<std::string>(filters.begin() + 1, filters.end()));
            }
            trigger += ",\"resource-type\":[\"document\"]";
        }
        specific.push_back(trigger + "}" + action);
        ++fStats.hiding;
    }
    std::exchange(fSelectors, std::vector<std::string>());
    std::exchange(fHiding, decltype(fHiding)());
    RuleTexts injections, genericInjections;
    Emit(fInjections, injections, genericInjections, routedSites);
    std::exchange(fSeen, decltype(fSeen)());
    RuleTexts library;
    if (std::string rule = Library(keyed); !rule.empty())
        library.push_back(std::move(rule));
    // Where the lookup runs: every document but those of $generichide and
    // other page exceptions, which cancel this rule. Standard's (first-
    // party rule) at Standard only; that of a list whose point is generic
    // hiding at every level ("summit:generic-always").
    RuleTexts generic;
    if (!keyed.empty())
        generic.push_back(std::string("{\"trigger\":{\"url-filter\":\".*\",\"resource-type\":[\"document\"]},\"action\":{\"type\":\"notify\",\"notification\":\"")
            + (fOptions.genericHiding ? "summit:generic-always" : "summit:generic") + "\"}}");

    // A run of rules of one kind: rules[begin, end).
    struct Run {
        const RuleTexts* rules;
        size_t begin = 0, end = std::string::npos;
    };
    auto assemble = [this](RuleList& list, std::initializer_list<Run> runs) {
        size_t size = 2, total = 0, everywhere = 0, drop = 0, dropEverywhere = 0;
        const auto isEverywhere = [](std::string_view rule) { return StartsWith(rule, "{\"trigger\":{\"url-filter\":\".*\""); };
        const auto hides = [](std::string_view rule) { return rule.find("\"type\":\"css-display-none\"") != std::string_view::npos; };
        for (const auto& run : runs) {
            for (size_t i = run.begin; i < std::min(run.end, run.rules->size()); ++i) {
                ++total;
                everywhere += isEverywhere((*run.rules)[i]);
            }
        }
        // Too many: hiding rules are left out, never the exceptions, which are
        // the last.
        dropEverywhere = everywhere > kMaxEverywhereRules ? everywhere - kMaxEverywhereRules : 0;
        drop = total > kMaxRules + dropEverywhere ? total - kMaxRules - dropEverywhere : 0;
        for (const auto& run : runs) {
            for (size_t i = run.begin; i < std::min(run.end, run.rules->size()); ++i)
                size += (*run.rules)[i].size() + 2;
        }
        list.json.reserve(size);
        list.json = "[";
        for (const auto& run : runs) {
            for (size_t i = run.begin; i < std::min(run.end, run.rules->size()); ++i) {
                if (list.rules == kMaxRules)
                    break;
                if ((drop || dropEverywhere) && hides((*run.rules)[i])) {
                    if (size_t& left = dropEverywhere && isEverywhere((*run.rules)[i]) ? dropEverywhere : drop) {
                        --left;
                        ++fStats.unsupported;
                        ++fStats.unsupportedKinds["too-many"];
                        continue;
                    }
                }
                if (list.rules)
                    list.json += ",\n";
                list.json += (*run.rules)[i];
                ++list.rules;
            }
        }
        list.json += "]";
    };
    // Page exceptions come last so that they also stop $important blocks.
    // $genericblock exceptions cancel the blocks for any site before them,
    // not those for the site after them; $generichide ones likewise. An
    // exception only cancels rules of its own list: each part has them all.
    // Stand-ins and $important blocks are in the last part. Whether a
    // site's own requests are blocked (Aggressive) is the engine's choice
    // per page, not the list's.
    const bool anyNetwork = !fExceptions.empty() || !fPageExceptions.empty() || !fGenericBlockPageExceptions.empty() || !fNoRedirects.empty();
    const size_t count = fBlocks.generic.size() + fBlocks.site.size();
    // The host table and its two block rules start the first part: before
    // every exception, as the blocks for any site they stand for. The
    // first rule (so the list's first action) carries the table:
    // "summit:hosts:" then the hashes (16 hex digits each, sorted) for any
    // request, '|', those for third-party requests, '|', the hosts of the
    // routed rules (Trigger), '|', the words of the rules routed by a word
    // (Options::tokenTable). A request whose host or a parent domain is
    // in the first two is run through the list as "summit-hosts:a" or
    // "summit-hosts:3", which only those block rules match; one whose host
    // or a parent domain has routed rules, as "summit-h:" and that host's
    // hash, then the address after the host; and for each word of its
    // address with routed rules, as "~t:", the word's hash, ':' and the
    // address. Later parts have the routed hosts and words alone: every
    // part has the exceptions.
    RuleTexts table, laterTable;
    size_t tableHosts = 0;
    auto hexList = [](std::vector<uint64_t>& hashes) {
        std::sort(hashes.begin(), hashes.end());
        hashes.erase(std::unique(hashes.begin(), hashes.end()), hashes.end());
        std::string text;
        text.reserve(hashes.size() * 16);
        for (uint64_t hash : hashes)
            text += HostTableHex(hash);
        return text;
    };
    auto notify = [](const std::string& notification) {
        return "{\"trigger\":{\"url-filter\":\"^summit-hosts:table$\"},\"action\":{\"type\":\"notify\",\"notification\":\"summit:hosts:" + notification + "\"}}";
    };
    if (!fTableAny.empty() || !fTable3p.empty() || !fRouted.empty() || !fTokens.empty()) {
        const std::string any = hexList(fTableAny), thirdParty = hexList(fTable3p), routed = hexList(fRouted);
        const std::string tokens = fTokens.empty() ? std::string() : '|' + hexList(fTokens);
        tableHosts = fTableAny.size() + fTable3p.size();
        table.push_back(notify(any + '|' + thirdParty + '|' + routed + tokens));
        laterTable.push_back(notify("||" + routed + tokens));
        NetworkRule sentinel;
        sentinel.types = kDefaultTypes;
        sentinel.filter.urlFilter = "^summit-hosts:a";
        table.push_back("{\"trigger\":" + Trigger(sentinel) + ",\"action\":{\"type\":\"block\"}}");
        sentinel.thirdParty = true;
        sentinel.filter.urlFilter = "^summit-hosts:3";
        table.push_back("{\"trigger\":" + Trigger(sentinel) + ",\"action\":{\"type\":\"block\"}}");
    }
    if (count || !table.empty() || !fBlocks.important.empty() || !fBlocks.redirects.empty() || (keepAlone && anyNetwork)) {
        const size_t perPart = std::max<size_t>(fOptions.partBlocks, 1);
        const size_t partCount = std::max<size_t>((count + perPart - 1) / perPart, 1);
        const size_t genericCount = fBlocks.generic.size();
        for (size_t part = 0; part < partCount; ++part) {
            // This part's share of the blocks, generic ones first.
            const size_t first = part * count / partCount, last = (part + 1) * count / partCount;
            const bool final = part + 1 == partCount;
            RuleList list;
            if (!part)
                list.hosts = tableHosts;
            assemble(list, { { part ? &laterTable : &table }, { &fBlocks.generic, std::min(first, genericCount), std::min(last, genericCount) }, { &fGenericBlockPageExceptions },
                { &fBlocks.site, first > genericCount ? first - genericCount : 0, last > genericCount ? last - genericCount : 0 },
                { &fBlocks.redirects, 0, final ? std::string::npos : 0 }, { &fNoRedirects, 0, final ? std::string::npos : 0 }, { &fExceptions },
                { &fBlocks.important, 0, final ? std::string::npos : 0 }, { &fPageExceptions } });
            fBlocks.generic.Release(std::min(last, genericCount));
            written("network-" + std::to_string(part + 1), list);
            result.network.push_back(std::move(list));
        }
    }

    const bool anyHiding = !fHidePageExceptions.empty() || !fGenericHidePageExceptions.empty();
    if (fOptions.genericHiding) {
        // Lists whose point is generic hiding: all of it, by rule alone.
        for (size_t i = 0; i < genericInjections.size(); ++i)
            injections.push_back(genericInjections[i]);
        genericInjections = RuleTexts();
    }
    // The routed sites (SiteFilter), as the table of a later
    // network part ("summit:hosts:||" and the hashes), after the library,
    // which is the first rule.
    RuleTexts hidingTable;
    if (!routedSites.empty())
        hidingTable.push_back("{\"trigger\":{\"url-filter\":\"^summit-hosts:table$\"},\"action\":{\"type\":\"notify\",\"notification\":\"summit:hosts:||"
            + hexList(routedSites) + "\"}}");
    if (!library.empty() || !generic.empty() || !universal.empty() || !genericExcept.empty() || !specific.empty() || !injections.empty()
        || (keepAlone && anyHiding)) {
        assemble(result.hiding, { { &library }, { &hidingTable }, { &generic }, { &universal }, { &genericExcept }, { &fGenericHidePageExceptions }, { &specific },
            { &injections }, { &fHidePageExceptions } });
        written("hiding", result.hiding);
    }
    if (!keyedUniversal.empty() || !keyedExcept.empty() || !genericInjections.empty()) {
        // Generic procedural filters use the library too.
        RuleTexts genericLibrary;
        if (std::string rule = genericInjections.empty() ? std::string() : Library({ }); !rule.empty())
            genericLibrary.push_back(std::move(rule));
        assemble(result.aggressive, { { &genericLibrary }, { &keyedUniversal }, { &keyedExcept }, { &genericInjections },
            { &fGenericHidePageExceptions }, { &fHidePageExceptions } });
        written("aggressive", result.aggressive);
    }
    if (!fCsp.empty() || (keepAlone && !fCspExceptions.empty())) {
        assemble(result.csp, { { &fCsp }, { &fCspExceptions }, { &fPageExceptions } });
        written("csp", result.csp);
    }
    fStats.genericKeyed = keyedCount;
    result.stats = fStats;
    return result;
}

// FNV-1a. Continue from the host digest for rules with a path segment.
uint64_t HostDigest(std::string_view host, uint64_t hash = 1469598103934665603ull)
{
    for (unsigned char c : host) {
        hash ^= static_cast<unsigned char>(std::tolower(c));
        hash *= 1099511628211ull;
    }
    return hash;
}

// Matches an Adblock Plus pattern (*, ^, | and || anchors) against url.
bool GlobMatch(std::string_view pattern, std::string_view url, size_t p, size_t u, bool endAnchor)
{
    while (p < pattern.size()) {
        const char c = pattern[p];
        if (c == '*') {
            while (p < pattern.size() && pattern[p] == '*')
                ++p;
            if (p == pattern.size())
                return true;
            for (size_t at = u; at <= url.size(); ++at) {
                if (GlobMatch(pattern, url, p, at, endAnchor))
                    return true;
            }
            return false;
        }
        if (c == '^') {
            if (u == url.size()) {
                ++p;
                continue;
            }
            const unsigned char x = url[u];
            if (std::isalnum(x) || x == '_' || x == '-' || x == '.' || x == '%')
                return false;
            ++p;
            ++u;
            continue;
        }
        if (u == url.size() || std::tolower(static_cast<unsigned char>(c)) != std::tolower(static_cast<unsigned char>(url[u])))
            return false;
        ++p;
        ++u;
    }
    return !endAnchor || u == url.size();
}

bool PatternMatches(std::string_view pattern, std::string_view url)
{
    bool endAnchor = false;
    if (EndsWith(pattern, "|")) {
        endAnchor = true;
        pattern.remove_suffix(1);
    }
    if (StartsWith(pattern, "||")) {
        pattern.remove_prefix(2);
        const size_t scheme = url.find("://");
        if (scheme == std::string_view::npos)
            return false;
        const size_t hostStart = scheme + 3;
        const size_t hostEnd = std::min(url.find_first_of("/:?#", hostStart), url.size());
        // At the host's start or after one of its dots.
        for (size_t at = hostStart; at < hostEnd; ++at) {
            if ((at == hostStart || url[at - 1] == '.') && GlobMatch(pattern, url, 0, at, endAnchor))
                return true;
        }
        return false;
    }
    if (StartsWith(pattern, "|")) {
        pattern.remove_prefix(1);
        return GlobMatch(pattern, url, 0, 0, endAnchor);
    }
    for (size_t at = 0; at <= url.size(); ++at) {
        if (GlobMatch(pattern, url, 0, at, endAnchor))
            return true;
    }
    return false;
}

} // namespace

const char* LevelName(Level level)
{
    switch (level) {
    case Level::Off: return "off";
    case Level::Standard: return "standard";
    case Level::Aggressive: return "aggressive";
    }
    return "standard";
}

std::optional<Level> ParseLevel(std::string_view name)
{
    if (name == "off")
        return Level::Off;
    if (name == "standard")
        return Level::Standard;
    if (name == "aggressive")
        return Level::Aggressive;
    return std::nullopt;
}

ListInfo ParseListInfo(std::string_view text)
{
    ListInfo info;
    size_t lines = 0;
    while (!text.empty() && lines++ < 64) {
        const size_t end = text.find('\n');
        std::string_view line = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (line.empty() || line.front() == '[')
            continue;
        if (line.front() != '!' && line.front() != '#')
            break;
        line.remove_prefix(1);
        line = Trim(line);
        auto field = [&](std::string_view name, std::string& value) {
            if (value.empty() && StartsWith(line, name) && line.size() > name.size() && line[name.size()] == ':')
                value = std::string(Trim(line.substr(name.size() + 1)));
        };
        field("Title", info.title);
        field("Version", info.version);
        field("Homepage", info.homepage);
        field("Licence", info.license);
        field("License", info.license);
        field("Diff-Path", info.diffPath);
        if (info.version.empty())
            field("Last modified", info.version);
        auto duration = [](std::string_view value) -> int64_t {
            value = Trim(value);
            int64_t number = 0;
            size_t i = 0;
            while (i < value.size() && std::isdigit(static_cast<unsigned char>(value[i]))) {
                number = number * 10 + (value[i++] - '0');
                if (number >= 100000)
                    return 0;
            }
            const std::string_view unit = Trim(value.substr(i));
            if (number <= 0)
                return 0;
            if (StartsWith(unit, "m"))
                return number * 60;
            return number * (StartsWith(unit, "h") ? 3600 : 86400);
        };
        if (!info.expires && StartsWith(line, "Expires:"))
            info.expires = std::min<int64_t>(duration(line.substr(8)), 1000 * 86400);
        if (!info.diffExpires && StartsWith(line, "Diff-Expires:"))
            info.diffExpires = duration(line.substr(13));
    }
    if (info.diffPath.find('%') != std::string::npos)
        info.diffPath.clear(); // a template, not a patch
    return info;
}

std::string Resources::ScriptletName(std::string_view name) const
{
    std::string key(Trim(name));
    if (auto found = scriptletAliases.find(key); found != scriptletAliases.end())
        return found->second;
    if (!EndsWith(key, ".js")) {
        if (auto found = scriptletAliases.find(key + ".js"); found != scriptletAliases.end())
            return found->second;
    }
    if (scriptlets.count(key))
        return key;
    return { };
}

std::string Resources::RedirectName(std::string_view name) const
{
    std::string key(Trim(name));
    if (auto found = redirectAliases.find(key); found != redirectAliases.end())
        return found->second;
    if (redirects.count(key))
        return key;
    return { };
}

std::string Resources::RedirectURL(const std::string& canonical) const
{
    const auto found = redirects.find(canonical);
    if (found == redirects.end())
        return { };
    return "data:" + found->second.mime + ";base64," + found->second.base64;
}

Resources ParseResources(std::string_view scriptletsJSON, std::string_view redirectsJSON, std::string_view proceduralJS, std::string_view genericJS)
{
    Resources resources;
    resources.procedural = std::string(Trim(proceduralJS));
    resources.generic = std::string(Trim(genericJS));
    try {
        if (!scriptletsJSON.empty()) {
            const auto data = nlohmann::json::parse(scriptletsJSON);
            resources.prelude = data.value("prelude", "");
            for (const auto& [name, entry] : data.at("scriptlets").items()) {
                Resources::Scriptlet scriptlet;
                scriptlet.fn = entry.at("fn").get<std::string>();
                scriptlet.source = entry.at("source").get<std::string>();
                scriptlet.world = entry.value("world", "MAIN");
                scriptlet.trusted = entry.value("trusted", false);
                scriptlet.priority = entry.value("priority", 0);
                for (const auto& dep : entry.value("deps", nlohmann::json::array()))
                    scriptlet.deps.push_back(dep.get<std::string>());
                resources.scriptlets.emplace(name, std::move(scriptlet));
            }
            const auto aliases = data.value("aliases", nlohmann::json::object());
            for (const auto& [alias, name] : aliases.items()) {
                if (name.is_string() && resources.scriptlets.count(name.get<std::string>()))
                    resources.scriptletAliases.emplace(alias, name.get<std::string>());
            }
        }
    } catch (const std::exception&) {
        resources.prelude.clear();
        resources.scriptlets.clear();
        resources.scriptletAliases.clear();
    }
    try {
        if (!redirectsJSON.empty()) {
            const auto data = nlohmann::json::parse(redirectsJSON);
            for (const auto& [name, entry] : data.at("resources").items()) {
                Resources::Stand stand;
                stand.mime = entry.value("mime", "");
                stand.base64 = entry.value("base64", "");
                stand.trusted = entry.value("trusted", false);
                resources.redirects.emplace(name, std::move(stand));
            }
            const auto aliases = data.value("aliases", nlohmann::json::object());
            for (const auto& [alias, name] : aliases.items()) {
                if (name.is_string() && resources.redirects.count(name.get<std::string>()))
                    resources.redirectAliases.emplace(alias, name.get<std::string>());
            }
        }
    } catch (const std::exception&) {
        resources.redirects.clear();
        resources.redirectAliases.clear();
    }
    return resources;
}

const std::vector<FilterList>& Catalogue()
{
    using C = Category;
    static const std::vector<FilterList> lists = [] {
        const std::string easylistLicence = "GPL-3.0-or-later or CC BY-SA 3.0 (easylist.to/pages/licence.html)";
        const std::string uboLicence = "GPL-3.0 (github.com/uBlockOrigin/uAssets)";
        const std::string adguardLicence = "GPL-3.0 (github.com/AdguardTeam/AdguardFilters)";
        auto make = [](std::string name, std::string title, std::vector<std::string> urls, std::string licence, Category category,
                        std::string homepage, bool on = false, bool trusted = false, std::vector<std::string> languages = { }) {
            FilterList list;
            list.name = std::move(name);
            list.title = std::move(title);
            list.urls = std::move(urls);
            list.licence = std::move(licence);
            list.category = category;
            list.homepage = std::move(homepage);
            list.defaultOn = on;
            list.bundled = on;
            list.trusted = trusted;
            list.languages = std::move(languages);
            return list;
        };
        const std::string uAssets = "https://github.com/uBlockOrigin/uAssets";
        // uBlock Origin's own copies (uAssetsCDN): its lists with their
        // !#include parts in place, and EasyList's, all with Diff-Path for
        // differential updates; the publishers' addresses after them.
        const std::string cdn = "https://ublockorigin.github.io/uAssetsCDN/";
        const std::string pages = "https://ublockorigin.pages.dev/";
        const std::string jsdelivr = "https://cdn.jsdelivr.net/gh/uBlockOrigin/uAssetsCDN@main/";
        auto ublock = [&](const std::string& file) {
            return std::vector<std::string> { cdn + "filters/" + file + ".min.txt", pages + "filters/" + file + ".min.txt", jsdelivr + "filters/" + file + ".min.txt" };
        };
        auto thirdParty = [&](const std::string& file, std::vector<std::string> more) {
            std::vector<std::string> urls { cdn + "thirdparties/" + file + ".txt", jsdelivr + "thirdparties/" + file + ".txt" };
            urls.insert(urls.end(), more.begin(), more.end());
            return urls;
        };
        std::vector<FilterList> all {
            make("easylist", "EasyList", thirdParty("easylist", { "https://easylist.to/easylist/easylist.txt" }), easylistLicence, C::Ads,
                "https://easylist.to/", true),
            make("easyprivacy", "EasyPrivacy", thirdParty("easyprivacy", { "https://easylist.to/easylist/easyprivacy.txt" }), easylistLicence,
                C::Privacy, "https://easylist.to/", true),
            make("ublock-filters", "uBlock filters – Ads", ublock("filters"), uboLicence, C::Ads, uAssets, true, true),
            make("ublock-privacy", "uBlock filters – Privacy", ublock("privacy"), uboLicence, C::Privacy, uAssets, true, true),
            make("ublock-badware", "uBlock filters – Badware risks", ublock("badware"), uboLicence, C::Security, uAssets, true, true),
            make("ublock-quick-fixes", "uBlock filters – Quick fixes", ublock("quick-fixes"), uboLicence, C::Ads, uAssets, true, true),
            // uBlock Origin's exceptions for what the lists above break.
            make("ublock-unbreak", "uBlock filters – Unbreak", ublock("unbreak"), uboLicence, C::Unbreak, uAssets, true, true),
            // Trackers behind first-party aliases (#341), for when the
            // canonical name is not known (a proxy resolves names).
            make("brave-firstparty-cname", "Brave – First-party CNAME trackers",
                { "https://raw.githubusercontent.com/brave/adblock-lists/master/brave-lists/brave-firstparty-cname.txt" },
                "MPL-2.0 (github.com/brave/adblock-lists)", C::CloakedTrackers, "https://github.com/brave/adblock-lists", true),
            // Hide cookie notices (#337), as Brave does: hidden, never answered.
            make("easylist-cookies", "EasyList – Cookie Notices",
                thirdParty("easylist-cookies", { "https://secure.fanboy.co.nz/fanboy-cookiemonster_ubo.txt" }), easylistLicence, C::CookieNotices,
                "https://easylist.to/", true),
            // Optional.
            make("peter-lowe", "Peter Lowe’s Ad and tracking server list",
                { "https://pgl.yoyo.org/adservers/serverlist.php?hostformat=hosts&showintro=1&mimetype=plaintext" },
                "No licence stated (pgl.yoyo.org/adservers)", C::Multipurpose, "https://pgl.yoyo.org/adservers/"),
            make("adguard-ads", "AdGuard – Ads", { "https://filters.adtidy.org/extension/ublock/filters/2_without_easylist.txt" }, adguardLicence, C::Ads,
                "https://github.com/AdguardTeam/AdguardFilters"),
            make("adguard-tracking", "AdGuard – Tracking Protection", { "https://filters.adtidy.org/extension/ublock/filters/3.txt" }, adguardLicence,
                C::Privacy, "https://github.com/AdguardTeam/AdguardFilters"),
            make("urlhaus", "Online Malicious URL Blocklist", { "https://malware-filter.gitlab.io/urlhaus-filter/urlhaus-filter-online.txt",
                "https://curbengh.github.io/malware-filter/urlhaus-filter-online.txt" }, "CC0 and MIT (gitlab.com/malware-filter)", C::Security,
                "https://gitlab.com/malware-filter/urlhaus-filter"),
            make("phishing-filter", "Phishing URL Blocklist", { "https://malware-filter.gitlab.io/phishing-filter/phishing-filter.txt",
                "https://curbengh.github.io/phishing-filter/phishing-filter.txt" }, "CC BY-SA 4.0 (see upstream data terms)", C::Security,
                "https://gitlab.com/malware-filter/phishing-filter"),
            make("ublock-cookies", "uBlock filters – Cookie Notices", { cdn + "filters/annoyances-cookies.txt", jsdelivr + "filters/annoyances-cookies.txt" },
                uboLicence, C::CookieNotices, uAssets, false, true),
            make("easylist-social", "EasyList – Social Widgets", thirdParty("easylist-social", { "https://secure.fanboy.co.nz/fanboy-social_ubo.txt" }),
                easylistLicence, C::Social, "https://easylist.to/"),
            // Click to load embedded players and posts (#469), Summit's own.
            [&] {
                FilterList list = make(std::string(kEmbedsList), "Summit – Click to load embeds", { }, "MIT (Summit's own rules)", C::Social,
                    "https://summitbrowser.works/");
                // Where the placeholders exist: air/OS's page script, which
                // Linux and Android inject too.
#if defined(__HAIKU__) || defined(SUMMIT_LINUX_DESKTOP) || defined(__ANDROID__)
                list.defaultOn = true;
#endif
                list.generated = true;
                return list;
            }(),
            // Web fonts the user blocks (#639), Summit's own: on only while
            // some are (ContentBlockerService::SetWebFonts).
            [&] {
                FilterList list = make(std::string(kFontsList), "Summit – Web fonts", { }, "MIT (Summit's own rules)", C::Annoyances,
                    "https://summitbrowser.works/");
                list.generated = true;
                return list;
            }(),
            make("easylist-newsletters", "EasyList – Newsletter Notices", thirdParty("easylist-newsletters", { }), easylistLicence, C::Notices,
                "https://easylist.to/"),
            make("easylist-notifications", "EasyList – Notifications", thirdParty("easylist-notifications", { }), easylistLicence, C::Notices,
                "https://easylist.to/"),
            make("adguard-app-banners", "AdGuard – Mobile App Banners", { "https://filters.adtidy.org/extension/ublock/filters/20.txt" }, adguardLicence,
                C::Notices, "https://github.com/AdguardTeam/AdguardFilters"),
            make("easylist-chat", "EasyList – Chat Widgets", thirdParty("easylist-chat", { }), easylistLicence, C::Chat, "https://easylist.to/"),
            make("easylist-annoyances", "EasyList – Other Annoyances", thirdParty("easylist-annoyances", { }), easylistLicence, C::Annoyances,
                "https://easylist.to/"),
            make("ublock-annoyances", "uBlock filters – Annoyances", ublock("annoyances"), uboLicence, C::Annoyances, uAssets, false, true),
        };
        // Regional lists, as uBlock Origin offers them (assets.json).
        struct Regional {
            const char* name;
            const char* title;
            const char* url;
            const char* homepage;
            std::vector<std::string> languages;
            const char* licence;
        };
        const Regional regional[] = {
            { "liste-ar", "Liste AR (Arabic)", "https://easylist-downloads.adblockplus.org/Liste_AR.txt", "https://github.com/easylist/listear", { "ar" }, "CC BY-SA 3.0" },
            { "bulgarian", "Bulgarian Adblock list", "https://stanev.org/abp/adblock_bg.txt", "https://stanev.org/abp/", { "bg", "mk" }, "See the homepage" },
            { "adguard-chinese", "AdGuard Chinese (中文)", "https://filters.adtidy.org/extension/ublock/filters/224.txt", "https://github.com/AdguardTeam/AdguardFilters", { "zh", "ug" }, "GPL-3.0" },
            { "easylist-czech-slovak", "EasyList Czech and Slovak", "https://raw.githubusercontent.com/tomasko126/easylistczechandslovak/master/filters.txt",
                "https://github.com/tomasko126/easylistczechandslovak", { "cs", "sk" }, "CC BY-SA 4.0" },
            { "easylist-germany", "EasyList Germany", "https://easylist.to/easylistgermany/easylistgermany.txt", "https://easylist.to/", { "de", "lb", "rm" }, "GPL-3.0 or CC BY-SA 3.0" },
            { "estonian", "Eesti saitidele kohandatud filter", "https://ubo-et.lepik.io/list.txt", "https://github.com/sander85/uBO-et", { "et" }, "CC0 1.0" },
            { "finnish", "Adblock List for Finland", "https://raw.githubusercontent.com/finnish-easylist-addition/finnish-easylist-addition/gh-pages/Finland_adb.txt",
                "https://github.com/finnish-easylist-addition/finnish-easylist-addition", { "fi" }, "Unlicense" },
            { "adguard-french", "AdGuard Français", "https://filters.adtidy.org/extension/ublock/filters/16.txt", "https://github.com/AdguardTeam/AdguardFilters",
                { "fr", "br", "oc" }, "GPL-3.0" },
            { "greek", "Greek AdBlock Filter", "https://www.void.gr/kargig/void-gr-filters.txt", "https://github.com/kargig/greek-adblockplus-filter", { "el" }, "CC BY-SA 4.0" },
            { "serbo-croatian", "Dandelion Sprout's Serbo-Croatian filters", "https://raw.githubusercontent.com/DandelionSprout/adfilt/master/SerboCroatianList.txt",
                "https://github.com/DandelionSprout/adfilt", { "bs", "hr", "sr" }, "Dandelicence" },
            { "hufilter", "hufilter (Hungarian)", "https://cdn.jsdelivr.net/gh/hufilter/hufilter@gh-pages/hufilter-ublock.txt", "https://github.com/hufilter/hufilter", { "hu" }, "CC BY 4.0" },
            { "abpindo", "ABPindo (Indonesian)", "https://raw.githubusercontent.com/ABPindo/indonesianadblockrules/master/subscriptions/abpindo.txt",
                "https://github.com/ABPindo/indonesianadblockrules", { "id", "ms" }, "GPL-3.0" },
            { "indianlist", "IndianList", "https://easylist-downloads.adblockplus.org/indianlist.txt", "https://github.com/mediumkreation/IndianList",
                { "hi", "bn", "gu", "kn", "ml", "mr", "ne", "pa", "ta", "te", "si" }, "GPL-3.0 or CC BY-SA 3.0" },
            { "persian", "PersianBlocker Ads", "https://raw.githubusercontent.com/PersianBlocker/PersianBlocker/main/PersianBlockerAds.txt",
                "https://github.com/PersianBlocker/PersianBlocker", { "fa", "ps", "tg" }, "AGPL-3.0" },
            { "icelandic", "Icelandic ABP List", "https://raw.githubusercontent.com/brave/adblock-lists/master/custom/is.txt", "https://github.com/brave/adblock-lists", { "is" }, "MPL-2.0" },
            { "easylist-hebrew", "EasyList Hebrew", "https://raw.githubusercontent.com/easylist/EasyListHebrew/master/EasyListHebrew.txt",
                "https://github.com/easylist/EasyListHebrew", { "he" }, "GPL-3.0 or CC BY-SA 3.0" },
            { "easylist-italy", "EasyList Italy", "https://easylist-downloads.adblockplus.org/easylistitaly.txt", "https://easylist.to/", { "it", "fur", "sc" }, "GPL-3.0 or CC BY-SA 3.0" },
            { "adguard-japanese", "AdGuard Japanese", "https://filters.adtidy.org/extension/ublock/filters/7.txt", "https://github.com/AdguardTeam/AdguardFilters", { "ja" }, "GPL-3.0" },
            { "korean", "filterslists-KO domains (한국어)", "https://cdn.jsdelivr.net/npm/@filteringdev/filterslists-ko@latest/dist/filterslist-DNS-classic.txt",
                "https://github.com/FilteringDev/filterslists-KO", { "ko" }, "GPL-3.0" },
            { "easylist-lithuania", "EasyList Lithuania", "https://raw.githubusercontent.com/EasyList-Lithuania/easylist_lithuania/master/easylistlithuania.txt",
                "https://github.com/EasyList-Lithuania/easylist_lithuania", { "lt" }, "GPL-3.0" },
            { "latvian", "Latvian List", "https://raw.githubusercontent.com/Latvian-List/adblock-latvian/master/lists/latvian-list.txt",
                "https://github.com/Latvian-List/adblock-latvian", { "lv" }, "CC BY-SA 4.0" },
            { "adguard-dutch", "AdGuard Dutch", "https://filters.adtidy.org/extension/ublock/filters/8.txt", "https://github.com/AdguardTeam/AdguardFilters",
                { "nl", "af", "fy" }, "GPL-3.0" },
            { "nordic", "Dandelion Sprouts nordiske filtre", "https://raw.githubusercontent.com/DandelionSprout/adfilt/master/NorwegianList.txt",
                "https://github.com/DandelionSprout/adfilt", { "nb", "nn", "no", "da" }, "Dandelicence" },
            { "polish", "Oficjalne Polskie Filtry", "https://raw.githubusercontent.com/MajkiIT/polish-ads-filter/master/polish-adblock-filters/adblock.txt",
                "https://github.com/MajkiIT/polish-ads-filter", { "pl" }, "CC BY-NC-SA 4.0" },
            { "romanian", "ROad-Block Light (Romanian)", "https://raw.githubusercontent.com/tcptomato/ROad-Block/master/road-block-filters-light.txt",
                "https://github.com/tcptomato/ROad-Block", { "ro" }, "MIT" },
            { "ru-adlist", "RU AdList", "https://easylist-downloads.adblockplus.org/advblock.txt", "https://github.com/easylist/ruadlist",
                { "ru", "be", "kk", "tt", "uz" }, "CC BY 3.0" },
            { "easylist-spanish", "EasyList Spanish", "https://easylist-downloads.adblockplus.org/easylistspanish.txt", "https://easylist.to/",
                { "es", "ca", "eu", "gl", "ast" }, "GPL-3.0 or CC BY-SA 3.0" },
            { "adguard-spanish-portuguese", "AdGuard Spanish/Portuguese", "https://filters.adtidy.org/extension/ublock/filters/9.txt",
                "https://github.com/AdguardTeam/AdguardFilters", { "pt", "es" }, "GPL-3.0" },
            { "slovenian", "Slovenian List", "https://raw.githubusercontent.com/betterwebleon/slovenian-list/master/filters.txt",
                "https://github.com/betterwebleon/slovenian-list", { "sl" }, "Unlicense" },
            { "swedish", "Frellwit's Swedish Filter", "https://raw.githubusercontent.com/lassekongo83/Frellwits-filter-lists/master/Frellwits-Swedish-Filter.txt",
                "https://github.com/lassekongo83/Frellwits-filter-lists", { "sv" }, "GPL-3.0" },
            { "easylist-thailand", "EasyList Thailand", "https://raw.githubusercontent.com/easylist-thailand/easylist-thailand/master/subscription/easylist-thailand.txt",
                "https://github.com/easylist-thailand/easylist-thailand", { "th" }, "Apache-2.0" },
            { "adguard-turkish", "AdGuard Turkish", "https://filters.adtidy.org/extension/ublock/filters/13.txt", "https://github.com/AdguardTeam/AdguardFilters", { "tr" }, "GPL-3.0" },
            { "adguard-ukrainian", "AdGuard Ukrainian", "https://filters.adtidy.org/extension/ublock/filters/23.txt", "https://github.com/AdguardTeam/AdguardFilters", { "uk" }, "GPL-3.0" },
            { "abpvn", "ABPVN List (Vietnamese)", "https://raw.githubusercontent.com/abpvn/abpvn/master/filter/abpvn_ublock.txt", "https://abpvn.com/", { "vi" }, "GPL-3.0" },
        };
        for (const auto& list : regional)
            all.push_back(make(list.name, list.title, { list.url }, list.licence, C::Regional, list.homepage, false, false, list.languages));
        return all;
    }();
    return lists;
}

std::vector<FilterList> DefaultLists()
{
    std::vector<FilterList> lists;
    for (const auto& list : Catalogue()) {
        if (list.defaultOn && !list.generated)
            lists.push_back(list);
    }
    return lists;
}

const FilterList* FindList(std::string_view name)
{
    for (const auto& list : Catalogue()) {
        if (list.name == name)
            return &list;
    }
    return nullptr;
}

std::vector<const FilterList*> RegionalListsFor(std::string_view language)
{
    std::string code = Lower(language.substr(0, std::min(language.find_first_of("-_"), language.size())));
    std::vector<const FilterList*> lists;
    if (code.empty() || code == "en")
        return lists;
    for (const auto& list : Catalogue()) {
        if (list.category == Category::Regional && std::find(list.languages.begin(), list.languages.end(), code) != list.languages.end())
            lists.push_back(&list);
    }
    return lists;
}

std::vector<const FilterList*> ListsForSwitch(std::string_view name)
{
    std::vector<const FilterList*> lists;
    auto add = [&](std::string_view list) {
        if (const FilterList* found = FindList(list))
            lists.push_back(found);
    };
    if (name == "cookie-notices")
        add("easylist-cookies");
    else if (name == "social")
        add("easylist-social");
    else if (name == "embeds")
        add(kEmbedsList);
    else if (name == "notices") {
        add("easylist-newsletters");
        add("easylist-notifications");
        add("adguard-app-banners");
    } else if (name == "chat")
        add("easylist-chat");
    return lists;
}

const char* CategoryName(Category category)
{
    switch (category) {
    case Category::Ads: return "Ads";
    case Category::Privacy: return "Privacy";
    case Category::Unbreak: return "Unbreak";
    case Category::Security: return "Security";
    case Category::Multipurpose: return "Multipurpose";
    case Category::Regional: return "Regional";
    case Category::CookieNotices: return "Cookie notices";
    case Category::Social: return "Social";
    case Category::Notices: return "Pop-ups";
    case Category::Chat: return "Chat";
    case Category::Annoyances: return "Annoyances";
    case Category::Custom: return "Custom";
    case Category::CloakedTrackers: return "Cloaked trackers";
    }
    return "Custom";
}

Group GroupOf(Category category)
{
    switch (category) {
    case Category::CookieNotices:
        return Group::CookieNotices;
    case Category::CloakedTrackers:
        return Group::Cname;
    case Category::Social:
    case Category::Notices:
    case Category::Chat:
    case Category::Annoyances:
        return Group::Annoyances;
    default:
        return Group::Main;
    }
}

const char* GroupPrefix(Group group)
{
    switch (group) {
    case Group::Main: return "summit";
    case Group::Cname: return "summit-cname";
    case Group::CookieNotices: return "summit-cookies";
    case Group::Annoyances: return "summit-annoyances";
    }
    return "summit";
}

std::string_view SummitRules(std::string_view groupPrefix)
{
    if (groupPrefix == GroupPrefix(Group::Main)) {
        // Pulse reserves space and draws a label even when its ad request is blocked.
        return "pulsetasmania.com.au##.pulse-ad\n"
            // uAssets puts this rule under !#if env_mobile, but it also
            // applies to the desktop site (#562).
            "www.nytimes.com##+js(set, Object.prototype.hasAd, false)\n";
    }
    if (groupPrefix == GroupPrefix(Group::CookieNotices)) {
        // A hidden notice is never answered (Brave's way), so a consent tool
        // that stops the page scrolling while its notice is up never lets go.
        // Fides (Ethyca) puts .fides-no-scroll { overflow: hidden } on the
        // body until it is answered; EasyList hides its notice on
        // nytimes.com, cntraveller.com, wetransfer.com... Only the vertical
        // overflow comes back, which the class alone took away.
        return "##body.fides-no-scroll:style(overflow-y: auto !important)\n";
    }
    return { };
}

bool EmbedAddressUsable(std::string_view address)
{
    if (!address.starts_with("https://") && !address.starts_with("http://")) return false;
    if (address.size() > 2048) return false;
    return std::none_of(address.begin(), address.end(), [](char c) {
        return static_cast<unsigned char>(c) <= ' ' || static_cast<unsigned char>(c) >= 0x7f || std::string_view("|$^*,#\\").find(c) != std::string_view::npos;
    });
}

std::string EmbedRules(const std::vector<std::string>& allowedSites, const std::vector<std::pair<std::string, std::string>>& allowedFrames)
{
    // Third-party frames and scripts only: each site's own pages stay.
    static constexpr std::string_view blocks[] = {
        "||youtube.com/embed/$subdocument,third-party",
        kYouTubePlayerRule,
        "||player.vimeo.com/video/$subdocument,third-party",
        "||platform.twitter.com/embed/$subdocument,third-party",
        "||platform.twitter.com/widgets.js$script,third-party",
        "||platform.x.com/widgets.js$script,third-party",
        "||facebook.com/plugins/post.php$subdocument,third-party",
        "||facebook.com/plugins/video.php$subdocument,third-party",
        "||instagram.com/p/$subdocument,third-party",
        "||instagram.com/reel/$subdocument,third-party",
        "||instagram.com/embed.js$script,third-party",
        "||tiktok.com/embed/$subdocument,third-party",
        "||tiktok.com/player/$subdocument,third-party",
        "||tiktok.com/embed.js$script,third-party",
    };
    std::string text(kEmbedsHeader);
    for (auto block : blocks)
        text.append(block).append("\n");
    // The placeholder's Load: that address, on that site.
    for (const auto& [site, address] : allowedFrames) {
        if (site.empty() || site.find_first_of("|,$#/ ") != std::string::npos || !EmbedAddressUsable(address))
            continue;
        text.append("@@|").append(address).append("|$subdocument,domain=").append(site).append("\n");
    }
    std::string domains;
    for (const auto& site : allowedSites) {
        if (site.empty() || site.find_first_of("|,$#/ ") != std::string::npos)
            continue;
        domains.append(domains.empty() ? "" : "|").append(site);
    }
    if (!domains.empty())
        for (auto block : blocks)
            text.append("@@").append(block).append(",domain=").append(domains).append("\n");
    return text;
}

std::string FontRules(std::string_view global, const std::map<std::string, std::string>& sites)
{
    std::string text = "! Title: Summit – Web fonts\n";
    // "|http": every web address; "*" alone is refused as a block of
    // everything. Sites by the choice that differs from the default's.
    std::map<std::string, std::string> domains;
    for (const auto& [site, choice] : sites) {
        if (site.empty() || site.find_first_of("|,$#/ ~") != std::string::npos || choice == global
            || (choice != "allow" && choice != "third-party"))
            continue;
        auto& list = domains[choice];
        list.append(list.empty() ? "" : "|").append(site);
    }
    auto withDomains = [&](const std::string& rule, const std::string& choice) {
        if (auto found = domains.find(choice); found != domains.end())
            text.append(rule).append(",domain=").append(found->second).append("\n");
    };
    if (global == "third-party") {
        text.append("|http$font,third-party\n");
        withDomains("@@|http$font", "allow");
    } else
        withDomains("|http$font,third-party", "third-party");
    return text;
}

std::string CustomListName(std::string_view url)
{
    return "custom-" + std::to_string(HostDigest(Trim(url)) % 1000000007ull);
}

bool LooksLikeFilterList(std::string_view text, bool small)
{
    if (text.size() < (small ? 8u : 1024u) || text.find('\0') != std::string_view::npos)
        return false;
    const std::string_view head = Trim(text.substr(0, 512));
    const std::string lowerHead = Lower(head.substr(0, 64));
    if (lowerHead.find("<html") != std::string::npos || lowerHead.find("<!doctype") != std::string::npos)
        return false;
    const bool header = StartsWith(head, "[Adblock") || StartsWith(head, "[uBlock") || StartsWith(head, "!") || StartsWith(head, "#")
        || StartsWith(head, "0.0.0.0") || StartsWith(head, "127.0.0.1");
    if (!header && !small)
        return false;
    size_t rules = 0, html = 0;
    while (!text.empty() && rules < 200) {
        const size_t end = text.find('\n');
        const std::string_view line = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (line.empty() || line.front() == '!' || line.front() == '[' || line.front() == '#')
            continue;
        if (line.front() == '<')
            ++html;
        else if (line.find_first_of(" \t<") == std::string_view::npos || StartsWith(line, "0.0.0.0 ") || StartsWith(line, "127.0.0.1 ")
            || line.find("##") != std::string_view::npos || line.find("#@#") != std::string_view::npos)
            ++rules;
    }
    return small ? rules >= 1 && html <= rules / 4 : rules >= 200;
}

std::string ConversionKey(const std::vector<std::string_view>& lists)
{
    // Bump when the converter's output changes for the same input.
    constexpr std::string_view converterVersion = "summit-content-blocker-13"; // 5: host table (Options::hostTable); 6: cosmetic lines FindCosmetic refuses are no network rules, and lists compiled again with the engine's ^summit- DFAs apart; 7: the host table on air/OS too; 8: Aggressive's class and id selectors looked up (Options::aggressiveByLookup); 9: the same on air/OS; 10: the sites of scriptlets, procedural filters, styles and site entities through the hiding list's host table; 11: lists compiled again with the engine's main DFAs combined up to 2000 nodes; 12: rules routed by a word of the address (Options::tokenTable); 13: hiding rules by their site past kMaxEverywhereRules
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context || !EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr))
        return { };
    auto add = [&](std::string_view text) {
        const uint64_t size = text.size();
        EVP_DigestUpdate(context.get(), &size, sizeof(size));
        EVP_DigestUpdate(context.get(), text.data(), text.size());
    };
    add(converterVersion);
    for (auto text : lists)
        add(text);
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (!EVP_DigestFinal_ex(context.get(), digest, &length))
        return { };
    static const char hex[] = "0123456789abcdef";
    std::string key;
    for (unsigned int i = 0; i < length; ++i) {
        key += hex[digest[i] >> 4];
        key += hex[digest[i] & 15];
    }
    return key;
}

std::optional<std::string> ApplyDiffPatch(std::string_view text, std::string_view patch, std::string_view name)
{
    // Find the part for name.
    std::string_view diff, checksum;
    while (!patch.empty()) {
        const size_t end = patch.find('\n');
        std::string_view line = patch.substr(0, end);
        patch = end == std::string_view::npos ? std::string_view() : patch.substr(end + 1);
        if (!StartsWith(line, "diff "))
            continue;
        std::string_view partName, partChecksum;
        size_t lines = 0;
        size_t at = 5;
        while (at < line.size()) {
            const size_t stop = std::min(line.find_first_of(" \t", at), line.size());
            const std::string_view field = line.substr(at, stop - at);
            at = stop + 1;
            const size_t colon = field.find(':');
            if (colon == std::string_view::npos)
                continue;
            const std::string_view key = field.substr(0, colon), value = field.substr(colon + 1);
            if (key == "name")
                partName = value;
            else if (key == "checksum")
                partChecksum = value;
            else if (key == "lines") {
                lines = 0;
                for (char c : value) {
                    if (!std::isdigit(static_cast<unsigned char>(c)))
                        return std::nullopt;
                    lines = lines * 10 + size_t(c - '0');
                }
            }
        }
        if (!lines || partChecksum.size() < 10)
            return std::nullopt;
        // The part's lines.
        size_t length = 0;
        for (size_t i = 0; i < lines; ++i) {
            const size_t next = patch.find('\n', length);
            length = next == std::string_view::npos ? patch.size() : next + 1;
        }
        if (partName == name) {
            diff = patch.substr(0, length);
            checksum = partChecksum;
            break;
        }
        patch.remove_prefix(std::min(length, patch.size()));
    }
    if (checksum.empty())
        return std::nullopt;
    // The text's lines, then the edits: "dN M" deletes M lines from line N
    // of the original numbering, "aN M" adds the M lines that follow after
    // line N.
    std::vector<std::string_view> lines;
    for (size_t at = 0;;) {
        const size_t end = text.find('\n', at);
        lines.push_back(text.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
        if (end == std::string_view::npos)
            break;
        at = end + 1;
    }
    std::vector<std::string_view> edits;
    for (size_t at = 0; at < diff.size();) {
        const size_t end = diff.find('\n', at);
        edits.push_back(diff.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
        at = end == std::string_view::npos ? diff.size() : end + 1;
    }
    std::vector<std::string_view> result;
    result.reserve(lines.size() + edits.size());
    size_t copied = 0; // original lines [0, copied) are done
    for (size_t i = 0; i < edits.size(); ++i) {
        const std::string_view edit = edits[i];
        if (edit.empty())
            break;
        if (edit.size() < 4 || (edit[0] != 'a' && edit[0] != 'd'))
            return std::nullopt;
        const size_t space = edit.find(' ');
        if (space == std::string_view::npos)
            return std::nullopt;
        size_t position = 0, count = 0;
        for (char c : edit.substr(1, space - 1)) {
            if (!std::isdigit(static_cast<unsigned char>(c)))
                return std::nullopt;
            position = position * 10 + size_t(c - '0');
        }
        for (char c : edit.substr(space + 1)) {
            if (!std::isdigit(static_cast<unsigned char>(c)))
                return std::nullopt;
            count = count * 10 + size_t(c - '0');
        }
        if (edit[0] == 'd') {
            if (!position || position - 1 < copied || position - 1 + count > lines.size())
                return std::nullopt;
            result.insert(result.end(), lines.begin() + copied, lines.begin() + (position - 1));
            copied = position - 1 + count;
        } else {
            if (position < copied || position > lines.size() || i + count >= edits.size())
                return std::nullopt;
            result.insert(result.end(), lines.begin() + copied, lines.begin() + position);
            copied = position;
            result.insert(result.end(), edits.begin() + i + 1, edits.begin() + i + 1 + count);
            i += count;
        }
    }
    result.insert(result.end(), lines.begin() + copied, lines.end());
    std::string patched;
    size_t size = 0;
    for (const auto& line : result)
        size += line.size() + 1;
    patched.reserve(size);
    for (size_t i = 0; i < result.size(); ++i) {
        if (i)
            patched += '\n';
        patched += result[i];
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (!EVP_Digest(patched.data(), patched.size(), digest, &length, EVP_sha1(), nullptr))
        return std::nullopt;
    static const char hex[] = "0123456789abcdef";
    std::string sha1;
    for (unsigned int i = 0; i < length; ++i) {
        sha1 += hex[digest[i] >> 4];
        sha1 += hex[digest[i] & 15];
    }
    if (!StartsWith(sha1, Lower(checksum)))
        return std::nullopt;
    return patched;
}

int64_t DiffPatchTime(std::string_view diffPath, int64_t diffExpires)
{
    // "../patches/2026.12.1.644.patch#name": year, month, day, minute.
    const size_t slash = diffPath.rfind('/');
    std::string_view name = diffPath.substr(slash == std::string_view::npos ? 0 : slash + 1);
    int64_t numbers[4] = { };
    for (int i = 0; i < 4; ++i) {
        size_t digits = 0;
        while (digits < name.size() && std::isdigit(static_cast<unsigned char>(name[digits])))
            numbers[i] = numbers[i] * 10 + (name[digits++] - '0');
        if (!digits || (i < 3 && (digits >= name.size() || name[digits] != '.')))
            return 0;
        name.remove_prefix(digits + (i < 3 ? 1 : 0));
    }
    const int64_t year = numbers[0], month = numbers[1], day = numbers[2];
    if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31)
        return 0;
    // Days since 1970-01-01 (proleptic Gregorian).
    const int64_t y = year - (month <= 2), era = y / 400, yoe = y - era * 400;
    const int64_t doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + numbers[3] * 60 + diffExpires;
}

std::string ResolveURL(std::string_view base, std::string_view relative)
{
    if (const size_t hash = relative.find('#'); hash != std::string_view::npos)
        relative = relative.substr(0, hash);
    if (relative.empty())
        return { };
    if (relative.find("://") != std::string_view::npos)
        return std::string(relative);
    const size_t scheme = base.find("://");
    if (scheme == std::string_view::npos)
        return { };
    const size_t pathStart = base.find('/', scheme + 3);
    if (pathStart == std::string_view::npos)
        return { };
    const std::string origin(base.substr(0, pathStart));
    std::vector<std::string> parts;
    if (relative.front() != '/') {
        std::string_view path = base.substr(pathStart, base.find_first_of("?#", pathStart) - pathStart);
        path = path.substr(0, path.rfind('/'));
        for (size_t at = 1; at <= path.size();) {
            const size_t end = std::min(path.find('/', at), path.size());
            if (end > at)
                parts.emplace_back(path.substr(at, end - at));
            at = end + 1;
        }
    }
    for (size_t at = relative.front() == '/' ? 1 : 0; at <= relative.size();) {
        const size_t end = std::min(relative.find('/', at), relative.size());
        const std::string_view part = relative.substr(at, end - at);
        if (part == "..") {
            if (parts.empty())
                return { };
            parts.pop_back();
        } else if (!part.empty() && part != ".")
            parts.emplace_back(part);
        at = end + 1;
    }
    std::string out = origin;
    for (const auto& part : parts)
        out += "/" + part;
    return out;
}

size_t Converted::NetworkRules() const
{
    size_t rules = 0;
    for (const auto& part : network)
        rules += part.rules + part.hosts;
    return rules + csp.rules;
}

std::string HostTableHex(uint64_t hash)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string text(16, '0');
    for (int i = 0; i < 16; ++i)
        text[i] = digits[(hash >> (60 - 4 * i)) & 0xf];
    return text;
}

uint64_t HostTableHash(std::string_view host)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (char c : host) {
        hash ^= static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
        hash *= 0x100000001b3ull;
    }
    return hash;
}

Options OptionsForLevel(Level level)
{
    Options options;
    options.level = level;
    return options;
}

Converted Convert(const std::vector<std::string_view>& lists, const Options& options, const std::vector<bool>& trusted, const ListWritten& written)
{
    if (options.level == Level::Off)
        return { };
    Converter converter(options, written);
    for (auto text : lists)
        converter.CollectBadfilters(text);
    for (size_t i = 0; i < lists.size(); ++i)
        converter.AddList(lists[i], i < trusted.size() && trusted[i]);
    return converter.Finish();
}

std::string PageExceptions(std::string_view list)
{
    std::string out;
    while (!list.empty()) {
        const size_t end = list.find('\n');
        std::string_view line = Trim(list.substr(0, end));
        list = end == std::string_view::npos ? std::string_view() : list.substr(end + 1);
        if (!StartsWith(line, "@@"))
            continue;
        // The options, as Converter::AddNetwork finds them.
        std::string_view pattern = line.substr(2), options;
        const size_t regexEnd = pattern.size() > 1 && pattern.front() == '/' ? pattern.rfind("/$") : std::string_view::npos;
        if (pattern.size() > 2 && pattern.front() == '/' && pattern.back() == '/')
            continue;
        if (regexEnd != std::string_view::npos && regexEnd > 0)
            options = pattern.substr(regexEnd + 2);
        else if (const size_t dollar = pattern.rfind('$'); dollar != std::string_view::npos)
            options = pattern.substr(dollar + 1);
        bool page = false;
        while (!options.empty() && !page) {
            const size_t comma = options.find(',');
            std::string_view option = Trim(options.substr(0, comma));
            options = comma == std::string_view::npos ? std::string_view() : options.substr(comma + 1);
            option = option.substr(0, option.find('='));
            for (std::string_view name : { "document", "doc", "elemhide", "ehide", "generichide", "ghide", "genericblock" })
                page = page || option == name;
        }
        if (page) {
            out.append(line);
            out.push_back('\n');
        }
    }
    return out;
}

std::vector<std::string> ConvertRule(std::string_view line, const Options& givenOptions, bool trusted)
{
    // A line's own rules, not a host table.
    Options options = givenOptions;
    options.hostTable = false;
    Converter converter(options);
    converter.AddList(line, trusted);
    Converted converted = converter.Finish(true);
    std::vector<std::string> rules;
    std::vector<const RuleList*> lists;
    for (const auto& part : converted.network)
        lists.push_back(&part);
    lists.push_back(&converted.hiding);
    lists.push_back(&converted.aggressive);
    lists.push_back(&converted.csp);
    for (const auto* list : lists) {
        if (list->json.size() <= 2)
            continue;
        std::string_view json(list->json);
        json = json.substr(1, json.size() - 2);
        while (!json.empty()) {
            const size_t end = json.find(",\n");
            std::string_view rule = json.substr(0, end);
            json = end == std::string_view::npos ? std::string_view() : json.substr(end + 2);
            // The library rides along with what uses it.
            if (rule.find("\"summit:library:") == std::string_view::npos)
                rules.emplace_back(rule);
        }
    }
    return rules;
}

std::string WhyNotApplied(std::string_view line, const Options& options)
{
    line = Trim(line);
    if (line.empty() || line.front() == '!' || line.front() == '[' || (line.front() == '#' && !FindCosmetic(line)))
        return { };
    Converter converter(options);
    converter.AddList(line, false);
    Converted converted = converter.Finish(true);
    if (converted.stats.blocks || converted.stats.exceptions || converted.stats.hiding || converted.stats.pageExceptions
        || converted.stats.scriptlets || converted.stats.procedural || converted.stats.styles || converted.stats.redirects
        || converted.stats.csp) {
        if (converter.fLastOtherLevel)
            return "applies to a site's own requests, which only Aggressive blocks";
        return { };
    }
    if (converted.stats.duplicates || converted.stats.badfiltered)
        return { };
    // Exceptions (#@#, #@#+js) apply to the other rules; they convert to
    // nothing on their own.
    if (line.find("#@#") != std::string_view::npos)
        return { };
    if (converter.fLastInvalid || converter.fLastUnsupported.empty())
        return "not a filter Summit understands";
    const std::string& kind = converter.fLastUnsupported;
    static const std::map<std::string, std::string> reasons {
        { "scriptlet-trust", "this scriptlet is only allowed in uBlock Origin's own lists" },
        { "scriptlet-unknown", "no scriptlet of this name" },
        { "scriptlet-generic", "scriptlets need a site" },
        { "scriptlet", "scriptlets are not available" },
        { "procedural", "procedural filters are not available" },
        { "html", "HTML filters (##^) are not supported" },
        { "redirect", "stand-ins are not available" },
        { "redirect-resource", "no stand-in of this name" },
        { "redirect-trust", "this stand-in is only allowed in uBlock Origin's own lists" },
        { "redirect-rule", "stand-ins are not available" },
        { "regex-alternation", "regular expressions with | are not supported" },
        { "regex-repetition", "regular expressions with {n} are not supported" },
        { "regex-group", "regular expressions with (?...) are not supported" },
        { "regex-escape", "this regular expression escape is not supported" },
        { "regex-anchor", "regular expressions with ^ or $ inside are not supported" },
        { "regex-non-ascii", "non-ASCII regular expressions are not supported" },
        { "regex", "this regular expression is not supported" },
        { "non-ascii", "non-ASCII addresses must be written in Punycode" },
        { "long", "the pattern is too long" },
        { "domain-entity", "sites such as google.* are not supported here" },
        { "everything", "it would block every request" },
        { "document", "$document blocks are not supported" },
        { "removeparam", "$removeparam is not supported yet" },
        { "csp", "this $csp value is not supported" },
        { "type", "no request type is left" },
        { "page-exception", "this page exception is not supported" },
    };
    if (auto found = reasons.find(kind); found != reasons.end())
        return found->second;
    return "$" + kind + " is not supported";
}

bool HostInSite(std::string_view host, std::string_view site)
{
    if (site.empty() || host.size() < site.size())
        return false;
    if (host.size() == site.size())
        return host == site;
    return EndsWith(host, site) && host[host.size() - site.size() - 1] == '.';
}

detail::IndexedHost::IndexedHost(uint64_t digest, uint16_t list)
    : list(list)
{
    std::memcpy(bytes, &digest, sizeof(digest));
}

uint64_t detail::IndexedHost::Digest() const
{
    uint64_t digest;
    std::memcpy(&digest, bytes, sizeof(digest));
    return digest;
}

bool detail::IndexedHost::operator<(const IndexedHost& other) const
{
    return Digest() != other.Digest() ? Digest() < other.Digest() : list < other.list;
}

bool detail::IndexedHost::operator==(const IndexedHost& other) const
{
    return Digest() == other.Digest() && list == other.list;
}

// Classify each byte once when scanning large filter lists.
static constexpr auto Separators(std::string_view chars)
{
    std::array<bool, 256> table {};
    for (unsigned char c : chars) table[c] = true;
    return table;
}

static size_t FindSeparator(std::string_view text, const std::array<bool, 256>& table, size_t start = 0)
{
    for (size_t i = start; i < text.size(); ++i)
        if (table[static_cast<unsigned char>(text[i])]) return i;
    return std::string_view::npos;
}

static constexpr auto kHostEnd = Separators("^/$*:|?");
static constexpr auto kPatternHostEnd = Separators("^/*|?:"); // Options have already been removed.
static constexpr auto kLiteralEnd = Separators("*^|");

void HostIndex::Build(const std::vector<std::pair<std::string, std::string_view>>& lists)
{
    clear();
    for (size_t index = 0; index < lists.size() && index < 65535; ++index) {
        fNames.push_back(lists[index].first);
        std::string_view text = lists[index].second;
        while (!text.empty()) {
            const size_t end = text.find('\n');
            std::string_view line = Trim(text.substr(0, end));
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            std::string_view host;
            if (StartsWith(line, "||")) {
                line.remove_prefix(2);
                const size_t stop = FindSeparator(line, kHostEnd);
                if (stop == std::string_view::npos || line[stop] != '^')
                    continue;
                // ||host^ alone or with options (types, parties, sites).
                if (stop + 1 < line.size() && line[stop + 1] != '$')
                    continue;
                if (line.find("$", stop) != std::string_view::npos
                    && (line.find("redirect", stop) != std::string_view::npos || line.find("badfilter", stop) != std::string_view::npos))
                    continue;
                host = line.substr(0, stop);
            } else if (StartsWith(line, "0.0.0.0 ") || StartsWith(line, "127.0.0.1 ")) {
                host = Trim(line.substr(line.find(' ') + 1));
                host = host.substr(0, std::min(host.find_first_of(" \t#"), host.size()));
            } else
                continue;
            if (host.empty() || host.find('.') == std::string_view::npos)
                continue;
            fEntries.emplace_back(HostDigest(host), uint16_t(index));
        }
    }
    // Every list naming a host, in conversion order.
    std::sort(fEntries.begin(), fEntries.end());
    fEntries.erase(std::unique(fEntries.begin(), fEntries.end()), fEntries.end());
    fEntries.shrink_to_fit();
}

std::string HostIndex::ListFor(std::string_view host, const std::function<bool(const std::string&)>& accept) const
{
    while (!host.empty()) {
        const uint64_t digest = HostDigest(host);
        auto found = std::lower_bound(fEntries.begin(), fEntries.end(), digest, [](const auto& entry, uint64_t value) { return entry.Digest() < value; });
        for (; found != fEntries.end() && found->Digest() == digest; ++found) {
            if (!accept || accept(fNames[found->list]))
                return fNames[found->list];
        }
        const size_t dot = host.find('.');
        if (dot == std::string_view::npos)
            break;
        host.remove_prefix(dot + 1);
    }
    return { };
}

std::vector<std::string> BlockedHosts(const std::vector<std::string_view>& lists)
{
    std::vector<std::string> hosts;
    std::unordered_set<std::string> excepted;
    for (std::string_view text : lists) {
        while (!text.empty()) {
            const size_t end = text.find('\n');
            std::string_view line = Trim(text.substr(0, end));
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            bool exception = StartsWith(line, "@@||");
            std::string_view host;
            if (StartsWith(line, "||") || exception) {
                line.remove_prefix(exception ? 4 : 2);
                const size_t stop = FindSeparator(line, kHostEnd);
                if (stop == std::string_view::npos || line[stop] != '^')
                    continue;
                std::string_view options = line.substr(stop + 1);
                // ||host^$badfilter cancels ||host^.
                if (!exception && options == "$badfilter") {
                    exception = true;
                    options = { };
                }
                if (!options.empty()) {
                    if (options.front() != '$')
                        continue;
                    // Only options that keep it a block of the whole host.
                    bool whole = true;
                    for (options.remove_prefix(1); !options.empty() && whole;) {
                        const size_t comma = options.find(',');
                        const std::string_view option = options.substr(0, comma);
                        options = comma == std::string_view::npos ? std::string_view() : options.substr(comma + 1);
                        static constexpr std::string_view allowed[] = { "third-party", "3p", "all", "script", "image", "xhr",
                            "xmlhttprequest", "subdocument", "ping", "other", "important" };
                        whole = std::find(std::begin(allowed), std::end(allowed), option) != std::end(allowed);
                    }
                    if (!whole)
                        continue;
                }
                host = line.substr(0, stop);
            } else if (StartsWith(line, "0.0.0.0 ") || StartsWith(line, "127.0.0.1 ")) {
                host = Trim(line.substr(line.find(' ') + 1));
                host = host.substr(0, std::min(host.find_first_of(" \t#"), host.size()));
            } else
                continue;
            if (host.empty() || host.find('.') == std::string_view::npos || host.size() > 253)
                continue;
            std::string name = Lower(host);
            if (exception)
                excepted.insert(std::move(name));
            else
                hosts.push_back(std::move(name));
        }
    }
    std::sort(hosts.begin(), hosts.end());
    hosts.erase(std::unique(hosts.begin(), hosts.end()), hosts.end());
    hosts.erase(std::remove_if(hosts.begin(), hosts.end(), [&](const std::string& host) { return excepted.count(host); }), hosts.end());
    return hosts;
}

void HostIndex::clear()
{
    fEntries.clear();
    fNames.clear();
}

std::string MatchingRule(std::string_view text, std::string_view url)
{
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (line.empty() || line.front() == '!' || line.front() == '[' || StartsWith(line, "@@") || FindCosmetic(line))
            continue;
        std::string_view pattern = line;
        if (const size_t dollar = pattern.rfind('$'); dollar != std::string_view::npos)
            pattern = pattern.substr(0, dollar);
        if (pattern.size() > 2 && pattern.front() == '/' && pattern.back() == '/')
            continue; // regular expressions are not checked
        if (StartsWith(line, "0.0.0.0 ") || StartsWith(line, "127.0.0.1 ")) {
            std::string_view host = Trim(line.substr(line.find(' ') + 1));
            host = host.substr(0, std::min(host.find_first_of(" \t#"), host.size()));
            if (host.empty() || host == "localhost" || host == "0.0.0.0")
                continue;
            if (PatternMatches("||" + std::string(host) + "^", url))
                return std::string(line);
            continue;
        }
        if (pattern.empty() || pattern == "*" || pattern == "|" || pattern == "||")
            continue;
        // The longest literal piece must be in the address: most rules
        // fail here.
        std::string_view literal;
        for (size_t at = 0; at < pattern.size();) {
            const size_t stop = std::min(FindSeparator(pattern, kLiteralEnd, at), pattern.size());
            if (stop - at > literal.size())
                literal = pattern.substr(at, stop - at);
            at = stop + 1;
        }
        if (!literal.empty()) {
            const auto found = std::search(url.begin(), url.end(), literal.begin(), literal.end(),
                [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
            if (found == url.end())
                continue;
        }
        if (PatternMatches(pattern, url))
            return std::string(line);
    }
    return { };
}

void DocumentBlocks::clear()
{
    *this = DocumentBlocks();
}

void DocumentBlocks::Build(const std::vector<std::pair<std::string, std::string_view>>& lists)
{
    clear();
    for (size_t index = 0; index < lists.size() && index < kException; ++index) {
        fNames.push_back(lists[index].first);
        std::string_view text = lists[index].second;
        while (!text.empty()) {
            const size_t end = text.find('\n');
            std::string_view line = Trim(text.substr(0, end));
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            if (line.empty() || line.front() == '!' || line.front() == '[' || line.front() == '#')
                continue;
            const size_t dollar = line.rfind('$');
            if (dollar == std::string_view::npos || FindCosmetic(line))
                continue;
            const bool exception = StartsWith(line, "@@");
            std::string_view pattern = line.substr(exception ? 2 : 0, dollar - (exception ? 2 : 0));
            // Options: $document, $doc or $all, and only those that change
            // nothing for a page (popup, important).
            bool page = false, other = false;
            std::string_view options = line.substr(dollar + 1);
            while (!options.empty() && !other) {
                const size_t comma = options.find(',');
                const std::string option = Lower(Trim(options.substr(0, comma)));
                options = comma == std::string_view::npos ? std::string_view() : options.substr(comma + 1);
                if (option == "document" || option == "doc" || option == "all")
                    page = true;
                else if (option != "popup" && option != "important" && option != "subdocument" && option != "frame")
                    other = true;
            }
            if (!page || other || pattern.empty() || pattern == "*" || pattern == "|" || pattern == "||"
                || (pattern.size() > 1 && pattern.front() == '/' && pattern.back() == '/'))
                continue;
            const uint16_t list = exception ? kException : uint16_t(index);
            std::optional<uint64_t> anchor;
            // ||host^ (or ||host): the whole host.
            if (StartsWith(pattern, "||")) {
                std::string_view rest = pattern.substr(2);
                const size_t stop = std::min(FindSeparator(rest, kPatternHostEnd), rest.size());
                const std::string_view host = rest.substr(0, stop);
                if (host.empty() || host.find('.') == std::string_view::npos)
                    continue;
                const std::string_view tail = rest.substr(stop);
                if (tail.empty() || tail == "^" || tail == "^|") {
                    fHosts.emplace_back(HostDigest(host), list);
                    continue;
                }
                if (rest[stop] != '*') {
                    // Keyed by the host and the first part of the path when
                    // the pattern spells it out (the malware URL lists hold
                    // a quarter of a million addresses, most on two hosts).
                    anchor = HostDigest(host);
                    if (tail.front() == '/') {
                        const size_t segmentEnd = tail.find_first_of("/^*|?", 1);
                        if (segmentEnd != std::string_view::npos && segmentEnd > 1 && tail[segmentEnd] == '/')
                            anchor = HostDigest(tail.substr(0, segmentEnd), *anchor);
                    }
                }
            }
            Pattern entry {};
            entry.offset = uint32_t(fText.size());
            entry.length = uint16_t(std::min<size_t>(pattern.size(), 0xffff));
            entry.list = list;
            // Find the literal within the stored pattern. Both offsets
            // within that view and its length fit in 16 bits.
            const size_t start = fText.size();
            fText.append(pattern.substr(0, entry.length));
            for (size_t i = start; i < fText.size(); ++i)
                fText[i] = char(std::tolower(static_cast<unsigned char>(fText[i])));
            const auto stored = std::string_view(fText).substr(start);
            for (size_t at = 0; at < stored.size();) {
                const size_t stop = std::min(FindSeparator(stored, kLiteralEnd, at), stored.size());
                if (stop - at > entry.literalLength) {
                    entry.literalOffset = uint16_t(at);
                    entry.literalLength = uint16_t(stop - at);
                }
                at = stop + 1;
            }
            const auto literal = stored.substr(entry.literalOffset, entry.literalLength);
            entry.firstTrigram = literal.size() >= 3 ? Trigram(literal, 0) : 0xffff;
            entry.lastTrigram = literal.size() >= 3 ? Trigram(literal, literal.size() - 3) : 0xffff;
            if (anchor) fAnchored.push_back({ *anchor, entry });
            else fFree.push_back(entry);
        }
    }
    std::sort(fHosts.begin(), fHosts.end());
    fHosts.erase(std::unique(fHosts.begin(), fHosts.end()), fHosts.end());
    // Text offsets give the original list order within one digest.
    std::sort(fAnchored.begin(), fAnchored.end(), [](const AnchoredPattern& a, const AnchoredPattern& b) {
        return a.digest != b.digest ? a.digest < b.digest : a.pattern.offset < b.pattern.offset;
    });
    fHosts.shrink_to_fit();
    fAnchored.shrink_to_fit();
    fFree.shrink_to_fit();
    fText.shrink_to_fit();
}

uint16_t DocumentBlocks::Trigram(std::string_view text, size_t at)
{
    const uint32_t value = uint32_t(uint8_t(text[at])) | uint32_t(uint8_t(text[at + 1])) << 8 | uint32_t(uint8_t(text[at + 2])) << 16;
    return uint16_t((value * 2654435761u) >> 20) % kTrigramBits;
}

// url in lower case; trigrams: its Trigram() bits.
bool DocumentBlocks::Matches(const Pattern& entry, std::string_view url, const uint64_t* trigrams) const
{
    auto present = [&](uint16_t bit) { return bit == 0xffff || (trigrams[bit / 64] >> (bit % 64) & 1); };
    if (!present(entry.firstTrigram) || !present(entry.lastTrigram))
        return false;
    const std::string_view pattern(fText.data() + entry.offset, entry.length);
    const auto literal = pattern.substr(entry.literalOffset, entry.literalLength);
    if (!literal.empty() && url.find(literal) == std::string_view::npos)
        return false;
    return PatternMatches(pattern, url);
}

std::string DocumentBlocks::ListFor(std::string_view address) const
{
    if (fHosts.empty() && !Patterns())
        return { };
    const std::string lowered = Lower(address);
    const std::string_view url = lowered;
    uint64_t trigrams[kTrigramBits / 64] = { };
    for (size_t at = 0; at + 3 <= url.size(); ++at) {
        const uint16_t bit = Trigram(url, at);
        trigrams[bit / 64] |= uint64_t(1) << (bit % 64);
    }
    const size_t scheme = url.find("://");
    if (scheme == std::string_view::npos)
        return { };
    std::string_view host = url.substr(scheme + 3);
    host = host.substr(0, std::min(host.find_first_of("/:?#"), host.size()));
    if (const size_t at = host.rfind('@'); at != std::string_view::npos)
        host.remove_prefix(at + 1);
    // The first blocking list, unless an exception matches.
    uint16_t blocked = kException;
    auto consider = [&](uint16_t list) {
        if (list != kException && (blocked == kException || list < blocked))
            blocked = list;
    };
    // The first part of the path ("/user" of /user/repo/...).
    std::string_view segment;
    {
        const size_t hostEnd = size_t(host.data() + host.size() - url.data());
        const size_t pathStart = url.find('/', hostEnd);
        const size_t queryStart = std::min(url.find_first_of("?#", hostEnd), url.size());
        if (pathStart < queryStart) {
            const size_t segmentEnd = url.find('/', pathStart + 1);
            if (segmentEnd < queryStart && segmentEnd > pathStart + 1)
                segment = url.substr(pathStart, segmentEnd - pathStart);
        }
    }
    bool excepted = false;
    auto checkPattern = [&](const Pattern& entry) {
        if (entry.list != kException && entry.list >= blocked) return;
        if (!Matches(entry, url, trigrams)) return;
        if (entry.list == kException)
            excepted = true;
        else
            blocked = entry.list;
    };
    auto lookAnchored = [&](uint64_t digest) {
        auto first = std::lower_bound(fAnchored.begin(), fAnchored.end(), digest,
            [](const AnchoredPattern& entry, uint64_t key) { return entry.digest < key; });
        for (; first != fAnchored.end() && first->digest == digest && !excepted; ++first)
            checkPattern(first->pattern);
    };
    for (std::string_view part = host; !part.empty() && !excepted;) {
        const uint64_t digest = HostDigest(part);
        for (auto found = std::lower_bound(fHosts.begin(), fHosts.end(), digest,
                 [](const auto& entry, uint64_t key) { return entry.Digest() < key; });
             found != fHosts.end() && found->Digest() == digest; ++found) {
            if (found->list == kException)
                excepted = true;
            else
                consider(found->list);
        }
        lookAnchored(digest);
        if (!segment.empty())
            lookAnchored(HostDigest(segment, digest));
        const size_t dot = part.find('.');
        if (dot == std::string_view::npos)
            break;
        part.remove_prefix(dot + 1);
    }
    for (const auto& pattern : fFree) {
        if (excepted) break;
        checkPattern(pattern);
    }
    if (excepted || blocked == kException)
        return { };
    return fNames[blocked];
}

} // namespace summit::contentblocker
