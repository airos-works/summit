#pragma once

// Android's intent: links (#815): "intent:ADDRESS#Intent;scheme=S;package=P;
// S.browser_fallback_url=U;end" asks for the app that opens S:ADDRESS. A page
// says no more than that: which part of an app opens (component), with what
// (action, extras) and by way of another intent (SEL) is not taken from it.
// The address goes through ExternalLinks.h as any other link.

#include "ExternalLinks.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace summit::androidintent {

struct Link {
    std::string url; // what an app gets; empty when the link names no scheme
    std::string package; // only this app may take it; empty for any
    std::string fallback; // the web page for when no app takes it
};

inline std::string Unescaped(std::string_view text)
{
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 && digit(text[i + 2]) >= 0) {
            result += char(digit(text[i + 1]) * 16 + digit(text[i + 2]));
            i += 2;
        } else result += text[i];
    }
    return result;
}

inline bool IsWeb(std::string_view url)
{
    const auto scheme = URLScheme(url);
    return scheme == "https" || scheme == "http";
}

inline bool IsPackage(std::string_view name)
{
    return name.size() <= 255 && name.find('.') != std::string_view::npos && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_';
    });
}

// Nothing for another scheme's address, and for one that is not whole.
inline std::optional<Link> Parse(std::string_view url)
{
    constexpr std::string_view begin = "#Intent;", end = "end";
    if (URLScheme(url) != "intent") return std::nullopt;
    const auto start = url.rfind(begin);
    if (start == std::string_view::npos || !url.ends_with(end)) return std::nullopt;
    const auto address = url.substr(7, start - 7);
    auto rest = url.substr(start + begin.size());
    Link link;
    std::string scheme;
    while (!rest.empty() && rest != end) {
        const auto stop = rest.find(';');
        if (stop == std::string_view::npos) return std::nullopt;
        const auto one = rest.substr(0, stop);
        rest.remove_prefix(stop + 1);
        // What follows is the other intent's.
        if (one == "SEL") break;
        const auto equals = one.find('=');
        if (equals == std::string_view::npos) continue;
        const auto name = one.substr(0, equals);
        const auto value = Unescaped(one.substr(equals + 1));
        if (name == "scheme") scheme = value;
        else if (name == "package" && IsPackage(value)) link.package = value;
        else if (name == "S.browser_fallback_url" && value.size() <= 8192 && IsWeb(value)) link.fallback = value;
    }
    // The address must have that very scheme, however it is written.
    if (!scheme.empty() && URLScheme(scheme + ":") != "intent") {
        std::string whole = scheme + ":" + std::string(address);
        if (!URLScheme(whole).empty()) link.url = std::move(whole);
    }
    return link;
}

// Android's own: the data of apps, and links that name an app's insides.
inline bool Refused(std::string_view scheme)
{
    return scheme == "content" || scheme == "android-app" || scheme == "android.resource" || scheme == "intent" || scheme == "package"
        || externallinks::Refused(scheme);
}

} // namespace summit::androidintent
