#include "BrowserImportParts.h"
#include "ImportDatabase.h"
#include "LinkPrivacy.h"
#include "SyncVault.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <ctime>
#include <tuple>

// Chromium's formats, as its sources define them: components/os_crypt (how
// values are encrypted), the Login Data and Cookies databases, and
// components/sessions (the SNSS session files).
namespace summit::importing {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;

int64_t Unix(int64_t chromium) { return chromium / 1000000 - kWindowsEpoch; }

// Why a value could not be opened.
enum Closed { Damaged, NoKeyring, NoWindowsKey, AppBound, Reasons };

// The keys of one browser. Each is made when a value first needs it, and
// erased with this object.
class Keys {
public:
    explicit Keys(Job& job) : fJob(job) { }
    ~Keys()
    {
        for (auto* list : {&fFixed, &fKeyring}) for (auto& key : *list) sync::Erase(key);
        sync::Erase(fWindows);
    }

    // `good` tells a right key from a wrong one, which can pass the
    // padding check by chance.
    template<typename Good> std::optional<std::string> Open(std::string_view sealed, const Good& good, Closed& why)
    {
        why = Damaged;
        const auto accept = [&](std::optional<std::string> clear) {
            if (clear && !good(*clear)) {
                sync::Erase(*clear);
                clear.reset();
            }
            return clear;
        };
        static constexpr std::string_view blob("\x01\x00\x00\x00\xd0\x8c\x9d\xdf", 8);
        if (sealed.starts_with(blob)) { // Before Chrome 80, Windows sealed each value.
            std::string clear;
            if (fJob.helpers.unprotect && fJob.helpers.unprotect(sealed, clear)) return accept(std::move(clear));
            why = NoWindowsKey;
            return std::nullopt;
        }
        // Only the browser itself can open these. That is its choice, and
        // Summit leaves it at that.
        if (sealed.starts_with("v20")) { why = AppBound; return std::nullopt; }
        // The key comes from the sandbox's portal and is the browser's own.
        if (sealed.starts_with("v12")) { why = AppBound; return std::nullopt; }
        const bool ten = sealed.starts_with("v10");
        if (!ten && !sealed.starts_with("v11")) return std::nullopt;
        const auto data = sealed.substr(3);
        if (ten && SealedByWindows()) {
            if (fWindows.empty()) { why = NoWindowsKey; return std::nullopt; }
            return data.size() < 28 ? std::nullopt : accept(OpenGcm(fWindows, data.substr(0, 12), data.substr(12)));
        }
        if (!ten) AskKeyring();
        if (fFixed.empty()) for (const char* word : {"peanuts", ""}) fFixed.push_back(DeriveKey(false, word, "saltysalt", 1, 16));
        for (const auto* list : {ten ? &fFixed : &fKeyring, ten ? &fKeyring : &fFixed})
            for (const auto& key : *list)
                if (auto clear = accept(OpenCbc(Block::AES128, key, std::string(16, ' '), data))) return clear;
        if (!ten) why = NoKeyring;
        return std::nullopt;
    }

private:
    bool SealedByWindows()
    {
        if (fState) return *fState;
        fState = false;
        std::string text;
        if (!ReadWhole(fJob.source.root / "Local State", text)) return false;
        const auto json = Json::parse(text, nullptr, false);
        const auto crypt = json.is_object() ? json.find("os_crypt") : json.end();
        if (!json.is_object() || crypt == json.end() || !crypt->is_object() || !crypt->contains("encrypted_key") || !(*crypt)["encrypted_key"].is_string())
            return false;
        fState = true;
        const auto sealed = linkprivacy::Base64Decode((*crypt)["encrypted_key"].get_ref<const std::string&>());
        if (sealed && sealed->starts_with("DPAPI") && fJob.helpers.unprotect
            && (!fJob.helpers.unprotect(std::string_view(*sealed).substr(5), fWindows) || fWindows.size() != 32)) sync::Erase(fWindows);
        return true;
    }

    void AskKeyring()
    {
        if (fAsked) return;
        fAsked = true;
        if (!fJob.helpers.keyring) return;
        for (auto& secret : fJob.helpers.keyring(fJob.source.application, fJob.source.product)) {
            fKeyring.push_back(DeriveKey(false, secret, "saltysalt", 1, 16));
            sync::Erase(secret);
        }
    }

    Job& fJob;
    std::vector<std::string> fFixed, fKeyring;
    std::string fWindows;
    std::optional<bool> fState;
    bool fAsked = false;
};

struct Refused {
    size_t count[Reasons] = {};
    void Report(Job& job, const char* one, const char* many, bool passwords) const
    {
        const auto& name = job.source.browser;
        const auto open = [&](size_t n) { return Count(n, one, many) + " from " + name + (n == 1 ? " was not imported: " : " were not imported: "); };
        const auto them = [](size_t n) { return std::string(n == 1 ? "it" : "them"); };
        const auto their = [](size_t n) { return std::string(n == 1 ? "its" : "their"); };
        if (const auto n = count[AppBound])
            job.Note(open(n) + name + " locks " + them(n) + " so that only " + name + " can open " + them(n) + "."
                + (passwords ? " To bring " + them(n) + ", export the passwords to a CSV file in " + name + "’s settings, then import that file in Summit."
                             : std::string(" You will need to sign in to ") + (n == 1 ? "that site" : "those sites") + " again."));
        if (const auto n = count[NoKeyring])
            job.Note(open(n) + "the desktop’s keyring did not give " + their(n) + " key. Unlock the keyring and import again.");
        if (const auto n = count[NoWindowsKey])
            job.Note(open(n) + "Windows could not unlock " + their(n) + " key. Only the user who saved " + them(n) + ", on the same PC, can.");
        if (const auto n = count[Damaged]) job.Note(open(n) + "the saved data is damaged or in a newer format.");
    }
};

void ReadLogins(Job& job, Keys& keys)
{
    LoginList list(job.out);
    Refused refused;
    // Those saved on this device, then those of the signed-in account.
    for (const char* name : {"Login Data", "Login Data For Account"}) {
        std::error_code code;
        const auto path = job.source.folder / name;
        if (!fs::is_regular_file(path, code)) continue;
        std::string error;
        ImportDatabase database(job.helpers.sqliteLibrary);
        if (!database.Open(path, error)) { job.CouldNotRead("passwords", error); continue; }
        // The newest password of an account first: LoginList keeps that one.
        const std::string order = database.HasColumn("logins", "date_password_modified") ? "MAX(date_password_modified, date_created)" : "date_created";
        if (!database.Query("SELECT origin_url, username_value, password_value FROM logins WHERE blacklisted_by_user = 0 AND scheme < 3 ORDER BY "
                    + order + " DESC", [&](void* row) {
                    if (job.Cancelled()) return;
                    const auto sealed = database.Text(row, 2);
                    if (sealed.empty()) return; // Signs in through another site.
                    Closed why;
                    if (auto clear = keys.Open(sealed, IsUTF8, why)) list.Add(database.Text(row, 0), database.Text(row, 1), std::move(*clear));
                    else ++refused.count[why];
                }, error)) job.CouldNotRead("passwords", error);
    }
    refused.Report(job, "password", "passwords", true);
}

void ReadCookies(Job& job, Keys& keys)
{
    std::error_code code;
    auto path = job.source.folder / "Network/Cookies";
    if (!fs::is_regular_file(path, code)) path = job.source.folder / "Cookies";
    std::string error;
    ImportDatabase database(job.helpers.sqliteLibrary);
    // On Windows a running Chromium keeps this file to itself.
    if (!database.Open(path, error)) return job.CouldNotRead("cookies", error);
    int64_t version = 0;
    database.Query("SELECT value FROM meta WHERE key = 'version'", [&](void* row) { version = database.Int(row, 0); }, error);
    const bool partitions = database.HasColumn("cookies", "top_frame_site_key");
    Refused refused;
    const auto now = std::time(nullptr);
    if (!database.Query("SELECT host_key, name, value, encrypted_value, path, expires_utc, is_secure, is_httponly, has_expires, samesite FROM cookies"
                + std::string(partitions ? " WHERE top_frame_site_key = ''" : ""), [&](void* row) {
                if (job.Cancelled()) return;
                Cookie cookie;
                cookie.domain = database.Text(row, 0);
                cookie.name = database.Text(row, 1);
                cookie.value = database.Text(row, 2);
                cookie.path = database.Text(row, 4);
                cookie.secure = database.Int(row, 6);
                cookie.httpOnly = database.Int(row, 7);
                if (database.Int(row, 8)) {
                    cookie.expires = Unix(database.Int(row, 5));
                    if (cookie.expires <= now) return;
                }
                const auto same = database.Int(row, 9);
                cookie.sameSite = same == 0 ? "None" : same == 1 ? "Lax" : same == 2 ? "Strict" : "";
                if (const auto sealed = database.Text(row, 3); !sealed.empty()) {
                    // Since version 24 the value follows its host's hash, so
                    // it cannot be moved to another host.
                    const auto prefix = version >= 24 ? Sha256(cookie.domain) : std::string();
                    Closed why;
                    auto clear = keys.Open(sealed, [&](const std::string& text) { return text.starts_with(prefix) && IsUTF8(std::string_view(text).substr(prefix.size())); }, why);
                    if (!clear) { ++refused.count[why]; return; }
                    cookie.value = clear->substr(prefix.size());
                    sync::Erase(*clear);
                }
                if (!cookie.domain.empty() && IsUTF8(cookie.name) && IsUTF8(cookie.value)) job.out.cookies.push_back(std::move(cookie));
            }, error)) job.CouldNotRead("cookies", error);
    refused.Report(job, "cookie", "cookies", false);
}

// Session files: a list of commands that rebuild the windows.
class Numbers {
public:
    explicit Numbers(std::string_view data) : fData(data) { }
    bool Take(size_t size, std::string_view& bytes)
    {
        if (fData.size() < size) return false;
        bytes = fData.substr(0, size);
        fData.remove_prefix(size);
        return true;
    }
    template<typename T> bool Get(T& value)
    {
        std::string_view bytes;
        if (!Take(sizeof(T), bytes)) return false;
        uint64_t number = 0;
        for (size_t i = sizeof(T); i--;) number = number << 8 | static_cast<unsigned char>(bytes[i]);
        value = static_cast<T>(number);
        return true;
    }
    // In a base::Pickle: a length, then the data up to the next multiple of 4.
    bool String(std::string_view& text, size_t unit)
    {
        int32_t length;
        std::string_view padding;
        if (!Get(length) || length < 0 || size_t(length) > fData.size() / unit || !Take(size_t(length) * unit, text)) return false;
        return Take(std::min(fData.size(), (4 - text.size() % 4) % 4), padding);
    }
private:
    std::string_view fData;
};

struct Navigation { int32_t index; std::string url, title; };
struct TabState {
    int32_t window = 0, place = 0, current = 0;
    bool pinned = false;
    std::vector<Navigation> pages; // by index
    std::vector<Navigation>::iterator From(int64_t index)
    {
        return std::find_if(pages.begin(), pages.end(), [&](const auto& page) { return page.index >= index; });
    }
    void Prune(int32_t index, int32_t count)
    {
        const auto end = int64_t(index) + count;
        pages.erase(From(index), From(end));
        for (auto& page : pages) if (page.index >= end) page.index -= count;
        if (current >= end) current -= count;
        else if (current >= index) current = index - 1;
    }
};
}

bool ParseChromiumSession(std::string_view data, std::vector<Window>& windows)
{
    Numbers file(data);
    uint32_t magic, version;
    // Version 3 ends its first part with a marker: a file without it was
    // still being written. (5 is the encrypted form.)
    if (!file.Get(magic) || !file.Get(version) || magic != 0x53534e53 || (version != 1 && version != 3)) return false;
    bool complete = version == 1;
    std::map<int32_t, TabState> tabs;
    std::map<int32_t, int32_t> shown, kinds; // by window
    uint16_t size;
    std::string_view bytes;
    while (file.Get(size) && size && file.Take(size, bytes)) {
        const auto command = static_cast<unsigned char>(bytes[0]);
        bytes.remove_prefix(1);
        Numbers in(bytes);
        int32_t id, a, b;
        switch (command) {
        case 255: complete |= bytes.empty(); break;
        case 0: if (in.Get(a) && in.Get(id)) tabs[id].window = a; break;
        case 2: if (in.Get(id) && in.Get(a)) tabs[id].place = a; break;
        case 5: // The pages after one were dropped by going somewhere else.
            if (in.Get(id) && in.Get(a)) { auto& tab = tabs[id]; tab.pages.erase(tab.From(a), tab.pages.end()); }
            break;
        case 6: {
            std::string_view url, title;
            uint32_t length;
            if (!in.Get(length) || !in.Get(id) || !in.Get(a) || !in.String(url, 1) || !in.String(title, 2)) break;
            auto& tab = tabs[id];
            Navigation page{a, std::string(url), FromUTF16(title, false)};
            auto at = tab.From(a);
            if (at != tab.pages.end() && at->index == a) *at = std::move(page);
            else tab.pages.insert(at, std::move(page));
            break;
        }
        case 7: if (in.Get(id) && in.Get(a)) tabs[id].current = a; break;
        case 8: if (in.Get(id) && in.Get(a)) shown[id] = a; break;
        case 9: if (in.Get(id) && in.Get(a)) kinds[id] = a; break;
        case 11: if (in.Get(id) && in.Get(a) && a > 0) tabs[id].Prune(0, a); break;
        case 12: if (in.Get(id) && in.Take(1, bytes)) tabs[id].pinned = bytes[0] != 0; break;
        case 16: if (in.Get(id)) tabs.erase(id); break;
        case 17: if (in.Get(id)) kinds.erase(id); break;
        case 24: if (in.Get(id) && in.Get(a) && in.Get(b) && a >= 0 && b > 0) tabs[id].Prune(a, b); break;
        default: break;
        }
    }
    if (!complete) return false;
    for (const auto& [id, kind] : kinds) {
        if (kind != 0) continue; // Pop-ups, apps and developer tools.
        std::vector<TabState*> inside;
        for (auto& [ignored, tab] : tabs) if (tab.window == id && !tab.pages.empty()) inside.push_back(&tab);
        std::stable_sort(inside.begin(), inside.end(), [](const auto* x, const auto* y) { return x->place < y->place; });
        Window window;
        for (size_t i = 0; i < inside.size(); ++i) {
            auto at = inside[i]->From(inside[i]->current);
            const auto& page = at == inside[i]->pages.end() ? inside[i]->pages.back() : *at;
            if (!WebPage(page.url)) continue;
            if (shown[id] == int32_t(i)) window.selected = window.tabs.size();
            window.tabs.push_back({page.url, page.title, inside[i]->pinned});
        }
        if (!window.tabs.empty()) windows.push_back(std::move(window));
    }
    return true;
}

std::vector<fs::path> ChromiumSessions(const fs::path& profile, bool* encrypted)
{
    std::vector<std::pair<int64_t, fs::path>> found;
    std::error_code code;
    for (auto entry = fs::directory_iterator(profile / "Sessions", code); !code && entry != fs::directory_iterator(); entry.increment(code)) {
        const auto name = PathText(entry->path().filename());
        int64_t stamp = 0;
        if (name.starts_with("Session_") && std::from_chars(name.data() + 8, name.data() + name.size(), stamp).ec == std::errc())
            found.emplace_back(stamp, entry->path());
    }
    std::sort(found.rbegin(), found.rend());
    std::vector<fs::path> paths;
    for (auto& [stamp, path] : found) paths.push_back(std::move(path));
    // Before Chrome 86.
    for (const char* name : {"Current Session", "Last Session"})
        if (fs::is_regular_file(profile / name, code)) paths.push_back(profile / name);
    if (encrypted) *encrypted = fs::is_directory(profile / "Sessions_Encrypted", code) && !fs::is_empty(profile / "Sessions_Encrypted", code);
    return paths;
}

// default_search_provider_data in Secure Preferences (Windows) or Preferences.
EngineEntry ReadChromiumEngine(const Source& source)
{
    bool read = false;
    for (const char* file : {"Secure Preferences", "Preferences"}) {
        std::string text;
        if (!ReadWhole(source.folder / file, text)) continue;
        const auto json = Json::parse(text, nullptr, false);
        if (!json.is_object()) continue;
        read = true;
        const auto provider = json.value("default_search_provider_data", Json());
        if (!provider.is_object()) continue;
        const auto data = provider.value("template_url_data", Json());
        if (!data.is_object()) continue;
        const auto field = [&](const char* name) {
            const auto it = data.find(name);
            return it != data.end() && it->is_string() ? it->get<std::string>() : std::string();
        };
        EngineEntry found{field("short_name"), {}, {}};
        // A search that is sent as a form has no address.
        if (!field("search_url_post_params").empty()) return found;
        found.address = PlainTemplate(field("url"));
        const auto number = data.find("prepopulate_id");
        const int64_t id = number != data.end() && number->is_number_integer() ? number->get<int64_t>() : 0;
        for (const auto& [own, host, known] : {std::tuple{1, "https://www.google.com/", "google"}, {3, "https://www.bing.com/", "bing"},
                {92, "https://duckduckgo.com/", "duckduckgo"}})
            if (id == own && found.address.starts_with(host)) found.known = known;
        return found;
    }
    // Never changed: it is not written down.
    if (read && (source.browser.starts_with("Google Chrome") || source.browser == "Chromium")) return {"Google", {}, "google"};
    if (read && source.browser.starts_with("Microsoft Edge")) return {"Microsoft Bing", {}, "bing"};
    return {};
}

void ReadChromiumCookies(Job& job)
{
    Keys keys(job);
    ReadCookies(job, keys);
}

void ReadChromium(Job& job, uint32_t kinds)
{
    if (kinds & (Passwords | Cookies)) {
        Keys keys(job);
        if (kinds & Passwords) ReadLogins(job, keys);
        if ((kinds & Cookies) && !job.Cancelled()) ReadCookies(job, keys);
    }
    if (!(kinds & OpenTabs) || job.Cancelled()) return;
    if (auto sidebar = ReadArcSidebar(job.source)) {
        job.out.windows = std::move(sidebar->windows);
        return;
    }
    bool encrypted = false, read = false;
    for (const auto& path : ChromiumSessions(job.source.folder, &encrypted)) {
        std::string data;
        if (!ReadWhole(path, data) || !ParseChromiumSession(data, job.out.windows)) continue;
        read = true;
        // The newest file is empty when the browser just started.
        if (!job.out.windows.empty()) return;
    }
    if (encrypted) job.Note(job.source.browser + " keeps its open tabs encrypted, so they could not be imported.");
    else if (!read) job.Note("The open tabs of " + job.source.browser + " could not be read. Close it and import again.");
}
}
