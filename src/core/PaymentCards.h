// Payment cards for AutoFill (#149), shared by air/OS (src/ui/AutoFillStore,
// the Haiku key store) and Linux (linux/common/Secrets.cpp, the Secret Service):
// the card as AutoFill keeps it, and how it is checked and shown. The
// security code (CVC) is never stored.
#pragma once
#include <string>

namespace summit {
struct AutoFillCard {
    std::string id; // letters and digits
    std::string name, number; // number: digits only
    int month = 0, year = 0;  // 1-12 and four digits; 0 when not known
    // Read back: what the list shows; locked: number is "" (the vault is locked).
    std::string last4, brand;
    bool locked = false;
    bool operator==(const AutoFillCard&) const = default;
};
// Digits only; empty unless they make a card number (12-19 digits that pass
// the Luhn check).
std::string CardNumberDigits(const std::string& text);
// "Visa", "Mastercard"... from the number's first digits, or "Card".
std::string CardBrand(const std::string& number);
// "Visa •••• 4242": the number as the browser shows it.
std::string MaskedCard(const AutoFillCard& card);
// "04/2028", or empty.
std::string CardExpiry(const AutoFillCard& card);
}
