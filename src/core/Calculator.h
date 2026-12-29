#pragma once
// The address field's calculator (#631): "2*(3+4)" shows 14 as the first
// row, and Enter copies it. A small recursive-descent evaluator: numbers
// (1.5, 2e3, 1,000), + - * / % ^ (or × ÷ **), parentheses, signs, powers,
// percentages, factorial, degrees, pi, tau, e and scientific functions.
// A separate conversion provider reuses the arithmetic and number format.
#include <optional>
#include <string>
#include <string_view>

namespace summit {
// The value of an arithmetic expression; nothing when the text is not one.
std::optional<double> Evaluate(std::string_view expression);
// The result as the address field shows it ("14", "0.333333333333"), or
// nothing when the text is not a calculation: it needs an operator or a
// function, and ignores a bare date, version or address.
std::optional<std::string> Calculate(std::string_view text);
// The result of an explicit conversion ("5 mi to km" -> "8.04672 km").
std::optional<std::string> ConvertUnits(std::string_view text);
// Locale-independent display for both kinds of result.
std::optional<std::string> FormatCalculation(double result);
}
