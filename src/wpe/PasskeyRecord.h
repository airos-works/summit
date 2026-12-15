#pragma once

#include "core/SyncRecords.h"
#include "core/SyncVault.h"
#include <glib.h>

// The WPE authenticator uses the same normal-form a{sv} on Linux
// and Android. Its fields correspond to the flattened BMessage on Haiku.
namespace summit::wpe {
inline std::string Bytes(GVariant* fields, const char* name)
{
    g_autoptr(GVariant) value = g_variant_lookup_value(fields, name, G_VARIANT_TYPE_BYTESTRING);
    if (!value) return {};
    gsize length = 0;
    const auto* data = static_cast<const char*>(g_variant_get_fixed_array(value, &length, 1));
    return data && length ? std::string(data, length) : std::string();
}

inline bool Flag(GVariant* fields, const char* name)
{
    gboolean flag = false;
    return g_variant_lookup(fields, name, "b", &flag) && flag;
}

inline bool DecodePasskey(GVariant* fields, const std::string& site, const std::string& identifier, sync::Passkey& result)
{
    if (!g_variant_is_normal_form(fields)) return false;
    gint32 algorithm = 0, version = 0;
    gint64 created = 0;
    const char* user = "";
    const char* display = "";
    g_variant_lookup(fields, "user_name", "&s", &user);
    g_variant_lookup(fields, "display_name", "&s", &display);
    g_variant_lookup(fields, "created", "x", &created);
    sync::Passkey item {site, Bytes(fields, "credential_id"), Bytes(fields, "user_handle"),
        user, display, Bytes(fields, "private_key"), Bytes(fields, "prf_secret"), Bytes(fields, "large_blob"),
        created, Flag(fields, "hidden")};
    if (!(g_variant_lookup(fields, "algorithm", "i", &algorithm) && algorithm == -7
        && g_variant_lookup(fields, "version", "i", &version) && version == 1
        && sync::Hex(item.id) == identifier && sync::ValidPasskey(item))) return false;
    result = std::move(item);
    return true;
}

// Returns a floating reference.
inline GVariant* EncodePasskey(const sync::Passkey& item, bool eligible, bool backedUp)
{
    GVariantDict fields;
    g_variant_dict_init(&fields, nullptr);
    g_variant_dict_insert(&fields, "version", "i", 1);
    g_variant_dict_insert(&fields, "algorithm", "i", -7);
    g_variant_dict_insert(&fields, "user_name", "s", item.user.c_str());
    g_variant_dict_insert(&fields, "display_name", "s", item.display.c_str());
    g_variant_dict_insert(&fields, "origin", "s", ("https://" + item.site).c_str());
    g_variant_dict_insert(&fields, "created", "x", static_cast<gint64>(item.created));
    if (eligible) g_variant_dict_insert(&fields, "backup_eligible", "b", TRUE);
    if (backedUp && eligible) g_variant_dict_insert(&fields, "backed_up", "b", TRUE);
    if (item.hidden) g_variant_dict_insert(&fields, "hidden", "b", TRUE);
    auto add = [&](const char* name, const std::string& value) {
        g_variant_dict_insert_value(&fields, name, g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, value.data(), value.size(), 1));
    };
    add("credential_id", item.id);
    add("user_handle", item.handle);
    add("private_key", item.key);
    add("prf_secret", item.prf);
    if (!item.blob.empty()) add("large_blob", item.blob);
    return g_variant_dict_end(&fields);
}
}
