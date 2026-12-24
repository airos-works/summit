#include "Secrets.h"
#include "core/LogText.h"
#include "core/SyncKeyring.h"
#include "core/SyncVault.h"

#include <dlfcn.h>
#include <glib-object.h>
#include <nlohmann/json.hpp>
#include <openssl/crypto.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

namespace summit::desktop {

namespace {

// libsecret's schema, as secret-schema.h lays it out.
struct SecretSchemaAttribute {
    const char* name;
    int type; // SECRET_SCHEMA_ATTRIBUTE_STRING = 0
};
struct SecretSchema {
    const char* name;
    int flags; // SECRET_SCHEMA_NONE = 0
    SecretSchemaAttribute attributes[32];
    int reserved;
    void* reserved1[7];
};

const SecretSchema kSchema = { "works.airos.Summit.HttpAuthentication", 0,
    { { "server", 0 }, { "port", 0 }, { "realm", 0 }, { nullptr, 0 } }, 0, { } };

const SecretSchema kFormSchema = { "works.airos.Summit.FormPassword", 0,
    { { "origin", 0 }, { nullptr, 0 } }, 0, { } };

const SecretSchema kPasskeySchema = { "works.airos.Summit.Passkey", 0,
    { { "keyring", 0 }, { "site", 0 }, { "credential", 0 }, { nullptr, 0 } }, 0, { } };

const SecretSchema kCardSchema = { "works.airos.Summit.Card", 0,
    { { "id", 0 }, { "brand", 0 }, { "last4", 0 }, { nullptr, 0 } }, 0, { } };

const SecretSchema kSyncSchema = { "works.airos.Summit.SyncUnlock", 0,
    { { "profile", 0 }, { nullptr, 0 } }, 0, { } };

const SecretSchema kSyncMarkSchema = { "works.airos.Summit.SyncMark", 0,
    { { "profile", 0 }, { nullptr, 0 } }, 0, { } };

// Form saves read the origin's list and write it back: one at a time.
std::mutex gFormMutex;

struct Library {
    char* (*lookup)(const SecretSchema*, GHashTable*, void*, GError**) = nullptr;
    gboolean (*store)(const SecretSchema*, GHashTable*, const char*, const char*, const char*, void*, GError**) = nullptr;
    gboolean (*clear)(const SecretSchema*, GHashTable*, void*, GError**) = nullptr;
    void (*free)(char*) = nullptr;
    // libsecret 0.19 and later: listing a schema's items (Preferences'
    // saved passwords).
    GList* (*search)(const SecretSchema*, GHashTable*, int flags, void*, GError**) = nullptr;
    GHashTable* (*attributesOf)(void* retrievable) = nullptr;
    void* (*secretOf)(void* retrievable, void*, GError**) = nullptr;
    const char* (*textOf)(void* value) = nullptr;
    void (*valueUnref)(void* value) = nullptr;
    bool loaded() const { return lookup && store && clear && free; }
};

const Library& library()
{
    static Library library = [] {
        Library l;
        if (void* handle = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL)) {
            l.lookup = reinterpret_cast<decltype(l.lookup)>(dlsym(handle, "secret_password_lookupv_sync"));
            l.store = reinterpret_cast<decltype(l.store)>(dlsym(handle, "secret_password_storev_sync"));
            l.clear = reinterpret_cast<decltype(l.clear)>(dlsym(handle, "secret_password_clearv_sync"));
            l.free = reinterpret_cast<decltype(l.free)>(dlsym(handle, "secret_password_free"));
            l.search = reinterpret_cast<decltype(l.search)>(dlsym(handle, "secret_password_searchv_sync"));
            l.attributesOf = reinterpret_cast<decltype(l.attributesOf)>(dlsym(handle, "secret_retrievable_get_attributes"));
            l.secretOf = reinterpret_cast<decltype(l.secretOf)>(dlsym(handle, "secret_retrievable_retrieve_secret_sync"));
            l.textOf = reinterpret_cast<decltype(l.textOf)>(dlsym(handle, "secret_value_get_text"));
            l.valueUnref = reinterpret_cast<decltype(l.valueUnref)>(dlsym(handle, "secret_value_unref"));
        }
        return l;
    }();
    return library;
}

GHashTable* Attributes(const HttpSignIn& signIn)
{
    GHashTable* table = g_hash_table_new_full(g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(table, const_cast<char*>("server"), g_strdup(signIn.host.c_str()));
    g_hash_table_insert(table, const_cast<char*>("port"), g_strdup(std::to_string(signIn.port).c_str()));
    g_hash_table_insert(table, const_cast<char*>("realm"), g_strdup(signIn.realm.c_str()));
    return table;
}

} // namespace

bool SecretsAvailable()
{
    return library().loaded();
}

void LookUpSignIn(const HttpSignIn& signIn, std::function<void(const std::string&, const std::string&)> answer)
{
    if (!SecretsAvailable()) {
        answer({ }, { });
        return;
    }
    struct Result {
        std::function<void(const std::string&, const std::string&)> answer;
        std::string user, password;
    };
    auto* result = new Result { std::move(answer), { }, { } };
    std::thread([signIn, result] {
        GHashTable* attributes = Attributes(signIn);
        GError* error = nullptr;
        if (char* secret = library().lookup(&kSchema, attributes, nullptr, &error)) {
            auto parsed = nlohmann::json::parse(secret, nullptr, false);
            if (parsed.is_object() && parsed.value("user", nlohmann::json()).is_string() && parsed.value("password", nlohmann::json()).is_string()) {
                result->user = parsed["user"].get<std::string>();
                result->password = parsed["password"].get<std::string>();
            }
            library().free(secret);
        }
        g_clear_error(&error);
        g_hash_table_unref(attributes);
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Result> result(static_cast<Result*>(data));
            result->answer(result->user, result->password);
        }, result);
    }).detach();
}

bool FindSignIn(const std::string& host, unsigned port, std::string& user, std::string& password)
{
    if (!SecretsAvailable() || !library().search || !library().secretOf || !library().textOf || !library().valueUnref)
        return false;
    GHashTable* attributes = Attributes({ host, port, { } });
    g_hash_table_remove(attributes, "realm");
    GError* error = nullptr;
    // SECRET_SEARCH_ALL | SECRET_SEARCH_LOAD_SECRETS, without UNLOCK.
    GList* items = library().search(&kSchema, attributes, (1 << 1) | (1 << 3), nullptr, &error);
    g_clear_error(&error);
    g_hash_table_unref(attributes);
    bool found = false;
    for (GList* item = items; item && !found; item = item->next) {
        void* secret = library().secretOf(item->data, nullptr, &error);
        g_clear_error(&error);
        if (!secret)
            continue;
        const char* text = library().textOf(secret);
        auto parsed = nlohmann::json::parse(text ? text : "", nullptr, false);
        library().valueUnref(secret);
        if (!parsed.is_object() || !parsed.value("user", nlohmann::json()).is_string() || !parsed.value("password", nlohmann::json()).is_string())
            continue;
        user = parsed["user"].get<std::string>();
        password = parsed["password"].get<std::string>();
        found = !user.empty();
    }
    g_list_free_full(items, g_object_unref);
    return found;
}

void SaveSignIn(const HttpSignIn& signIn, const std::string& user, const std::string& password)
{
    if (!SecretsAvailable())
        return;
    std::thread([signIn, user, password] {
        GHashTable* attributes = Attributes(signIn);
        GError* error = nullptr;
        if (user.empty())
            library().clear(&kSchema, attributes, nullptr, &error);
        else {
            std::string label = "Summit: " + signIn.host + (signIn.realm.empty() ? std::string() : " (" + signIn.realm + ")");
            std::string secret = nlohmann::json { { "user", user }, { "password", password } }.dump();
            library().store(&kSchema, attributes, nullptr, label.c_str(), secret.c_str(), nullptr, &error);
        }
        if (error)
            g_message("Summit: the keyring: %s", log::Plain(error->message));
        g_clear_error(&error);
        g_hash_table_unref(attributes);
    }).detach();
}

void SaveSignInWhenAccepted(WebKitAuthenticationRequest* request, const HttpSignIn& signIn, const std::string& user, const std::string& password)
{
    struct Answer {
        HttpSignIn signIn;
        std::string user, password;
    };
    g_signal_connect_data(request, "authenticated", G_CALLBACK(+[](WebKitAuthenticationRequest*, WebKitCredential*, Answer* answer) {
        SaveSignIn(answer->signIn, answer->user, answer->password);
    }), new Answer { signIn, user, password }, [](gpointer data, GClosure*) { delete static_cast<Answer*>(data); }, G_CONNECT_DEFAULT);
}

} // namespace summit::desktop

namespace summit::desktop {

namespace {

GHashTable* FormAttributes(const std::string& origin)
{
    GHashTable* table = g_hash_table_new_full(g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(table, const_cast<char*>("origin"), g_strdup(origin.c_str()));
    return table;
}

// In the background thread. available: false when there is no keyring to
// ask (no Secret Service, or it failed).
std::vector<FormLogin> ReadFormLogins(const std::string& origin, bool& available, bool requireRecord = false)
{
    available = !requireRecord;
    std::vector<FormLogin> logins;
    GHashTable* attributes = FormAttributes(origin);
    GError* error = nullptr;
    if (char* secret = library().lookup(&kFormSchema, attributes, nullptr, &error)) {
        auto parsed = nlohmann::json::parse(secret, nullptr, false);
        if (parsed.is_array()) {
            for (const auto& entry : parsed) {
                if (entry.is_object() && entry.value("user", nlohmann::json()).is_string() && entry.value("password", nlohmann::json()).is_string())
                    logins.push_back({ entry["user"].get<std::string>(), entry["password"].get<std::string>() });
            }
        }
        if (requireRecord) available = !logins.empty() && logins.size() == parsed.size();
        library().free(secret);
    }
    if (error)
        available = false;
    g_clear_error(&error);
    g_hash_table_unref(attributes);
    return logins;
}

// In the background thread: the origin's accounts, or none (the item goes).
bool WriteFormLogins(const std::string& origin, const std::vector<FormLogin>& logins)
{
    GHashTable* attributes = FormAttributes(origin);
    GError* error = nullptr;
    bool changed;
    if (logins.empty())
        changed = library().clear(&kFormSchema, attributes, nullptr, &error);
    else {
        nlohmann::json list = nlohmann::json::array();
        for (const auto& saved : logins)
            list.push_back({ { "user", saved.user }, { "password", saved.password } });
        std::string label = "Summit: " + origin;
        std::string secret = list.dump();
        changed = library().store(&kFormSchema, attributes, nullptr, label.c_str(), secret.c_str(), nullptr, &error);
        std::fill(secret.begin(), secret.end(), '\0');
    }
    const bool written = changed && !error;
    if (error)
        g_message("Summit: the keyring: %s", log::Plain(error->message));
    g_clear_error(&error);
    g_hash_table_unref(attributes);
    return written;
}

// Adds the account, or gives the same user's account its password; false
// when it was saved already.
bool Merge(std::vector<FormLogin>& logins, const FormLogin& login)
{
    for (auto& saved : logins) {
        if (saved.user == login.user) {
            if (saved.password == login.password)
                return false;
            saved.password = login.password;
            return true;
        }
    }
    logins.push_back(login);
    return true;
}

// work() in a thread of its own, then answer(its result) on the main loop.
template<typename T>
void RunInBackground(std::function<T()> work, std::function<void(T)> answer)
{
    struct Job {
        std::function<void(T)> answer;
        T result;
    };
    auto* job = new Job { std::move(answer), T() };
    std::thread([work = std::move(work), job] {
        job->result = work();
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Job> job(static_cast<Job*>(data));
            job->answer(std::move(job->result));
        }, job);
    }).detach();
}

} // namespace

void LookUpFormLogins(const std::string& origin, std::function<void(std::vector<FormLogin>, bool available)> answer)
{
    if (!SecretsAvailable() || origin.empty()) {
        answer({ }, false);
        return;
    }
    struct Result {
        std::function<void(std::vector<FormLogin>, bool)> answer;
        std::vector<FormLogin> logins;
        bool available = false;
    };
    auto* result = new Result { std::move(answer), { } };
    std::thread([origin, result] {
        {
            std::lock_guard lock(gFormMutex);
            result->logins = ReadFormLogins(origin, result->available);
        }
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Result> result(static_cast<Result*>(data));
            result->answer(std::move(result->logins), result->available);
        }, result);
    }).detach();
}

void SaveFormLogin(const std::string& origin, const FormLogin& login)
{
    if (!SecretsAvailable() || origin.empty() || login.password.empty())
        return;
    std::thread([origin, login] {
        std::lock_guard lock(gFormMutex);
        bool available = false;
        auto logins = ReadFormLogins(origin, available);
        if (available && Merge(logins, login))
            WriteFormLogins(origin, logins);
    }).detach();
}

static std::pair<std::vector<SavedFormLogin>, bool> AllFormLogins()
{
    std::pair<std::vector<SavedFormLogin>, bool> result { { }, true };
    GHashTable* none = g_hash_table_new(g_str_hash, g_str_equal);
    GError* error = nullptr;
    // SECRET_SEARCH_ALL | SECRET_SEARCH_UNLOCK.
    GList* items = library().search(&kFormSchema, none, (1 << 1) | (1 << 2), nullptr, &error);
    g_hash_table_unref(none);
    if (error) {
        g_message("Summit: the keyring: %s", log::Plain(error->message));
        g_clear_error(&error);
        result.second = false;
    }
    std::set<std::string> origins;
    for (GList* item = items; item; item = item->next) {
        if (GHashTable* attributes = library().attributesOf(item->data)) {
            if (auto* origin = static_cast<const char*>(g_hash_table_lookup(attributes, "origin")); origin && *origin)
                origins.insert(origin);
            else result.second = false;
            g_hash_table_unref(attributes);
        } else result.second = false;
    }
    g_list_free_full(items, g_object_unref);
    for (const auto& origin : origins) {
        bool available = false;
        for (auto& login : ReadFormLogins(origin, available, true))
            result.first.push_back({ origin, std::move(login.user), std::move(login.password) });
        if (!available) result.second = false;
    }
    return result;
}

static bool ReadLoginsLocked(std::vector<sync::Login>& out)
{
    if (!SecretsAvailable() || !library().search || !library().attributesOf) return false;
    auto [accounts, complete] = AllFormLogins();
    if (!complete) return false;
    for (auto& account : accounts)
        out.push_back({std::move(account.origin), std::move(account.user), std::move(account.password)});
    sync::Sort(out);
    return true;
}

static GHashTable* ProfileAttributes(const std::string& profile)
{
    GHashTable* table = g_hash_table_new_full(g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(table, const_cast<char*>("profile"), g_strdup(profile.c_str()));
    return table;
}

bool ReadSyncMark(const std::string& profile, std::string& mark)
{
    mark.clear();
    if (!SecretsAvailable() || !library().search) return false;
    g_autoptr(GHashTable) attributes = ProfileAttributes(profile);
    g_autoptr(GError) error = nullptr;
    // A lookup in a locked keyring says that there is none: ask for the item
    // first (SECRET_SEARCH_ALL | SECRET_SEARCH_UNLOCK).
    GList* items = library().search(&kSyncMarkSchema, attributes, (1 << 1) | (1 << 2), nullptr, &error);
    const bool found = items;
    g_list_free_full(items, g_object_unref);
    if (error || !found) return !error;
    char* text = library().lookup(&kSyncMarkSchema, attributes, nullptr, &error);
    if (error || !text) return false;
    mark = text;
    library().free(text);
    return true;
}

bool WriteSyncMark(const std::string& profile, const std::string& mark)
{
    if (!SecretsAvailable()) return false;
    g_autoptr(GHashTable) attributes = ProfileAttributes(profile);
    g_autoptr(GError) error = nullptr;
    return library().store(&kSyncMarkSchema, attributes, nullptr, "Summit Sync: state of the sign-ins", mark.c_str(), nullptr, &error) && !error;
}

bool ProtectSyncKeys(const std::string& profile, bool seal, std::string_view in, std::string& out)
{
    const auto& secret = library();
    if (!secret.loaded() || in.empty()) return false;
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    std::string key;
    {
        g_autoptr(GHashTable) table = ProfileAttributes(profile);
        GError* error = nullptr;
        char* stored = secret.lookup(&kSyncSchema, table, nullptr, &error);
        if (error) {
            g_error_free(error);
            return false;
        }
        if (stored) {
            key = stored;
            OPENSSL_cleanse(stored, key.size());
            secret.free(stored);
        }
    }
    try {
        if (key.empty()) {
            if (!seal) return false;
            key = sync::Hex(sync::RandomBytes(sync::VaultKey::kKeySize));
            g_autoptr(GHashTable) table = ProfileAttributes(profile);
            GError* error = nullptr;
            const bool stored = secret.store(&kSyncSchema, table, nullptr, "Summit Sync", key.c_str(), nullptr, &error);
            if (error) g_error_free(error);
            if (!stored) {
                sync::Erase(key);
                return false;
            }
        }
        std::string raw;
        const bool valid = sync::IsHex(key, 2 * sync::VaultKey::kKeySize);
        for (size_t i = 0; valid && i < key.size(); i += 2)
            raw.push_back(static_cast<char>(std::stoi(key.substr(i, 2), nullptr, 16)));
        sync::Erase(key);
        if (!valid) return false;
        sync::VaultKey wrapping;
        wrapping.Import(raw, sync::Hash(profile), true);
        sync::Erase(raw);
        out = seal ? wrapping.Seal("sync-unlock", in) : wrapping.Open("sync-unlock", in);
        return !out.empty();
    } catch (...) {
        sync::Erase(key);
        return false;
    }
}

bool ForgetSyncKey(const std::string& profile)
{
    if (!SecretsAvailable())
        return true; // None was ever kept.
    g_autoptr(GHashTable) attributes = ProfileAttributes(profile);
    library().clear(&kSyncMarkSchema, attributes, nullptr, nullptr); // no secret: it may stay
    g_autoptr(GError) error = nullptr;
    library().clear(&kSyncSchema, attributes, nullptr, &error); // FALSE without an error: it had none
    // A locked keyring clears nothing and calls that no error: look, without
    // asking to unlock it.
    GList* left = !error && library().search ? library().search(&kSyncSchema, attributes, 1 << 1 /* all */, nullptr, &error) : nullptr;
    const bool gone = !error && !left;
    g_list_free_full(left, g_object_unref);
    if (!gone)
        g_message("Summit: the sync key of a deleted profile is still in the keyring: %s", error ? log::Plain(error->message) : "it is locked");
    return gone;
}

bool ReadSyncLogins(std::vector<sync::Login>& out)
{
    std::lock_guard lock(gFormMutex);
    return ReadLoginsLocked(out);
}

bool WriteSyncLogins(const std::vector<sync::Login>& expected, const std::vector<sync::Login>& replacement)
{
    std::lock_guard lock(gFormMutex);
    std::vector<sync::Login> current;
    if (!ReadLoginsLocked(current) || current != expected) return false;
    std::set<std::string> changed;
    if (!sync::UpdateRecords(expected, replacement, [&](const auto& item, const auto*) {
            changed.insert(item.origin);
            return true;
        }, [&](const auto& item) { changed.insert(item.origin); return true; })) return false;
    std::map<std::string, std::vector<FormLogin>> grouped;
    for (const auto& item : replacement)
        if (changed.contains(item.origin)) grouped[item.origin].push_back({item.user, item.password});
    for (const auto& origin : changed)
        if (!WriteFormLogins(origin, grouped[origin])) return false;
    return true;
}

void ListFormLogins(std::function<void(std::vector<SavedFormLogin>, bool available)> answer)
{
    if (!SecretsAvailable() || !library().search || !library().attributesOf) {
        answer({ }, false);
        return;
    }
    RunInBackground<std::pair<std::vector<SavedFormLogin>, bool>>([] {
        std::lock_guard lock(gFormMutex);
        return AllFormLogins();
    }, [answer = std::move(answer)](std::pair<std::vector<SavedFormLogin>, bool> result) {
        answer(std::move(result.first), result.second);
    });
}

void RemoveFormLogin(const std::string& origin, const std::string& user, std::function<void()> done)
{
    if (!SecretsAvailable()) {
        done();
        return;
    }
    RunInBackground<bool>([origin, user] {
        std::lock_guard lock(gFormMutex);
        bool available = false;
        auto logins = ReadFormLogins(origin, available);
        if (available && std::erase_if(logins, [&](const FormLogin& saved) { return saved.user == user; }))
            WriteFormLogins(origin, logins);
        return true;
    }, [done = std::move(done)](bool) { done(); });
}

void SaveFormLogins(std::vector<SavedFormLogin> imported, std::function<void(size_t saved)> done)
{
    if (!SecretsAvailable()) {
        done(0);
        return;
    }
    RunInBackground<size_t>([imported = std::move(imported)] {
        std::lock_guard lock(gFormMutex);
        std::map<std::string, std::vector<FormLogin>> byOrigin;
        for (const auto& login : imported) {
            if (!login.origin.empty() && !login.password.empty())
                byOrigin[login.origin].push_back({ login.user, login.password });
        }
        size_t saved = 0;
        for (const auto& [origin, logins] : byOrigin) {
            bool available = false;
            auto existing = ReadFormLogins(origin, available);
            if (!available)
                break;
            bool changed = false;
            for (const auto& login : logins) {
                if (Merge(existing, login)) {
                    changed = true;
                    ++saved;
                }
            }
            if (changed && !WriteFormLogins(origin, existing))
                break;
        }
        return saved;
    }, std::move(done));
}

void AddFormLogins(std::vector<SavedFormLogin> imported, std::function<void(size_t, size_t, bool)> done)
{
    if (!SecretsAvailable()) {
        done(0, 0, false);
        return;
    }
    struct Result { size_t added = 0, kept = 0; bool available = true; };
    auto wipe = [](auto& logins) {
        for (auto& login : logins)
            OPENSSL_cleanse(login.password.data(), login.password.size());
    };
    // Shared: a std::function copies what it holds.
    auto logins = std::make_shared<std::vector<SavedFormLogin>>(std::move(imported));
    RunInBackground<Result>([logins, wipe] {
        std::lock_guard lock(gFormMutex);
        std::map<std::string, std::vector<FormLogin>> byOrigin;
        for (auto& login : *logins)
            if (!login.origin.empty() && !login.password.empty())
                byOrigin[login.origin].push_back({ login.user, login.password });
        wipe(*logins);
        Result result;
        for (auto& [origin, wanted] : byOrigin) {
            std::vector<FormLogin> existing;
            if (result.available)
                existing = ReadFormLogins(origin, result.available);
            size_t added = 0;
            if (result.available)
                for (const auto& login : wanted) {
                    if (std::any_of(existing.begin(), existing.end(), [&](const auto& saved) { return saved.user == login.user; })) {
                        ++result.kept;
                        continue;
                    }
                    existing.push_back(login);
                    ++added;
                }
            if (added) {
                if (WriteFormLogins(origin, existing))
                    result.added += added;
                else
                    result.available = false;
            }
            wipe(wanted);
            wipe(existing);
        }
        return result;
    }, [done = std::move(done)](Result result) { done(result.added, result.kept, result.available); });
}

std::vector<std::string> ChromiumKeyringSecrets(const std::string& application)
{
    std::vector<std::string> secrets;
    if (!SecretsAvailable())
        return secrets;
    for (const char* name : { "chrome_libsecret_os_crypt_password_v2", "chrome_libsecret_os_crypt_password" }) {
        const SecretSchema schema = { name, 0, { { "application", 0 }, { nullptr, 0 } }, 0, { } };
        GHashTable* attributes = g_hash_table_new_full(g_str_hash, g_str_equal, nullptr, g_free);
        g_hash_table_insert(attributes, const_cast<char*>("application"), g_strdup(application.c_str()));
        GError* error = nullptr;
        if (char* secret = library().lookup(&schema, attributes, nullptr, &error)) {
            if (*secret)
                secrets.emplace_back(secret);
            OPENSSL_cleanse(secret, strlen(secret));
            library().free(secret);
        }
        g_clear_error(&error);
        g_hash_table_unref(attributes);
    }
    return secrets;
}

namespace {

GHashTable* PasskeyAttributes(const std::string& keyring, const std::string* site, const std::string* credential)
{
    GHashTable* table = g_hash_table_new_full(g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(table, const_cast<char*>("keyring"), g_strdup(keyring.c_str()));
    if (site)
        g_hash_table_insert(table, const_cast<char*>("site"), g_strdup(site->c_str()));
    if (credential)
        g_hash_table_insert(table, const_cast<char*>("credential"), g_strdup(credential->c_str()));
    return table;
}

// One change of the passkey items at a time (a passkey replaced is added,
// then the old one removed).
std::recursive_mutex gPasskeyMutex;

} // namespace

bool WithPasskeyRecords(const std::function<bool()>& update)
{
    std::lock_guard lock(gPasskeyMutex);
    return update();
}

bool ListPasskeyRecords(const std::string& keyring, std::vector<PasskeyRecord>& records, bool requireComplete)
{
    if (!SecretsAvailable() || !library().search || !library().attributesOf)
        return false;
    std::lock_guard lock(gPasskeyMutex);
    GHashTable* attributes = PasskeyAttributes(keyring, nullptr, nullptr);
    GError* error = nullptr;
    // SECRET_SEARCH_ALL | SECRET_SEARCH_UNLOCK.
    GList* items = library().search(&kPasskeySchema, attributes, (1 << 1) | (1 << 2), nullptr, &error);
    g_hash_table_unref(attributes);
    if (error) {
        g_message("Summit: the keyring (passkeys): %s", log::Plain(error->message));
        g_clear_error(&error);
        g_list_free_full(items, g_object_unref);
        return false;
    }
    const size_t count = g_list_length(items);
    std::vector<std::pair<std::string, std::string>> keys;
    for (GList* item = items; item; item = item->next) {
        if (GHashTable* found = library().attributesOf(item->data)) {
            auto* site = static_cast<const char*>(g_hash_table_lookup(found, "site"));
            auto* credential = static_cast<const char*>(g_hash_table_lookup(found, "credential"));
            if (site && credential)
                keys.emplace_back(site, credential);
            g_hash_table_unref(found);
        }
    }
    g_list_free_full(items, g_object_unref);
    bool readable = true;
    for (auto& [site, credential] : keys) {
        GHashTable* exact = PasskeyAttributes(keyring, &site, &credential);
        char* secret = library().lookup(&kPasskeySchema, exact, nullptr, &error);
        g_hash_table_unref(exact);
        if (error) {
            g_clear_error(&error);
            readable = false;
            continue;
        }
        if (!secret)
            continue;
        gsize length = 0;
        guchar* data = g_base64_decode(secret, &length);
        PasskeyRecord record { site, credential, std::vector<uint8_t>(data, data + length) };
        // Both copies hold a private key.
        OPENSSL_cleanse(data, length);
        g_free(data);
        OPENSSL_cleanse(secret, strlen(secret));
        library().free(secret);
        records.push_back(std::move(record));
    }
    return requireComplete ? readable && records.size() == count : readable || !records.empty();
}

bool AddPasskeyRecord(const std::string& keyring, const PasskeyRecord& record)
{
    if (!SecretsAvailable())
        return false;
    std::lock_guard lock(gPasskeyMutex);
    GHashTable* attributes = PasskeyAttributes(keyring, &record.site, &record.credential);
    char* secret = g_base64_encode(record.data.data(), record.data.size());
    const std::string label = "Summit passkey: " + record.site;
    GError* error = nullptr;
    const bool saved = library().store(&kPasskeySchema, attributes, nullptr, label.c_str(), secret, nullptr, &error);
    OPENSSL_cleanse(secret, strlen(secret));
    g_free(secret);
    g_hash_table_unref(attributes);
    if (error)
        g_message("Summit: the keyring (passkeys): %s", log::Plain(error->message));
    const bool stored = saved && !error;
    g_clear_error(&error);
    return stored;
}

bool RemovePasskeyRecord(const std::string& keyring, const std::string& site, const std::string& credential)
{
    if (!SecretsAvailable())
        return false;
    std::lock_guard lock(gPasskeyMutex);
    GHashTable* attributes = PasskeyAttributes(keyring, &site, &credential);
    GError* error = nullptr;
    const bool removed = library().clear(&kPasskeySchema, attributes, nullptr, &error);
    g_hash_table_unref(attributes);
    if (error)
        g_message("Summit: the keyring (passkeys): %s", log::Plain(error->message));
    g_clear_error(&error);
    return removed;
}

namespace {

std::mutex gCardMutex;

GHashTable* CardAttributes(const std::string& id)
{
    GHashTable* table = g_hash_table_new_full(g_str_hash, g_str_equal, nullptr, g_free);
    g_hash_table_insert(table, const_cast<char*>("id"), g_strdup(id.c_str()));
    return table;
}

} // namespace

bool ListCards(std::vector<summit::AutoFillCard>& cards)
{
    if (!SecretsAvailable() || !library().search || !library().attributesOf)
        return false;
    std::lock_guard lock(gCardMutex);
    GHashTable* none = g_hash_table_new(g_str_hash, g_str_equal);
    GError* error = nullptr;
    // SECRET_SEARCH_ALL | SECRET_SEARCH_UNLOCK.
    GList* items = library().search(&kCardSchema, none, (1 << 1) | (1 << 2), nullptr, &error);
    g_hash_table_unref(none);
    if (error) {
        g_message("Summit: the keyring (cards): %s", log::Plain(error->message));
        g_clear_error(&error);
        g_list_free_full(items, g_object_unref);
        return false;
    }
    std::vector<std::string> ids;
    for (GList* item = items; item; item = item->next) {
        if (GHashTable* found = library().attributesOf(item->data)) {
            if (auto* id = static_cast<const char*>(g_hash_table_lookup(found, "id")); id && *id)
                ids.emplace_back(id);
            g_hash_table_unref(found);
        }
    }
    g_list_free_full(items, g_object_unref);
    for (const auto& id : ids) {
        GHashTable* attributes = CardAttributes(id);
        char* secret = library().lookup(&kCardSchema, attributes, nullptr, &error);
        g_hash_table_unref(attributes);
        if (error) {
            g_clear_error(&error);
            continue;
        }
        if (!secret)
            continue;
        const auto record = nlohmann::json::parse(secret, nullptr, false);
        OPENSSL_cleanse(secret, strlen(secret));
        library().free(secret);
        if (!record.is_object())
            continue;
        summit::AutoFillCard card;
        card.id = id;
        card.name = record.value("name", "");
        card.number = record.value("number", "");
        card.month = record.value("month", 0);
        card.year = record.value("year", 0);
        card.brand = summit::CardBrand(card.number);
        card.last4 = card.number.size() >= 4 ? card.number.substr(card.number.size() - 4) : card.number;
        cards.push_back(std::move(card));
    }
    return true;
}

bool SaveCard(summit::AutoFillCard& card)
{
    if (!SecretsAvailable() || card.number.empty())
        return false;
    std::lock_guard lock(gCardMutex);
    if (card.id.empty()) {
        static const char* digits = "0123456789abcdef";
        for (int i = 0; i < 16; ++i)
            card.id += digits[g_random_int_range(0, 16)];
    }
    GHashTable* attributes = CardAttributes(card.id);
    const std::string brand = summit::CardBrand(card.number), last4 = card.number.size() >= 4 ? card.number.substr(card.number.size() - 4) : card.number;
    g_hash_table_insert(attributes, const_cast<char*>("brand"), g_strdup(brand.c_str()));
    g_hash_table_insert(attributes, const_cast<char*>("last4"), g_strdup(last4.c_str()));
    GError* error = nullptr;
    GHashTable* byId = CardAttributes(card.id);
    library().clear(&kCardSchema, byId, nullptr, &error);
    g_hash_table_unref(byId);
    g_clear_error(&error);
    std::string secret = nlohmann::json { { "name", card.name }, { "number", card.number }, { "month", card.month }, { "year", card.year } }.dump();
    const std::string label = "Summit: " + summit::MaskedCard(card);
    const bool stored = library().store(&kCardSchema, attributes, nullptr, label.c_str(), secret.c_str(), nullptr, &error);
    OPENSSL_cleanse(secret.data(), secret.size());
    g_hash_table_unref(attributes);
    if (error) {
        g_message("Summit: the keyring (cards): %s", log::Plain(error->message));
        g_clear_error(&error);
    }
    return stored;
}

bool RemoveCard(const std::string& id)
{
    if (!SecretsAvailable() || id.empty())
        return false;
    std::lock_guard lock(gCardMutex);
    GHashTable* attributes = CardAttributes(id);
    GError* error = nullptr;
    const bool removed = library().clear(&kCardSchema, attributes, nullptr, &error);
    g_hash_table_unref(attributes);
    g_clear_error(&error);
    return removed;
}

void ListCardsLater(std::function<void(std::vector<summit::AutoFillCard>, bool)> answer)
{
    RunInBackground<std::pair<std::vector<summit::AutoFillCard>, bool>>([] {
        std::pair<std::vector<summit::AutoFillCard>, bool> result;
        result.second = ListCards(result.first);
        for (auto& card : result.first) {
            OPENSSL_cleanse(card.number.data(), card.number.size());
            card.number.clear();
        }
        return result;
    }, [answer = std::move(answer)](std::pair<std::vector<summit::AutoFillCard>, bool> result) {
        answer(std::move(result.first), result.second);
    });
}

void SaveCardLater(summit::AutoFillCard card, std::function<void(bool)> done)
{
    RunInBackground<bool>([card]() mutable {
        const bool saved = SaveCard(card);
        OPENSSL_cleanse(card.number.data(), card.number.size());
        return saved;
    }, std::move(done));
}

void RemoveCardLater(const std::string& id, std::function<void()> done)
{
    RunInBackground<bool>([id] { return RemoveCard(id); }, [done = std::move(done)](bool) { done(); });
}

} // namespace summit::desktop
