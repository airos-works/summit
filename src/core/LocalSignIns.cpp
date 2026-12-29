#include "LocalSignIns.h"

#include "SyncKeyring.h"
#include "SyncRecords.h"
#include "SyncVault.h"

#include <openssl/crypto.h>
#include <algorithm>
#include <fstream>
#include <set>

namespace summit::sync {
namespace {
constexpr size_t kMaxFile = 32 * 1024 * 1024;
using ID = std::pair<std::string, std::string>;

bool ValidLogin(const Login& item)
{
    return WebsiteOrigin(item.origin) && !item.password.empty() && item.password.size() <= 65536
        && item.user.size() <= 4096 && item.user.find('\0') == item.user.npos && item.password.find('\0') == item.password.npos;
}

Json Binary(const std::string& value)
{
    return Json::binary({value.begin(), value.end()});
}

std::string Bytes(const Json& value)
{
    const auto& data = value.get_binary();
    return {data.begin(), data.end()};
}
}

std::filesystem::path KeepAside(const std::filesystem::path& path)
{
    for (int number = 1; number < 1000; ++number) {
        auto name = path.stem();
        name += "-old-" + std::to_string(number);
        name += path.extension();
        const auto kept = path.parent_path() / name;
        std::error_code error;
        if (std::filesystem::exists(kept, error) || error) continue;
        std::filesystem::rename(path, kept, error);
        return error ? std::filesystem::path() : kept;
    }
    return {};
}

LocalSignIns::LocalSignIns(std::filesystem::path path, Protect protect)
    : fPath(std::move(path)), fProtect(std::move(protect)) { }

LocalSignIns::Data::~Data()
{
    for (auto& login : logins) Erase(login.password);
    for (auto& key : keys) {
        Erase(key.data.key);
        Erase(key.data.prf);
        Erase(key.data.blob);
    }
}

Secrets LocalSignIns::Data::Selected(uint32_t categories) const
{
    Secrets selected;
    if (categories & Logins) {
        selected.logins = logins;
        Sort(selected.logins);
    }
    if (categories & Passkeys) {
        for (const auto& key : keys)
            if (key.eligible) selected.passkeys.push_back(key.data);
        Sort(selected.passkeys);
    }
    return selected;
}

bool LocalSignIns::Load(Data& data, Problem* problem)
{
    if (problem) *problem = Problem::Reading;
    try {
        if (!std::filesystem::exists(fPath)) {
            data.fresh = true;
            return !fOpened;
        }
        std::ifstream file(fPath, std::ios::binary | std::ios::ate);
        const auto size = file.tellg();
        if (!file || size <= 0 || static_cast<size_t>(size) > kMaxFile) return false;
        std::string bytes(static_cast<size_t>(size), '\0'), clear;
        if (!file.seekg(0).read(bytes.data(), size)) return false;
        if (problem) *problem = Problem::Opening;
        if (!fProtect(false, bytes, clear) || clear.size() > kMaxFile) return false;
        auto doc = Json::from_cbor(clear, true, false);
        Erase(clear);
        if (doc.at("version") != 1 || !doc.at("logins").is_array() || !doc.at("keys").is_array()) return false;
        data.fresh = doc.value("fresh", false);
        std::set<ID> logins, keys;
        for (const auto& row : doc.at("logins")) {
            Login login {row.at("origin"), row.at("user"), row.at("password")};
            if (!ValidLogin(login) || !logins.emplace(login.origin, login.user).second) return false;
            data.logins.push_back(std::move(login));
        }
        for (const auto& row : doc.at("keys")) {
            LocalPasskey key {{row.at("site"), Bytes(row.at("id")), Bytes(row.at("handle")), row.at("user"),
                row.at("display"), Bytes(row.at("key")), Bytes(row.at("prf")), Bytes(row.at("blob")),
                row.at("created"), row.at("hidden")}, row.at("eligible"), row.at("backedUp")};
            if (!ValidPasskey(key.data) || (key.backedUp && !key.eligible) || !keys.emplace(key.data.site, key.data.id).second)
                return false;
            data.keys.push_back(std::move(key));
        }
        fOpened = true;
        if (problem) *problem = Problem::None;
        return true;
    } catch (...) {
        return false;
    }
}

bool LocalSignIns::Write(const Data& data)
{
    try {
        Json logins = Json::array(), keys = Json::array();
        std::set<ID> loginIDs, keyIDs;
        for (const auto& login : data.logins) {
            if (!ValidLogin(login) || !loginIDs.emplace(login.origin, login.user).second) return false;
            logins.push_back({{"origin", login.origin}, {"user", login.user}, {"password", login.password}});
        }
        for (const auto& item : data.keys) {
            const auto& p = item.data;
            if (!ValidPasskey(p) || (!item.eligible && item.backedUp) || !keyIDs.emplace(p.site, p.id).second) return false;
            keys.push_back({{"site", p.site}, {"user", p.user}, {"display", p.display}, {"created", p.created},
                {"hidden", p.hidden}, {"eligible", item.eligible}, {"backedUp", item.backedUp}, {"id", Binary(p.id)},
                {"handle", Binary(p.handle)}, {"key", Binary(p.key)}, {"prf", Binary(p.prf)}, {"blob", Binary(p.blob)}});
        }
        Json document {{"version", 1}, {"logins", std::move(logins)}, {"keys", std::move(keys)}};
        if (data.fresh) document["fresh"] = true;
        auto clear = Json::to_cbor(document);
        std::string encrypted;
        const bool ok = clear.size() <= kMaxFile
            && fProtect(true, {reinterpret_cast<const char*>(clear.data()), clear.size()}, encrypted);
        OPENSSL_cleanse(clear.data(), clear.size());
        if (!ok || encrypted.empty() || encrypted.size() > kMaxFile) return false;
        WriteProfileFile(fPath, encrypted);
        fOpened = true;
        return true;
    } catch (...) {
        return false;
    }
}

bool LocalSignIns::Read(uint32_t categories, Secrets& out)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data)) return false;
    out = data.Selected(categories);
    return true;
}

bool LocalSignIns::Replace(uint32_t categories, const Secrets& expected, const Secrets& after)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data) || expected != data.Selected(categories)) return false;
    bool changed = false;
    if ((categories & Logins) && expected.logins != after.logins) {
        data.logins = after.logins;
        changed = true;
    }
    if (categories & Passkeys) {
        // Preserve all single-device credentials and refuse a collision
        // with one of them. An existing public key must never be changed.
        std::map<ID, const LocalPasskey*> before;
        for (const auto& key : data.keys) before.emplace(ID{key.data.site, key.data.id}, &key);
        std::vector<LocalPasskey> merged;
        for (const auto& key : data.keys)
            if (!key.eligible) merged.push_back(key);
        for (const auto& item : after.passkeys) {
            auto found = before.find({item.site, item.id});
            if (found != before.end()) {
                const auto& old = *found->second;
                if (!old.eligible || old.data.key != item.key || old.data.handle != item.handle || old.data.prf != item.prf)
                    return false;
                if (!old.backedUp) changed = true;
            }
            merged.push_back({item, true, true});
        }
        changed |= expected.passkeys != after.passkeys;
        data.keys = std::move(merged);
    }
    return !changed || Write(data);
}

bool LocalSignIns::Summaries(std::vector<SignInSummary>& out)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data)) return false;
    out.clear();
    for (const auto& login : data.logins) out.push_back({login.origin, login.user, {}});
    for (const auto& key : data.keys)
        out.push_back({key.data.site, key.data.user, Hex(key.data.id), key.eligible, key.backedUp, key.data.created});
    return true;
}

bool LocalSignIns::Forget(const SignInSummary& item)
{
    if (item.id.empty()) return Forget(item.site, item.user);
    std::lock_guard lock(fMutex);
    Data data;
    if (!IsHex(item.id, 32) || !Load(data)) return false;
    return std::erase_if(data.keys, [&](const auto& key) {
        return key.data.site == item.site && key.data.user == item.user && Hex(key.data.id) == item.id;
    }) && Write(data);
}

bool LocalSignIns::List(std::vector<LocalPasskey>& keys)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data)) return false;
    keys.swap(data.keys);
    return true;
}

bool LocalSignIns::Put(const LocalPasskey& key)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data)) return false;
    for (auto& old : data.keys) {
        if (Identity(old.data) != Identity(key.data)) continue;
        if (old.data.key != key.data.key || old.eligible != key.eligible || old.data.handle != key.data.handle
            || old.data.prf != key.data.prf) return false;
        const bool backedUp = old.backedUp;
        old = key;
        old.backedUp = backedUp;
        return Write(data);
    }
    data.keys.push_back(key);
    return Write(data);
}

bool LocalSignIns::Remove(const std::string& site, const std::string& id)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data)) return false;
    return std::erase_if(data.keys, [&](auto& key) { return key.data.site == site && key.data.id == id; }) && Write(data);
}

bool LocalSignIns::LoginsFor(const std::string& origin, std::vector<Login>& out)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!WebsiteOrigin(origin) || !Load(data)) return false;
    for (const auto& login : data.logins)
        if (login.origin == origin) out.push_back(login);
    return true;
}

bool LocalSignIns::Save(const Login& item)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!ValidLogin(item) || !Load(data)) return false;
    std::erase_if(data.logins, [&](auto& login) { return Identity(login) == Identity(item); });
    data.logins.push_back(item);
    return Write(data);
}

bool LocalSignIns::Add(const std::vector<Login>& items, Added& result)
{
    std::lock_guard lock(fMutex);
    Data data;
    Added count;
    if (!Load(data)) return false;
    std::set<std::pair<std::string, std::string>> known;
    for (const auto& login : data.logins) known.emplace(login.origin, login.user);
    for (const auto& item : items) {
        if (!ValidLogin(item)) ++count.refused;
        else if (!known.emplace(item.origin, item.user).second) ++count.kept;
        else {
            data.logins.push_back(item);
            ++count.added;
        }
    }
    if (count.added && !Write(data)) return false;
    result = count;
    return true;
}

bool LocalSignIns::Forget(const std::string& origin, const std::string& user)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data)) return false;
    return std::erase_if(data.logins, [&](auto& login) { return login.origin == origin && login.user == user; }) && Write(data);
}

bool LocalSignIns::All(std::vector<Login>& out)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data)) return false;
    out.swap(data.logins);
    return true;
}

bool LocalSignIns::Change(const std::string& origin, const std::string& user, const Login& after)
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!ValidLogin(after) || after.origin != origin || !Load(data)) return false;
    Login* found = nullptr;
    for (auto& login : data.logins) {
        if (login.origin != origin) continue;
        if (login.user == user) found = &login;
        else if (login.user == after.user) return false;
    }
    if (!found) return false;
    Erase(found->password);
    *found = after;
    return Write(data);
}

bool LocalSignIns::Unopenable()
{
    std::lock_guard lock(fMutex);
    Data data;
    Problem problem = Problem::None;
    return !Load(data, &problem) && problem == Problem::Opening;
}

std::filesystem::path LocalSignIns::SetAside()
{
    std::lock_guard lock(fMutex);
    Data data;
    Problem problem = Problem::None;
    if (Load(data, &problem) || problem != Problem::Opening) return {};
    const auto kept = KeepAside(fPath);
    if (!kept.empty()) fOpened = false;
    return kept;
}

bool LocalSignIns::StartedAgain()
{
    std::lock_guard lock(fMutex);
    Data data;
    return Load(data) && data.fresh;
}

bool LocalSignIns::Merged()
{
    std::lock_guard lock(fMutex);
    Data data;
    if (!Load(data)) return false;
    if (!data.fresh) return true;
    data.fresh = false;
    return Write(data);
}
}
