#pragma once
#include "core/PaymentCards.h"
#include "core/Profile.h"
#include <cstdint>
#include <string>
#include <vector>

namespace summit {
// AutoFill (#149): contact cards and addresses (AutoFillAddress, in the
// profile) and payment cards, which are kept in the Haiku key store in the
// keyring "Summit cards", apart from the passwords: a generic key per card
// with its identifier as the key's, and the name, number and expiry in a
// flattened BMessage, the number sealed by SecretVault (#420) with its last
// four digits and brand beside it for the list. The security code (CVC) is
// never stored. Like
// PasswordStore, every CardStore call may wait for the user (to allow Summit
// or unlock the keyring): never call them on a window's thread.
namespace CardStore {
std::vector<AutoFillCard> Cards();
// Adds the card, or replaces the one with its identifier (one is made when
// it has none). An error message, or empty.
std::string Save(AutoFillCard& card);
bool Remove(const std::string& id);
// Seals card numbers older versions kept in the clear; how many.
size_t SealLegacy();
}
}
