#include "Calculator.h"
#include <cmath>

namespace summit {
namespace {
using namespace std::literals;

enum class Kind { Length, Mass, Volume, Time, Speed, Data, Temperature };

struct Unit {
    Kind kind;
    std::string_view symbol;
    double scale;
    std::string_view names[6] {};
};

// International foot and mile, avoirdupois mass, and liquid measure.
// Conversion factors from NIST SP 811, Appendix B.8.
constexpr double kMile = 1609.344;
constexpr double kPound = 0.45359237;
constexpr double kUSGallon = 3.785411784;
constexpr double kImperialGallon = 4.54609;
constexpr Unit kUnits[] = {
    { Kind::Length, "mm", 0.001, { "millimeter", "millimeters", "millimetre", "millimetres" } },
    { Kind::Length, "cm", 0.01, { "centimeter", "centimeters", "centimetre", "centimetres" } },
    { Kind::Length, "m", 1, { "meter", "meters", "metre", "metres" } },
    { Kind::Length, "km", 1000, { "kilometer", "kilometers", "kilometre", "kilometres" } },
    { Kind::Length, "in", 0.0254, { "inch", "inches" } },
    { Kind::Length, "ft", 0.3048, { "foot", "feet" } },
    { Kind::Length, "yd", 0.9144, { "yard", "yards" } },
    { Kind::Length, "mi", kMile, { "mile", "miles" } },
    { Kind::Length, "nmi", 1852, { "nautical mile", "nautical miles" } },
    { Kind::Mass, "mg", 1e-6, { "milligram", "milligrams" } },
    { Kind::Mass, "g", 0.001, { "gram", "grams" } },
    { Kind::Mass, "kg", 1, { "kilogram", "kilograms", "kilo", "kilos" } },
    { Kind::Mass, "t", 1000, { "tonne", "tonnes", "metric ton", "metric tons" } },
    { Kind::Mass, "oz", kPound / 16, { "ounce", "ounces" } },
    { Kind::Mass, "lb", kPound, { "lbs", "pound", "pounds" } },
    { Kind::Mass, "st", 14 * kPound, { "stone", "stones" } },
    { Kind::Volume, "mL", 0.001, { "milliliter", "milliliters", "millilitre", "millilitres" } },
    { Kind::Volume, "L", 1, { "liter", "liters", "litre", "litres" } },
    { Kind::Volume, "US gal", kUSGallon, { "gal", "gallon", "gallons", "US gallon", "US gallons" } },
    { Kind::Volume, "US qt", kUSGallon / 4, { "qt", "quart", "quarts", "US quart", "US quarts" } },
    { Kind::Volume, "US pt", kUSGallon / 8, { "pt", "pint", "pints", "US pint", "US pints" } },
    { Kind::Volume, "US cup", kUSGallon / 16, { "cup", "cups", "US cups" } },
    { Kind::Volume, "US fl oz", kUSGallon / 128, { "fl oz", "floz", "fluid ounce", "fluid ounces" } },
    { Kind::Volume, "US tbsp", kUSGallon / 256, { "tbsp", "tablespoon", "tablespoons" } },
    { Kind::Volume, "US tsp", kUSGallon / 768, { "tsp", "teaspoon", "teaspoons" } },
    { Kind::Volume, "imp gal", kImperialGallon, { "imperial gallon", "imperial gallons", "UK gal", "UK gallon", "UK gallons" } },
    { Kind::Volume, "imp pt", kImperialGallon / 8, { "imperial pint", "imperial pints", "UK pt", "UK pint", "UK pints" } },
    { Kind::Volume, "imp fl oz", kImperialGallon / 160, { "imperial fluid ounce", "imperial fluid ounces", "UK fl oz" } },
    { Kind::Time, "ms", 0.001, { "millisecond", "milliseconds" } },
    { Kind::Time, "s", 1, { "sec", "secs", "second", "seconds" } },
    { Kind::Time, "min", 60, { "mins", "minute", "minutes" } },
    { Kind::Time, "h", 3600, { "hr", "hrs", "hour", "hours" } },
    { Kind::Time, "d", 86400, { "day", "days" } },
    { Kind::Time, "wk", 7 * 86400, { "week", "weeks" } },
    { Kind::Speed, "km/h", 1000.0 / 3600, { "kmh", "kph" } },
    { Kind::Speed, "m/s", 1, { "mps" } },
    { Kind::Speed, "mph", kMile / 3600, { "mi/h" } },
    { Kind::Speed, "kn", 1852.0 / 3600, { "knot", "knots" } },
    { Kind::Temperature, "°C", 1, { "c", "celsius", "° c" } },
    { Kind::Temperature, "°F", 1, { "f", "fahrenheit", "° f" } },
    { Kind::Temperature, "K", 1, { "kelvin" } },
    // Decimal and binary prefixes. A final lower-case b denotes bits.
    { Kind::Data, "b", 0.125, { "bit", "bits" } },
    { Kind::Data, "kb", 1e3 / 8, { "kilobit", "kilobits" } },
    { Kind::Data, "Mb", 1e6 / 8, { "megabit", "megabits" } },
    { Kind::Data, "Gb", 1e9 / 8, { "gigabit", "gigabits" } },
    { Kind::Data, "Tb", 1e12 / 8, { "terabit", "terabits" } },
    { Kind::Data, "Kib", 128, { "kibibit", "kibibits" } },
    { Kind::Data, "Mib", 131072, { "mebibit", "mebibits" } },
    { Kind::Data, "Gib", 134217728, { "gibibit", "gibibits" } },
    { Kind::Data, "Tib", 137438953472.0, { "tebibit", "tebibits" } },
    { Kind::Data, "B", 1, { "byte", "bytes" } },
    { Kind::Data, "kB", 1e3, { "kilobyte", "kilobytes" } },
    { Kind::Data, "MB", 1e6, { "megabyte", "megabytes" } },
    { Kind::Data, "GB", 1e9, { "gigabyte", "gigabytes" } },
    { Kind::Data, "TB", 1e12, { "terabyte", "terabytes" } },
    { Kind::Data, "KiB", 1024, { "kibibyte", "kibibytes" } },
    { Kind::Data, "MiB", 1048576, { "mebibyte", "mebibytes" } },
    { Kind::Data, "GiB", 1073741824, { "gibibyte", "gibibytes" } },
    { Kind::Data, "TiB", 1099511627776.0, { "tebibyte", "tebibytes" } },
};

bool Equal(std::string_view left, std::string_view right)
{
    if (left.size() != right.size()) return false;
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    for (size_t i = 0; i < left.size(); ++i)
        if (lower(left[i]) != lower(right[i])) return false;
    return true;
}

const Unit* FindUnit(std::string_view text)
{
    if (text.empty()) return nullptr;
    for (const auto& unit : kUnits) {
        if (Equal(text, unit.symbol) && (unit.kind != Kind::Data || text.back() == unit.symbol.back()))
            return &unit;
        for (auto name : unit.names) {
            if (name.empty()) break;
            if (Equal(text, name)) return &unit;
        }
    }
    return nullptr;
}

double Convert(double amount, const Unit& from, const Unit& to)
{
    if (&from == &to) return amount;
    if (from.kind != Kind::Temperature) return amount * (from.scale / to.scale);
    double celsius = amount;
    if (from.symbol == "°F") celsius = (amount - 32) / 1.8;
    if (from.symbol == "K") celsius = amount - 273.15;
    if (to.symbol == "°F") return celsius * 1.8 + 32;
    if (to.symbol == "K") return celsius + 273.15;
    return celsius;
}

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}
}

std::optional<std::string> ConvertUnits(std::string_view text)
{
    if (text.size() > 256 || text.find_first_of("0123456789") == text.npos) return std::nullopt;
    text = Trim(text);
    if (text.starts_with('=')) text = Trim(text.substr(1));
    std::string normalized;
    if (text.find('\t') != text.npos || text.find("  ") != text.npos) {
        for (char c : text) {
            if (c == '\t') c = ' ';
            if (c != ' ' || !normalized.ends_with(' ')) normalized += c;
        }
        text = normalized;
    }
    // An inch can also look like the connector "in". Try each complete
    // split until both sides have matching units, as in "5 in in cm".
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != ' ' && text[i] != '=' && text[i] != '-' && text[i] != '\xe2') continue;
        for (auto separator : { " to "sv, " in "sv, " as "sv, " into "sv, "="sv, "->"sv, "→"sv }) {
            if (!Equal(text.substr(i, separator.size()), separator)) continue;
            auto left = Trim(text.substr(0, i));
            const auto end = left.find_last_of("0123456789.)!%");
            if (end == left.npos) continue;
            const auto* from = FindUnit(Trim(left.substr(end + 1)));
            if (!from) continue;
            const auto* to = FindUnit(Trim(text.substr(i + separator.size())));
            if (!to || to->kind != from->kind) continue;
            const auto amount = Evaluate(left.substr(0, end + 1));
            if (!amount) return std::nullopt;
            const double converted = Convert(*amount, *from, *to);
            if (converted == 0 && *amount != 0 && from->kind != Kind::Temperature) return std::nullopt;
            if (auto result = FormatCalculation(converted))
                return *result + " " + std::string(to->symbol);
            return std::nullopt;
        }
    }
    return std::nullopt;
}
}
