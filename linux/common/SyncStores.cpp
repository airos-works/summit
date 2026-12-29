#include "SyncStores.h"
#include "Passkeys.h"
#include "Secrets.h"
#include "core/SyncKeyring.h"
#include "core/SyncRecords.h"
#include "wpe/PasskeyRecord.h"
#include "core/SyncVault.h"

#include <dlfcn.h>
#include <glib.h>
#include <openssl/crypto.h>
#include <set>

namespace summit::desktop {
namespace {
using namespace sync;
using ID = std::pair<std::string, std::string>;
using Keys = std::set<ID>;

bool ReadPasskeys(std::vector<Passkey>& out, Keys* protectedKeys = nullptr, Keys* backedUp = nullptr)
{
    std::vector<PasskeyRecord> records;
    bool ok = ListPasskeyRecords(Passkeys::keyring(), records, true);
    for (auto& record : records) {
        // The WPE authenticator serializes the same fields as Haiku's
        // flattened BMessage, using a normal-form a{sv} in Secret Service.
        if (ok) {
            g_autoptr(GVariant) fields = g_variant_ref_sink(g_variant_new_from_data(G_VARIANT_TYPE_VARDICT,
                record.data.data(), record.data.size(), FALSE, nullptr, nullptr));
            const ID id{record.site, record.credential};
            if (!g_variant_is_normal_form(fields)) ok = false;
            else if (!wpe::Flag(fields, "backup_eligible")) {
                if (protectedKeys) protectedKeys->insert(id);
            } else {
                Passkey item;
                ok = wpe::DecodePasskey(fields, record.site, record.credential, item);
                if (ok) out.push_back(std::move(item));
                if (backedUp && wpe::Flag(fields, "backed_up")) backedUp->insert(id);
            }
        }
        OPENSSL_cleanse(record.data.data(), record.data.size());
    }
    Sort(out);
    return ok;
}

bool WritePasskey(const Passkey& item)
{
    g_autoptr(GVariant) data = g_variant_ref_sink(wpe::EncodePasskey(item, true, true));
    PasskeyRecord record {item.site, Hex(item.id), std::vector<uint8_t>(g_variant_get_size(data))};
    g_variant_store(data, record.data.data());
    const bool ok = AddPasskeyRecord(Passkeys::keyring(), record);
    OPENSSL_cleanse(record.data.data(), record.data.size());
    return ok;
}

bool Save(uint32_t groups, const Secrets& expected, const Secrets& after)
{
    if ((groups & Logins) && !WriteSyncLogins(expected.logins, after.logins)) return false;
    if (!(groups & sync::Passkeys)) return true;
    return WithPasskeyRecords([&] {
        std::vector<Passkey> current;
        Keys local, backedUp;
        if (!ReadPasskeys(current, &local, &backedUp) || current != expected.passkeys) return false;
        return UpdateRecords(expected.passkeys, after.passkeys, [&](const Passkey& item, const Passkey* old) {
            const ID id{item.site, Hex(item.id)};
            if (local.contains(id) || (old && item.key != old->key)) return false;
            return (old && *old == item && backedUp.contains(id)) || WritePasskey(item);
        }, [&](const Passkey& item) {
            return RemovePasskeyRecord(Passkeys::keyring(), item.site, Hex(item.id));
        }, true);
    });
}
}

sync::Stores SyncStores(FormHistory& forms, bool defaultProfile, const std::string& folder)
{
    sync::Stores stores;
    stores.forms = &forms;
    if (defaultProfile && SecretsAvailable()) {
        stores.available = sync::Logins;
        if (auto enable = reinterpret_cast<void(*)(int)>(dlsym(RTLD_DEFAULT, "webkit_summit_passkeys_set_backup_enabled"))) {
            stores.available |= sync::Passkeys;
            stores.enablePasskeyBackup = enable;
        }
        stores.read = [](uint32_t groups, sync::Secrets& data) {
            return (!(groups & sync::Logins) || ReadSyncLogins(data.logins))
                && (!(groups & sync::Passkeys) || ReadPasskeys(data.passkeys));
        };
        stores.save = Save;
        stores.readMark = [folder](std::string& mark) { return ReadSyncMark(folder, mark); };
        stores.writeMark = [folder](const std::string& mark) { return WriteSyncMark(folder, mark); };
    }
    return stores;
}
}
