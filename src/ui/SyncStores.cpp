#include "WatchedKeyStore.h"
#include "SyncStores.h"
#include "PasswordStore.h"
#include "core/BuildTarget.h"
#include "SecretVault.h"
#include "core/SyncKeyring.h"
#include "core/SyncRecords.h"
#include "core/SyncVault.h"

#include <DataIO.h>
#include <Key.h>
#include <KeyStore.h>
#include <Message.h>
#include <OS.h>
#include <Roster.h>
#include <algorithm>
#include <atomic>
#include <dlfcn.h>
#include <openssl/crypto.h>

namespace summit {
namespace {
using namespace sync;
using KeyID = std::pair<std::string, std::string>;
std::atomic<bigtime_t> sKeyringSince { 0 };
// Sync has one worker.
struct KeyringUse {
    KeyringUse() { sKeyringSince = system_time(); }
    ~KeyringUse() { sKeyringSince = 0; }
};
struct Original {
    std::unique_ptr<BKey> key;
    bool backedUp;
};
using Originals = std::map<KeyID, Original>;
constexpr const char* kMarkKey = "summit-sync"; // Stores::readMark

std::string Bytes(const BMessage& fields, const char* name)
{
    ssize_t size;
    const void* data;
    if (fields.FindData(name, B_RAW_TYPE, &data, &size) != B_OK || size <= 0) return {};
    return {static_cast<const char*>(data), static_cast<size_t>(size)};
}

bool ReadPasskeys(std::vector<Passkey>& passkeys, Originals* originals)
{
    WatchedKeyStore store;
    BKey key;
    uint32 cookie = 0;
    status_t status;
    while ((status = store.GetNextKey(KeyringName("Summit passkeys"), B_KEY_TYPE_GENERIC, B_KEY_PURPOSE_WEB, cookie, key)) == B_OK) {
        if (!key.Data() || !key.Identifier() || !key.SecondaryIdentifier()) return false;
        BMemoryIO data(key.Data(), key.DataLength());
        BMessage record;
        if (record.Unflatten(&data) != B_OK) return false;
        if (!record.GetBool("backup_eligible", false)) continue;
        if (record.GetInt32("algorithm", 0) != -7 || record.GetInt32("version", 0) != 1) return false;
        const std::string site = key.Identifier(), credential = key.SecondaryIdentifier();
        std::string plain;
        if (!vault::Open(Bytes(record, "sealed"), "passkey\n" + site + "\n" + credential, plain)) return false;
        BMemoryIO input(plain.data(), plain.size());
        BMessage fields;
        const bool ok = fields.Unflatten(&input) == B_OK;
        Erase(plain);
        if (!ok) return false;
        Passkey item {site, Bytes(record, "credential_id"), Bytes(record, "user_handle"),
            record.GetString("user_name", ""), record.GetString("display_name", ""),
            Bytes(fields, "private_key"), Bytes(fields, "prf_secret"), Bytes(fields, "large_blob"),
            record.GetInt64("created", 0), record.GetBool("hidden", false)};
        fields.MakeEmpty();
        if (Hex(item.id) != credential || !ValidPasskey(item)) return false;
        if (originals) originals->emplace(KeyID{site, credential},
            Original{std::make_unique<BKey>(key), record.GetBool("backed_up", false)});
        passkeys.push_back(std::move(item));
    }
    Sort(passkeys);
    return status == B_ENTRY_NOT_FOUND || (status == B_BAD_VALUE && cookie == 0);
}

bool Read(uint32_t groups, Secrets& out, Originals* originals = nullptr)
{
    if (vault::Locked()) return false;
    if (groups & Logins) {
        bool complete = false;
        auto accounts = PasswordStore::Accounts({}, &complete);
        if (!complete) return false;
        for (auto& account : accounts) {
            if (account.origin.starts_with("proxy://")) continue;
            if (account.locked || !WebsiteOrigin(account.origin) || account.password.empty()) return false;
            out.logins.push_back({std::move(account.origin), std::move(account.username), std::move(account.password)});
        }
        Sort(out.logins);
    }
    return !(groups & Passkeys) || ReadPasskeys(out.passkeys, originals);
}

bool Put(BMessage& fields, const char* name, const std::string& data)
{
    return fields.AddData(name, B_RAW_TYPE, data.data(), data.size()) == B_OK;
}

// Use the engine's local format. Its signature counter is always zero.
// Do not persist the portable secrets until the local vault seals them.
bool WritePasskey(BKeyStore& store, const Passkey& item, const Passkey* old, Originals& originals)
{
    const std::string credential = Hex(item.id);
    auto found = originals.find({item.site, credential});
    if (old && (found == originals.end() || item.key != old->key)) return false;
    if (old && *old == item && found->second.backedUp) return true;
    BMessage secrets;
    BMallocIO flat;
    if (!Put(secrets, "private_key", item.key) || !Put(secrets, "prf_secret", item.prf)
        || (!item.blob.empty() && !Put(secrets, "large_blob", item.blob)) || secrets.Flatten(&flat) != B_OK) return false;
    secrets.MakeEmpty();
    const auto box = vault::Seal({static_cast<const char*>(flat.Buffer()), flat.BufferLength()},
        "passkey\n" + item.site + "\n" + credential);
    OPENSSL_cleanse(const_cast<void*>(flat.Buffer()), flat.BufferLength());
    if (box.empty()) return false;
    BMessage record;
    BMallocIO data;
    if (record.AddInt32("version", 1) != B_OK || record.AddInt32("algorithm", -7) != B_OK
        || !Put(record, "credential_id", item.id) || !Put(record, "user_handle", item.handle)
        || record.AddString("user_name", item.user.c_str()) != B_OK || record.AddString("display_name", item.display.c_str()) != B_OK
        || record.AddString("origin", ("https://" + item.site).c_str()) != B_OK || record.AddInt64("created", item.created) != B_OK
        || record.AddBool("backup_eligible", true) != B_OK || record.AddBool("backed_up", true) != B_OK
        || (item.hidden && record.AddBool("hidden", true) != B_OK) || !Put(record, "sealed", box)
        || record.Flatten(&data) != B_OK) return false;
    const char* ring = KeyringName("Summit passkeys");
    BKey key(B_KEY_PURPOSE_WEB, item.site.c_str(), credential.c_str(), static_cast<const uint8*>(data.Buffer()), data.BufferLength());
    if (old && store.RemoveKey(ring, *found->second.key) != B_OK) return false;
    if (store.AddKey(ring, key) == B_OK) return true;
    if (old) store.AddKey(ring, *found->second.key);
    return false;
}

bool Save(uint32_t groups, const Secrets& expected, const Secrets& after)
{
    Originals originals;
    Secrets current;
    if (!Read(groups, current, &originals) || current != expected) return false;
    if ((groups & Logins) && !UpdateRecords(expected.logins, after.logins,
        [](const Login& item, const Login* old) {
            if (PasswordStore::Save(item.origin, item.user, item.password).empty()) return true;
            if (old) PasswordStore::Save(old->origin, old->user, old->password);
            return false;
        }, [](const Login& item) { return PasswordStore::Remove(item.origin, item.user); })) return false;
    if (!(groups & Passkeys)) return true;
    WatchedKeyStore store;
    const char* ring = KeyringName("Summit passkeys");
    if (!after.passkeys.empty()) store.AddKeyring(ring);
    return UpdateRecords(expected.passkeys, after.passkeys, [&](const Passkey& item, const Passkey* old) {
        return WritePasskey(store, item, old, originals);
    }, [&](const Passkey& item) {
        auto found = originals.find({item.site, Hex(item.id)});
        return found != originals.end() && store.RemoveKey(ring, *found->second.key) == B_OK;
    }, true);
}
}

bigtime_t SyncKeyringWait()
{
    const bigtime_t since = sKeyringSince;
    return since ? std::max<bigtime_t>(1, system_time() - since) : 0;
}

void ShowKeyringQuestion()
{
    if (const team_id server = be_roster->TeamFor("application/x-vnd.Haiku-keystore_server"); server >= 0) be_roster->ActivateApp(server);
}

sync::Stores SyncStores(FormHistory& forms, bool defaultProfile)
{
    sync::Stores stores;
    stores.forms = &forms;
#if SUMMIT_AIROS
    stores.platform = "airos";
    stores.deviceName = "air/OS computer";
#else
    stores.platform = "haiku";
    stores.deviceName = "Haiku computer";
#endif
    // An unlock lasts across restarts (until Lock or Disconnect): the vault
    // keys are kept sealed by the password vault, so a primary password
    // still guards them; while it is locked, sync waits for it.
    stores.protect = [](bool seal, std::string_view in, std::string& out) {
        constexpr std::string_view kContext = "summit sync unlock";
        const KeyringUse use;
        if (!seal) return vault::Open(in, kContext, out);
        out = vault::Seal(in, kContext);
        return !out.empty();
    };
    if (defaultProfile) {
        stores.available = sync::Logins;
        // Older installed engines cannot attest backup eligibility.
        if (auto enable = reinterpret_cast<void(*)(int)>(dlsym(RTLD_DEFAULT, "webkit_summit_passkeys_set_backup_enabled"))) {
            stores.available |= sync::Passkeys;
            stores.enablePasskeyBackup = enable;
        }
        stores.read = [](uint32_t groups, sync::Secrets& out) {
            const KeyringUse use;
            return Read(groups, out);
        };
        stores.save = [](uint32_t groups, const Secrets& expected, const Secrets& after) {
            const KeyringUse use;
            return Save(groups, expected, after);
        };
        // Beside the accounts: whoever loses or restores them does so with
        // the mark (#961): the passkeys' keyring is in the same file. It says
        // nothing about them.
        stores.readMark = [](std::string& mark) {
            const KeyringUse use;
            BKeyStore store;
            BKey key;
            const status_t status = store.GetKey(KeyringName("Summit"), B_KEY_TYPE_GENERIC, kMarkKey, key);
            if (status == B_OK && key.Data()) mark.assign(reinterpret_cast<const char*>(key.Data()), key.DataLength());
            else mark.clear();
            return status == B_OK || status == B_ENTRY_NOT_FOUND || status == B_BAD_VALUE; // no key, or no keyring yet
        };
        stores.writeMark = [](const std::string& mark) {
            const KeyringUse use;
            const char* ring = KeyringName("Summit");
            BKeyStore store;
            store.AddKeyring(ring);
            BKey old;
            if (store.GetKey(ring, B_KEY_TYPE_GENERIC, kMarkKey, old) == B_OK && store.RemoveKey(ring, old) != B_OK) return false;
            return store.AddKey(ring, BKey(B_KEY_PURPOSE_GENERIC, kMarkKey, nullptr,
                reinterpret_cast<const uint8*>(mark.data()), mark.size())) == B_OK;
        };
    }
    return stores;
}
}
