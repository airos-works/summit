#include "core/PaymentCards.h"
#include <cctype>
#include <cstdio>
#include <string>

namespace summit {

std::string CardNumberDigits(const std::string& text)
{
    std::string digits;
    for (unsigned char character : text) {
        if (std::isdigit(character)) digits += static_cast<char>(character);
        else if (character != ' ' && character != '-') return {};
    }
    if (digits.size() < 12 || digits.size() > 19) return {};
    int sum = 0;
    for (size_t i = 0; i < digits.size(); ++i) {
        int digit = digits[digits.size() - 1 - i] - '0';
        if (i % 2) digit = digit * 2 > 9 ? digit * 2 - 9 : digit * 2;
        sum += digit;
    }
    return sum % 10 ? std::string() : digits;
}

std::string CardBrand(const std::string& number)
{
    auto prefix = [&](size_t length) { return number.size() >= length ? std::stoi(number.substr(0, length)) : -1; };
    if (number.empty() || !std::isdigit(static_cast<unsigned char>(number[0]))) return "Card";
    if (number[0] == '4') return "Visa";
    if ((prefix(2) >= 51 && prefix(2) <= 55) || (prefix(4) >= 2221 && prefix(4) <= 2720)) return "Mastercard";
    if (prefix(2) == 34 || prefix(2) == 37) return "American Express";
    if (prefix(4) == 6011 || prefix(2) == 65 || (prefix(3) >= 644 && prefix(3) <= 649)) return "Discover";
    if (prefix(2) == 35) return "JCB";
    if (prefix(2) == 36 || prefix(2) == 38 || prefix(2) == 30) return "Diners Club";
    if (prefix(2) == 62) return "UnionPay";
    return "Card";
}

std::string MaskedCard(const AutoFillCard& card)
{
    if (card.number.empty()) return (card.brand.empty() ? "Card" : card.brand) + " •••• " + card.last4;
    const std::string last = card.number.size() >= 4 ? card.number.substr(card.number.size() - 4) : card.number;
    return CardBrand(card.number) + " •••• " + last;
}

std::string CardExpiry(const AutoFillCard& card)
{
    if (card.month < 1 || card.month > 12 || card.year < 2000) return {};
    char text[16];
    std::snprintf(text, sizeof(text), "%02d/%04d", card.month, card.year);
    return text;
}
}
