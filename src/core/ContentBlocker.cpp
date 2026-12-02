#include "ContentBlocker.h"
#include <openssl/evp.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <set>
#include <unordered_map>
#include <unordered_set>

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
        if (inHost && (c == '/' || c == '^' || c == '*' || c == ':' || c == '?'))
            inHost = false;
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
    { "#@?#", CosmeticKind::Unsupported },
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
    return false;
}

struct NetworkRule {
    bool exception = false;
    bool important = false;
    bool matchCase = false;
    bool page = false;     // @@...$document: no blocking on these pages
    bool hidePage = false; // @@...$elemhide: no element hiding on these pages
    bool genericHidePage = false; // @@...$generichide: only the hiding rules for the site
    bool genericBlockPage = false; // @@...$genericblock: only the blocks for the site
    uint32_t types = 0;
    std::optional<bool> thirdParty;
    Domains domains;
    Filter filter;
};

struct HidingRule {
    // Generic: on every site but the excluded ones ("*example.com"), or on
    // every site at all when one of the lists has it without exclusions.
    bool generic = false, everywhere = false;
    std::set<std::string> include, exclude;
};

class Converter {
public:
    explicit Converter(const Options& options)
        : fOptions(options)
    {
    }
    void CollectBadfilters(std::string_view text);
    void AddList(std::string_view text);
    // Converts one rule; false when it was not a rule (comment, directive).
    void AddLine(std::string_view line);
    // keepAlone: write out exceptions even without blocks (for ConvertRule).
    Converted Finish(bool keepAlone = false);

    Stats fStats;
    // Blocks for any site and those for some sites ($domain=), kept apart so
    // that $genericblock exceptions can come between them; likewise
    // $generichide exceptions between generic and site-specific hiding.
    std::vector<std::string> fGenericBlocks, fSiteBlocks, fExceptions, fImportant, fPageExceptions;
    std::vector<std::string> fGenericBlockPageExceptions, fGenericHidePageExceptions, fHidePageExceptions;

private:
    void Unsupported(const std::string& kind)
    {
        ++fStats.unsupported;
        ++fStats.unsupportedKinds[kind];
    }
    void AddNetwork(std::string_view line);
    void AddCosmetic(std::string_view line, size_t at, const CosmeticKind&);
    bool ParseOptions(std::string_view options, NetworkRule&);
    std::string Trigger(const NetworkRule&, bool block) const;
    static std::string BadfilterKey(std::string_view line);

    Options fOptions;
    std::unordered_set<std::string> fBadfilters;
    // The rules written so far, by hash: a list repeats rules of another.
    std::unordered_set<size_t> fSeen;
    // Element hiding, in the order the lists first name each selector.
    std::vector<std::string> fSelectors;
    std::unordered_map<std::string, HidingRule> fHiding;
    // #@# exceptions: selector -> sites ("" for every site).
    std::unordered_map<std::string, std::set<std::string>> fUnhide;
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

void Converter::AddList(std::string_view text)
{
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
    AddNetwork(line);
}

bool Converter::ParseOptions(std::string_view options, NetworkRule& rule)
{
    uint32_t include = 0, exclude = 0;
    while (!options.empty()) {
        const size_t comma = options.find(',');
        std::string_view option = Trim(options.substr(0, comma));
        options = comma == std::string_view::npos ? std::string_view() : options.substr(comma + 1);
        if (option.empty())
            continue;
        const bool negated = option.front() == '~';
        if (negated)
            option.remove_prefix(1);
        std::string_view value;
        if (const size_t equals = option.find('='); equals != std::string_view::npos) {
            value = option.substr(equals + 1);
            option = option.substr(0, equals);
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
        if (name == "redirect" || name == "rewrite" || name == "empty" || name == "mp4") {
            // The point of these rules is the harmless stand-in they answer
            // with (#321): uBlock Origin's lists use them to keep a site's
            // video player working. Blocking alone breaks what they fix.
            Unsupported("redirect");
            return false;
        }
        if (name == "webrtc" || name == "object-subrequest") {
            // Request kinds that do not exist (any more).
            exclude |= kDefaultTypes | Popup;
            continue;
        }
        Unsupported(name.empty() ? std::string("invalid") : name);
        return false;
    }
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

std::string Converter::Trigger(const NetworkRule& rule, bool block) const
{
    std::string out = "{\"url-filter\":";
    AppendJSONString(out, rule.filter.urlFilter);
    if (!rule.filter.alternatives.empty()) {
        out += ",\"url-filter-alternatives\":";
        AppendJSONList(out, rule.filter.alternatives);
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
    std::optional<bool> thirdParty = rule.thirdParty;
    if (block && fOptions.level == Level::Standard)
        thirdParty = true;
    if (thirdParty)
        out += *thirdParty ? ",\"load-type\":[\"third-party\"]" : ",\"load-type\":[\"first-party\"]";
    if (!rule.domains.include.empty()) {
        out += ",\"if-domain\":";
        AppendJSONList(out, rule.domains.include);
    } else if (!rule.domains.exclude.empty()) {
        out += ",\"unless-domain\":";
        AppendJSONList(out, rule.domains.exclude);
    }
    out += '}';
    return out;
}

void Converter::AddNetwork(std::string_view line)
{
    if (!fBadfilters.empty() && fBadfilters.count(BadfilterKey(line))) {
        ++fStats.badfiltered;
        return;
    }
    NetworkRule rule;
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
            ++fStats.invalid;
        else
            Unsupported(kind);
        return;
    }
    if (rule.domains.lostInclude)
        ++fStats.unsupportedKinds["domain-entry"];
    if (!rule.domains.include.empty() && !rule.domains.exclude.empty())
        ++fStats.unsupportedKinds["domain-exclusion"];

    const bool block = !rule.exception;
    if (block && fOptions.level == Level::Standard && rule.thirdParty == false) {
        // A rule for the site's own requests: Standard spares them.
        ++fStats.otherLevel;
        return;
    }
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

    std::string json = "{\"trigger\":" + Trigger(rule, block) + ",\"action\":{\"type\":\""
        + (block ? "block" : "ignore-previous-rules") + "\"}}";
    if (!fSeen.insert(std::hash<std::string> { }(json)).second) {
        ++fStats.duplicates;
        return;
    }
    if (rule.exception) {
        ++fStats.exceptions;
        fExceptions.push_back(std::move(json));
    } else {
        ++fStats.blocks;
        (rule.important ? fImportant : rule.domains.include.empty() ? fGenericBlocks : fSiteBlocks).push_back(std::move(json));
    }
}

void Converter::AddCosmetic(std::string_view line, size_t at, const CosmeticKind& kind)
{
    switch (kind.kind) {
    case CosmeticKind::Scriptlet:
        Unsupported("scriptlet");
        return;
    case CosmeticKind::Html:
        Unsupported("html");
        return;
    case CosmeticKind::Procedural:
    case CosmeticKind::Unsupported:
        Unsupported("procedural");
        return;
    case CosmeticKind::Hide:
    case CosmeticKind::Unhide:
        break;
    }
    const std::string_view selector = Trim(line.substr(at + kind.separator.size()));
    if (selector.empty() || selector.size() > kMaxSelector || BraceOutsideQuotes(selector)
        || selector.front() == '+' || selector.front() == '^') {
        ++fStats.invalid;
        return;
    }
    if (ProceduralSelector(selector)) {
        Unsupported("procedural");
        return;
    }
    const Domains domains = ParseDomains(line.substr(0, at), ',');
    std::string key(selector);
    if (kind.kind == CosmeticKind::Unhide) {
        auto& sites = fUnhide[key];
        if (domains.include.empty() && !domains.lostInclude)
            sites.insert("");
        sites.insert(domains.include.begin(), domains.include.end());
        return;
    }
    if (domains.lostInclude && domains.include.empty()) {
        Unsupported("domain-entity");
        return;
    }
    auto [entry, inserted] = fHiding.try_emplace(key);
    if (inserted)
        fSelectors.push_back(key);
    else
        ++fStats.duplicates;
    HidingRule& rule = entry->second;
    if (domains.include.empty()) {
        // Generic, maybe with sites it is not for ("~example.com##.ad").
        rule.generic = true;
        if (domains.exclude.empty())
            rule.everywhere = true;
        rule.exclude.insert(domains.exclude.begin(), domains.exclude.end());
        return;
    }
    rule.include.insert(domains.include.begin(), domains.include.end());
    if (!domains.exclude.empty())
        ++fStats.unsupportedKinds["domain-exclusion"];
}

Converted Converter::Finish(bool keepAlone)
{
    Converted result;
    // Element hiding: generic rules first (WebKit compiles those that apply
    // on every site into one style sheet shared by every page), then those
    // with sites, then the page exceptions, which stop all of them.
    std::vector<std::string> universal, genericExcept, specific;
    for (const auto& selector : fSelectors) {
        const HidingRule& rule = fHiding[selector];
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
            if (!fOptions.genericHiding)
                continue;
            std::set<std::string> exclude;
            if (!rule.everywhere)
                exclude = rule.exclude;
            exclude.insert(unhidden.begin(), unhidden.end());
            if (exclude.empty())
                universal.push_back("{\"trigger\":{\"url-filter\":\".*\"}" + action);
            else {
                std::string trigger = "{\"trigger\":{\"url-filter\":\".*\",\"unless-domain\":";
                AppendJSONList(trigger, std::vector<std::string>(exclude.begin(), exclude.end()));
                genericExcept.push_back(trigger + "}" + action);
            }
            ++fStats.hiding;
            continue;
        }
        std::vector<std::string> include;
        for (const auto& entry : rule.include) {
            if (!unhiddenOn(entry))
                include.push_back(entry);
        }
        if (include.empty())
            continue;
        std::string trigger = "{\"trigger\":{\"url-filter\":\".*\",\"resource-type\":[\"document\"],\"if-domain\":";
        AppendJSONList(trigger, include);
        specific.push_back(trigger + "}" + action);
        ++fStats.hiding;
    }

    // A run of rules of one kind: rules[begin, end).
    struct Run {
        const std::vector<std::string>* rules;
        size_t begin = 0, end = std::string::npos;
    };
    auto assemble = [](RuleList& list, std::initializer_list<Run> runs) {
        size_t size = 2;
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
    const bool anyNetwork = !fExceptions.empty() || !fPageExceptions.empty() || !fGenericBlockPageExceptions.empty();
    const size_t blocks = fGenericBlocks.size() + fSiteBlocks.size();
    if (blocks || !fImportant.empty() || (keepAlone && anyNetwork)) {
        const size_t perPart = std::max<size_t>(fOptions.partBlocks, 1);
        const size_t parts = std::max<size_t>((blocks + perPart - 1) / perPart, 1);
        const size_t generic = fGenericBlocks.size();
        for (size_t part = 0; part < parts; ++part) {
            // This part's share of the blocks, generic ones first.
            const size_t first = part * blocks / parts, last = (part + 1) * blocks / parts;
            RuleList list;
            assemble(list, { { &fGenericBlocks, std::min(first, generic), std::min(last, generic) }, { &fGenericBlockPageExceptions },
                { &fSiteBlocks, first > generic ? first - generic : 0, last > generic ? last - generic : 0 }, { &fExceptions },
                { &fImportant, 0, part + 1 == parts ? std::string::npos : 0 }, { &fPageExceptions } });
            result.network.push_back(std::move(list));
        }
    }
    const bool anyHiding = !fHidePageExceptions.empty() || !fGenericHidePageExceptions.empty();
    if (!universal.empty() || !genericExcept.empty() || !specific.empty() || (keepAlone && anyHiding))
        assemble(result.hiding, { { &universal }, { &genericExcept }, { &fGenericHidePageExceptions }, { &specific }, { &fHidePageExceptions } });
    result.stats = fStats;
    return result;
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
        if (!info.expires && StartsWith(line, "Expires:")) {
            std::string_view value = Trim(line.substr(8));
            int64_t number = 0;
            size_t i = 0;
            while (i < value.size() && std::isdigit(static_cast<unsigned char>(value[i])))
                number = number * 10 + (value[i++] - '0');
            const std::string_view unit = Trim(value.substr(i));
            if (number > 0 && number < 1000)
                info.expires = number * (StartsWith(unit, "h") ? 3600 : 86400);
        }
    }
    return info;
}

const std::vector<FilterList>& DefaultLists()
{
    static const std::vector<FilterList> lists {
        { "easylist", "EasyList", { "https://easylist.to/easylist/easylist.txt", "https://easylist-downloads.adblockplus.org/easylist.txt" },
            "GPL-3.0-or-later or CC BY-SA 3.0 (easylist.to/pages/licence.html)" },
        { "easyprivacy", "EasyPrivacy", { "https://easylist.to/easylist/easyprivacy.txt", "https://easylist-downloads.adblockplus.org/easyprivacy.txt" },
            "GPL-3.0-or-later or CC BY-SA 3.0 (easylist.to/pages/licence.html)" },
        // uBlock Origin's exceptions for what the lists above break.
        { "ublock-unbreak", "uBlock filters – Unbreak", { "https://ublockorigin.github.io/uAssets/filters/unbreak.txt",
            "https://ublockorigin.pages.dev/filters/unbreak.txt" }, "GPL-3.0 (github.com/uBlockOrigin/uAssets)" },
    };
    return lists;
}

bool LooksLikeFilterList(std::string_view text)
{
    if (text.size() < 1024 || text.find('\0') != std::string_view::npos)
        return false;
    const std::string_view head = Trim(text.substr(0, 256));
    if (!StartsWith(head, "[Adblock") && !StartsWith(head, "!"))
        return false;
    size_t rules = 0;
    while (!text.empty() && rules < 200) {
        const size_t end = text.find('\n');
        const std::string_view line = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        if (!line.empty() && line.front() != '!' && line.front() != '[' && line.find_first_of(" \t<") == std::string_view::npos)
            ++rules;
    }
    return rules >= 200;
}

std::string ConversionKey(Level level, const std::vector<std::string_view>& lists)
{
    // Bump when the converter's output changes for the same input.
    constexpr std::string_view converterVersion = "summit-content-blocker-2";
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context || !EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr))
        return { };
    auto add = [&](std::string_view text) {
        const uint64_t size = text.size();
        EVP_DigestUpdate(context.get(), &size, sizeof(size));
        EVP_DigestUpdate(context.get(), text.data(), text.size());
    };
    add(converterVersion);
    add(LevelName(level));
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

size_t Converted::NetworkRules() const
{
    size_t rules = 0;
    for (const auto& part : network)
        rules += part.rules;
    return rules;
}

Options OptionsForLevel(Level level)
{
    Options options;
    options.level = level;
    options.genericHiding = level == Level::Aggressive;
    return options;
}

Converted Convert(const std::vector<std::string_view>& lists, const Options& options)
{
    if (options.level == Level::Off)
        return { };
    Converter converter(options);
    for (auto text : lists)
        converter.CollectBadfilters(text);
    for (auto text : lists)
        converter.AddList(text);
    return converter.Finish();
}

std::vector<std::string> ConvertRule(std::string_view line, const Options& options)
{
    Converter converter(options);
    converter.AddLine(line);
    Converted converted = converter.Finish(true);
    std::vector<std::string> rules;
    std::vector<const RuleList*> lists;
    for (const auto& part : converted.network)
        lists.push_back(&part);
    lists.push_back(&converted.hiding);
    for (const auto* list : lists) {
        if (list->json.size() <= 2)
            continue;
        std::string_view json(list->json);
        json = json.substr(1, json.size() - 2);
        while (!json.empty()) {
            const size_t end = json.find(",\n");
            rules.emplace_back(json.substr(0, end));
            json = end == std::string_view::npos ? std::string_view() : json.substr(end + 2);
        }
    }
    return rules;
}

bool HostInSite(std::string_view host, std::string_view site)
{
    if (site.empty() || host.size() < site.size())
        return false;
    if (host.size() == site.size())
        return host == site;
    return EndsWith(host, site) && host[host.size() - site.size() - 1] == '.';
}

} // namespace summit::contentblocker
