#include "Address.h"
#include "Bangs.h"
#include "Protocol.h"
#include "Tor.h"
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif
#include <algorithm>
#include <mutex>
#include <cctype>
#include <utility>

namespace summit {
std::string Trim(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return std::string(text);
}

static std::string Encode(std::string_view text, bool preserveSlashes)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
            || c == '-' || c == '_' || c == '.' || c == '~' || (preserveSlashes && c == '/')) result += c;
        else { result += '%'; result += hex[c >> 4]; result += hex[c & 15]; }
    }
    return result;
}

std::string WordAddress(std::string_view text)
{
    const auto word = Trim(text);
    // A label of a host name: letters, digits and "-" inside; other letters
    // than English ones too (the engine writes them as xn--).
    if (word.empty() || word.size() > 63 || word.front() == '-' || word.back() == '-') return {};
    for (const unsigned char c : word)
        if (!(c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-')) return {};
    return "www." + word + ".com";
}

std::string PercentEncode(std::string_view text)
{
    return Encode(text, false);
}

std::string FileURL(std::string_view path)
{
    if (path.empty() || path.front() != '/' || path.find('\0') != std::string_view::npos) return {};
    return "file://" + Encode(path, true);
}

std::string LogAddress(std::string_view address, bool hidden)
{
    return hidden ? std::string("(private)") : std::string(address);
}

std::string EscapeHTML(std::string_view text)
{
    std::string out;
    for (char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out += c;
        }
    }
    return out;
}

namespace {
const std::vector<SearchEngine> builtinEngines {
    {"duckduckgo", "DuckDuckGo", "https://duckduckgo.com/?q={searchTerms}", {}, false,
        "https://duckduckgo.com/ac/?q={searchTerms}&type=list"},
    {"google", "Google", "https://www.google.com/search?q={searchTerms}", {}, false,
        "https://www.google.com/complete/search?client=firefox&ie=utf-8&oe=utf-8&q={searchTerms}"},
    {"bing", "Bing", "https://www.bing.com/search?q={searchTerms}", {}, false,
        "https://www.bing.com/osjson.aspx?query={searchTerms}&form=OSDJAS"},
};
std::mutex engineLock;
std::vector<SearchEngine> customEngines, extensionEngines;
std::vector<SearchEngine> engines = builtinEngines;
// With the lock held.
void ListEngines()
{
    engines = builtinEngines;
    engines.insert(engines.end(), customEngines.begin(), customEngines.end());
    engines.insert(engines.end(), extensionEngines.begin(), extensionEngines.end());
}
// An extension's keyword as it is; the user's own also with a capital a
// phone's keyboard put there.
bool OwnsWord(const SearchEngine& engine, std::string_view word)
{
    if (engine.keyword.empty() || engine.keyword.size() != word.size()) return false;
    return engine.keyword == word || (engine.id.starts_with("custom:") && std::equal(word.begin(), word.end(), engine.keyword.begin(),
        [](char a, char b) { return (a >= 'A' && a <= 'Z' ? a - 'A' + 'a' : a) == b; }));
}
std::string chosenEngine = "duckduckgo";
std::string fallbackEngine = "duckduckgo";
std::string privateEngine;
}

std::vector<SearchEngine> SearchEngines()
{
    std::lock_guard lock(engineLock);
    return engines;
}

void SetExtensionSearchEngines(std::vector<SearchEngine> extensions)
{
    std::lock_guard lock(engineLock);
    extensionEngines = std::move(extensions);
    ListEngines();
}

void SetCustomSearchEngines(std::vector<SearchEngine> custom)
{
    std::lock_guard lock(engineLock);
    customEngines = std::move(custom);
    ListEngines();
}

void UpdateExtensionSearchEngine(const std::string& identifier, std::optional<SearchEngine> provider)
{
    const auto id = "extension:" + identifier;
    std::lock_guard lock(engineLock);
    std::erase_if(extensionEngines, [&](const auto& engine) { return engine.id == id; });
    if (provider) extensionEngines.push_back(std::move(*provider));
    ListEngines();
}

void SetSearchEngine(std::string_view id, std::string_view fallback)
{
    std::lock_guard lock(engineLock);
    chosenEngine = id;
    fallbackEngine = fallback;
}

void SetPrivateSearchEngine(std::string_view id)
{
    std::lock_guard lock(engineLock);
    privateEngine = id;
}

SearchEngine CurrentSearchEngine(bool privateMode)
{
    if (privateMode) {
        std::lock_guard lock(engineLock);
        for (const auto& engine : engines)
            if (!privateEngine.empty() && engine.id == privateEngine && !engine.id.starts_with("extension:")) return engine;
    }
    return CurrentSearchEngine();
}

SearchEngine CurrentSearchEngine()
{
    std::lock_guard lock(engineLock);
    for (const auto& engine : engines)
        if (engine.id == chosenEngine) return engine;
    for (const auto& engine : engines)
        if (engine.id == fallbackEngine) return engine;
    return builtinEngines.front();
}

std::string SearchEngine::URL(std::string_view terms) const
{
    constexpr std::string_view token = "{searchTerms}";
    const auto escaped = PercentEncode(Trim(terms));
    auto url = urlTemplate;
    size_t start = 0;
    while ((start = url.find(token, start)) != std::string::npos) {
        url.replace(start, token.size(), escaped);
        start += escaped.size();
    }
    return url;
}

SearchEngine SuggestionSearchEngine(bool torWindow, bool privateMode)
{
    if (torWindow)
        return {"onion", tor::kTorSearchName, std::string(tor::kTorSearchPrefix) + "{searchTerms}", {}};
    return CurrentSearchEngine(privateMode);
}

std::string SearchURL(std::string_view text)
{
    return CurrentSearchEngine().URL(text);
}

std::string SearchURL(std::string_view text, bool privateMode)
{
    return CurrentSearchEngine(privateMode).URL(text);
}

Address ResolveAddress(std::string_view input, const std::function<bool(std::string_view)>& keyword)
{
    const auto text = Trim(input);
    if (text.empty() || text == "summit:home") return {"summit:home", {}, false};
    if (text.size() > 65536) return {{}, "This address is too long.", false};
    if (std::any_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        return {{}, "An address cannot contain control characters.", false};
    if (const auto space = text.find_first_of(" \t"); space != std::string::npos) {
        const auto keyword = std::string_view(text).substr(0, space);
        std::lock_guard lock(engineLock);
        for (const auto& engine : engines) {
            if (OwnsWord(engine, keyword))
                return {engine.URL(std::string_view(text).substr(space + 1)), {}, true, Trim(std::string_view(text).substr(space + 1))};
        }
    }
    // A "!bang" (#624) unless a keyword owns its word.
    if (text.find('!') != std::string::npos) {
        const auto reserved = [&](std::string_view word) {
            {
                std::lock_guard lock(engineLock);
                for (const auto& engine : engines)
                    if (OwnsWord(engine, word)) return true;
            }
            return keyword && keyword(word);
        };
        if (auto bang = bangs::Resolve(text, reserved)) {
            if (!bang->search.empty()) return {SearchURL(bang->search), {}, true, bang->search, bang->name};
            return {bang->url, {}, false, {}, bang->name};
        }
    }
    const auto colon = text.find(':');
    const auto slash = text.find_first_of("/?#");
    auto host = text.substr(0, slash);
    // A pasted IPv6 literal has no brackets. Parse the entire input so
    // the last group cannot be mistaken for a port or the first for a scheme.
    if (slash == text.npos && colon != text.npos && text.find(':', colon + 1) != text.npos) {
        in6_addr address {};
        if (inet_pton(AF_INET6, text.c_str(), &address) == 1)
            return {"http://[" + text + "]", {}, false};
    }
    std::string bareHost(host.substr(0, host.find(':')));
    std::transform(bareHost.begin(), bareHost.end(), bareHost.begin(), [](unsigned char c) { return std::tolower(c); });
    const bool local = bareHost == "localhost" || (!host.empty() && host.front() == '[');
    // A numeric port after a hostname must not be mistaken for a URI scheme.
    bool port = false;
    if (colon != std::string::npos && colon < host.size() && colon + 1 < host.size()
        && (local || host.substr(0, colon).find('.') != std::string::npos))
        port = std::all_of(host.begin() + colon + 1, host.end(), [](unsigned char c) { return std::isdigit(c); });
    if (colon != std::string::npos && (slash == std::string::npos || colon < slash) && !port && !local) {
        auto scheme = text.substr(0, colon);
        std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](unsigned char c) { return std::tolower(c); });
        if (scheme == "http" || scheme == "https" || scheme == "file" || scheme == "webkit-extension" || scheme == "chrome-extension" || scheme == "moz-extension")
            return {scheme + text.substr(colon), {}, false};
        if (text == "about:blank") return {text, {}, false};
        if (scheme == "summit") {
            auto page = text;
            std::transform(page.begin(), page.end(), page.begin(), [](unsigned char c) { return std::tolower(c); });
            if (page == "summit:home" || page == "summit:history" || page == "summit:bookmarks" || page == "summit:reading-list"
                || page == "summit:privacy-report" || page == "summit:privacy-test" || page == "summit:feeds" || page == "summit:tor" || page == "summit:archive")
                return {page, {}, false};
            // A feed's preview (#335): the feed's address as it was given.
            if (page.starts_with("summit:feed?url=http")) return {"summit:feed?url=" + text.substr(16), {}, false};
            return {{}, "There is no Summit page called " + text.substr(colon + 1) + ".", false};
        }
        if (IsExternalScheme(scheme)) return {scheme + text.substr(colon), {}, false};
        return {{}, "This address type is not supported: " + scheme, false};
    }
    if (text.front() == '/') return {FileURL(text), {}, false};
    const bool whitespace = text.find_first_of(" \t\r\n") != std::string::npos;
    const bool domain = host.find('.') != std::string::npos && host.front() != '.'
        && host.back() != '.' && host.find('@') == std::string::npos;
    // Onion services (#331) are mostly plain http, which is a secure context
    // there: the connection is end-to-end encrypted by Tor. Not https first.
    const bool onion = bareHost.size() > 6 && bareHost.ends_with(".onion");
    // As Chrome, an address on the local network is not https first: an IP address or a name no public registry
    // gives out (a router, a NAS, a development server), which mostly have no https and no other way in (there is no
    // http fallback after a typed https address fails).
    const bool ipv4 = !bareHost.empty() && std::count(bareHost.begin(), bareHost.end(), '.') == 3
        && std::all_of(bareHost.begin(), bareHost.end(), [](unsigned char c) { return std::isdigit(c) || c == '.'; });
    bool privateName = false;
    for (std::string_view suffix : {".local", ".lan", ".internal", ".home.arpa", ".localdomain", ".home", ".corp",
             ".intranet", ".private", ".test", ".localhost"})
        privateName = privateName || (bareHost.size() > suffix.size() && bareHost.ends_with(suffix));
    if (!whitespace && (local || domain)) {
        const bool http = local || onion || ipv4 || privateName;
        return {(http ? "http://" : "https://") + text, {}, false, {}, {}, !http};
    }
    return {SearchURL(text), {}, true, text};
}

std::string AddressToLoad(const Address& address, bool mayUseHttp)
{
    if (!address.guessed || !mayUseHttp || !address.url.starts_with("https://")) return address.url;
    const auto host = std::string_view(address.url).substr(8, address.url.find_first_of("/?#", 8) - 8);
    if (host.find(':') != std::string_view::npos) return address.url;
    return "http://" + address.url.substr(8);
}

std::string AddressToTryAgain(std::string_view asked, std::string_view failed)
{
    const auto plain = [](std::string_view url, std::string_view scheme, std::string_view port) {
        // The engine writes neither the port of the scheme nor an empty path.
        std::string rest(url.substr(scheme.size()));
        rest.resize(std::min(rest.size(), rest.find('#')));
        const auto end = std::min(rest.size(), rest.find_first_of("/?"));
        if (end == rest.size() || rest[end] == '?') rest.insert(end, "/");
        if (end >= port.size() && rest.compare(end - port.size(), port.size(), port) == 0) rest.erase(end - port.size(), port.size());
        return rest;
    };
    if (asked.starts_with("http://") && failed.starts_with("https://")
        && plain(asked, "http://", ":80") == plain(failed, "https://", ":443"))
        return std::string(asked);
    return std::string(failed);
}

std::string WebActionURL(std::string_view input)
{
    auto url = Trim(input);
    if (url.size() > 65536 || std::any_of(url.begin(), url.end(), [](unsigned char c) {
        return c <= ' ' || c == 127 || c == '\\';
    })) return {};
    const auto start = url.find("://");
    if (start != 4 && start != 5) return {};
    std::transform(url.begin(), url.begin() + start, url.begin(), [](unsigned char c) { return std::tolower(c); });
    if (!url.starts_with("http://") && !url.starts_with("https://")) return {};
    if (DisplayAddress(url) != url || AddressHost(url).empty()) return {};
    return url;
}

std::vector<SearchEngine> SearchChoices(std::string_view text, bool privateMode)
{
    const auto query = Trim(text);
    if (const auto address = ResolveAddress(query); !address.search || !address.bang.empty()) return {};
    const auto keyword = query.substr(0, query.find_first_of(" \t"));
    auto engines = SearchEngines();
    for (const auto& engine : engines)
        if (OwnsWord(engine, keyword) && keyword.size() != query.size()) return {};
    const auto current = CurrentSearchEngine(privateMode).id;
    std::erase_if(engines, [&](const auto& engine) {
        return engine.id == current || (privateMode && engine.id.starts_with("extension:"));
    });
    return engines;
}

std::string SearchOnce(std::string_view id, std::string_view text, bool privateMode)
{
    for (const auto& engine : SearchChoices(text, privateMode))
        if (engine.id == id) return WebActionURL(engine.URL(text));
    return {};
}

Address ResolveExternalAddress(std::string_view input)
{
    const auto text = Trim(input);
    if (text.empty()) return {{}, "There is nothing to open.", false};
    auto address = ResolveAddress(text);
    if (address.search || address.url.starts_with("http://") || address.url.starts_with("https://")) return address;
    // Too long, or control characters: refused, not searched for.
    if (address.url.empty() && !address.error.empty() && !address.error.starts_with("There is no Summit page")
        && !address.error.starts_with("This address type"))
        return address;
    return {SearchURL(text), {}, true, text};
}

namespace {
// The code point at text[index] and its length in bytes; a byte that does
// not start a valid sequence counts as U+FFFD, one byte long.
std::pair<char32_t, size_t> DecodeUTF8(std::string_view text, size_t index)
{
    const auto byte = static_cast<unsigned char>(text[index]);
    if (byte < 0x80) return {byte, 1};
    const size_t length = byte >= 0xf0 && byte < 0xf5 ? 4 : byte >= 0xe0 ? 3 : byte >= 0xc2 && byte < 0xe0 ? 2 : 0;
    if (!length || index + length > text.size()) return {0xfffd, 1};
    char32_t code = byte & (0xff >> (length + 1));
    for (size_t i = 1; i < length; ++i) {
        const auto next = static_cast<unsigned char>(text[index + i]);
        if ((next & 0xc0) != 0x80) return {0xfffd, 1};
        code = (code << 6) | (next & 0x3f);
    }
    return {code, length};
}

// Characters that change how text around them is shown, or are not seen:
// bidi embeddings, overrides, isolates and marks; zero-width characters;
// the soft hyphen; tag characters; variation selectors.
bool Invisible(char32_t code)
{
    return code == 0x00ad || code == 0x061c || code == 0x180e || (code >= 0x200b && code <= 0x200f)
        || (code >= 0x202a && code <= 0x202e) || (code >= 0x2060 && code <= 0x206f) || code == 0xfeff
        || (code >= 0xfe00 && code <= 0xfe0f) || (code >= 0xfff9 && code <= 0xfffb) || (code >= 0xe0000 && code <= 0xe0fff);
}

bool Space(char32_t code)
{
    return code == ' ' || code == '\t' || code == '\n' || code == '\r' || code == '\f' || code == '\v' || code == 0x85
        || code == 0xa0 || code == 0x1680 || (code >= 0x2000 && code <= 0x200a) || code == 0x2028 || code == 0x2029
        || code == 0x202f || code == 0x205f || code == 0x3000;
}
}

std::string DisplayText(std::string_view text, size_t maxCharacters)
{
    std::string shown;
    size_t characters = 0;
    bool space = false, cut = false;
    for (size_t index = 0; index < text.size();) {
        const auto [code, length] = DecodeUTF8(text, index);
        const std::string_view bytes = code == 0xfffd && length == 1 ? std::string_view("\xef\xbf\xbd") : text.substr(index, length);
        index += length;
        if (Space(code)) { space = !shown.empty(); continue; }
        if (code < 0x20 || (code >= 0x7f && code < 0xa0) || Invisible(code)) continue;
        if (characters + (space ? 1 : 0) >= maxCharacters) { cut = true; break; }
        if (space) { shown += ' '; ++characters; space = false; }
        shown += bytes;
        ++characters;
    }
    if (cut && maxCharacters) {
        // Room for the ellipsis: the last character goes.
        while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xc0) == 0x80) shown.pop_back();
        if (!shown.empty()) shown.pop_back();
        while (!shown.empty() && shown.back() == ' ') shown.pop_back();
        shown += "\xe2\x80\xa6";
    }
    return shown;
}

std::string DisplayAddress(std::string_view url)
{
    std::string shown;
    for (size_t index = 0; index < url.size();) {
        const auto [code, length] = DecodeUTF8(url, index);
        if (!(code < 0x20 || code == 0x7f || Invisible(code))) shown.append(url.substr(index, length));
        index += length;
    }
    // The host only, as Chrome shows it.
    return WithoutUserInfo(shown);
}

std::string WithoutUserInfo(std::string_view url)
{
    std::string shown(url);
    const auto scheme = shown.find("://");
    if (scheme != std::string::npos) {
        const auto start = scheme + 3;
        const auto end = shown.find_first_of("/?#", start);
        const auto at = shown.rfind('@', end == std::string::npos ? std::string::npos : end - 1);
        if (at != std::string::npos && at >= start && (end == std::string::npos || at < end)) shown.erase(start, at + 1 - start);
    }
    return shown;
}

bool SecureOrigin(std::string_view origin)
{
    if (origin.starts_with("https://") || origin.starts_with("file://")) return true;
    for (std::string_view local : {"http://localhost", "http://127.0.0.1", "http://[::1]"})
        if (origin == local || (origin.starts_with(local) && origin.size() > local.size() && origin[local.size()] == ':')) return true;
    return false;
}

std::string AddressHost(std::string_view url)
{
    const auto scheme = url.find("://");
    if (scheme == std::string_view::npos) return {};
    auto authority = url.substr(scheme + 3);
    authority = authority.substr(0, authority.find_first_of("/?#"));
    if (const auto at = authority.rfind('@'); at != std::string_view::npos) authority.remove_prefix(at + 1);
    std::string host(authority.starts_with("[") ? authority.substr(0, authority.find(']') + 1) : authority.substr(0, authority.find(':')));
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return host;
}

bool InsecurePage(std::string_view url)
{
    if (!url.starts_with("http://")) return false;
    const auto host = AddressHost(url);
    return !host.empty() && !SecureOrigin("http://" + host);
}
}
