#include "PasswordSuggestion.h"

#include <openssl/rand.h>

#include <algorithm>
#include <cctype>
#include <sstream>

namespace summit::passwords {
namespace {

constexpr size_t kLength = 20, kShortest = 8, kLongest = 128;
constexpr const char* kUpper = "ABCDEFGHJKLMNPQRSTUVWXYZ";
constexpr const char* kLower = "abcdefghijkmnopqrstuvwxyz";
constexpr const char* kDigit = "23456789";
// Few sites refuse these.
constexpr const char* kSpecial = "-_!@#";

std::string Lower(std::string_view text)
{
    std::string lower(text);
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower;
}

bool HasToken(const std::string& autocomplete, std::string_view token)
{
    std::istringstream words(Lower(autocomplete));
    std::string word;
    while (words >> word) {
        if (word == token) return true;
    }
    return false;
}

bool Mentions(const FormField& field, std::initializer_list<std::string_view> words)
{
    const std::string text = Lower(field.name) + " " + Lower(field.id);
    return std::any_of(words.begin(), words.end(), [&](std::string_view word) { return text.find(word) != std::string::npos; });
}

struct Rules {
    size_t least = 0, most = kLongest, consecutive = 0; // consecutive 0: any
    std::vector<std::string> required;
    std::string allowed;
};

// One class of a rule at `at`: a word, or [characters].
std::string ReadClass(const std::string& text, size_t& at)
{
    std::string characters;
    if (text[at] == '[') {
        // "]" counts as a character only right before the end: "[-]]".
        size_t end = text.find(']', at + 1);
        if (end == std::string::npos) {
            at = text.size();
            return { };
        }
        if (end + 1 < text.size() && text[end + 1] == ']') ++end;
        for (char c : text.substr(at + 1, end - at - 1)) {
            if (c > ' ' && c < 127 && characters.find(c) == std::string::npos) characters += c;
        }
        at = end + 1;
        return characters;
    }
    size_t end = at;
    while (end < text.size() && (std::isalpha(static_cast<unsigned char>(text[end])) || text[end] == '-')) ++end;
    const std::string word = Lower(std::string_view(text).substr(at, end - at));
    at = std::max(end, at + 1);
    if (word == "upper") return kUpper;
    if (word == "lower") return kLower;
    if (word == "digit") return kDigit;
    if (word == "special") return kSpecial;
    if (word == "ascii-printable" || word == "unicode") return std::string(kUpper) + kLower + kDigit + kSpecial;
    return { };
}

void ReadRules(const std::string& text, Rules& rules)
{
    size_t at = 0;
    while (at < text.size()) {
        const size_t colon = text.find(':', at);
        if (colon == std::string::npos) return;
        std::string name = Lower(std::string_view(text).substr(at, colon - at));
        std::erase_if(name, [](char c) { return std::isspace(static_cast<unsigned char>(c)) || c == ';'; });
        // To the ";" outside of [...].
        size_t i = colon + 1;
        std::string all;
        if (name == "required" || name == "allowed") {
            while (i < text.size() && text[i] != ';') {
                if (std::isspace(static_cast<unsigned char>(text[i])) || text[i] == ',') {
                    ++i;
                    continue;
                }
                all += ReadClass(text, i);
            }
            // "required: upper, digit" asks for one of either.
            if (name == "required" && !all.empty()) rules.required.push_back(all);
            if (name == "allowed") rules.allowed += all;
        } else {
            const size_t end = std::min(text.find(';', i), text.size());
            size_t number = 0;
            bool any = false;
            for (char c : text.substr(i, end - i)) {
                if (!std::isdigit(static_cast<unsigned char>(c))) continue;
                number = std::min<size_t>(number * 10 + static_cast<size_t>(c - '0'), 100000);
                any = true;
            }
            if (any && name == "minlength") rules.least = std::max(rules.least, number);
            if (any && name == "maxlength") rules.most = std::min(rules.most, number);
            if (any && number && name == "max-consecutive") rules.consecutive = rules.consecutive ? std::min(rules.consecutive, number) : number;
            i = end;
        }
        at = std::min(i, text.size()) + 1;
    }
}

uint32_t SecureRandom(uint32_t bound)
{
    // Without the values that would make the first numbers more likely.
    const uint32_t limit = UINT32_MAX - UINT32_MAX % bound;
    for (;;) {
        uint32_t value = 0;
        if (RAND_bytes(reinterpret_cast<unsigned char*>(&value), sizeof(value)) != 1) return bound; // no random numbers
        if (value < limit) return value % bound;
    }
}

} // namespace

std::vector<int> NewPasswordFields(const std::vector<FormField>& fields, int focused)
{
    std::vector<int> marked, open;
    bool current = false;
    for (const auto& field : fields) {
        if (field.type != "password") continue;
        if (HasToken(field.autocomplete, "new-password")) marked.push_back(field.index);
        else if (HasToken(field.autocomplete, "current-password") || Mentions(field, { "current", "old", "existing" })) current = true;
        else if (!HasToken(field.autocomplete, "one-time-code") && !Mentions(field, { "otp", "totp", "pin", "code", "token", "cvc", "cvv" })) open.push_back(field.index);
    }
    std::vector<int> found = marked;
    if (found.empty()) {
        // Without marks: a password and its repetition, beside an old one or
        // not; or one field whose name says it.
        const auto saysNew = [&](int index) {
            return std::any_of(fields.begin(), fields.end(), [&](const FormField& field) {
                return field.index == index && Mentions(field, { "new", "confirm", "repeat", "again", "verify", "retype", "signup", "sign-up", "sign_up", "register", "create" });
            });
        };
        if (open.size() == 2 || (open.size() == 1 && (current || saysNew(open[0])))) found = open;
    }
    if (std::find(found.begin(), found.end(), focused) == found.end()) return { };
    return found;
}

std::string SuggestPassword(const std::vector<FormField>& all, const std::vector<int>& fields, const Random& source)
{
    Rules rules;
    for (const auto& field : all) {
        if (std::find(fields.begin(), fields.end(), field.index) == fields.end()) continue;
        ReadRules(field.rules, rules);
        if (field.minLength > 0) rules.least = std::max(rules.least, static_cast<size_t>(field.minLength));
        if (field.maxLength > 0) rules.most = std::min(rules.most, static_cast<size_t>(field.maxLength));
    }
    if (rules.required.empty() && rules.allowed.empty()) rules.required = { kUpper, kLower, kDigit, kSpecial };
    // Each character once, or some would be more likely.
    const auto once = [](std::string& text) { std::sort(text.begin(), text.end()); text.erase(std::unique(text.begin(), text.end()), text.end()); };
    std::string characters = rules.allowed;
    for (auto& one : rules.required) {
        once(one);
        characters += one;
    }
    once(characters);
    const size_t length = std::min(std::max(kLength, rules.least), rules.most);
    if (length < rules.least || length < kShortest || length < rules.required.size() || characters.size() < 2) return { };

    const Random random = source ? source : Random(SecureRandom);
    bool failed = false;
    const auto below = [&](size_t bound) {
        const uint32_t value = random(static_cast<uint32_t>(bound));
        if (value >= bound) failed = true;
        return failed ? size_t(0) : static_cast<size_t>(value);
    };
    // A password that breaks "max-consecutive" is thrown away whole, so that
    // the others stay equally likely.
    for (int attempt = 0; attempt < 200 && !failed; ++attempt) {
        std::string password;
        for (const auto& one : rules.required) password += one[below(one.size())];
        while (password.size() < length) password += characters[below(characters.size())];
        for (size_t i = password.size() - 1; i; --i) std::swap(password[i], password[below(i + 1)]);
        if (failed) break;
        size_t run = 1, longest = 1;
        for (size_t i = 1; i < password.size(); ++i) {
            run = password[i] == password[i - 1] ? run + 1 : 1;
            longest = std::max(longest, run);
        }
        if (!rules.consecutive || longest <= rules.consecutive) return password;
    }
    return { };
}

} // namespace summit::passwords
