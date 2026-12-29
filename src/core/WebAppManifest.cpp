#include "WebAppManifest.h"
#include "Protocol.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string_view>

namespace summit {
namespace {
using nlohmann::json;

bool StartsWith(const std::string& text, const char* prefix) { return text.rfind(prefix, 0) == 0; }

std::string Text(const json& object, const char* key)
{
    if (!object.is_object()) return {};
    auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

std::string Trimmed(std::string text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

bool Web(const std::string& url) { return StartsWith(url, "https://") || StartsWith(url, "http://"); }

// The largest side an icon offers ("192x192 512x512", "any" counts as big).
int IconSize(const std::string& sizes)
{
    int best = 0;
    size_t position = 0;
    while (position < sizes.size()) {
        const auto end = sizes.find(' ', position);
        const auto token = sizes.substr(position, end == std::string::npos ? std::string::npos : end - position);
        if (token == "any") best = std::max(best, 1024);
        else if (const auto x = token.find_first_of("xX"); x != std::string::npos) best = std::max(best, std::atoi(token.c_str()));
        if (end == std::string::npos) break;
        position = end + 1;
    }
    return best;
}

// Keep the existing raster preference across both sources. The desktop
// can use an SVG directly on Linux, and FaviconCache rasterizes it on Haiku.
std::string ChooseIcon(const json& icons, const std::string& base, std::string& svg)
{
    std::string chosen;
    int chosenScore = -1;
    if (!icons.is_array()) return chosen;
    for (const auto& icon : icons) {
        const auto src = Trimmed(Text(icon, "src"));
        if (src.empty() || Text(icon, "purpose") == "monochrome") continue;
        auto type = Text(icon, "type");
        type = Trimmed(type.substr(0, type.find(';')));
        auto path = src.substr(0, src.find_first_of("?#"));
        for (auto* text : {&type, &path})
            for (char& c : *text)
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (type == "image/svg+xml" || path.ends_with(".svg")) {
            if (svg.empty()) svg = ResolveURL(base, src);
            continue;
        }
        const int size = IconSize(Text(icon, "sizes"));
        const int score = size >= 64 ? 100000 - size : size;
        if (score > chosenScore) { chosenScore = score; chosen = ResolveURL(base, src); }
    }
    return chosen;
}

// The shared resolver is for hierarchical page, feed and extension URLs.
// A slash in the query or fragment is never part of the authority or path.
std::string_view Origin(std::string_view url)
{
    const auto scheme = url.find("://");
    if (scheme == url.npos) return {};
    return url.substr(0, url.find_first_of("/?#", scheme + 3));
}

int DotSegment(std::string_view segment)
{
    int count = 0;
    while (!segment.empty() && count < 2) {
        if (segment.front() == '.') segment.remove_prefix(1);
        else if (segment.starts_with("%2e") || segment.starts_with("%2E")) segment.remove_prefix(3);
        else return 0;
        ++count;
    }
    return segment.empty() ? count : 0;
}

std::string NormalizePath(std::string_view path)
{
    std::string result;
    while (!path.empty()) {
        path.remove_prefix(1); // leading slash
        const auto end = path.find('/');
        const auto segment = path.substr(0, end);
        const int dots = DotSegment(segment);
        if (dots == 2 && !result.empty()) result.resize(result.rfind('/'));
        // A final dot segment denotes a directory. Keep ordinary empty
        // segments too, since /a//b and /a/b can name different resources.
        if (!dots || end == path.npos) result += '/';
        if (!dots) result += segment;
        if (end == path.npos) break;
        path.remove_prefix(end);
    }
    return result;
}

// WHATWG URL path, special-query and fragment percent-encode sets.
std::string EncodeWebPath(std::string_view text)
{
    std::string result;
    std::string_view extra = "^`{}";
    bool fragment = false;
    for (unsigned char c : text) {
        if (c == '#') { fragment = true; extra = "`"; }
        if (c == '?' && !fragment) extra = "'";
        if (c <= ' ' || c >= 0x7f || c == '"' || c == '<' || c == '>' || extra.find(c) != extra.npos) {
            constexpr char hex[] = "0123456789ABCDEF";
            result += '%';
            result += hex[c >> 4];
            result += hex[c & 15];
        } else result += c;
    }
    return result;
}
}

std::string ResolveURL(const std::string& base, const std::string& reference)
{
    auto ref = Trimmed(reference);
    std::erase_if(ref, [](char c) { return c == '\t' || c == '\r' || c == '\n'; });
    std::string origin(Origin(base));
    const auto colon = ref.find(':');
    if (colon != ref.npos) {
        const auto scheme = URLScheme(std::string_view(ref).substr(0, colon + 1));
        if (!scheme.empty()) {
            if (scheme != "http" && scheme != "https") return ref;
            ref.erase(0, colon + 1);
            // With the base's own scheme, "https:next" is relative.
            if (!origin.starts_with(scheme + ":")) {
                origin = scheme + ":";
                ref.insert(0, "//");
            }
        }
    }
    if (origin.empty()) return {};
    const bool web = origin.starts_with("http:") || origin.starts_with("https:");
    if (web) {
        const auto end = ref.find_first_of("?#");
        std::replace(ref.begin(), end == ref.npos ? ref.end() : ref.begin() + end, '\\', '/');
    }

    std::string path;
    if (ref.starts_with("//")) {
        const auto host = web ? ref.find_first_not_of('/', 2) : 2;
        if (host >= ref.size() || ref[host] == '?' || ref[host] == '#') return {};
        const auto end = ref.find_first_of("/?#", host);
        origin = origin.substr(0, origin.find(':') + 1) + "//" + ref.substr(host, end - host);
        if (web) {
            // Normalize ordinary DNS names and ports. Leave user info and
            // other forms the protocol handler does not accept to WebKit.
            if (const auto normalized = ProtocolOrigin(origin); !normalized.empty()) origin = normalized;
        }
        ref = end == ref.npos ? "" : ref.substr(end);
    } else if (!ref.starts_with('/')) {
        std::string_view previous(base);
        previous.remove_prefix(origin.size());
        const bool inheritQuery = ref.empty() || ref.starts_with('#');
        previous = previous.substr(0, previous.find_first_of(inheritQuery ? "#" : "?#"));
        if (!inheritQuery && !ref.starts_with('?')) {
            const auto slash = previous.rfind('/');
            previous = slash == previous.npos ? std::string_view() : previous.substr(0, slash + 1);
        }
        path = previous;
    }
    if (!path.starts_with('/') && !ref.starts_with('/')) path.insert(0, "/");
    path += ref;
    const auto suffix = path.find_first_of("?#");
    auto resolved = NormalizePath(std::string_view(path).substr(0, suffix));
    if (suffix != path.npos) resolved += path.substr(suffix);
    return origin + (web ? EncodeWebPath(resolved) : resolved);
}

bool InWebAppScope(const std::string& scope, const std::string& url)
{
    const auto origin = Origin(scope);
    if (origin.empty() || origin.ends_with("://") || origin != Origin(url)) return false;
    if (url.starts_with(scope)) return true;
    // A bare host also has the root path.
    return scope.size() == origin.size() + 1 && scope.back() == '/'
        && (url.size() == origin.size() || url[origin.size()] == '?' || url[origin.size()] == '#');
}

std::string LauncherName(const std::string& name)
{
    std::string result;
    for (char character : name) result += character == '/' || character == ':' || static_cast<unsigned char>(character) < 0x20 ? '-' : character;
    result = Trimmed(result);
    if (result.empty() || result == "." || result == "..") result = "Web App";
    if (result.size() > 64) {
        result.resize(64);
        // Not in the middle of a UTF-8 character.
        while (!result.empty() && (static_cast<unsigned char>(result.back()) & 0xC0) == 0x80) result.pop_back();
        if (!result.empty() && static_cast<unsigned char>(result.back()) >= 0xC0) result.pop_back();
    }
    return result;
}

WebAppPlan PlanWebApp(const std::string& pageInfo)
{
    WebAppPlan plan;
    json info;
    try { info = json::parse(pageInfo); } catch (const std::exception&) { return plan; }
    if (!info.is_object()) return plan;
    const auto pageURL = Text(info, "url");
    if (!Web(pageURL)) return plan;
    const auto& manifest = info.contains("manifest") ? info["manifest"] : json();
    const auto manifestURL = Text(info, "manifestURL");
    const std::string base = Web(manifestURL) ? manifestURL : pageURL;
    plan.name = Trimmed(Text(manifest, "name"));
    if (plan.name.empty()) plan.name = Trimmed(Text(manifest, "short_name"));
    if (plan.name.empty()) plan.name = Trimmed(Text(info, "appName"));
    if (plan.name.empty()) plan.name = Trimmed(Text(info, "title"));
    const auto origin = Origin(pageURL);
    if (origin.ends_with("://")) return {};
    if (plan.name.empty()) plan.name = origin.substr(origin.find("://") + 3);
    // A start address or scope on another site is ignored, as in other browsers.
    auto sameOrigin = [&](const std::string& url) { return Origin(url) == origin; };
    plan.startURL = ResolveURL(base, Text(manifest, "start_url"));
    if (Text(manifest, "start_url").empty() || !sameOrigin(plan.startURL)) plan.startURL = pageURL;
    plan.scope = ResolveURL(base, Text(manifest, "scope"));
    if (const auto suffix = plan.scope.find_first_of("?#"); suffix != plan.scope.npos) plan.scope.resize(suffix);
    if (Text(manifest, "scope").empty() || !sameOrigin(plan.scope) || !InWebAppScope(plan.scope, plan.startURL)) {
        const auto path = plan.startURL.substr(0, plan.startURL.find_first_of("?#"));
        plan.scope = path == origin ? path + "/" : path.substr(0, path.rfind('/') + 1);
    }
    plan.display = Text(manifest, "display");
    std::string svg;
    plan.iconURL = ChooseIcon(manifest.is_object() && manifest.contains("icons") ? manifest["icons"] : json(), base, svg);
    if (plan.iconURL.empty()) plan.iconURL = ChooseIcon(info.contains("icons") ? info["icons"] : json(), pageURL, svg);
    if (plan.iconURL.empty()) plan.iconURL = svg;
    if (plan.name.size() > 200) plan.name.resize(200);
    return plan;
}
}
