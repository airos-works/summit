#pragma once
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>

namespace summit::references {
enum class Context { Text, Attribute, XML };

struct Named {
    char name[33];
    uint32_t first;
    uint32_t second = 0;
};

inline const Named* Find(std::string_view name)
{
    static constexpr Named names[] = {
#include "HTMLCharacterNames.inc"
    };
    const auto match = std::lower_bound(std::begin(names), std::end(names), name,
        [](const Named& entry, std::string_view key) { return entry.name < key; });
    return match != std::end(names) && name == match->name ? match : nullptr;
}

inline bool Alphanumeric(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// The HTML tokenizer takes the longest match. Only legacy names (at most
// six characters) can match without a semicolon. In attributes that match
// must not consume part of a parameter such as &copy= or &notable=.
inline const Named* Match(std::string_view tail, Context context, size_t& length)
{
    length = 0;
    while (length < tail.size() && length < 31 && Alphanumeric(tail[length])) ++length;
    if (!length) return nullptr;
    if (length < tail.size() && tail[length] == ';') {
        if (const auto* match = Find(tail.substr(0, length + 1))) {
            ++length;
            return match;
        }
    }
    // XML feeds also use HTML names in practice, but require the semicolon.
    if (context == Context::XML) return nullptr;
    for (length = std::min<size_t>(length, 6); length; --length) {
        if (context == Context::Attribute && length < tail.size()
            && (tail[length] == '=' || Alphanumeric(tail[length]))) return nullptr;
        if (const auto* match = Find(tail.substr(0, length))) return match;
    }
    return nullptr;
}

inline void AppendUTF8(std::string& out, uint32_t code)
{
    if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) code = 0xFFFD;
    if (code < 0x80) out += char(code);
    else if (code < 0x800) { out += char(0xC0 | (code >> 6)); out += char(0x80 | (code & 0x3F)); }
    else if (code < 0x10000) {
        out += char(0xE0 | (code >> 12)); out += char(0x80 | ((code >> 6) & 0x3F)); out += char(0x80 | (code & 0x3F));
    } else {
        out += char(0xF0 | (code >> 18)); out += char(0x80 | ((code >> 12) & 0x3F));
        out += char(0x80 | ((code >> 6) & 0x3F)); out += char(0x80 | (code & 0x3F));
    }
}

// https://html.spec.whatwg.org/multipage/parsing.html#numeric-character-reference-end-state
inline uint32_t HTMLCodePoint(uint32_t code)
{
    static constexpr uint32_t c1[] = {
        0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
        0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178
    };
    return code >= 0x80 && code <= 0x9F ? c1[code - 0x80] : code;
}

inline std::string Decode(std::string_view text, Context context)
{
    std::string out;
    out.reserve(text.size());
    while (!text.empty()) {
        const auto amp = text.find('&');
        out += text.substr(0, amp);
        if (amp == text.npos) break;
        text.remove_prefix(amp + 1);
        if (text.starts_with('#')) {
            const bool hex = text.starts_with("#x") || text.starts_with("#X");
            const auto start = text.data() + (hex ? 2 : 1);
            const auto end = text.data() + text.size();
            uint32_t code = 0;
            const auto [next, error] = std::from_chars(start, end, code, hex ? 16 : 10);
            const bool terminated = next != end && *next == ';';
            if (next != start && (terminated || context != Context::XML)) {
                if (error == std::errc::result_out_of_range) code = 0xFFFD;
                AppendUTF8(out, context == Context::XML ? code : HTMLCodePoint(code));
                text.remove_prefix(next - text.data() + terminated);
                continue;
            }
        } else {
            size_t length;
            if (const auto* match = Match(text, context, length)) {
                AppendUTF8(out, match->first);
                if (match->second) AppendUTF8(out, match->second);
                text.remove_prefix(length);
                continue;
            }
        }
        out += '&';
    }
    return out;
}
}
