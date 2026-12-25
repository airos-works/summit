#include "Calculator.h"
#include <charconv>
#include <cmath>
#include <system_error>
#ifdef __APPLE__
#include <cerrno>
#include <xlocale.h>
#endif

namespace summit {
namespace {
constexpr double kPi = 3.14159265358979323846;

// Keep a year-month-day search out of the first suggestion. An equals sign
// or spaces around the minus signs still ask for subtraction.
bool LooksLikeDate(std::string_view text)
{
    if (text.size() < 8 || text.size() > 10 || text[4] != '-'
        || text.substr(0, 4).find_first_not_of("0123456789") != std::string_view::npos)
        return false;
    const auto dash = text.find('-', 5);
    if (dash == std::string_view::npos) return false;
    auto field = [](std::string_view part, unsigned max) {
        if (part.empty() || part.size() > 2) return false;
        unsigned value = 0;
        const auto end = part.data() + part.size();
        auto result = std::from_chars(part.data(), end, value);
        return result.ec == std::errc() && result.ptr == end && value && value <= max;
    };
    return field(text.substr(5, dash - 5), 12) && field(text.substr(dash + 1), 31);
}

class Parser {
public:
    explicit Parser(std::string_view text) : fText(text) {}

    std::optional<double> Run()
    {
        auto value = Sum();
        Skip();
        if (!value || fPosition != fText.size() || fDepth > 64) return std::nullopt;
        return value;
    }
    bool Operated() const { return fOperated; }

private:
    void Skip()
    {
        while (fPosition < fText.size() && (fText[fPosition] == ' ' || fText[fPosition] == '\t')) ++fPosition;
    }
    // One of the operators, as typed: ASCII, or "×" "÷" "−" in UTF-8.
    bool Take(std::string_view token)
    {
        Skip();
        if (fText.substr(fPosition, token.size()) != token) return false;
        fPosition += token.size();
        return true;
    }

    std::optional<double> Sum()
    {
        auto value = Product();
        while (value) {
            if (Take("+")) { auto right = Product(); if (!right) return std::nullopt; *value += *right; }
            else if (Take("-") || Take("\xe2\x88\x92")) { auto right = Product(); if (!right) return std::nullopt; *value -= *right; }
            else break;
            if (!std::isfinite(*value)) return std::nullopt;
            fOperated = true;
        }
        return value;
    }

    std::optional<double> Product()
    {
        auto value = Unary();
        while (value) {
            char op = 0;
            if (Take("*") || Take("\xc3\x97")) op = '*';
            else if (Take("/") || Take("\xc3\xb7")) op = '/';
            else if (Take("%")) {
                // A trailing percent is handled in Postfix. Between values
                // it is a remainder unless the user wrote "20% of 50".
                if (Take("of") || Take("Of") || Take("OF") || Take("oF")) {
                    *value /= 100;
                    op = '*';
                } else op = '%';
            }
            else break;
            auto right = Unary();
            if (!right) return std::nullopt;
            if (op == '*') *value *= *right;
            else if (op == '/') { if (*right == 0) return std::nullopt; *value /= *right; }
            else { if (*right == 0) return std::nullopt; *value = std::fmod(*value, *right); }
            if (!std::isfinite(*value)) return std::nullopt;
            fOperated = true;
        }
        return value;
    }

    // A power binds more tightly than a leading sign. Its exponent may
    // itself have a sign and a power, as in 2^-2^2 = 2^(-(2^2)).
    std::optional<double> Unary()
    {
        const bool negative = Take("-") || Take("\xe2\x88\x92");
        if (!negative && !Take("+")) return Power();
        if (++fDepth > 64) return std::nullopt;
        auto value = Unary();
        --fDepth;
        if (value && negative) *value = -*value;
        return value;
    }

    std::optional<double> Power()
    {
        auto base = Postfix();
        if (!base) return std::nullopt;
        if (Take("^") || Take("**")) {
            if (++fDepth > 64) return std::nullopt;
            auto exponent = Unary();
            --fDepth;
            if (!exponent) return std::nullopt;
            fOperated = true;
            *base = std::pow(*base, *exponent);
            if (!std::isfinite(*base)) return std::nullopt;
        }
        return base;
    }

    std::optional<double> Postfix()
    {
        auto value = Primary();
        if (!value) return std::nullopt;
        if (Take("!")) {
            if (*value < 0 || *value > 170 || std::floor(*value) != *value) return std::nullopt;
            double product = 1;
            for (int n = 2; n <= *value; ++n) product *= n;
            fOperated = true;
            return product;
        }
        if (Take("°")) {
            fOperated = true;
            return *value * (kPi / 180);
        }
        const auto before = fPosition;
        if (Take("%")) {
            Skip();
            const auto rest = fText.substr(fPosition);
            // Keep signed operands like "7 % -3" working as before.
            if (rest.empty() || rest.find_first_of("),*/^") == 0 || rest.starts_with("×") || rest.starts_with("÷")) {
                fOperated = true;
                return *value / 100;
            }
            fPosition = before;
        }
        return value;
    }

    std::optional<double> Primary()
    {
        Skip();
        if (fPosition >= fText.size()) return std::nullopt;
        if (Take("(")) {
            if (++fDepth > 64) return std::nullopt;
            auto value = Sum();
            --fDepth;
            if (!value || !Take(")")) return std::nullopt;
            return value;
        }
        if (Take("π")) return kPi;
        if (Take("τ")) return 2 * kPi;
        const char c = fText[fPosition];
        if ((c >= '0' && c <= '9') || c == '.') return Number();
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return Name();
        return std::nullopt;
    }

    bool Thousands(size_t comma) const
    {
        const auto group = fText.substr(comma + 1, 3);
        if (group.size() != 3 || group.find_first_not_of("0123456789") != std::string_view::npos) return false;
        return comma + 4 >= fText.size() || fText[comma + 4] < '0' || fText[comma + 4] > '9';
    }

    std::optional<double> Number()
    {
        std::string digits;
        bool point = false, exponent = false;
        while (fPosition < fText.size()) {
            const char c = fText[fPosition];
            if (c >= '0' && c <= '9') digits += c;
            else if (c == '.' && !point && !exponent) { point = true; digits += c; }
            // "1,000": a thousands separator, followed by exactly three digits.
            else if (c == ',' && fGroupNumbers && !point && !exponent && !digits.empty() && Thousands(fPosition)) {}
            else if ((c == 'e' || c == 'E') && !exponent && !digits.empty() && fPosition + 1 < fText.size()
                && ((fText[fPosition + 1] >= '0' && fText[fPosition + 1] <= '9')
                    || ((fText[fPosition + 1] == '-' || fText[fPosition + 1] == '+') && fPosition + 2 < fText.size()
                        && fText[fPosition + 2] >= '0' && fText[fPosition + 2] <= '9'))) {
                exponent = true;
                digits += 'e';
                if (fText[fPosition + 1] == '-' || fText[fPosition + 1] == '+') digits += fText[++fPosition];
            } else break;
            ++fPosition;
        }
        if (digits.empty() || digits == ".") return std::nullopt;
        // A second decimal point ("1.2.3") is not a number.
        if (fPosition < fText.size() && fText[fPosition] == '.') return std::nullopt;
        // Not strtod: the locale's decimal separator must not matter.
#ifdef __APPLE__
        // from_chars reads a double from iOS and macOS 26 only; a null locale is C's.
        char* end = nullptr;
        errno = 0;
        const double value = strtod_l(digits.c_str(), &end, nullptr);
        if (end != digits.c_str() + digits.size()) return std::nullopt;
        if (errno == ERANGE && (value == 0 || std::isinf(value))) return std::nullopt;
#else
        double value = 0;
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        if (error != std::errc() || end != digits.data() + digits.size()) return std::nullopt;
#endif
        return value;
    }

    std::optional<double> Name()
    {
        const auto start = fPosition;
        while (fPosition < fText.size() && ((fText[fPosition] >= 'a' && fText[fPosition] <= 'z')
            || (fText[fPosition] >= 'A' && fText[fPosition] <= 'Z') || (fText[fPosition] >= '0' && fText[fPosition] <= '9')))
            ++fPosition;
        std::string name(fText.substr(start, fPosition - start));
        for (auto& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (name == "pi") return kPi;
        if (name == "tau") return 2 * kPi;
        if (name == "e") return 2.71828182845904523536;
        if (!Take("(") || ++fDepth > 64) return std::nullopt;
        // In a new multi-argument function, even the comma in max(1,234)
        // separates arguments. Preserve existing calls such as log(1,000).
        const bool grouping = fGroupNumbers;
        fGroupNumbers = name != "min" && name != "max" && name != "pow";
        auto result = Call(name);
        fGroupNumbers = grouping;
        --fDepth;
        if (!result || !std::isfinite(*result) || !Take(")")) return std::nullopt;
        fOperated = true;
        return result;
    }

    std::optional<double> Call(std::string_view name)
    {
        auto first = Sum();
        if (!first) return std::nullopt;
        if (name == "min" || name == "max") {
            while (Take(",")) {
                auto next = Sum();
                if (!next) return std::nullopt;
                if (name == "min" ? *next < *first : *next > *first) first = next;
            }
            return first;
        }
        if ((name == "log" || name == "pow") && Take(",")) {
            auto second = Sum();
            if (!second) return std::nullopt;
            if (name == "pow") return std::pow(*first, *second);
            if (*first <= 0 || *second <= 0 || *second == 1) return std::nullopt;
            return std::log(*first) / std::log(*second);
        }
        static const struct { const char* name; double (*function)(double); } functions[] = {
            {"sqrt", [](double x) { return std::sqrt(x); }}, {"abs", [](double x) { return std::fabs(x); }},
            {"cbrt", [](double x) { return std::cbrt(x); }},
            {"round", [](double x) { return std::round(x); }}, {"floor", [](double x) { return std::floor(x); }},
            {"ceil", [](double x) { return std::ceil(x); }}, {"exp", [](double x) { return std::exp(x); }},
            {"ln", [](double x) { return std::log(x); }}, {"log", [](double x) { return std::log10(x); }},
            {"log2", [](double x) { return std::log2(x); }}, {"log10", [](double x) { return std::log10(x); }},
            {"sin", [](double x) { return std::sin(x); }}, {"cos", [](double x) { return std::cos(x); }},
            {"tan", [](double x) { return std::tan(x); }}, {"atan", [](double x) { return std::atan(x); }},
            {"asin", [](double x) { return std::asin(x); }}, {"acos", [](double x) { return std::acos(x); }},
            {"sinh", [](double x) { return std::sinh(x); }}, {"cosh", [](double x) { return std::cosh(x); }},
            {"tanh", [](double x) { return std::tanh(x); }},
        };
        for (const auto& function : functions)
            if (name == function.name) return function.function(*first);
        return std::nullopt;
    }

    std::string_view fText;
    size_t fPosition = 0;
    int fDepth = 0;
    bool fOperated = false;
    bool fGroupNumbers = true;
};
}

std::optional<double> Evaluate(std::string_view expression)
{
    if (expression.empty() || expression.size() > 256) return std::nullopt;
    Parser parser(expression);
    auto value = parser.Run();
    if (!value || !std::isfinite(*value)) return std::nullopt;
    return value;
}

std::optional<std::string> Calculate(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    if (LooksLikeDate(text)) return std::nullopt;
    while (!text.empty() && (text.front() == ' ' || text.front() == '=')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '=')) text.remove_suffix(1);
    if (text.empty() || text.size() > 256) return std::nullopt;
    Parser parser(text);
    auto value = parser.Run();
    if (!value || !parser.Operated()) return std::nullopt;
    return FormatCalculation(*value);
}

std::optional<std::string> FormatCalculation(double result)
{
    if (!std::isfinite(result)) return std::nullopt;
    if (result == 0) result = 0; // no "-0"
    // With a point whatever the locale (to_chars), 12 significant digits.
    char shown[64];
    const auto [end, error] = std::fabs(result) < 1e15 && result == std::floor(result)
        ? std::to_chars(shown, shown + sizeof(shown), result, std::chars_format::fixed, 0)
        : std::to_chars(shown, shown + sizeof(shown), result, std::chars_format::general, 12);
    if (error != std::errc()) return std::nullopt;
    return std::string(shown, end);
}
}
