#pragma once
// The address field's calculator (#631): "2*(3+4)" shows 14 as the first
// row, and Enter copies it. A small recursive-descent evaluator: numbers
// (1.5, 2e3, 1,000), + - * / % ^ (or × ÷ **), parentheses, unary minus, pi
// and e, and sqrt, abs, round, floor, ceil, exp, ln, log, sin, cos, tan.
// Never JavaScript, never units.
#include <optional>
#include <string>
#include <string_view>

namespace summit {
// The value of an arithmetic expression; nothing when the text is not one.
std::optional<double> Evaluate(std::string_view expression);
// The result as the address field shows it ("14", "0.333333333333"), or
// nothing when the text is not a calculation: it needs an operator or a
// function, so a number, a date-like "1.2.3" or an address is not one.
std::optional<std::string> Calculate(std::string_view text);
}
