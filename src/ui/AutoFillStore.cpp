#include "WatchedKeyStore.h"
#include "AutoFillStore.h"
#include "core/AutoFill.h"
#include "SecretVault.h"
#include <openssl/crypto.h>
#include <DataIO.h>
#include <Key.h>
#include <KeyStore.h>
#include <Message.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace summit {
namespace {
#define kKeyring KeyringName("Summit cards")

std::string CardContext(const std::string& id)
{
    return "card\n" + id;
}
}

namespace CardStore {
std::vector<AutoFillCard> Cards()
{
    std::vector<AutoFillCard> cards;
    WatchedKeyStore store;
    uint32 cookie = 0;
    BKey key;
    // A keyring that does not exist yet (no card was ever saved) answers at
    // once, without asking the user to allow Summit.
    while (store.GetNextKey(kKeyring, B_KEY_TYPE_GENERIC, B_KEY_PURPOSE_WEB, cookie, key) == B_OK) {
        if (!key.Identifier() || !key.Data()) continue;
        BMemoryIO input(key.Data(), key.DataLength());
        BMessage record;
        if (record.Unflatten(&input) != B_OK) continue;
        AutoFillCard card { key.Identifier(), record.GetString("name", ""), record.GetString("number", ""),
            static_cast<int>(record.GetInt32("month", 0)), static_cast<int>(record.GetInt32("year", 0)) };
        if (const char* sealed = record.GetString("sealed_number", nullptr)) {
            card.locked = !vault::Open(sealed, CardContext(card.id), card.number);
            card.last4 = record.GetString("last4", "");
            card.brand = record.GetString("brand", "Card");
        }
        record.MakeEmpty();
        if (!card.locked && CardNumberDigits(card.number).empty()) continue;
        if (!card.locked) {
            card.last4 = card.number.substr(card.number.size() - 4);
            card.brand = CardBrand(card.number);
        }
        cards.push_back(std::move(card));
        if (cards.size() >= 1000) break;
    }
    return cards;
}

std::string Save(AutoFillCard& card)
{
    card.number = CardNumberDigits(card.number);
    if (card.number.empty()) return "That is not a card number.";
    if (card.id.empty()) card.id = autofill::NewID();
    const std::string sealed = vault::Seal(card.number, CardContext(card.id));
    if (sealed.empty()) return vault::Locked() ? "Saved cards are locked: enter your primary password first." : "The card could not be encrypted.";
    BMessage record;
    record.AddString("name", card.name.c_str());
    record.AddString("sealed_number", sealed.c_str());
    record.AddString("last4", card.number.substr(card.number.size() - 4).c_str());
    record.AddString("brand", CardBrand(card.number).c_str());
    record.AddInt32("month", card.month);
    record.AddInt32("year", card.year);
    BMallocIO data;
    if (record.Flatten(&data) != B_OK) return "The card could not be stored.";
    record.MakeEmpty();
    WatchedKeyStore store;
    // The keyring is made on first use; it exists from then on.
    store.AddKeyring(kKeyring);
    Remove(card.id);
    BKey key(B_KEY_PURPOSE_WEB, card.id.c_str(), nullptr, static_cast<const uint8*>(data.Buffer()), data.BufferLength());
    const status_t status = store.AddKey(kKeyring, key);
    return status == B_OK ? std::string() : std::string(strerror(status));
}

bool Remove(const std::string& id)
{
    // Found by enumeration, as PasskeyStore::Remove does: keystore_server
    // asks the user once per kind of access, and listing already asked.
    WatchedKeyStore store;
    uint32 cookie = 0;
    BKey key;
    while (store.GetNextKey(kKeyring, B_KEY_TYPE_GENERIC, B_KEY_PURPOSE_WEB, cookie, key) == B_OK) {
        if (key.Identifier() && id == key.Identifier()) return store.RemoveKey(kKeyring, key) == B_OK;
    }
    return false;
}

size_t SealLegacy()
{
    std::vector<AutoFillCard> clear;
    {
        WatchedKeyStore store;
        uint32 cookie = 0;
        BKey key;
        while (store.GetNextKey(kKeyring, B_KEY_TYPE_GENERIC, B_KEY_PURPOSE_WEB, cookie, key) == B_OK) {
            if (!key.Identifier() || !key.Data()) continue;
            BMemoryIO input(key.Data(), key.DataLength());
            BMessage record;
            if (record.Unflatten(&input) != B_OK || !record.HasString("number")) continue;
            clear.push_back({ key.Identifier(), record.GetString("name", ""), record.GetString("number", ""),
                static_cast<int>(record.GetInt32("month", 0)), static_cast<int>(record.GetInt32("year", 0)) });
        }
    }
    size_t sealed = 0;
    for (auto& card : clear) {
        if (Save(card).empty()) ++sealed;
        OPENSSL_cleanse(card.number.data(), card.number.size());
    }
    return sealed;
}
}
}
