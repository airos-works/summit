#include "Secrets.h"

#include <dlfcn.h>
#include <glib.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <mutex>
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

// Form saves read the origin's list and write it back: one at a time.
std::mutex gFormMutex;

struct Library {
    char* (*lookup)(const SecretSchema*, GHashTable*, void*, GError**) = nullptr;
    gboolean (*store)(const SecretSchema*, GHashTable*, const char*, const char*, const char*, void*, GError**) = nullptr;
    gboolean (*clear)(const SecretSchema*, GHashTable*, void*, GError**) = nullptr;
    void (*free)(char*) = nullptr;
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
            g_message("Summit: the keyring: %s", error->message);
        g_clear_error(&error);
        g_hash_table_unref(attributes);
    }).detach();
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
std::vector<FormLogin> ReadFormLogins(const std::string& origin, bool& available)
{
    available = true;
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
        library().free(secret);
    }
    if (error)
        available = false;
    g_clear_error(&error);
    g_hash_table_unref(attributes);
    return logins;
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
        if (!available)
            return;
        bool replaced = false;
        for (auto& saved : logins) {
            if (saved.user == login.user) {
                saved.password = login.password;
                replaced = true;
            }
        }
        if (!replaced)
            logins.push_back(login);
        nlohmann::json list = nlohmann::json::array();
        for (const auto& saved : logins)
            list.push_back({ { "user", saved.user }, { "password", saved.password } });
        GHashTable* attributes = FormAttributes(origin);
        GError* error = nullptr;
        std::string label = "Summit: " + origin;
        library().store(&kFormSchema, attributes, nullptr, label.c_str(), list.dump().c_str(), nullptr, &error);
        if (error)
            g_message("Summit: the keyring: %s", error->message);
        g_clear_error(&error);
        g_hash_table_unref(attributes);
    }).detach();
}

} // namespace summit::desktop
