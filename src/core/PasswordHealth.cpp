#include "PasswordHealth.h"
#include "PrivacyStats.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <string>
#include <utility>

namespace summit {
namespace {
// The most common passwords of breach lists (the start of them), lower case.
constexpr std::array kCommon {
    "password", "123456", "12345678", "123456789", "1234567890", "qwerty", "qwertyuiop", "abc123", "111111", "123123",
    "letmein", "welcome", "monkey", "dragon", "iloveyou", "admin", "login", "princess", "sunshine", "football", "baseball",
    "master", "shadow", "superman", "trustno1", "passw0rd", "starwars", "whatever", "freedom", "hello", "charlie", "secret",
    "michael", "jennifer", "computer", "internet", "summer", "winter", "google", "changeme", "default", "pokemon", "batman",
    "asdfghjkl", "zxcvbnm", "1q2w3e4r", "qazwsx", "000000", "654321", "666666", "121212", "7777777", "987654321",
};

bool Sequence(std::string_view text)
{
    static constexpr std::string_view runs[] = { "0123456789", "9876543210", "abcdefghijklmnopqrstuvwxyz", "qwertyuiop",
        "asdfghjkl", "zxcvbnm", "qwertzuiop", "azertyuiop" };
    for (auto run : runs)
        if (text.size() >= 4 && run.find(text) != std::string_view::npos) return true;
    return false;
}

size_t EditDistance(std::string_view a, std::string_view b)
{
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t up = row[j];
            row[j] = std::min({ row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1) });
            diagonal = up;
        }
    }
    return row[b.size()];
}

// A label's code points from its IDNA form ("xn--..."; RFC 3492), or empty
// when it is not valid Punycode.
std::u32string DecodePunycode(std::string_view label)
{
    constexpr uint32_t base = 36, tMin = 1, tMax = 26, skew = 38, damp = 700;
    std::u32string output;
    const size_t delimiter = label.rfind('-');
    if (delimiter != std::string_view::npos)
        for (size_t i = 0; i < delimiter; ++i) {
            if (static_cast<unsigned char>(label[i]) >= 0x80) return {};
            output += static_cast<char32_t>(label[i]);
        }
    uint32_t n = 128, bias = 72, i = 0;
    for (size_t in = delimiter == std::string_view::npos ? 0 : delimiter + 1; in < label.size();) {
        const uint32_t oldI = i;
        for (uint32_t w = 1, k = base;; k += base) {
            if (in >= label.size()) return {};
            const char c = label[in++];
            const uint32_t digit = c >= '0' && c <= '9' ? c - '0' + 26 : c >= 'a' && c <= 'z' ? c - 'a'
                : c >= 'A' && c <= 'Z' ? c - 'A' : base;
            if (digit >= base || digit > (0xFFFFFFFFu - i) / w) return {};
            i += digit * w;
            const uint32_t t = k <= bias ? tMin : k >= bias + tMax ? tMax : k - bias;
            if (digit < t) break;
            if (w > 0xFFFFFFFFu / (base - t)) return {};
            w *= base - t;
        }
        const uint32_t length = static_cast<uint32_t>(output.size()) + 1;
        uint32_t delta = oldI == 0 ? (i - oldI) / damp : (i - oldI) / 2;
        delta += delta / length;
        uint32_t k = 0;
        for (; delta > ((base - tMin) * tMax) / 2; k += base) delta /= base - tMin;
        bias = k + (base - tMin + 1) * delta / (delta + skew);
        n += i / length;
        i %= length;
        if (n > 0x10FFFF || output.size() > 63) return {};
        output.insert(output.begin() + i, static_cast<char32_t>(n));
        ++i;
    }
    return output;
}

// A small table of the characters that look like Latin letters or digits in
// host names (from Unicode's confusables.txt: Cyrillic, Greek, Armenian and
// Latin letters with marks or of other forms), as Chrome's IDN spoof checker
// uses them. 0: no look-alike.
char Confusable(char32_t c)
{
    if (c < 0x80) return static_cast<char>(c);
    static constexpr std::pair<char32_t, char> table[] = {
        // Latin-1 and Latin Extended-A letters with marks.
        {0xE0, 'a'}, {0xE1, 'a'}, {0xE2, 'a'}, {0xE3, 'a'}, {0xE4, 'a'}, {0xE5, 'a'}, {0xE7, 'c'}, {0xE8, 'e'}, {0xE9, 'e'},
        {0xEA, 'e'}, {0xEB, 'e'}, {0xEC, 'i'}, {0xED, 'i'}, {0xEE, 'i'}, {0xEF, 'i'}, {0xF1, 'n'}, {0xF2, 'o'}, {0xF3, 'o'},
        {0xF4, 'o'}, {0xF5, 'o'}, {0xF6, 'o'}, {0xF8, 'o'}, {0xF9, 'u'}, {0xFA, 'u'}, {0xFB, 'u'}, {0xFC, 'u'}, {0xFD, 'y'},
        {0xFF, 'y'}, {0x101, 'a'}, {0x103, 'a'}, {0x105, 'a'}, {0x107, 'c'}, {0x109, 'c'}, {0x10B, 'c'}, {0x10D, 'c'},
        {0x10F, 'd'}, {0x111, 'd'}, {0x113, 'e'}, {0x115, 'e'}, {0x117, 'e'}, {0x119, 'e'}, {0x11B, 'e'}, {0x11D, 'g'},
        {0x11F, 'g'}, {0x121, 'g'}, {0x123, 'g'}, {0x125, 'h'}, {0x127, 'h'}, {0x129, 'i'}, {0x12B, 'i'}, {0x12D, 'i'},
        {0x12F, 'i'}, {0x131, 'i'}, {0x135, 'j'}, {0x137, 'k'}, {0x13A, 'l'}, {0x13C, 'l'}, {0x13E, 'l'}, {0x142, 'l'},
        {0x144, 'n'}, {0x146, 'n'}, {0x148, 'n'}, {0x14D, 'o'}, {0x14F, 'o'}, {0x151, 'o'}, {0x155, 'r'}, {0x157, 'r'},
        {0x159, 'r'}, {0x15B, 's'}, {0x15D, 's'}, {0x15F, 's'}, {0x161, 's'}, {0x163, 't'}, {0x165, 't'}, {0x167, 't'},
        {0x169, 'u'}, {0x16B, 'u'}, {0x16D, 'u'}, {0x16F, 'u'}, {0x171, 'u'}, {0x173, 'u'}, {0x175, 'w'}, {0x177, 'y'},
        {0x17A, 'z'}, {0x17C, 'z'}, {0x17E, 'z'}, {0x180, 'b'}, {0x188, 'c'}, {0x18C, 'd'}, {0x192, 'f'}, {0x199, 'k'},
        {0x19A, 'l'}, {0x1A1, 'o'}, {0x1B0, 'u'}, {0x1CE, 'a'}, {0x1D0, 'i'}, {0x1D2, 'o'}, {0x1D4, 'u'}, {0x1E7, 'g'},
        {0x1E9, 'k'}, {0x1EB, 'o'}, {0x1F0, 'j'}, {0x1F5, 'g'}, {0x1F9, 'n'}, {0x219, 's'}, {0x21B, 't'}, {0x227, 'a'},
        {0x229, 'e'}, {0x22F, 'o'}, {0x233, 'y'}, {0x237, 'j'},
        // IPA and other Latin forms.
        {0x250, 'a'}, {0x251, 'a'}, {0x253, 'b'}, {0x254, 'c'}, {0x256, 'd'}, {0x257, 'd'}, {0x25B, 'e'}, {0x260, 'g'},
        {0x261, 'g'}, {0x262, 'g'}, {0x265, 'u'}, {0x266, 'h'}, {0x268, 'i'}, {0x269, 'i'}, {0x26A, 'i'}, {0x26B, 'l'},
        {0x26F, 'w'}, {0x271, 'm'}, {0x272, 'n'}, {0x274, 'n'}, {0x275, 'o'}, {0x27C, 'r'}, {0x27D, 'r'}, {0x280, 'r'},
        {0x282, 's'}, {0x287, 't'}, {0x288, 't'}, {0x289, 'u'}, {0x28B, 'u'}, {0x28C, 'v'}, {0x28F, 'y'}, {0x290, 'z'},
        {0x291, 'z'}, {0x299, 'b'}, {0x29C, 'h'}, {0x29F, 'l'},
        // Greek.
        {0x3AC, 'a'}, {0x3AD, 'e'}, {0x3AE, 'n'}, {0x3AF, 'i'}, {0x3B1, 'a'}, {0x3B2, 'b'}, {0x3B3, 'y'}, {0x3B5, 'e'},
        {0x3B7, 'n'}, {0x3B9, 'i'}, {0x3BA, 'k'}, {0x3BD, 'v'}, {0x3BF, 'o'}, {0x3C1, 'p'}, {0x3C2, 'c'}, {0x3C3, 'o'},
        {0x3C4, 't'}, {0x3C5, 'u'}, {0x3C7, 'x'}, {0x3C9, 'w'}, {0x3CA, 'i'}, {0x3CB, 'u'}, {0x3CC, 'o'}, {0x3CD, 'u'},
        {0x3CE, 'w'}, {0x3F2, 'c'}, {0x3F3, 'j'},
        // Cyrillic.
        {0x430, 'a'}, {0x431, '6'}, {0x432, 'b'}, {0x433, 'r'}, {0x435, 'e'}, {0x437, '3'}, {0x438, 'u'}, {0x43A, 'k'},
        {0x43C, 'm'}, {0x43D, 'h'}, {0x43E, 'o'}, {0x43F, 'n'}, {0x440, 'p'}, {0x441, 'c'}, {0x442, 't'}, {0x443, 'y'},
        {0x445, 'x'}, {0x44C, 'b'}, {0x450, 'e'}, {0x451, 'e'}, {0x452, 'h'}, {0x454, 'e'}, {0x455, 's'}, {0x456, 'i'},
        {0x457, 'i'}, {0x458, 'j'}, {0x45B, 'h'}, {0x45C, 'k'}, {0x45E, 'y'}, {0x461, 'w'}, {0x48D, 'b'}, {0x491, 'r'},
        {0x493, 'f'}, {0x49B, 'k'}, {0x49D, 'k'}, {0x4AB, 'c'}, {0x4AF, 'y'}, {0x4B1, 'y'}, {0x4B3, 'x'}, {0x4BB, 'h'},
        {0x4BD, 'e'}, {0x4C0, 'l'}, {0x4C8, 'h'}, {0x4CF, 'l'}, {0x4D1, 'a'}, {0x4D3, 'a'}, {0x4D5, 'a'}, {0x4D7, 'e'},
        {0x4D9, 'e'}, {0x4E1, '3'}, {0x4E3, 'u'}, {0x4E5, 'u'}, {0x4E7, 'o'}, {0x4E9, 'o'}, {0x4EF, 'y'}, {0x4F1, 'y'},
        {0x4F3, 'y'}, {0x501, 'd'}, {0x50D, 'g'}, {0x511, 'e'}, {0x51B, 'q'}, {0x51D, 'w'},
        // Armenian.
        {0x561, 'w'}, {0x563, 'q'}, {0x566, 'q'}, {0x570, 'h'}, {0x571, 'g'}, {0x575, 'j'}, {0x578, 'n'}, {0x57C, 'n'},
        {0x57D, 'u'}, {0x581, 'g'}, {0x582, 'l'}, {0x584, 'p'}, {0x585, 'o'},
        // Latin Extended Additional (dots and hooks below and above).
        {0x1E01, 'a'}, {0x1E03, 'b'}, {0x1E05, 'b'}, {0x1E07, 'b'}, {0x1E0B, 'd'}, {0x1E0D, 'd'}, {0x1E0F, 'd'},
        {0x1E11, 'd'}, {0x1E13, 'd'}, {0x1E1F, 'f'}, {0x1E21, 'g'}, {0x1E23, 'h'}, {0x1E25, 'h'}, {0x1E27, 'h'},
        {0x1E29, 'h'}, {0x1E2B, 'h'}, {0x1E2D, 'i'}, {0x1E31, 'k'}, {0x1E33, 'k'}, {0x1E35, 'k'}, {0x1E37, 'l'},
        {0x1E3B, 'l'}, {0x1E3D, 'l'}, {0x1E3F, 'm'}, {0x1E41, 'm'}, {0x1E43, 'm'}, {0x1E45, 'n'}, {0x1E47, 'n'},
        {0x1E49, 'n'}, {0x1E4B, 'n'}, {0x1E55, 'p'}, {0x1E57, 'p'}, {0x1E59, 'r'}, {0x1E5B, 'r'}, {0x1E5F, 'r'},
        {0x1E61, 's'}, {0x1E63, 's'}, {0x1E6B, 't'}, {0x1E6D, 't'}, {0x1E6F, 't'}, {0x1E71, 't'}, {0x1E73, 'u'},
        {0x1E75, 'u'}, {0x1E77, 'u'}, {0x1E7D, 'v'}, {0x1E7F, 'v'}, {0x1E81, 'w'}, {0x1E83, 'w'}, {0x1E85, 'w'},
        {0x1E87, 'w'}, {0x1E89, 'w'}, {0x1E8B, 'x'}, {0x1E8D, 'x'}, {0x1E8F, 'y'}, {0x1E91, 'z'}, {0x1E93, 'z'},
        {0x1E95, 'z'}, {0x1E97, 't'}, {0x1E99, 'y'}, {0x1EA1, 'a'}, {0x1EA3, 'a'}, {0x1EB9, 'e'}, {0x1EBB, 'e'},
        {0x1EBD, 'e'}, {0x1EC9, 'i'}, {0x1ECB, 'i'}, {0x1ECD, 'o'}, {0x1ECF, 'o'}, {0x1EE5, 'u'}, {0x1EE7, 'u'},
        {0x1EF3, 'y'}, {0x1EF5, 'y'}, {0x1EF7, 'y'}, {0x1EF9, 'y'},
    };
    const auto* end = std::end(table);
    const auto* found = std::lower_bound(std::begin(table), end, c, [](const auto& entry, char32_t value) { return entry.first < value; });
    return found != end && found->first == c ? found->second : 0;
}

// An IDNA label as the Latin letters and digits it looks like ("xn--pple-43d",
// Cyrillic "аpple", is "apple"); the label itself when it is not IDNA, empty
// when a character looks like none.
std::string LatinLookAlike(std::string_view label)
{
    if (label.size() < 5 || label.substr(0, 4) != "xn--") return std::string(label);
    const std::u32string decoded = DecodePunycode(label.substr(4));
    if (decoded.empty()) return {};
    std::string out;
    for (char32_t c : decoded) {
        const char latin = Confusable(c);
        if (!latin) return {};
        out += latin;
    }
    return out;
}

// The name with look-alike characters made the same.
std::string Skeleton(std::string_view name)
{
    std::string out;
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == 'r' && i + 1 < name.size() && name[i + 1] == 'n') { out += 'm'; ++i; continue; }
        if (c == 'v' && i + 1 < name.size() && name[i + 1] == 'v') { out += 'w'; ++i; continue; }
        if (c == '-') continue;
        out += c == '0' ? 'o' : c == '1' || c == 'i' ? 'l' : c == '5' ? 's' : c == '3' ? 'e' : c;
    }
    return out;
}
}

bool WeakPassword(std::string_view password)
{
    if (password.size() < 8) return true;
    std::string lower(password);
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (std::all_of(lower.begin(), lower.end(), [&](char c) { return c == lower[0]; })) return true;
    if (Sequence(lower)) return true;
    // A common password, maybe with digits or a "!" after it ("password1!").
    std::string stem = lower;
    while (!stem.empty() && (std::isdigit(static_cast<unsigned char>(stem.back())) || stem.back() == '!')) stem.pop_back();
    for (const char* common : kCommon)
        if (lower == common || stem == common) return true;
    // Only one kind of character and short of 12: digits only, or letters only.
    const bool digits = std::all_of(lower.begin(), lower.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
    const bool letters = std::all_of(lower.begin(), lower.end(), [](char c) { return std::isalpha(static_cast<unsigned char>(c)); });
    return (digits || letters) && password.size() < 12;
}

std::string LookAlikeOf(std::string_view host, const std::vector<std::string>& known)
{
    const std::string site = RegistrableDomain(host);
    if (site.size() < 6 || site.find_first_not_of("0123456789.") == std::string::npos) return {};
    const size_t dot = site.find('.');
    const std::string name = site.substr(0, dot), suffix = dot == std::string::npos ? std::string() : site.substr(dot);
    const std::string latin = LatinLookAlike(name);
    std::string best;
    for (const auto& candidate : known) {
        if (candidate == site) return {};
        const size_t candidateDot = candidate.find('.');
        const std::string other = candidate.substr(0, candidateDot);
        if (other.size() < 5 || candidateDot == std::string::npos) continue;
        // A name one edit or one look-alike away, on the same suffix. (The
        // same name on another suffix is too often the site's own: google.de.)
        if (suffix != candidate.substr(candidateDot) || name == other) continue;
        if ((EditDistance(name, other) == 1 || Skeleton(name) == Skeleton(other)) && best.empty()) best = candidate;
        // Characters of other scripts, or with marks, that look like the
        // known name's (#423): "xn--pple-43d" (Cyrillic а) is apple.
        if (best.empty() && !latin.empty() && latin != name && (latin == other || Skeleton(latin) == Skeleton(other))) best = candidate;
    }
    return best;
}

unsigned long BreachCount(std::string_view answer, std::string_view sha1)
{
    if (sha1.size() != 40) return 0;
    const std::string_view suffix = sha1.substr(5);
    size_t start = 0;
    while (start < answer.size()) {
        size_t end = answer.find('\n', start);
        if (end == std::string_view::npos) end = answer.size();
        std::string_view line = answer.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const size_t colon = line.find(':');
        if (colon == 35 && line.substr(0, colon).size() == suffix.size()) {
            bool same = true;
            for (size_t i = 0; i < suffix.size() && same; ++i)
                same = std::toupper(static_cast<unsigned char>(line[i])) == std::toupper(static_cast<unsigned char>(suffix[i]));
            if (same) return std::strtoul(std::string(line.substr(colon + 1)).c_str(), nullptr, 10);
        }
        start = end + 1;
    }
    return 0;
}
}
