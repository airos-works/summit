#include "WatchedKeyStore.h"
#include "PasswordStore.h"
#include "SecretVault.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <Key.h>
#include <KeyStore.h>
#include <DataIO.h>
#include <Message.h>
#include <algorithm>
#include <memory>
#include <cstring>
#include <sstream>

namespace summit {
namespace {
#define kKeyring KeyringName("Summit")

// What a sealed password is bound to (#420): it opens for its own record only.
std::string PasswordContext(const std::string& origin, const std::string& username)
{
    return "password\n" + origin + "\n" + username;
}

std::string OriginOfURL(const std::string& url)
{
    const auto scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    std::string origin = url.substr(0, url.find_first_of("/?#", scheme + 3));
    for (auto& character : origin) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return origin.starts_with("https://") || origin.starts_with("http://") ? origin : std::string();
}

// One CSV field, quoted when it needs to be.
std::string Field(const std::string& value)
{
    if (value.find_first_of(",\"\n\r") == std::string::npos) return value;
    std::string quoted = "\"";
    for (char character : value) {
        if (character == '"') quoted += '"';
        quoted += character;
    }
    return quoted + "\"";
}

// Reuse hints (#423): for each saved account, 20 bits of a salted, slow hash
// of its password, kept beside the accounts (generic key "summit-reuse") so
// that a saved password typed on a look-alike site is noticed while the vault
// is locked. 20 bits say "maybe the same" for the warning and nothing useful
// to someone with the key store: about a million other passwords share each
// hint. Updated whenever passwords are saved, removed or read in the clear.
constexpr const char* kReuseKey = "summit-reuse";
constexpr uint32 kHintMask = (1u << 20) - 1;
std::mutex gHintLock;

struct Hints {
    std::string salt;
    std::map<std::pair<std::string, std::string>, uint32> entries;
};

Hints ReadHints()
{
    Hints hints;
    WatchedKeyStore store;
    BKey key;
    BMessage record;
    if (store.GetKey(kKeyring, B_KEY_TYPE_GENERIC, kReuseKey, key) == B_OK && key.Data()) {
        BMemoryIO input(key.Data(), key.DataLength());
        if (record.Unflatten(&input) == B_OK) {
            hints.salt = record.GetString("salt", "");
            const char* origin = nullptr;
            for (int32 i = 0; record.FindString("origin", i, &origin) == B_OK; ++i)
                hints.entries[{origin, record.GetString("username", i, "")}] = record.GetUInt32("hint", i, 0) & kHintMask;
        }
    }
    if (hints.salt.size() != 32) {
        unsigned char salt[16];
        if (RAND_bytes(salt, sizeof(salt)) == 1) {
            static const char* digits = "0123456789abcdef";
            hints.salt.clear();
            for (unsigned char byte : salt) { hints.salt += digits[byte >> 4]; hints.salt += digits[byte & 15]; }
        }
        hints.entries.clear();
    }
    return hints;
}

void WriteHints(const Hints& hints)
{
    BMessage record;
    record.AddString("salt", hints.salt.c_str());
    for (const auto& [account, hint] : hints.entries) {
        record.AddString("origin", account.first.c_str());
        record.AddString("username", account.second.c_str());
        record.AddUInt32("hint", hint);
    }
    BMallocIO flat;
    if (record.Flatten(&flat) != B_OK) return;
    BKey key(B_KEY_PURPOSE_GENERIC, kReuseKey, nullptr, static_cast<const uint8*>(flat.Buffer()), flat.BufferLength());
    WatchedKeyStore store;
    store.AddKeyring(kKeyring);
    BKey old;
    if (store.GetKey(kKeyring, B_KEY_TYPE_GENERIC, kReuseKey, old) == B_OK) store.RemoveKey(kKeyring, old);
    store.AddKey(kKeyring, key);
}

std::optional<uint32> Hint(const std::string& password, const std::string& salt)
{
    if (salt.empty()) return std::nullopt;
    unsigned char out[4];
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()), reinterpret_cast<const unsigned char*>(salt.data()),
            static_cast<int>(salt.size()), 20000, EVP_sha256(), sizeof(out), out) != 1)
        return std::nullopt;
    return ((uint32(out[0]) << 16) | (uint32(out[1]) << 8) | out[2]) & kHintMask;
}

std::vector<std::vector<std::string>> ParseCSV(const std::string& text)
{
    std::vector<std::vector<std::string>> rows(1);
    std::string field;
    bool quoted = false, any = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char character = text[i];
        if (quoted) {
            if (character == '"' && i + 1 < text.size() && text[i + 1] == '"') { field += '"'; ++i; }
            else if (character == '"') quoted = false;
            else field += character;
        } else if (character == '"') { quoted = true; any = true; }
        else if (character == ',') { rows.back().push_back(field); field.clear(); any = true; }
        else if (character == '\n' || character == '\r') {
            if (character == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            if (any || !field.empty()) rows.back().push_back(field);
            field.clear();
            any = false;
            rows.emplace_back();
        } else { field += character; any = true; }
    }
    if (any || !field.empty()) rows.back().push_back(field);
    while (!rows.empty() && rows.back().empty()) rows.pop_back();
    return rows;
}
}

namespace PasswordStore {
std::vector<SavedAccount> Accounts(const std::string& origin, bool* complete)
{
    std::vector<SavedAccount> accounts;
    WatchedKeyStore store;
    uint32 cookie = 0;
    BPasswordKey key;
    status_t status;
    while ((status = store.GetNextKey(kKeyring, B_KEY_TYPE_PASSWORD, B_KEY_PURPOSE_WEB, cookie, key)) == B_OK) {
        const char* identifier = key.Identifier();
        if (!identifier || (!origin.empty() && origin != identifier)) continue;
        SavedAccount account { identifier, key.SecondaryIdentifier() ? key.SecondaryIdentifier() : "",
            key.Password() ? key.Password() : "" };
        if (vault::IsSealed(account.password)) {
            std::string password;
            account.locked = !vault::Open(account.password, PasswordContext(account.origin, account.username), password);
            OPENSSL_cleanse(account.password.data(), account.password.size());
            account.password = std::move(password);
        }
        accounts.push_back(std::move(account));
        if (accounts.size() >= 10000) break;
    }
    if (complete) *complete = status == B_ENTRY_NOT_FOUND || (status == B_BAD_VALUE && !cookie);
    return accounts;
}

std::string Save(const std::string& origin, const std::string& username, const std::string& password)
{
    // A proxy's account (#329) is kept as "proxy://host:port".
    const bool proxy = origin.starts_with("proxy://") && origin.size() > 8 && origin.find_first_of("/?#@ ", 8) == std::string::npos;
    if ((!proxy && OriginOfURL(origin) != origin) || password.empty()) return "That is not a web site's address.";
    // Sealed before it reaches the key store (#420); never stored in the clear.
    const std::string sealed = vault::Seal(password, PasswordContext(origin, username));
    if (sealed.empty()) return vault::Locked() ? "Saved passwords are locked: enter your primary password first." : "The password could not be encrypted.";
    WatchedKeyStore store;
    // The keyring is made on first use; it exists from then on.
    store.AddKeyring(kKeyring);
    Remove(origin, username);
    BPasswordKey key(sealed.c_str(), B_KEY_PURPOSE_WEB, origin.c_str(), username.c_str());
    const status_t status = store.AddKey(kKeyring, key);
    if (status == B_OK) {
        std::lock_guard guard(gHintLock);
        Hints hints = ReadHints();
        if (auto hint = Hint(password, hints.salt)) {
            hints.entries[{origin, username}] = *hint;
            WriteHints(hints);
        }
    }
    return status == B_OK ? std::string() : std::string(strerror(status));
}

std::vector<std::string> ReuseCandidates(const std::string& password)
{
    std::vector<std::string> origins;
    std::lock_guard guard(gHintLock);
    Hints hints = ReadHints();
    const auto hint = Hint(password, hints.salt);
    if (!hint) return origins;
    for (const auto& [account, value] : hints.entries)
        if (value == *hint) origins.push_back(account.first);
    return origins;
}

void NoteReuseHints(const std::vector<SavedAccount>& accounts)
{
    std::lock_guard guard(gHintLock);
    Hints hints = ReadHints();
    bool changed = false;
    std::set<std::pair<std::string, std::string>> present;
    for (const auto& account : accounts) {
        present.insert({account.origin, account.username});
        if (account.locked || account.password.empty() || hints.entries.contains({account.origin, account.username})) continue;
        if (auto hint = Hint(account.password, hints.salt)) {
            hints.entries[{account.origin, account.username}] = *hint;
            changed = true;
        }
    }
    // A key store that could not be read lists nothing: keep the hints then.
    if (!accounts.empty())
        changed |= std::erase_if(hints.entries, [&](const auto& entry) { return !present.contains(entry.first); }) > 0;
    if (changed) WriteHints(hints);
}

bool Remove(const std::string& origin, const std::string& username)
{
    WatchedKeyStore store;
    BPasswordKey key;
    if (store.GetKey(kKeyring, B_KEY_TYPE_PASSWORD, origin.c_str(), username.c_str(), false, key) != B_OK) return false;
    if (store.RemoveKey(kKeyring, key) != B_OK) return false;
    std::lock_guard guard(gHintLock);
    Hints hints = ReadHints();
    if (hints.entries.erase({origin, username})) WriteHints(hints);
    return true;
}

size_t SealLegacy()
{
    std::vector<SavedAccount> clear;
    {
        WatchedKeyStore store;
        uint32 cookie = 0;
        BPasswordKey key;
        while (store.GetNextKey(kKeyring, B_KEY_TYPE_PASSWORD, B_KEY_PURPOSE_WEB, cookie, key) == B_OK)
            if (key.Identifier() && key.Password() && *key.Password() && !vault::IsSealed(key.Password()))
                clear.push_back({key.Identifier(), key.SecondaryIdentifier() ? key.SecondaryIdentifier() : "", key.Password()});
    }
    size_t sealed = 0;
    for (auto& account : clear) {
        if (Save(account.origin, account.username, account.password).empty()) ++sealed;
        OPENSSL_cleanse(account.password.data(), account.password.size());
    }
    return sealed;
}

std::string ExportCSV()
{
    std::ostringstream csv;
    csv << "url,username,password\n";
    for (const auto& account : Accounts())
        csv << Field(account.origin) << ',' << Field(account.username) << ',' << Field(account.password) << '\n';
    return csv.str();
}

size_t ImportCSV(const std::string& text, std::string& error)
{
    const auto rows = ParseCSV(text);
    if (rows.empty()) { error = "The file is empty."; return 0; }
    // Firefox: "url","username","password",...; Chrome: name,url,username,password.
    size_t urlColumn = 0, userColumn = 1, passwordColumn = 2;
    const auto& header = rows.front();
    for (size_t i = 0; i < header.size(); ++i) {
        if (header[i] == "url" || header[i] == "origin") urlColumn = i;
        else if (header[i] == "username" || header[i] == "login") userColumn = i;
        else if (header[i] == "password") passwordColumn = i;
    }
    size_t imported = 0;
    for (size_t row = 1; row < rows.size(); ++row) {
        const auto& fields = rows[row];
        if (fields.size() <= std::max({urlColumn, userColumn, passwordColumn})) continue;
        const auto origin = OriginOfURL(fields[urlColumn]);
        if (origin.empty() || fields[passwordColumn].empty()) continue;
        if (Save(origin, fields[userColumn], fields[passwordColumn]).empty()) ++imported;
    }
    if (!imported) error = "No accounts were found in the file.";
    return imported;
}
}

namespace PasskeyStore {
namespace {
#define kPasskeyKeyring KeyringName("Summit passkeys")
}

std::vector<SavedPasskey> Passkeys()
{
    std::vector<SavedPasskey> passkeys;
    WatchedKeyStore store;
    uint32 cookie = 0;
    BKey key;
    // A keyring that does not exist yet (no passkey was ever made) answers
    // at once, without asking the user to allow Summit.
    while (store.GetNextKey(kPasskeyKeyring, B_KEY_TYPE_GENERIC, B_KEY_PURPOSE_WEB, cookie, key) == B_OK) {
        if (!key.Identifier() || !key.SecondaryIdentifier() || !key.Data()) continue;
        BMemoryIO input(key.Data(), key.DataLength());
        BMessage record;
        if (record.Unflatten(&input) != B_OK) continue;
        passkeys.push_back({key.Identifier(), key.SecondaryIdentifier(), record.GetString("user_name", ""),
            record.GetString("display_name", ""), record.GetBool("hidden", false)});
        if (passkeys.size() >= 10000) break;
    }
    return passkeys;
}

size_t SealLegacy()
{
    // The engine's format (WebAuthenticatorCoordinatorProxyHaiku.cpp): the
    // secret fields move into a flattened message, sealed for the passkey,
    // in the record's "sealed" field.
    struct Clear { std::unique_ptr<BKey> key; std::unique_ptr<BMessage> record; };
    std::vector<Clear> clear;
    WatchedKeyStore store;
    {
        uint32 cookie = 0;
        BKey key;
        while (store.GetNextKey(kPasskeyKeyring, B_KEY_TYPE_GENERIC, B_KEY_PURPOSE_WEB, cookie, key) == B_OK) {
            if (!key.Identifier() || !key.SecondaryIdentifier() || !key.Data()) continue;
            BMemoryIO input(key.Data(), key.DataLength());
            auto record = std::make_unique<BMessage>();
            if (record->Unflatten(&input) == B_OK && record->HasData("private_key", B_RAW_TYPE))
                clear.push_back({std::make_unique<BKey>(key), std::move(record)});
        }
    }
    size_t sealed = 0;
    for (auto& [oldKey, recordPointer] : clear) {
        BKey& old = *oldKey;
        BMessage& record = *recordPointer;
        BMessage secrets;
        for (const char* name : { "private_key", "prf_secret", "large_blob" }) {
            const void* data = nullptr;
            ssize_t size = 0;
            if (record.FindData(name, B_RAW_TYPE, &data, &size) == B_OK) secrets.AddData(name, B_RAW_TYPE, data, size);
            record.RemoveName(name);
        }
        BMallocIO flat;
        if (secrets.Flatten(&flat) != B_OK) continue;
        secrets.MakeEmpty();
        const std::string box = vault::Seal(std::string_view(static_cast<const char*>(flat.Buffer()), flat.BufferLength()),
            std::string("passkey\n") + old.Identifier() + "\n" + old.SecondaryIdentifier());
        OPENSSL_cleanse(const_cast<void*>(flat.Buffer()), flat.BufferLength());
        if (box.empty()) continue;
        record.AddData("sealed", B_RAW_TYPE, box.data(), box.size());
        BMallocIO data;
        if (record.Flatten(&data) != B_OK) continue;
        BKey key(B_KEY_PURPOSE_WEB, old.Identifier(), old.SecondaryIdentifier(), static_cast<const uint8*>(data.Buffer()), data.BufferLength());
        if (store.RemoveKey(kPasskeyKeyring, old) != B_OK) continue;
        if (store.AddKey(kPasskeyKeyring, key) == B_OK) ++sealed;
        else store.AddKey(kPasskeyKeyring, old);
    }
    for (auto& [old, record] : clear) {
        if (old->Data()) OPENSSL_cleanse(const_cast<uint8*>(old->Data()), old->DataLength());
        record->MakeEmpty();
    }
    return sealed;
}

bool Remove(const std::string& site, const std::string& credential)
{
    // Found by enumeration, as Passkeys() does: keystore_server asks the
    // user once per kind of access, and listing already asked.
    WatchedKeyStore store;
    uint32 cookie = 0;
    BKey key;
    while (store.GetNextKey(kPasskeyKeyring, B_KEY_TYPE_GENERIC, B_KEY_PURPOSE_WEB, cookie, key) == B_OK) {
        if (key.Identifier() && key.SecondaryIdentifier() && site == key.Identifier() && credential == key.SecondaryIdentifier())
            return store.RemoveKey(kPasskeyKeyring, key) == B_OK;
    }
    return false;
}
}
}
