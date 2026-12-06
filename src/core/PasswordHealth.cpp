#include "PasswordHealth.h"
#include "PrivacyStats.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>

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
