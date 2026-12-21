#include "SiteSearch.h"
#include "Bangs.h"
#include <algorithm>
#include <nlohmann/json.hpp>

namespace summit {
namespace {
constexpr std::string_view kTerms = "{searchTerms}";

char LowerASCII(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

std::string Lower(std::string_view text)
{
    std::string lower(text);
    for (auto& c : lower) c = LowerASCII(c);
    return lower;
}

bool Blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
bool Control(char c) { return static_cast<unsigned char>(c) < 32 || c == 127; }

size_t Count(std::string_view text, std::string_view part)
{
    size_t count = 0;
    for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size())) ++count;
    return count;
}

void ReplaceAll(std::string& text, std::string_view from, std::string_view to)
{
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
}

std::string_view WithoutWWW(std::string_view host)
{
    return host.starts_with("www.") ? host.substr(4) : host;
}

// A %s address as the user or a page gave it. `field` names it in the error.
std::string CheckAddress(std::string& address, const std::string& field)
{
    address = Trim(address);
    if (address.size() > kMaxEngineAddress) return "The " + field + " is too long.";
    ReplaceAll(address, kTerms, "%s");
    if (address.find("://") == std::string::npos) address.insert(0, "https://");
    const auto scheme = Lower(address.substr(0, address.find("://")));
    if (scheme != "https" && scheme != "http") return "The " + field + " must start with https:// or http://.";
    address.replace(0, scheme.size(), scheme);
    if (std::any_of(address.begin(), address.end(), [](char c) { return Blank(c) || Control(c) || c == '\\'; }))
        return "The " + field + " cannot contain spaces.";
    const auto start = scheme.size() + 3;
    const auto end = std::min(address.find_first_of("/?#", start), address.size());
    const auto authority = std::string_view(address).substr(start, end - start);
    // What is typed must never choose the site it is sent to.
    if (authority.find('%') != std::string_view::npos) return "Put %s after the site's name in the " + field + ".";
    if (authority.empty() || AddressHost(address).empty()) return "The " + field + " needs a site, such as example.com.";
    if (authority.find('@') != std::string_view::npos) return "The " + field + " cannot contain a user name.";
    const auto places = Count(address, "%s");
    if (!places) return "The " + field + " needs %s where the search text goes.";
    if (places > 1) return "The " + field + " can have only one %s.";
    return {};
}

// A minimal reader for OpenSearch descriptions: elements, attributes and
// text. Anything that is not plain, well-formed enough XML ends the reading.
class Description {
public:
    explicit Description(std::string_view text) : fText(text) {}

    struct Tag {
        std::string name; // without its namespace prefix
        std::vector<std::pair<std::string, std::string>> attributes;
        bool closing = false, empty = false;
        std::string Get(std::string_view attribute) const
        {
            for (const auto& [name, value] : attributes)
                if (name == attribute) return value;
            return {};
        }
    };

    // The next tag, with the text before it; false at the end or on bad markup.
    bool Next(Tag& tag, std::string& text)
    {
        text.clear();
        while (fAt < fText.size()) {
            const auto open = fText.find('<', fAt);
            if (open == std::string_view::npos) return false;
            text += Decode(fText.substr(fAt, open - fAt));
            fAt = open;
            const auto rest = fText.substr(fAt);
            if (rest.starts_with("<!--")) { if (!Skip("-->")) return false; continue; }
            if (rest.starts_with("<?")) { if (!Skip("?>")) return false; continue; }
            if (rest.starts_with("<![CDATA[")) {
                const auto end = rest.find("]]>");
                if (end == std::string_view::npos) return false;
                text += rest.substr(9, end - 9);
                fAt += end + 3;
                continue;
            }
            // <!DOCTYPE …>, <!ENTITY …>.
            if (rest.starts_with("<!")) { fRefused = true; return false; }
            return ReadTag(tag);
        }
        return false;
    }
    bool Refused() const { return fRefused; }

private:
    bool Skip(std::string_view end)
    {
        const auto found = fText.find(end, fAt);
        if (found == std::string_view::npos) return false;
        fAt = found + end.size();
        return true;
    }

    void SkipBlanks() { while (fAt < fText.size() && Blank(fText[fAt])) ++fAt; }

    std::string Name()
    {
        const auto start = fAt;
        while (fAt < fText.size() && !Blank(fText[fAt]) && std::string_view("=/><\"'").find(fText[fAt]) == std::string_view::npos) ++fAt;
        auto name = fText.substr(start, fAt - start);
        if (const auto colon = name.rfind(':'); colon != std::string_view::npos && !name.starts_with("xmlns")) name.remove_prefix(colon + 1);
        return std::string(name);
    }

    bool ReadTag(Tag& tag)
    {
        tag = {};
        ++fAt;
        if (fAt < fText.size() && fText[fAt] == '/') { tag.closing = true; ++fAt; }
        tag.name = Name();
        if (tag.name.empty()) return false;
        while (true) {
            SkipBlanks();
            if (fAt >= fText.size()) return false;
            if (fText[fAt] == '>') { ++fAt; return true; }
            if (fText[fAt] == '/') { tag.empty = true; ++fAt; continue; }
            auto name = Name();
            SkipBlanks();
            if (name.empty() || fAt >= fText.size() || fText[fAt] != '=' || tag.attributes.size() >= 32) return false;
            ++fAt;
            SkipBlanks();
            if (fAt >= fText.size() || (fText[fAt] != '"' && fText[fAt] != '\'')) return false;
            const char quote = fText[fAt++];
            const auto end = fText.find(quote, fAt);
            if (end == std::string_view::npos) return false;
            tag.attributes.emplace_back(std::move(name), Decode(fText.substr(fAt, end - fAt)));
            fAt = end + 1;
        }
    }

    // The five predefined entities and character references; others stay as
    // they are written.
    static std::string Decode(std::string_view text)
    {
        std::string out;
        for (size_t i = 0; i < text.size(); ++i) {
            const auto end = text[i] == '&' ? text.find(';', i) : std::string_view::npos;
            if (end == std::string_view::npos || end - i > 10) { out += text[i]; continue; }
            const auto name = text.substr(i + 1, end - i - 1);
            uint32_t code = 0;
            if (name == "amp") code = '&';
            else if (name == "lt") code = '<';
            else if (name == "gt") code = '>';
            else if (name == "quot") code = '"';
            else if (name == "apos") code = '\'';
            else if (name.size() > 1 && name[0] == '#') {
                const bool hex = name[1] == 'x' || name[1] == 'X';
                for (char c : name.substr(hex ? 2 : 1)) {
                    const char lower = LowerASCII(c);
                    const int digit = lower >= '0' && lower <= '9' ? lower - '0' : hex && lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
                    if (digit < 0 || code > 0x10ffff) { code = 0; break; }
                    code = code * (hex ? 16 : 10) + static_cast<uint32_t>(digit);
                }
            }
            if (!code || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) { out += text[i]; continue; }
            if (code < 0x80) out += static_cast<char>(code);
            else if (code < 0x800) { out += static_cast<char>(0xc0 | (code >> 6)); out += static_cast<char>(0x80 | (code & 63)); }
            else if (code < 0x10000) {
                out += static_cast<char>(0xe0 | (code >> 12)); out += static_cast<char>(0x80 | ((code >> 6) & 63));
                out += static_cast<char>(0x80 | (code & 63));
            } else {
                out += static_cast<char>(0xf0 | (code >> 18)); out += static_cast<char>(0x80 | ((code >> 12) & 63));
                out += static_cast<char>(0x80 | ((code >> 6) & 63)); out += static_cast<char>(0x80 | (code & 63));
            }
            i = end;
        }
        return out;
    }

    std::string_view fText;
    size_t fAt = 0;
    bool fRefused = false;
};

// An OpenSearch template's parameters: the terms stay, the ones Summit has
// an answer for are filled in, optional ones go. False for one it cannot fill.
bool FillTemplate(std::string& address)
{
    std::string out;
    for (size_t i = 0; i < address.size();) {
        const auto end = address[i] == '{' ? address.find('}', i) : std::string::npos;
        if (end == std::string::npos) { out += address[i++]; continue; }
        auto name = address.substr(i + 1, end - i - 1);
        i = end + 1;
        const bool optional = !name.empty() && name.back() == '?';
        if (optional) name.pop_back();
        if (name == "searchTerms") out += kTerms;
        else if (name == "inputEncoding" || name == "outputEncoding") out += "UTF-8";
        else if (optional) continue;
        else if (name == "startPage" || name == "startIndex") out += '1';
        else if (name == "count") out += "20";
        else if (name == "language") out += '*';
        else return false;
    }
    address = std::move(out);
    return true;
}
}

const char* const kOpenSearchLinksScript = R"JS((() => JSON.stringify([...document.querySelectorAll('link[rel~="search" i][href]')]
    .filter(link => /^\s*application\/opensearchdescription\+xml\s*(;|$)/i.test(link.type)).slice(0, 10)
    .map(link => ({ title: String(link.title || "").slice(0, 200), url: String(link.href).slice(0, 2048) }))))())JS";

bool IsCustomEngineID(std::string_view id)
{
    constexpr std::string_view prefix = "custom:";
    return id.size() == prefix.size() + 16 && id.starts_with(prefix)
        && id.find_first_not_of("0123456789abcdef", prefix.size()) == std::string_view::npos;
}

std::string CheckCustomEngine(CustomEngine& engine, const CustomEngines& others)
{
    engine.name = DisplayText(engine.name, kMaxEngineName);
    if (engine.name.empty()) return "Enter a name.";
    engine.keyword = Lower(Trim(engine.keyword));
    if (engine.keyword.size() > kMaxEngineKeyword) return "The keyword is too long.";
    if (std::any_of(engine.keyword.begin(), engine.keyword.end(), [](char c) { return Blank(c) || Control(c); }))
        return "A keyword is one word.";
    // "!w" stays a bang's, and "a/b" or "a:b" an address.
    if (engine.keyword.starts_with("!")) return "A keyword cannot start with “!”.";
    if (engine.keyword.find_first_of("/:?#\\") != std::string::npos) return "A keyword cannot contain / : ? # or \\.";
    if (auto error = CheckAddress(engine.address, "address"); !error.empty()) return error;
    if (engine.suggestions = Trim(engine.suggestions); !engine.suggestions.empty())
        if (auto error = CheckAddress(engine.suggestions, "suggestions address"); !error.empty()) return error;
    if (!engine.keyword.empty())
        for (const auto& [id, other] : others)
            if (id != engine.id && other.keyword == engine.keyword)
                return "“" + engine.keyword + "” is already the keyword of " + other.name + ".";
    return {};
}

SearchEngine AsSearchEngine(const CustomEngine& engine)
{
    SearchEngine result{engine.id, engine.name, engine.address, engine.keyword};
    ReplaceAll(result.urlTemplate, "%s", kTerms);
    result.suggestTemplate = engine.suggestions;
    ReplaceAll(result.suggestTemplate, "%s", kTerms);
    return result;
}

std::vector<OpenSearchLink> ParseOpenSearchLinks(std::string_view text, std::string_view pageURL)
{
    std::vector<OpenSearchLink> links;
    if (text.size() > 64 * 1024) return links;
    const auto list = nlohmann::json::parse(text, nullptr, false);
    if (!list.is_array()) return links;
    for (const auto& item : list) {
        if (links.size() == 10) break;
        if (!item.is_object()) continue;
        const auto title = item.find("title"), address = item.find("url");
        if (address == item.end() || !address->is_string()) continue;
        const auto url = WebActionURL(address->get_ref<const std::string&>());
        if (url.empty() || url.size() > kMaxEngineAddress || (pageURL.starts_with("https://") && !url.starts_with("https://"))) continue;
        if (std::any_of(links.begin(), links.end(), [&](const auto& link) { return link.url == url; })) continue;
        auto name = title != item.end() && title->is_string() ? DisplayText(title->get_ref<const std::string&>(), kMaxEngineName) : std::string();
        if (name.empty()) name = std::string(WithoutWWW(AddressHost(url)));
        links.push_back({std::move(name), url});
    }
    return links;
}

std::optional<CustomEngine> ParseOpenSearch(std::string_view xml, std::string& error)
{
    constexpr auto kUnusable = "This site's search description cannot be used.";
    error = kUnusable;
    if (xml.size() > kMaxOpenSearchBytes || xml.find('\0') != std::string_view::npos) return std::nullopt;
    if (xml.starts_with("\xef\xbb\xbf")) xml.remove_prefix(3);
    Description reader(xml);
    Description::Tag tag;
    std::string text, shortName, longName, address, suggestions;
    bool root = false, post = false;
    // The Url element whose Param children follow.
    std::string* open = nullptr;
    const auto finish = [&] {
        if (open && !FillTemplate(*open)) open->clear();
        open = nullptr;
    };
    while (reader.Next(tag, text)) {
        if (!root) {
            if (tag.closing || tag.name != "OpenSearchDescription") return std::nullopt;
            root = true;
            continue;
        }
        if (tag.closing) {
            if (tag.name == "ShortName" && shortName.empty()) shortName = DisplayText(text, kMaxEngineName);
            else if (tag.name == "LongName" && longName.empty()) longName = DisplayText(text, kMaxEngineName);
            else if (tag.name == "Url") finish();
            else if (tag.name == "OpenSearchDescription") break;
            continue;
        }
        if (tag.name == "Url") {
            finish();
            const auto type = Lower(Trim(tag.Get("type"))), rel = Lower(tag.Get("rel"));
            const bool results = type == "text/html" || type == "application/xhtml+xml", suggest = type == "application/x-suggestions+json";
            auto method = Lower(tag.Get("method"));
            if ((!results && !suggest) || (!rel.empty() && rel != "results" && rel != "suggestions")) continue;
            if (!method.empty() && method != "get") { post |= results; continue; }
            auto& target = results ? address : suggestions;
            if (!target.empty()) continue;
            target = tag.Get("template");
            open = &target;
            if (tag.empty) finish();
        } else if (tag.name == "Param" && open) {
            // Mozilla's <Param name="q" value="{searchTerms}"/>.
            const auto name = tag.Get("name"), value = tag.Get("value");
            if (name.empty() || open->size() + name.size() + value.size() > kMaxEngineAddress) continue;
            *open += open->find('?') == std::string::npos ? '?' : '&';
            *open += PercentEncode(name) + '=';
            // Its value may be a parameter ({searchTerms}) or plain text.
            *open += value.find('{') == std::string::npos ? PercentEncode(value) : value;
        }
    }
    if (!root || reader.Refused()) return std::nullopt;
    finish();
    if (address.empty() && post) {
        error = "This site's search takes no address, so it cannot be added.";
        return std::nullopt;
    }
    CustomEngine engine;
    engine.name = shortName.empty() ? longName : shortName;
    engine.address = std::move(address);
    engine.suggestions = std::move(suggestions);
    if (engine.address.empty()) return std::nullopt;
    if (engine.name.empty()) engine.name = std::string(WithoutWWW(AddressHost(engine.address)));
    // Suggestions Summit cannot use are no reason to refuse the engine.
    if (!engine.suggestions.empty() && !CheckAddress(engine.suggestions, {}).empty()) engine.suggestions.clear();
    if (auto wrong = CheckCustomEngine(engine); !wrong.empty()) return std::nullopt;
    error.clear();
    return engine;
}

std::optional<SiteSearchMode::Site> SiteSearchMode::Find(std::string_view typed, bool privateMode, const Keyword& bookmarkKeyword)
{
    const auto word = Trim(typed);
    if (word.empty() || word.size() > 300 || word.front() == '!'
        || std::any_of(word.begin(), word.end(), [](char c) { return Blank(c) || Control(c); })) return std::nullopt;
    if (bookmarkKeyword && bookmarkKeyword(word)) return std::nullopt;
    auto engines = SearchEngines();
    if (privateMode) std::erase_if(engines, [](const auto& engine) { return engine.id.starts_with("extension:"); });
    // The user's own first.
    std::stable_partition(engines.begin(), engines.end(), [](const auto& engine) { return IsCustomEngineID(engine.id); });
    auto host = Lower(word);
    const auto site = [](const SearchEngine& engine) {
        return Site{engine.name, std::string(WithoutWWW(AddressHost(engine.urlTemplate))), engine.urlTemplate, {}};
    };
    for (const auto& engine : engines)
        if (!engine.keyword.empty() && Lower(engine.keyword) == host) return site(engine);
    for (std::string_view scheme : {"https://", "http://"})
        if (host.starts_with(scheme)) { host.erase(0, scheme.size()); break; }
    if (host.ends_with('/')) host.pop_back();
    if (host.starts_with("www.")) host.erase(0, 4);
    if (host.find('.') == std::string::npos || host.find_first_of("/?#@:") != std::string::npos) return std::nullopt;
    for (const auto& engine : engines)
        if (WithoutWWW(AddressHost(engine.urlTemplate)) == host) return site(engine);
    if (auto bang = bangs::ForHost(host)) return Site{std::move(bang->name), std::move(host), {}, std::move(bang->trigger)};
    return std::nullopt;
}

std::string SiteSearchMode::Hint(std::string_view text, bool privateMode, const Keyword& bookmarkKeyword) const
{
    if (fSite) return {};
    const auto site = Find(text, privateMode, bookmarkKeyword);
    return site ? "Search " + site->name : std::string();
}

bool SiteSearchMode::Enter(std::string_view text, bool privateMode, const Keyword& bookmarkKeyword)
{
    if (fSite) return false;
    fSite = Find(text, privateMode, bookmarkKeyword);
    fTyped = fSite ? std::string(text) : std::string();
    return fSite.has_value();
}

std::string SiteSearchMode::Label() const { return fSite ? "Search " + fSite->name : std::string(); }
std::string SiteSearchMode::Host() const { return fSite ? fSite->host : std::string(); }

std::string SiteSearchMode::URL(std::string_view text) const
{
    if (!fSite) return {};
    const auto terms = Trim(text);
    if (!fSite->trigger.empty()) {
        auto bang = bangs::Resolve("!" + fSite->trigger + (terms.empty() ? "" : " " + terms));
        return bang && !bang->url.empty() ? bang->url : "https://" + fSite->host + "/";
    }
    if (terms.empty()) return fSite->address.substr(0, fSite->address.find_first_of("/?#", fSite->address.find("://") + 3)) + "/";
    return SearchEngine{{}, {}, fSite->address, {}}.URL(terms);
}

bool SiteSearchMode::Backspace(bool textEmpty)
{
    if (!fSite || !textEmpty) return false;
    fSite.reset();
    return true;
}

void SiteSearchMode::Leave()
{
    fSite.reset();
    fTyped.clear();
}
}
