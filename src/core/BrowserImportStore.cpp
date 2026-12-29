// What a front end does with what BrowserImport read (#726), where several do
// the same; and the readers and stores that only some need.
#include "BrowserImportParts.h"
#include "Wording.h"
#include "ImportDatabase.h"
#include "Profile.h"
#include "SyncVault.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>

namespace summit::importing {

std::string CountText(size_t number, const char* one, const char* many) { return std::to_string(number) + " " + (number == 1 ? one : many); }

namespace {
// Rows of fields; a quoted field may hold commas, line ends and "" for ".
std::vector<std::vector<std::string>> CSVRows(std::string_view text)
{
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    std::vector<std::vector<std::string>> rows(1);
    std::string field;
    bool quoted = false, any = false;
    const auto end = [&] {
        rows.back().push_back(field);
        sync::Erase(field);
        field.clear();
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c != '"') field += c;
            else if (i + 1 < text.size() && text[i + 1] == '"') field += text[++i];
            else quoted = false;
        } else if (c == '"') quoted = any = true;
        else if (c == ',') {
            end();
            any = true;
        } else if (c == '\n' || c == '\r') {
            if (any || !field.empty()) end();
            if (!rows.back().empty()) rows.emplace_back();
            any = false;
        } else field += c;
    }
    if (any || !field.empty()) end();
    if (rows.back().empty()) rows.pop_back();
    return rows;
}
}

bool ReadPasswordsCSV(std::string_view text, Imported& imported, std::string& error)
{
    auto rows = CSVRows(text);
    struct Wipe {
        std::vector<std::vector<std::string>>& rows;
        ~Wipe() { for (auto& row : rows) for (auto& field : row) sync::Erase(field); }
    } wipe{rows};
    // Firefox: "url","username","password",…; Chrome: name,url,username,password,note.
    int address = -1, user = -1, password = -1;
    if (!rows.empty()) for (size_t i = 0; i < rows.front().size(); ++i) {
        std::string name = rows.front()[i];
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return c < 0x80 ? char(std::tolower(c)) : char(c); });
        const auto is = [&](std::initializer_list<const char*> names) { return std::find(names.begin(), names.end(), name) != names.end(); };
        if (address < 0 && is({"url", "origin", "login_uri", "website"})) address = int(i);
        else if (user < 0 && is({"username", "login", "login_username", "user"})) user = int(i);
        else if (password < 0 && is({"password", "login_password"})) password = int(i);
    }
    if (address < 0 || password < 0) {
        error = "This is not a password export: it has no columns named url and password.";
        return false;
    }
    LoginList list(imported);
    size_t refused = 0;
    for (size_t row = 1; row < rows.size(); ++row) {
        auto& fields = rows[row];
        const auto field = [&](int at) { return at >= 0 && size_t(at) < fields.size() ? fields[size_t(at)] : std::string(); };
        if (!list.Add(field(address), field(user), field(password))) ++refused;
    }
    if (refused) imported.notes.push_back(CountText(refused, "row was", "rows were") + " left out: not a password for a website.");
    if (imported.logins.empty()) {
        error = "No accounts were found in the file.";
        return false;
    }
    return true;
}

std::string StoreBookmarks(Profile& profile, const ImportedBookmarks& read, bool& changed)
{
    const std::string folder = "Imported from " + read.source;
    const size_t found = CountBookmarks(read.bookmarks);
    const auto result = profile.bookmarks.Import(read.bookmarks, folder, std::time(nullptr));
    bool history = false;
    const size_t pages = profile.ImportHistory(read.history, &history);
    changed = result.Changed() || history;
    std::string text;
    const auto add = [&](const std::string& sentence) { text += (text.empty() ? "" : " ") + sentence; };
    if (result.added || result.foldersAdded || result.separatorsAdded) {
        std::string items;
        const auto describe = [&](size_t n, const char* one, const char* many) {
            if (n) items += (items.empty() ? "" : ", ") + CountText(n, one, many);
        };
        describe(result.added, "bookmark", "bookmarks");
        describe(result.foldersAdded, "folder", "folders");
        describe(result.separatorsAdded, "separator", "separators");
        add("Imported " + items + " from " + read.source + " into the folder “" + folder + "” in Other Bookmarks.");
    } else if (!result.updated && found && result.duplicates == found)
        add("Nothing new to import: every bookmark from " + read.source + " is bookmarked already.");
    else if (!result.updated && (found || read.history.empty()))
        add("There were no new bookmarks to import from " + read.source + ".");
    if (result.updated) add("Updated bookmark metadata on " + CountText(result.updated, "existing item", "existing items") + ".");
    if (result.unsupported)
        add(CountText(result.unsupported, "bookmark", "bookmarks") + " could not be kept: Summit bookmarks web addresses, files, "
            "javascript: bookmarklets and place: smart folders.");
    if (result.overLimit) add("Some items did not fit in Summit's bookmarks.");
    if (pages) add("Added " + CountText(pages, "page", "pages") + " to History.");
    else if (history) add("Updated visits for pages already in History.");
    return text;
}

void NoteMissing(const Source& source, uint32_t kinds, const Imported& imported, std::vector<std::string>& notes)
{
    const auto none = [&](uint32_t kind, bool empty, const char* what) {
        if ((kinds & kind) && empty && std::none_of(notes.begin(), notes.end(), [&](const auto& note) { return note.find(what) != note.npos; }))
            notes.push_back(source.browser + " has no " + what + "s to import.");
    };
    none(Passwords, imported.logins.empty(), "password");
    none(Cookies, imported.cookies.empty(), "cookie");
    none(OpenTabs, imported.windows.empty(), "open tab");
}

std::string PlainTemplate(std::string_view text)
{
    std::string plain;
    for (size_t at = 0; at < text.size();) {
        const auto open = text.find('{', at), close = open == text.npos ? open : text.find('}', open);
        plain += text.substr(at, close == text.npos ? text.npos : open - at);
        if (close == text.npos) break;
        const auto word = text.substr(open + 1, close - open - 1);
        if (word == "searchTerms") plain += "%s";
        else if (word == "google:baseURL") plain += "https://www.google.com/";
        else if (word == "bing:baseURL") plain += "https://www.bing.com/";
        else if (word == "inputEncoding" || word == "outputEncoding") plain += "UTF-8";
        at = close + 1;
    }
    while (plain.ends_with('&') || plain.ends_with('?')) plain.pop_back();
    return plain;
}

EngineAnswer ReadSearchEngine(const Source& source)
{
    auto entry = source.family == Family::Chromium ? ReadChromiumEngine(source)
        : source.family == Family::Firefox ? ReadFirefoxEngine(source) : EngineEntry();
    // The name comes from a file others write to (a site's own engine).
    entry.name = DisplayText(entry.name, kMaxEngineName);
    if (entry.name.empty()) return {};
    const auto builtin = SearchEngines();
    const auto leave = [&](const char* why) { return EngineAnswer{{}, source.browser + " searches with “" + entry.name + "”, which " + why}; };
    if (entry.known.empty()) {
        if (entry.address.empty()) return leave("Summit does not know. It can be added in " SUMMIT_SETTINGS ".");
        CustomEngine engine{{}, entry.name, {}, entry.address, {}};
        if (!CheckCustomEngine(engine).empty()) return leave("Summit cannot use. Its address could not be read.");
        if (!engine.address.starts_with("https://")) return leave("was left out: its address is not secure (https).");
        entry.address = engine.address;
        for (const auto& own : builtin)
            if (!own.id.starts_with("custom:") && !own.id.starts_with("extension:") && AsSearchEngine(engine).urlTemplate == own.urlTemplate) entry.known = own.id;
    }
    if (entry.known.empty()) return {FoundEngine{{}, entry.name, entry.address}, {}};
    for (const auto& own : builtin)
        if (own.id == entry.known) return {FoundEngine{own.id, own.name, {}}, {}};
    return {};
}

namespace {
// The engine in the profile, or "".
std::string OwnEngine(const Profile& profile, const FoundEngine& engine)
{
    if (!engine.id.empty()) return engine.id;
    for (const auto& [id, own] : profile.customEngines)
        if (own.address == engine.address) return id;
    return {};
}
}

bool UsesSearchEngine(const Profile& profile, const FoundEngine& engine)
{
    const auto own = OwnEngine(profile, engine);
    return !own.empty() && own == profile.searchEngine;
}

std::string UseSearchEngine(Profile& profile, const FoundEngine& engine)
{
    if (UsesSearchEngine(profile, engine)) return {};
    if (engine.id.empty() && !engine.address.starts_with("https://")) return "This search engine’s address is not secure (https).";
    auto own = OwnEngine(profile, engine);
    if (own.empty()) {
        if (auto wrong = profile.SaveCustomEngine({{}, engine.name, {}, engine.address, {}}); !wrong.empty()) return wrong;
        own = OwnEngine(profile, engine);
    }
    const auto before = CurrentSearchEngine(true).id;
    if (!profile.ChooseSearchEngine(own)) return "This search engine could not be chosen.";
    if (profile.privateSearchEngine.empty() && !before.starts_with("extension:")) {
        profile.privateSearchEngine = before;
        SetPrivateSearchEngine(before);
    }
    return {};
}

bool StoreCookies(const std::filesystem::path& jar, const std::vector<Cookie>& cookies, const std::string& sqliteLibrary, CookieCount& count, std::string& error)
{
    ImportDatabase database(sqliteLibrary);
    if (!database.OpenInPlace(jar, error)) return false;
    int64_t version = -1;
    if (!database.Query("PRAGMA user_version", [&](void* row) { version = database.Int(row, 0); }, error)) return false;
    // CookieJarDB's schemaVersion, with what each column means.
    if (version != 3 || !database.HasColumn("Cookie", "partitionkey")) {
        error = "the cookie store has a format this version does not know";
        return false;
    }
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    // A cookie that is there stays, unless it ran out. In short transactions:
    // the network process cannot store a cookie while one is open.
    const std::string insert = "INSERT OR IGNORE INTO Cookie (name, value, domain, path, expires, size, session, httponly, secure, created, samesite, partitionkey) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, '')";
    constexpr size_t kAtOnce = 200;
    for (size_t from = 0; from < cookies.size(); from += kAtOnce) {
        const size_t to = std::min(cookies.size(), from + kAtOnce);
        CookieCount part;
        bool ok = database.Run("BEGIN IMMEDIATE", {}, nullptr, error)
            && database.Run("DELETE FROM Cookie WHERE session = 0 AND expires <= ?", {int64_t(now)}, nullptr, error);
        for (size_t i = from; ok && i < to; ++i) {
            const auto& cookie = cookies[i];
            const std::string path = cookie.path.empty() ? "/" : cookie.path;
            std::string domain = cookie.domain;
            std::transform(domain.begin(), domain.end(), domain.begin(), [](unsigned char c) { return c < 0x80 ? char(std::tolower(c)) : char(c); });
            // Lax without one, as the browsers that wrote them treat it.
            const int64_t sameSite = cookie.sameSite == "None" ? 0 : cookie.sameSite == "Strict" ? 2 : 1;
            int changed = 0;
            ok = database.Run(insert, {std::string_view(cookie.name), std::string_view(cookie.value), std::string_view(domain), std::string_view(path),
                cookie.expires * 1000, int64_t(cookie.name.size() + cookie.value.size()), int64_t(cookie.expires == 0), int64_t(cookie.httpOnly),
                int64_t(cookie.secure), double(now), sameSite}, &changed, error);
            if (ok) ++(changed ? part.added : part.kept);
        }
        ok = ok && database.Run("COMMIT", {}, nullptr, error);
        if (!ok) {
            std::string ignored;
            database.Run("ROLLBACK", {}, nullptr, ignored);
            count.failed += cookies.size() - from;
            break;
        }
        count.added += part.added;
        count.kept += part.kept;
    }
    return true;
}
}
