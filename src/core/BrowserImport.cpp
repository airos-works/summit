#include "BrowserImportParts.h"
#include "ImportDatabase.h"
#include "Protocol.h"
#include "SyncVault.h"
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <set>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace summit::importing {
namespace fs = std::filesystem;
using Json = nlohmann::json;

const char* KindName(Kind kind)
{
    switch (kind) {
    case Passwords: return "Passwords";
    case Cookies: return "Cookies (stay signed in)";
    case OpenTabs: return "Open tabs";
    case BookmarksAndHistory: return "Bookmarks and history";
    }
    return "";
}

std::string Source::Label() const { return profile.empty() ? browser : browser + " — " + profile; }

Imported::~Imported()
{
    for (auto& login : logins) sync::Erase(login.password);
    for (auto& cookie : cookies) sync::Erase(cookie.value);
}

bool ReadWhole(const fs::path& path, std::string& data)
{
    std::error_code code;
    const auto size = fs::file_size(path, code);
    if (code || size > kMaxFile) return false;
    std::ifstream stream(path, std::ios::binary);
    data.assign(size_t(size), '\0');
    stream.read(data.data(), std::streamsize(size));
    // A running browser may just have made it shorter.
    data.resize(size_t(stream.gcount()));
    return stream.gcount() > 0 || size == 0;
}

bool IsUTF8(std::string_view text)
{
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        const size_t length = c < 0x80 ? 1 : c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
        if (!length || i + length > text.size()) return false;
        for (size_t k = 1; k < length; ++k)
            if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) return false;
        if (length > 2) {
            const auto second = static_cast<unsigned char>(text[i + 1]);
            if ((c == 0xE0 && second < 0xA0) || (c == 0xED && second >= 0xA0) || (c == 0xF0 && second < 0x90) || (c == 0xF4 && second >= 0x90))
                return false;
        }
        i += length;
    }
    return true;
}

std::string FromUTF16(std::string_view bytes, bool bigEndian)
{
    const auto unit = [&](size_t i) {
        const uint32_t a = static_cast<unsigned char>(bytes[i]), b = static_cast<unsigned char>(bytes[i + 1]);
        return bigEndian ? a << 8 | b : b << 8 | a;
    };
    std::string text;
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        uint32_t code = unit(i);
        if (code >= 0xD800 && code < 0xDC00 && i + 3 < bytes.size() && unit(i + 2) >= 0xDC00 && unit(i + 2) < 0xE000) {
            code = 0x10000 + ((code - 0xD800) << 10) + (unit(i + 2) - 0xDC00);
            i += 2;
        } else if (code >= 0xD800 && code < 0xE000) code = 0xFFFD;
        if (code < 0x80) text += char(code);
        else if (code < 0x800) { text += char(0xC0 | code >> 6); text += char(0x80 | (code & 63)); }
        else if (code < 0x10000) { text += char(0xE0 | code >> 12); text += char(0x80 | (code >> 6 & 63)); text += char(0x80 | (code & 63)); }
        else { text += char(0xF0 | code >> 18); text += char(0x80 | (code >> 12 & 63)); text += char(0x80 | (code >> 6 & 63)); text += char(0x80 | (code & 63)); }
    }
    return text;
}

bool WebPage(std::string_view url) { return url.size() <= 32768 && IsUTF8(url) && !ProtocolOrigin(url).empty(); }

std::string Count(size_t count, const char* one, const char* many) { return std::to_string(count) + " " + (count == 1 ? one : many); }

namespace {
const unsigned char* Bytes(std::string_view text) { return reinterpret_cast<const unsigned char*>(text.data()); }
unsigned char* Bytes(std::string& text) { return reinterpret_cast<unsigned char*>(text.data()); }
using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
}

std::string DeriveKey(bool sha256, std::string_view password, std::string_view salt, int rounds, size_t size)
{
    std::string key(size, '\0');
    if (PKCS5_PBKDF2_HMAC(password.data(), int(password.size()), Bytes(salt), int(salt.size()), rounds, sha256 ? EVP_sha256() : EVP_sha1(),
            int(size), Bytes(key)) != 1) key.clear();
    return key;
}

std::string Sha1(std::string_view data)
{
    std::string hash(SHA_DIGEST_LENGTH, '\0');
    SHA1(Bytes(data), data.size(), Bytes(hash));
    return hash;
}

std::string Sha256(std::string_view data)
{
    std::string hash(SHA256_DIGEST_LENGTH, '\0');
    SHA256(Bytes(data), data.size(), Bytes(hash));
    return hash;
}

std::string Sha384(std::string_view data)
{
    std::string hash(SHA384_DIGEST_LENGTH, '\0');
    SHA384(Bytes(data), data.size(), Bytes(hash));
    return hash;
}

std::string HmacSha1(std::string_view key, std::string_view data)
{
    std::string hash(SHA_DIGEST_LENGTH, '\0');
    unsigned size = 0;
    HMAC(EVP_sha1(), key.data(), int(key.size()), Bytes(data), data.size(), Bytes(hash), &size);
    return hash;
}

std::optional<std::string> OpenCbc(Block block, std::string_view key, std::string_view iv, std::string_view data)
{
    const auto* kind = block == Block::AES128 ? EVP_aes_128_cbc() : block == Block::AES256 ? EVP_aes_256_cbc() : EVP_des_ede3_cbc();
    const size_t size = block == Block::TripleDES ? 8 : 16;
    if (key.size() != size_t(EVP_CIPHER_key_length(kind)) || iv.size() != size || data.empty() || data.size() % size || data.size() > kMaxFile)
        return std::nullopt;
    Cipher context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    std::string clear(data.size() + size, '\0');
    int written = 0, last = 0;
    if (!context || EVP_DecryptInit_ex(context.get(), kind, nullptr, Bytes(key), Bytes(iv)) != 1
        || EVP_DecryptUpdate(context.get(), Bytes(clear), &written, Bytes(data), int(data.size())) != 1
        || EVP_DecryptFinal_ex(context.get(), Bytes(clear) + written, &last) != 1) {
        sync::Erase(clear);
        return std::nullopt;
    }
    clear.resize(size_t(written + last));
    return clear;
}

std::optional<std::string> OpenGcm(std::string_view key, std::string_view nonce, std::string_view data, std::string_view header)
{
    if (key.size() != 32 || nonce.size() != 12 || data.size() < 16 || data.size() > kMaxFile) return std::nullopt;
    auto tag = std::string(data.substr(data.size() - 16));
    data.remove_suffix(16);
    Cipher context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    std::string clear(data.size() + 16, '\0');
    int ignored = 0, written = 0, last = 0;
    if (!context || EVP_DecryptInit_ex(context.get(), EVP_aes_256_gcm(), nullptr, Bytes(key), Bytes(nonce)) != 1
        || (!header.empty() && EVP_DecryptUpdate(context.get(), nullptr, &ignored, Bytes(header), int(header.size())) != 1)
        || EVP_DecryptUpdate(context.get(), Bytes(clear), &written, Bytes(data), int(data.size())) != 1
        || EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_GCM_SET_TAG, 16, tag.data()) != 1
        || EVP_DecryptFinal_ex(context.get(), Bytes(clear) + written, &last) != 1) {
        sync::Erase(clear);
        return std::nullopt;
    }
    clear.resize(size_t(written + last));
    return clear;
}

bool LoginList::Add(std::string_view url, std::string user, std::string password)
{
    auto origin = ProtocolOrigin(url);
    // What the password stores and Sync accept.
    if (origin.empty() || user.size() > 4096 || password.size() > 65536 || !IsUTF8(user) || !IsUTF8(password)
        || user.find('\0') != user.npos || password.find('\0') != password.npos) {
        sync::Erase(password);
        return false;
    }
    if (password.empty()) return true; // "Never save here", or a sign-in through another site.
    if (fKnown.emplace(std::pair(origin, user), true).second)
        fInto.logins.push_back({std::move(origin), std::move(user), std::move(password)});
    else sync::Erase(password);
    return true;
}

void Job::CouldNotRead(const char* what, const std::string& error)
{
    Note(source.browser + "’s " + what + " could not be read: " + error + (error.empty() || error.back() != '.' ? "." : "")
        + (error.starts_with("SQLite (") ? "" : " Close " + source.browser + " and try again."));
}

// Where browsers keep their profiles.
namespace {
struct Browser {
    const char* name;
    Family family;
    const char* place;     // in ~/.config, or in ~ when it starts with a dot
    const char* onWindows; // in %LOCALAPPDATA%; Firefox's family in %APPDATA%
    const char* flatpak;
    const char* snap;
    const char* application; // for the keyring
    const char* product;
};
constexpr Family C = Family::Chromium, F = Family::Firefox;
constexpr Browser kBrowsers[] = {
    {"Google Chrome", C, "google-chrome", "Google/Chrome/User Data", "com.google.Chrome", "", "chrome", "Chrome"},
    {"Google Chrome Beta", C, "google-chrome-beta", "Google/Chrome Beta/User Data", "", "", "chrome", "Chrome"},
    {"Google Chrome Dev", C, "google-chrome-unstable", "Google/Chrome Dev/User Data", "com.google.ChromeDev", "", "chrome", "Chrome"},
    {"Google Chrome Canary", C, "google-chrome-canary", "Google/Chrome SxS/User Data", "", "", "chrome", "Chrome"},
    {"Chromium", C, "chromium", "Chromium/User Data", "org.chromium.Chromium", "chromium", "chromium", "Chromium"},
    {"Ungoogled Chromium", C, "chromium", "", "io.github.ungoogled_software.ungoogled_chromium", "", "chromium", "Chromium"},
    {"Brave", C, "BraveSoftware/Brave-Browser", "BraveSoftware/Brave-Browser/User Data", "com.brave.Browser", "brave", "brave", "Brave"},
    {"Brave Beta", C, "BraveSoftware/Brave-Browser-Beta", "BraveSoftware/Brave-Browser-Beta/User Data", "", "", "brave", "Brave"},
    {"Brave Nightly", C, "BraveSoftware/Brave-Browser-Nightly", "BraveSoftware/Brave-Browser-Nightly/User Data", "", "", "brave", "Brave"},
    {"Microsoft Edge", C, "microsoft-edge", "Microsoft/Edge/User Data", "com.microsoft.Edge", "", "microsoft-edge", "Microsoft Edge"},
    {"Microsoft Edge Beta", C, "microsoft-edge-beta", "Microsoft/Edge Beta/User Data", "", "", "microsoft-edge", "Microsoft Edge"},
    {"Microsoft Edge Dev", C, "microsoft-edge-dev", "Microsoft/Edge Dev/User Data", "", "", "microsoft-edge", "Microsoft Edge"},
    {"Vivaldi", C, "vivaldi", "Vivaldi/User Data", "com.vivaldi.Vivaldi", "vivaldi", "vivaldi", "Vivaldi"},
    {"Vivaldi Snapshot", C, "vivaldi-snapshot", "", "", "", "vivaldi", "Vivaldi"},
    // Opera's profile is the folder itself; Windows keeps it in %APPDATA%.
    {"Opera", C, "opera", "Opera Software/Opera Stable", "com.opera.Opera", "opera", "opera", "Opera"},
    {"Opera GX", C, "opera-gx", "Opera Software/Opera GX Stable", "", "", "opera", "Opera"},
    {"Helium", C, "net.imput.helium", "imput/Helium/User Data", "", "", "chromium", "Chromium"},
    // The folder's name goes on with the publisher's id.
    {"Arc", C, "", "Packages/TheBrowserCompany.Arc*/LocalCache/Local/Arc/User Data", "", "", "", "Arc"},
    {"Firefox", F, ".mozilla/firefox", "Mozilla/Firefox", "org.mozilla.firefox", "firefox", "", ""},
    // Firefox 147 and later follow XDG for new profiles.
    {"Firefox", F, "mozilla/firefox", "", "org.mozilla.firefox", "", "", ""},
    {"LibreWolf", F, ".librewolf", "librewolf", "io.gitlab.librewolf-community", "", "", ""},
    {"LibreWolf", F, "librewolf/librewolf", "", "io.gitlab.librewolf-community", "", "", ""},
    {"Zen", F, ".zen", "zen", "app.zen_browser.zen", "", "", ""},
    {"Zen", F, "zen", "", "app.zen_browser.zen", "", "", ""},
    {"Floorp", F, ".floorp", "Floorp", "one.ablaze.floorp", "", "", ""},
    {"Waterfox", F, ".waterfox", "Waterfox", "net.waterfox.waterfox", "", "", ""},
    {"Falkon", Family::Falkon, "falkon", "falkon", "org.kde.falkon", "", "", ""},
};

fs::path Native(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

bool Mine(const fs::path& folder)
{
#ifdef _WIN32
    std::error_code code;
    return fs::is_directory(folder, code);
#else
    // Another account's profile stays closed, also to a root shell.
    struct stat info;
    return stat(folder.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == geteuid();
#endif
}

bool Has(const fs::path& folder, const char* name)
{
    std::error_code code;
    return fs::is_regular_file(folder / name, code);
}

std::string Text(const Json& object, const char* name)
{
    if (!object.is_object()) return {};
    const auto it = object.find(name);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

void AddChromium(const Browser& browser, const fs::path& root, std::vector<Source>& found)
{
    std::string text;
    Json state = ReadWhole(root / "Local State", text) ? Json::parse(text, nullptr, false) : Json();
    Json info, profiles = state.is_object() && state.contains("profile") ? state["profile"] : Json();
    if (profiles.is_object() && profiles.contains("info_cache") && profiles["info_cache"].is_object()) info = profiles["info_cache"];
    std::set<std::string> names;
    std::error_code code;
    for (auto entry = fs::directory_iterator(root, code); !code && entry != fs::directory_iterator(); entry.increment(code)) {
        const auto name = PathText(entry->path().filename());
        if (name == "Default" || name.starts_with("Profile ") || (info.is_object() && info.contains(name))) names.insert(name);
    }
    names.insert(""); // Opera's, in the root itself
    const auto last = Text(profiles, "last_used");
    const size_t first = found.size();
    for (const auto& name : names) {
        const auto folder = name.empty() ? root : root / Native(name);
        Source source{browser.name, name, Family::Chromium, 0, name == (last.empty() ? "Default" : last), folder, root, {}, browser.application, browser.product};
        if (!Mine(folder)) continue;
        if (Has(folder, "Login Data") || Has(folder, "Login Data For Account")) source.kinds |= Passwords;
        if (Has(folder, "Network/Cookies") || Has(folder, "Cookies")) source.kinds |= Cookies;
        bool encrypted = false;
        if (!ChromiumSessions(folder, &encrypted).empty() || encrypted) source.kinds |= OpenTabs;
        if (Has(folder, "Bookmarks")) source.bookmarks = folder / "Bookmarks";
        else if (Has(folder, "History")) source.bookmarks = folder / "History";
        if (std::string_view(browser.name) == "Arc" && !name.empty() && Has(root.parent_path(), "StorableSidebar.json")) {
            source.sidebar = root.parent_path() / "StorableSidebar.json";
            source.kinds |= BookmarksAndHistory | OpenTabs;
        }
        if (!source.bookmarks.empty()) source.kinds |= BookmarksAndHistory;
        if (!source.kinds || !(Has(folder, "Preferences") || (source.kinds & (Passwords | BookmarksAndHistory)))) continue;
        if (info.is_object() && info.contains(name))
            if (auto shown = Text(info[name], "name"); !shown.empty()) source.profile = std::move(shown);
        found.push_back(std::move(source));
    }
    if (found.size() == first + 1) found.back().profile.clear();
}

void AddFirefox(const Browser& browser, const fs::path& root, std::vector<Source>& found)
{
    std::string ini;
    if (!ReadWhole(root / "profiles.ini", ini)) return;
    struct Entry { std::string name, path; bool relative = true, standard = false; };
    std::vector<Entry> entries;
    std::set<std::string> installs; // what each installed copy opens
    bool profile = false, install = false;
    for (size_t start = 0; start < ini.size();) {
        auto end = ini.find('\n', start);
        if (end == ini.npos) end = ini.size();
        auto line = std::string_view(ini).substr(start, end - start);
        start = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (line.starts_with('[')) {
            profile = line.starts_with("[Profile");
            install = line.starts_with("[Install");
            if (profile) entries.emplace_back();
            continue;
        }
        const auto equals = line.find('=');
        if (equals == line.npos) continue;
        const auto key = line.substr(0, equals), value = line.substr(equals + 1);
        if (install && key == "Default") installs.emplace(value);
        if (!profile) continue;
        if (key == "Name") entries.back().name = value;
        else if (key == "Path") entries.back().path = value;
        else if (key == "IsRelative") entries.back().relative = value != "0";
        else if (key == "Default") entries.back().standard = value == "1";
    }
    const size_t first = found.size();
    for (auto& entry : entries) {
        if (entry.path.empty() || entry.path.find('\0') != entry.path.npos) continue;
        const auto folder = entry.relative ? root / Native(entry.path) : Native(entry.path);
        if (!Mine(folder)) continue;
        Source source{browser.name, IsUTF8(entry.name) ? entry.name : "", Family::Firefox, 0,
            installs.empty() ? entry.standard : installs.contains(entry.path), folder, root, {}, {}, {}};
        if (Has(folder, "key4.db") && (Has(folder, "logins.json") || Has(folder, "logins.db"))) source.kinds |= Passwords;
        if (Has(folder, "cookies.sqlite")) source.kinds |= Cookies;
        source.zen = std::string_view(browser.name) == "Zen";
        if ((source.zen && !ZenSessions(folder).empty()) || !FirefoxSessions(folder).empty()) {
            source.kinds |= OpenTabs;
            if (source.zen) source.kinds |= BookmarksAndHistory;
        }
        if (Has(folder, "places.sqlite")) {
            source.bookmarks = folder / "places.sqlite";
            source.kinds |= BookmarksAndHistory;
        }
        if (source.kinds) found.push_back(std::move(source));
    }
    if (found.size() == first + 1) found.back().profile.clear();
}

void AddFalkon(const Browser& browser, const fs::path& root, std::vector<Source>& found)
{
    std::string ini, start = "default";
    if (ReadWhole(root / "profiles" / "profiles.ini", ini))
        if (const auto at = ini.find("startProfile="); at != ini.npos) {
            start = ini.substr(at + 13, ini.find_first_of("\r\n", at) - at - 13);
            std::erase(start, '"');
        }
    std::set<std::string> names;
    std::error_code code;
    for (auto entry = fs::directory_iterator(root / "profiles", code); !code && entry != fs::directory_iterator(); entry.increment(code))
        names.insert(PathText(entry->path().filename()));
    const size_t first = found.size();
    for (const auto& name : names) {
        const auto folder = root / "profiles" / Native(name);
        if (!Mine(folder)) continue;
        Source source{browser.name, name, Family::Falkon, 0, name == start, folder, root, {}, {}, {}};
        if (Has(folder, "browsedata.db")) source.kinds |= Passwords;
        if (Has(folder, "Cookies") || Has(folder, "Network/Cookies")) source.kinds |= Cookies;
        if (Has(folder, "session.dat")) source.kinds |= OpenTabs;
        if (Has(folder, "bookmarks.json")) {
            source.bookmarks = folder / "bookmarks.json";
            source.kinds |= BookmarksAndHistory;
        }
        if (source.kinds) found.push_back(std::move(source));
    }
    if (found.size() == first + 1) found.back().profile.clear();
}
}

Folders Folders::Here()
{
    Folders folders;
#ifdef _WIN32
    const auto get = [](const wchar_t* name) {
        const wchar_t* value = _wgetenv(name);
        return value ? fs::path(value) : fs::path();
    };
    folders.local = get(L"LOCALAPPDATA");
    folders.roaming = get(L"APPDATA");
#else
    const auto get = [](const char* name) {
        const char* value = std::getenv(name);
        return value && *value == '/' ? fs::path(value) : fs::path();
    };
    folders.home = get("HOME");
#ifdef __HAIKU__
    if (!folders.home.empty()) folders.settings = folders.home / "config/settings";
    folders.home.clear();
#else
    folders.config = get("XDG_CONFIG_HOME");
    folders.data = get("XDG_DATA_HOME");
    if (folders.config.empty() && !folders.home.empty()) folders.config = folders.home / ".config";
#endif
#endif
    return folders;
}

std::vector<Source> FindSources(const Folders& folders)
{
    std::vector<Source> found;
    std::set<fs::path> seen;
    const auto add = [&](const Browser& browser, const fs::path& root, const char* kind) {
        std::error_code code;
        const auto real = fs::canonical(root, code);
        // Snap's "current" is a link, and two entries can share a folder.
        if (code || !Mine(root) || !seen.insert(real).second) return;
        const size_t first = found.size();
        if (browser.family == Family::Chromium) AddChromium(browser, root, found);
        else if (browser.family == Family::Firefox) AddFirefox(browser, root, found);
        else AddFalkon(browser, root, found);
        if (*kind) for (size_t i = first; i < found.size(); ++i) found[i].browser += std::string(" (") + kind + ")";
    };
    for (const auto& browser : kBrowsers) {
        const std::string_view place = browser.place;
        const bool dotted = place.starts_with('.');
        const auto leaf = fs::path(place).filename();
        if (!folders.config.empty() && !dotted && !place.empty()) add(browser, folders.config / place, "");
        if (!folders.home.empty()) {
            if (dotted) add(browser, folders.home / place, "");
            if (*browser.flatpak) {
                const auto app = folders.home / ".var/app" / browser.flatpak;
                add(browser, dotted ? app / place : app / "config" / place, "Flatpak");
            }
            if (*browser.snap) {
                const auto snap = folders.home / "snap" / browser.snap;
                const auto inside = dotted ? fs::path(place) : fs::path(".config") / place;
                if (!dotted) add(browser, snap / "common" / leaf, "Snap");
                add(browser, snap / "common" / inside, "Snap");
                add(browser, snap / "current" / inside, "Snap");
            }
        }
        if (*browser.onWindows) {
            const bool roams = browser.family == Family::Firefox || std::string_view(browser.name).starts_with("Opera");
            const auto& base = roams ? folders.roaming : folders.local;
            if (base.empty()) continue;
            const std::string_view inside = browser.onWindows;
            const auto star = inside.find('*');
            if (star == inside.npos) {
                add(browser, base / inside, "");
                continue;
            }
            const auto slash = inside.rfind('/', star);
            std::error_code code;
            for (auto entry = fs::directory_iterator(base / inside.substr(0, slash), code); !code && entry != fs::directory_iterator(); entry.increment(code))
                if (PathText(entry->path().filename()).starts_with(inside.substr(slash + 1, star - slash - 1)))
                    add(browser, entry->path() / inside.substr(star + 2), "");
        }
    }
    if (!folders.settings.empty()) {
        // Firefox's ports for air/OS and Haiku: settings/Mozilla/<its name>.
        std::error_code code;
        std::set<fs::path> ports;
        for (auto entry = fs::directory_iterator(folders.settings / "Mozilla", code); !code && entry != fs::directory_iterator(); entry.increment(code))
            ports.insert(entry->path());
        for (const auto& port : ports) {
            auto name = PathText(port.filename());
            if (name == "firefox") name = "Firefox";
            add({name.c_str(), F, "", "", "", "", "", ""}, port, "");
        }
        for (const auto& [name, place] : {std::pair{"LibreWolf", "librewolf"}, {"Floorp", "Floorp"}, {"Floorp", "floorp"},
                 {"Waterfox", "Waterfox"}, {"Waterfox", "waterfox"}})
            add({name, F, "", "", "", "", "", ""}, folders.settings / place, "");
        add({"Falkon", Family::Falkon, "", "", "", "", "", ""}, folders.settings / "falkon", "");
    }
    // Ardia keeps one session for all its spaces. Only check file names
    // here, since the user has not chosen a browser or any data yet.
    const auto ardia = [&](const fs::path& folder) {
        if (!Mine(folder)) return;
        Source source;
        source.browser = "Ardia";
        source.profile = "All spaces";
        source.family = Family::Ardia;
        source.folder = folder;
        if (Has(folder, "session.db") || Has(folder, "session.json")) source.kinds |= OpenTabs;
        if (Has(folder, "bookmarks-cache.json")) {
            source.bookmarks = folder / "bookmarks-cache.json";
            source.kinds |= BookmarksAndHistory;
        }
        if (source.kinds) found.push_back(std::move(source));
    };
    if (!folders.data.empty()) ardia(folders.data / "ardia-gpui");
    else if (!folders.home.empty()) ardia(folders.home / ".local/share/ardia-gpui");
    if (!folders.local.empty()) ardia(folders.local / "Ardia");
    // Two rows must not read the same.
    std::set<std::string> labels;
    for (auto& source : found) {
        if (labels.insert(source.Label()).second) continue;
        source.profile += (source.profile.empty() ? "" : ", ") + PathText(source.folder.filename());
        labels.insert(source.Label());
    }
    return found;
}

Imported Read(const Source& source, uint32_t kinds, const Helpers& helpers)
{
    Imported out;
    Job job{source, helpers, out};
    kinds &= source.kinds;
    if (!Mine(source.folder)) {
        job.Note(source.Label() + " is no longer there, or belongs to another user.");
        return out;
    }
    if (source.family == Family::Chromium) ReadChromium(job, kinds);
    else if (source.family == Family::Firefox) ReadFirefox(job, kinds);
    else if (source.family == Family::Falkon) ReadFalkon(job, kinds);
    else if (source.family == Family::Ardia && (kinds & OpenTabs)) ReadArdiaTabs(job);
    size_t tabs = 0;
    for (auto& window : out.windows) {
        if (tabs + window.tabs.size() > kMaxTabs) window.tabs.resize(kMaxTabs - tabs);
        tabs += window.tabs.size();
        if (window.selected >= window.tabs.size()) window.selected = 0;
    }
    std::erase_if(out.windows, [](const auto& window) { return window.tabs.empty(); });
    return out;
}
}
