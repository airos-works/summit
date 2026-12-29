#include "BrowserImportParts.h"
#include "ImportDatabase.h"
#include "LinkPrivacy.h"
#include "SyncVault.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <ctime>

// Firefox's formats: NSS's key4.db (PKCS #5 around the login key), the
// logins in logins.json or, in newer versions, logins.db, cookies.sqlite
// and the compressed session files. Falkon's are at the end.
namespace summit::importing {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;

std::string Text(const Json& object, const char* name)
{
    if (!object.is_object()) return {};
    const auto it = object.find(name);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

int64_t Number(const Json& object, const char* name)
{
    if (!object.is_object()) return 0;
    const auto it = object.find(name);
    return it != object.end() && it->is_number_integer() ? it->get<int64_t>() : 0;
}

const Json& List(const Json& object, const char* name)
{
    static const Json none = Json::array();
    if (!object.is_object()) return none;
    const auto it = object.find(name);
    return it != object.end() && it->is_array() ? *it : none;
}

// Just enough DER: one value after another.
class Der {
public:
    explicit Der(std::string_view data) : fData(data) { }
    bool Next(unsigned char tag, std::string_view& value, std::string_view* whole = nullptr)
    {
        if (fData.size() < 2 || static_cast<unsigned char>(fData[0]) != tag) return false;
        size_t length = static_cast<unsigned char>(fData[1]), start = 2;
        if (length & 0x80) {
            const size_t bytes = length & 0x7f;
            if (!bytes || bytes > 4 || fData.size() < 2 + bytes) return false;
            length = 0;
            for (size_t i = 0; i < bytes; ++i) length = length << 8 | static_cast<unsigned char>(fData[start++]);
        }
        if (fData.size() - start < length) return false;
        value = fData.substr(start, length);
        if (whole) *whole = fData.substr(0, start + length);
        fData.remove_prefix(start + length);
        return true;
    }
    bool Enter(Der& inside)
    {
        std::string_view value;
        if (!Next(0x30, value)) return false;
        inside = Der(value);
        return true;
    }
    bool Int(int64_t& number)
    {
        std::string_view value;
        if (!Next(2, value) || value.empty() || value.size() > 5) return false;
        number = 0;
        for (unsigned char byte : value) number = number << 8 | byte;
        return true;
    }
private:
    std::string_view fData;
};
constexpr unsigned char kObject = 6, kOctets = 4;
using namespace std::string_view_literals;
constexpr auto kPbeSha1TripleDES = "\x2a\x86\x48\x86\xf7\x0d\x01\x0c\x05\x01\x03"sv; // 1.2.840.113549.1.12.5.1.3
constexpr auto kPbes2 = "\x2a\x86\x48\x86\xf7\x0d\x01\x05\x0d"sv;
constexpr auto kPbkdf2 = "\x2a\x86\x48\x86\xf7\x0d\x01\x05\x0c"sv;
constexpr auto kHmacSha256 = "\x2a\x86\x48\x86\xf7\x0d\x02\x09"sv;
constexpr auto kAes256Cbc = "\x60\x86\x48\x01\x65\x03\x04\x01\x2a"sv;
constexpr auto kTripleDESCbc = "\x2a\x86\x48\x86\xf7\x0d\x03\x07"sv;
constexpr int64_t kMaxRounds = 10000000;

// What key4.db holds, sealed with the primary password (usually none).
std::optional<std::string> OpenNss(std::string_view sealed, std::string_view salt, std::string_view password)
{
    Der top(sealed), outer(""), method(""), parameters("");
    std::string_view algorithm, data, entrySalt;
    int64_t rounds = 0;
    if (!top.Enter(outer) || !outer.Enter(method) || !method.Next(kObject, algorithm) || !method.Enter(parameters) || !outer.Next(kOctets, data))
        return std::nullopt;
    auto start = std::string(salt) + std::string(password);
    // Newer versions make a longer salt with a primary password, and hash
    // with the function of that length.
    auto secret = salt.size() == 48 ? Sha384(start) : Sha1(start);
    sync::Erase(start);
    std::string key, iv;
    std::optional<std::string> clear;
    if (algorithm == kPbeSha1TripleDES) {
        if (parameters.Next(kOctets, entrySalt) && parameters.Int(rounds) && rounds > 0 && rounds <= kMaxRounds) {
            // NSS's own way to a key from the salts and the password.
            const std::string entry(entrySalt);
            auto padded = entry;
            padded.resize(std::max<size_t>(20, entry.size()), '\0');
            auto base = Sha1(secret + entry);
            for (auto round = rounds; --round > 0;) base = Sha1(base);
            auto second = HmacSha1(base, padded);
            auto bytes = HmacSha1(base, padded + entry) + HmacSha1(base, second + entry);
            key = bytes.substr(0, 24);
            iv = bytes.substr(bytes.size() - 8);
            clear = OpenCbc(Block::TripleDES, key, iv, data);
            for (auto* used : {&base, &second, &bytes}) sync::Erase(*used);
        }
    } else if (algorithm == kPbes2) {
        Der derivation(""), cipher(""), pbkdf(""), hash("");
        std::string_view name, prf, vector, whole;
        int64_t size = 0;
        if (parameters.Enter(derivation) && parameters.Enter(cipher) && derivation.Next(kObject, name) && name == kPbkdf2
            && derivation.Enter(pbkdf) && pbkdf.Next(kOctets, entrySalt) && pbkdf.Int(rounds) && pbkdf.Int(size) && pbkdf.Enter(hash)
            && hash.Next(kObject, prf) && prf == kHmacSha256 && cipher.Next(kObject, name) && name == kAes256Cbc
            && cipher.Next(kOctets, vector, &whole) && size == 32 && rounds > 0 && rounds <= kMaxRounds) {
            // NSS writes 14 bytes and uses them with their header as the IV.
            iv = vector.size() == 14 ? whole : vector;
            key = DeriveKey(true, secret, entrySalt, int(rounds), 32);
            clear = OpenCbc(Block::AES256, key, iv, data);
        }
    }
    sync::Erase(secret);
    sync::Erase(key);
    return clear;
}

struct NssKeys {
    std::map<std::string, std::string> byID, byLabel;
    ~NssKeys() { for (auto* keys : {&byID, &byLabel}) for (auto& [name, key] : *keys) sync::Erase(key); }
};

enum class Unlocked { Yes, No, Cancelled };
Unlocked OpenKeys(Job& job, NssKeys& keys, std::string& error)
{
    ImportDatabase database(job.helpers.sqliteLibrary);
    if (!database.Open(job.source.folder / "key4.db", error)) return Unlocked::No;
    std::string salt, check;
    if (!database.Query("SELECT item1, item2 FROM metaData WHERE id = 'password'", [&](void* row) {
            salt = database.Text(row, 0);
            check = database.Text(row, 1);
        }, error)) return Unlocked::No;
    std::string password;
    const auto right = [&] {
        const auto clear = OpenNss(check, salt, password);
        return clear && *clear == "password-check";
    };
    for (int attempt = 0; !right(); ++attempt) {
        sync::Erase(password);
        auto answer = attempt < 10 && !job.Cancelled() && job.helpers.primaryPassword ? job.helpers.primaryPassword(attempt > 0) : std::nullopt;
        if (!answer) return Unlocked::Cancelled;
        password = *answer;
        sync::Erase(*answer);
    }
    const bool read = database.Query("SELECT a11, a102, a3 FROM nssPrivate", [&](void* row) {
        auto key = OpenNss(database.Text(row, 0), salt, password);
        if (!key) return;
        if (auto label = database.Text(row, 2); !label.empty()) keys.byLabel[label] = *key;
        keys.byID[database.Text(row, 1)] = std::move(*key);
    }, error);
    sync::Erase(password);
    return read ? Unlocked::Yes : Unlocked::No;
}

// logins.json: base64 of a key's id, a cipher with its IV, and the data.
std::optional<std::string> OpenLogin(const std::string& encoded, const NssKeys& keys)
{
    const auto sealed = linkprivacy::Base64Decode(encoded);
    if (!sealed) return std::nullopt;
    Der top(*sealed), outer(""), method("");
    std::string_view id, algorithm, iv, data;
    if (!top.Enter(outer) || !outer.Next(kOctets, id) || !outer.Enter(method) || !method.Next(kObject, algorithm) || !method.Next(kOctets, iv)
        || !outer.Next(kOctets, data)) return std::nullopt;
    const auto key = keys.byID.find(std::string(id));
    if (key == keys.byID.end()) return std::nullopt;
    if (algorithm == kAes256Cbc) return OpenCbc(Block::AES256, std::string_view(key->second).substr(0, 32), iv, data);
    if (algorithm == kTripleDESCbc) return OpenCbc(Block::TripleDES, std::string_view(key->second).substr(0, 24), iv, data);
    return std::nullopt;
}

// logins.db: a compact JWE with the key itself, {"alg":"dir","enc":"A256GCM"}.
std::optional<Json> OpenFields(std::string_view token, const NssKeys& keys)
{
    const auto key = keys.byLabel.find("as-logins-key");
    if (key == keys.byLabel.end()) return std::nullopt;
    std::vector<std::string_view> parts;
    for (size_t start = 0;;) {
        const auto dot = token.find('.', start);
        parts.push_back(token.substr(start, dot == token.npos ? dot : dot - start));
        if (dot == token.npos) break;
        start = dot + 1;
    }
    if (parts.size() != 5 || !parts[1].empty()) return std::nullopt;
    const auto header = linkprivacy::Base64Decode(parts[0]), iv = linkprivacy::Base64Decode(parts[2]), data = linkprivacy::Base64Decode(parts[3]),
        tag = linkprivacy::Base64Decode(parts[4]);
    if (!header || !iv || !data || !tag || tag->size() != 16) return std::nullopt;
    const auto method = Json::parse(*header, nullptr, false);
    if (Text(method, "alg") != "dir" || Text(method, "enc") != "A256GCM") return std::nullopt;
    auto clear = OpenGcm(key->second, *iv, *data + *tag, parts[0]);
    if (!clear) return std::nullopt;
    auto fields = Json::parse(*clear, nullptr, false);
    sync::Erase(*clear);
    return fields.is_object() ? std::optional(std::move(fields)) : std::nullopt;
}

bool UsesDatabase(const fs::path& profile)
{
    std::error_code code;
    if (!fs::is_regular_file(profile / "logins.db", code)) return false;
    std::string prefs;
    return !fs::is_regular_file(profile / "logins.json", code)
        || (ReadWhole(profile / "prefs.js", prefs) && prefs.find("user_pref(\"signon.storage.rust.active\", true)") != prefs.npos);
}

void ReadLogins(Job& job)
{
    const auto& name = job.source.browser;
    struct Row { std::string origin, user, password; int64_t changed; };
    std::vector<Row> rows; // still sealed
    std::string error;
    const bool database = UsesDatabase(job.source.folder);
    if (database) {
        ImportDatabase logins(job.helpers.sqliteLibrary);
        // Local changes, then what Firefox Sync brought and nobody changed here.
        if (!logins.Open(job.source.folder / "logins.db", error)
            || !logins.Query("SELECT origin, secFields, timePasswordChanged FROM loginsL WHERE is_deleted = 0 UNION ALL "
                             "SELECT origin, secFields, timePasswordChanged FROM loginsM WHERE is_overridden = 0", [&](void* row) {
                   rows.push_back({logins.Text(row, 0), logins.Text(row, 1), {}, logins.Int(row, 2)});
               }, error)) return job.CouldNotRead("passwords", error);
    } else {
        std::string text;
        const auto json = ReadWhole(job.source.folder / "logins.json", text) ? Json::parse(text, nullptr, false) : Json();
        if (!json.is_object()) return job.CouldNotRead("passwords", "logins.json is damaged");
        for (const auto& login : List(json, "logins"))
            rows.push_back({Text(login, "hostname"), Text(login, "encryptedUsername"), Text(login, "encryptedPassword"), Number(login, "timePasswordChanged")});
    }
    if (rows.empty()) return;
    NssKeys keys;
    const auto unlocked = OpenKeys(job, keys, error);
    if (unlocked == Unlocked::Cancelled)
        return job.Note(Count(rows.size(), "password", "passwords") + " from " + name + (rows.size() == 1 ? " was" : " were")
            + " not imported: " + (rows.size() == 1 ? "it needs " : "they need ") + name + "’s primary password.");
    if (unlocked == Unlocked::No) return job.CouldNotRead("passwords", error);
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.changed > b.changed; });
    LoginList list(job.out);
    size_t damaged = 0;
    for (const auto& row : rows) {
        std::optional<std::string> user, password;
        if (database) {
            if (auto fields = OpenFields(row.user, keys)) {
                user = Text(*fields, "u");
                password = Text(*fields, "p");
                if (auto field = fields->find("p"); field != fields->end() && field->is_string()) sync::Erase(field->get_ref<std::string&>());
            }
        } else {
            user = OpenLogin(row.user, keys);
            password = OpenLogin(row.password, keys);
        }
        if (user && password) list.Add(row.origin, std::move(*user), std::move(*password)); // chrome:// ones are Firefox's own.
        else ++damaged;
    }
    if (damaged)
        job.Note(Count(damaged, "password", "passwords") + " from " + name + (damaged == 1 ? " was" : " were")
            + " not imported: the saved data is damaged or in a newer format.");
}

void ReadCookies(Job& job)
{
    std::string error;
    ImportDatabase database(job.helpers.sqliteLibrary);
    if (!database.Open(job.source.folder / "cookies.sqlite", error)) return job.CouldNotRead("cookies", error);
    const bool same = database.HasColumn("moz_cookies", "sameSite");
    const auto now = std::time(nullptr);
    // Containers and partitioned cookies carry attributes of their origin.
    if (!database.Query("SELECT host, name, value, path, expiry, isSecure, isHttpOnly, " + std::string(same ? "sameSite" : "256")
                + " FROM moz_cookies WHERE originAttributes = ''", [&](void* row) {
                Cookie cookie;
                cookie.domain = database.Text(row, 0);
                cookie.name = database.Text(row, 1);
                cookie.value = database.Text(row, 2);
                cookie.path = database.Text(row, 3);
                cookie.expires = database.Int(row, 4);
                // Milliseconds in newer versions, seconds in older ones.
                if (cookie.expires > 100000000000) cookie.expires /= 1000;
                cookie.secure = database.Int(row, 5);
                cookie.httpOnly = database.Int(row, 6);
                // Older versions wrote 0 for a cookie that did not say.
                const auto site = database.Int(row, 7);
                cookie.sameSite = site == 1 ? "Lax" : site == 2 ? "Strict" : site == 0 && cookie.secure ? "None" : "";
                if (cookie.expires > now && !cookie.domain.empty() && IsUTF8(cookie.name) && IsUTF8(cookie.value)) job.out.cookies.push_back(std::move(cookie));
            }, error)) job.CouldNotRead("cookies", error);
}
}

std::optional<std::string> DecodeLz4(std::string_view block, size_t size)
{
    if (size > kMaxFile) return std::nullopt;
    std::string out;
    // A block grows 255 times at most: a header cannot claim more.
    out.reserve(std::min(size, block.size() * 255 + 16));
    size_t at = 0;
    const auto length = [&](size_t base, size_t& total) {
        total = base;
        if (base != 15) return true;
        unsigned char byte;
        do {
            if (at == block.size()) return false;
            byte = static_cast<unsigned char>(block[at++]);
            total += byte;
        } while (byte == 255);
        return true;
    };
    while (at < block.size()) {
        const auto token = static_cast<unsigned char>(block[at++]);
        size_t literals, match;
        if (!length(token >> 4, literals) || literals > block.size() - at || literals > size - out.size()) return std::nullopt;
        out.append(block.substr(at, literals));
        at += literals;
        if (at == block.size()) break; // The last sequence has no match.
        if (block.size() - at < 2) return std::nullopt;
        const size_t offset = static_cast<unsigned char>(block[at]) | static_cast<unsigned char>(block[at + 1]) << 8;
        at += 2;
        if (!length(token & 15, match)) return std::nullopt;
        match += 4;
        if (!offset || offset > out.size() || match > size - out.size()) return std::nullopt;
        for (size_t i = 0; i < match; ++i) out += out[out.size() - offset];
    }
    if (out.size() != size) return std::nullopt;
    return out;
}

std::optional<std::string> OpenMozLz4(std::string_view data)
{
    constexpr std::string_view magic("mozLz40\0", 8);
    if (!data.starts_with(magic) || data.size() < 12) return std::nullopt;
    size_t size = 0;
    for (size_t i = 4; i--;) size = size << 8 | static_cast<unsigned char>(data[8 + i]);
    return DecodeLz4(data.substr(12), size);
}

// search.json.mozlz4. The engines Firefox comes with are listed without their
// addresses, so the usual ones are known here.
EngineEntry ReadFirefoxEngine(const Source& source)
{
    std::string data;
    if (!ReadWhole(source.folder / "search.json.mozlz4", data)) return {};
    const auto text = OpenMozLz4(data);
    const auto json = text ? Json::parse(*text, nullptr, false) : Json();
    if (!json.is_object()) return {};
    const auto meta = json.value("metaData", Json());
    auto chosen = Text(meta, "defaultEngineId");
    if (chosen.empty()) chosen = Text(meta, "appDefaultEngineId");
    // Before Firefox 113 or so, by name.
    const auto named = chosen.empty() ? Text(meta, "current") : std::string();
    if (chosen.empty() && named.empty()) return {};
    for (const auto& engine : List(json, "engines")) {
        if (!engine.is_object()) continue;
        const auto id = Text(engine, "id"), name = Text(engine, "_name");
        if (chosen.empty() ? name != named : id != chosen) continue;
        EngineEntry found{name, {}, {}};
        for (const auto& url : List(engine, "_urls")) {
            const auto type = Text(url, "type");
            if (!type.empty() && type != "text/html") continue;
            // A search that is sent as a form has no address.
            if (const auto method = Text(url, "method"); !method.empty() && method != "GET") break;
            found.address = Text(url, "template");
            char joint = found.address.find('?') == std::string::npos ? '?' : '&';
            for (const auto& item : List(url, "params")) {
                const auto key = Text(item, "name"), value = Text(item, "value");
                if (key.empty() || found.address.empty()) continue;
                found.address += joint + key + "=" + value;
                joint = '&';
            }
            break;
        }
        found.address = PlainTemplate(found.address);
        if (!found.address.empty()) return found;
        // "google", "google@search.mozilla.orgdefault", "wikipedia-de".
        const auto kind = id.substr(0, id.find_first_of("@"));
        for (const auto& [prefix, known] : {std::pair{"google", "google"}, {"bing", "bing"}, {"ddg", "duckduckgo"}})
            if (kind == prefix || kind.starts_with(std::string(prefix) + "-")) found.known = known;
        if (kind == "ecosia") found.address = "https://www.ecosia.org/search?q=%s";
        else if (kind == "qwant") found.address = "https://www.qwant.com/?q=%s";
        else if (kind == "startpage") found.address = "https://www.startpage.com/sp/search?q=%s";
        else if (kind == "perplexity") found.address = "https://www.perplexity.ai/search?q=%s";
        return found;
    }
    return {};
}

bool ParseFirefoxSession(std::string_view data, std::vector<Window>& windows)
{
    const auto text = OpenMozLz4(data);
    const auto json = text ? Json::parse(*text, nullptr, false) : Json();
    if (!json.is_object()) return false;
    for (const auto& from : List(json, "windows")) {
        if (!from.is_object() || from.value("isPrivate", Json(false)) == Json(true)) continue;
        Window window;
        int64_t place = 0;
        for (const auto& tab : List(from, "tabs")) {
            ++place;
            const auto& entries = List(tab, "entries");
            if (entries.empty()) continue;
            const auto index = std::clamp<int64_t>(Number(tab, "index"), 1, int64_t(entries.size()));
            const auto& page = entries[size_t(index - 1)];
            const auto url = Text(page, "url");
            if (!WebPage(url)) continue;
            if (place == Number(from, "selected")) window.selected = window.tabs.size();
            window.tabs.push_back({url, Text(page, "title"), tab.value("pinned", Json(false)) == Json(true)});
        }
        if (!window.tabs.empty()) windows.push_back(std::move(window));
    }
    return true;
}

std::vector<fs::path> FirefoxSessions(const fs::path& profile)
{
    // One is written while Firefox runs, the other when it quits; the last
    // two are older copies.
    std::vector<fs::path> paths;
    std::error_code code;
    for (const char* name : {"sessionstore-backups/recovery.jsonlz4", "sessionstore.jsonlz4", "sessionstore-backups/recovery.baklz4", "sessionstore-backups/previous.jsonlz4"})
        if (fs::is_regular_file(profile / name, code)) paths.push_back(profile / name);
    if (paths.size() > 1 && paths[1].filename() == "sessionstore.jsonlz4" && FileTime(paths[1]) > FileTime(paths[0])) std::swap(paths[0], paths[1]);
    return paths;
}

void ReadFirefox(Job& job, uint32_t kinds)
{
    if (kinds & Passwords) ReadLogins(job);
    if ((kinds & Cookies) && !job.Cancelled()) ReadCookies(job);
    if (!(kinds & OpenTabs) || job.Cancelled()) return;
    if (job.source.zen) {
        auto sidebar = ReadZenSidebar(job.source, job.helpers.cancelled);
        if (job.Cancelled()) return;
        if (!sidebar)
            job.Note("The open tabs of Zen could not be read. Close it and import again.");
        else {
            job.out.windows = std::move(sidebar->windows);
            if (sidebar->recovered) job.Note("Zen's open tabs came from a backup. Some changes may be missing.");
            if (sidebar->skippedLocked) job.Note("Locked Zen spaces were left out of the open tabs.");
        }
        return;
    }
    bool read = false;
    for (const auto& path : FirefoxSessions(job.source.folder)) {
        std::string data;
        if (!ReadWhole(path, data) || !ParseFirefoxSession(data, job.out.windows)) continue;
        read = true;
        if (!job.out.windows.empty()) return;
    }
    if (!read) job.Note("The open tabs of " + job.source.browser + " could not be read. Close it and import again.");
}

// Falkon: a QDataStream of its windows.
namespace {
class Stream {
public:
    explicit Stream(std::string_view data) : fData(data) { }
    bool Skip(size_t size)
    {
        if (fData.size() < size) return false;
        fData.remove_prefix(size);
        return true;
    }
    bool Int(uint32_t& value)
    {
        if (fData.size() < 4) return false;
        value = 0;
        for (int i = 0; i < 4; ++i) value = value << 8 | static_cast<unsigned char>(fData[i]);
        return Skip(4);
    }
    bool Byte(unsigned char& value)
    {
        if (fData.empty()) return false;
        value = static_cast<unsigned char>(fData[0]);
        return Skip(1);
    }
    // QByteArray and QString: the size in bytes, or -1 for a null one.
    bool Bytes(std::string_view& value)
    {
        uint32_t size;
        if (!Int(size)) return false;
        if (size == 0xffffffff) size = 0;
        if (size > fData.size()) return false;
        value = fData.substr(0, size);
        return Skip(size);
    }
    // A tab's icon: 0, or 1 and a PNG, whose chunks say where it ends.
    bool SkipPixmap()
    {
        uint32_t there, length;
        if (!Int(there)) return false;
        if (!there) return true;
        if (!fData.starts_with("\x89PNG\r\n\x1a\n") || !Skip(8)) return false;
        for (;;) {
            if (!Int(length)) return false;
            const bool last = fData.starts_with("IEND");
            if (!Skip(4) || !Skip(size_t(length) + 4)) return false;
            if (last) return true;
        }
    }
    // QHash<QString, QVariant>, of the few types Falkon and its plugins use.
    bool SkipHash()
    {
        uint32_t count, type, number;
        std::string_view text;
        if (!Int(count)) return false;
        while (count--) {
            if (!Bytes(text) || !Int(type) || !Skip(1)) return false;
            if (type == 1) { if (!Skip(1)) return false; }                 // bool
            else if (type == 2 || type == 3) { if (!Skip(4)) return false; } // int
            else if (type >= 4 && type <= 6) { if (!Skip(8)) return false; } // 64 bits
            else if (type == 10 || type == 12) { if (!Bytes(text)) return false; }
            else if (type == 11) {
                if (!Int(number)) return false;
                while (number--) if (!Bytes(text)) return false;
            } else return false;
        }
        return true;
    }
private:
    std::string_view fData;
};
}

bool ParseFalkonSession(std::string_view data, std::vector<Window>& windows)
{
    Stream in(data);
    uint32_t version, count;
    if (!in.Int(version) || version < 3 || version > 4 || !in.Int(count)) return false;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t format, desktop, current, tabs, number;
        std::string_view bytes, title, url;
        if (!in.Int(format) || format != 2 || !in.Bytes(bytes) || !in.Bytes(bytes) || !in.Int(desktop) || !in.Int(current) || !in.Int(tabs)) return i > 0;
        Window window;
        for (uint32_t k = 0; k < tabs; ++k) {
            unsigned char pinned = 0;
            // Everything up to the last tab that could be read is kept.
            const bool read = in.Int(format) && format == 6 && in.Bytes(title) && in.Bytes(url) && in.SkipPixmap() && in.Bytes(bytes) && in.Byte(pinned);
            if (!read) {
                if (!window.tabs.empty()) windows.push_back(std::move(window));
                return !windows.empty();
            }
            if (WebPage(url)) {
                if (k == current) window.selected = window.tabs.size();
                window.tabs.push_back({std::string(url), FromUTF16(title, true), pinned != 0});
            }
            // Zoom, parent, children, the extensions' notes.
            bool rest = in.Int(number) && in.Int(number) && in.Int(number);
            for (uint32_t child = rest ? number : 0; rest && child--;) rest = in.Skip(4);
            if (!rest || !in.SkipHash()) {
                if (!window.tabs.empty()) windows.push_back(std::move(window));
                return !windows.empty();
            }
        }
        if (!window.tabs.empty()) windows.push_back(std::move(window));
        if (!in.SkipHash()) break;
    }
    return true;
}

void ReadFalkon(Job& job, uint32_t kinds)
{
    if (kinds & Passwords) {
        std::string error;
        ImportDatabase database(job.helpers.sqliteLibrary);
        if (!database.Open(job.source.folder / "browsedata.db", error)) job.CouldNotRead("passwords", error);
        else {
            // It keeps a host without http or https: the history knows.
            std::map<std::string, bool> plain;
            LoginList list(job.out);
            std::vector<std::array<std::string, 3>> rows;
            size_t sealed = 0;
            if (!database.Query("SELECT server, username, password FROM autofill ORDER BY last_used DESC, id DESC", [&](void* row) {
                    rows.push_back({database.Text(row, 0), database.Text(row, 1), database.Text(row, 2)});
                }, error)) job.CouldNotRead("passwords", error);
            if (database.HasTable("autofill_encrypted"))
                database.Query("SELECT COUNT(*) FROM autofill_encrypted", [&](void* row) { sealed = size_t(database.Int(row, 0)); }, error);
            database.Query("SELECT url FROM history", [&](void* row) {
                const auto url = database.Text(row, 0);
                const bool http = url.starts_with("http://");
                if (!http && !url.starts_with("https://")) return;
                const auto start = url.find("//") + 2;
                const auto [it, added] = plain.emplace(url.substr(start, url.find_first_of("/?#", start) - start), http);
                if (!added && !http) it->second = false;
            }, error);
            for (auto& [server, user, password] : rows) {
                const auto known = plain.find(server);
                list.Add((known != plain.end() && known->second ? "http://" : "https://") + server, std::move(user), std::move(password));
            }
            if (sealed)
                job.Note(Count(sealed, "password", "passwords") + " from Falkon" + (sealed == 1 ? " was" : " were")
                    + " not imported: Falkon’s master password protects " + (sealed == 1 ? "it. Export it" : "them. Export them")
                    + " in Falkon’s password manager.");
        }
    }
    if ((kinds & Cookies) && !job.Cancelled()) ReadChromiumCookies(job);
    if (!(kinds & OpenTabs) || job.Cancelled()) return;
    std::string data;
    if (!ReadWhole(job.source.folder / "session.dat", data) || !ParseFalkonSession(data, job.out.windows))
        job.Note("The open tabs of Falkon could not be read. Close it and import again.");
}
}
