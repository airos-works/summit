// The importers of #726, on profiles that real browsers wrote: Chromium 159
// (without and with a desktop keyring), Firefox 162 (logins.json and the
// newer logins.db) and 72 (Triple DES), each without and with a primary
// password, and Falkon with Qt 6. The databases are kept as SQL with their
// rows as they were. Every name and password in them was made up.
#include "core/BookmarkIO.h"
#include "core/BrowserImportParts.h"
#include "core/ImportDatabase.h"
#include "core/LinkPrivacy.h"
#include "core/EngineCookies.h"
#include "core/Profile.h"
#include "core/Wording.h"
#include "TestPosix.h"
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #x "\n"; } } while (0)

using namespace summit::importing;
namespace fs = std::filesystem;
static const char* const kLibrary = summit::kSqliteLibrary;

static std::string ReadText(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
static void WriteText(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
static bool Execute(const fs::path& path, const std::string& sql)
{
    void* handle = dlopen(kLibrary, RTLD_NOW);
    if (!handle) return false;
    auto open = reinterpret_cast<int (*)(const char*, void**)>(dlsym(handle, "sqlite3_open"));
    auto exec = reinterpret_cast<int (*)(void*, const char*, void*, void*, char**)>(dlsym(handle, "sqlite3_exec"));
    auto close = reinterpret_cast<int (*)(void*)>(dlsym(handle, "sqlite3_close"));
    void* database = nullptr;
    const bool done = open(path.string().c_str(), &database) == 0 && exec(database, sql.c_str(), nullptr, nullptr, nullptr) == 0;
    close(database);
    return done;
}
// Copies a fixture, making its databases again.
static void Lay(const fs::path& from, const fs::path& to)
{
    for (const auto& entry : fs::recursive_directory_iterator(from)) {
        if (!entry.is_regular_file()) continue;
        auto target = to / fs::relative(entry.path(), from);
        if (target.extension() != ".sql") { WriteText(target, ReadText(entry.path())); continue; }
        target.replace_extension();
        fs::create_directories(target.parent_path());
        CHECK(Execute(target, ReadText(entry.path())));
        // The cookies would run out one day.
        const auto name = target.filename().string();
        if (name == "Cookies") CHECK(Execute(target, "UPDATE cookies SET expires_utc = expires_utc + 3000000000000000 WHERE has_expires"));
        if (name == "cookies.sqlite") CHECK(Execute(target, "UPDATE moz_cookies SET expiry = expiry + CASE WHEN expiry > 100000000000 THEN 3000000000000 ELSE 3000000000 END"));
    }
}

static const Source* Find(const std::vector<Source>& sources, const std::string& label)
{
    for (const auto& source : sources) if (source.Label() == label) return &source;
    return nullptr;
}
static std::string Logins(const Imported& imported)
{
    std::vector<std::string> lines;
    for (const auto& login : imported.logins) lines.push_back(login.origin + " " + login.user + " " + login.password);
    std::sort(lines.begin(), lines.end());
    std::string text;
    for (const auto& line : lines) text += line + "\n";
    return text;
}
static const std::string kLogins = "http://router.example:8080 admin " + std::string(70, 'x') + "\nhttps://news.example bob@mail.example pässwörd ✓\n"
    "https://shop.example ann correct horse 1\n";
static const Cookie* FindCookie(const Imported& imported, const std::string& domain, const std::string& name)
{
    for (const auto& cookie : imported.cookies) if (cookie.domain == domain && cookie.name == name) return &cookie;
    return nullptr;
}
static Source At(Family family, const fs::path& folder, const fs::path& root)
{
    Source source;
    source.browser = family == Family::Firefox ? "Firefox" : "Chromium";
    source.family = family;
    source.kinds = Passwords | Cookies | OpenTabs;
    source.folder = folder;
    source.root = root;
    source.application = "chromium";
    source.product = "Chromium";
    return source;
}
static Helpers Quiet()
{
    Helpers helpers;
    helpers.sqliteLibrary = kLibrary;
    return helpers;
}
static bool Tells(const Imported& imported, const std::string& text)
{
    return std::any_of(imported.notes.begin(), imported.notes.end(), [&](const auto& note) { return note.find(text) != note.npos; });
}

static void ChromiumTests(const fs::path& fixtures, const fs::path& work)
{
    const auto home = work / "chromium";
    Lay(fixtures / "chromium", home);
    const auto source = At(Family::Chromium, home / "Default", home);
    auto helpers = Quiet();
    int asked = 0;
    helpers.keyring = [&](const std::string&, const std::string&) { ++asked; return std::vector<std::string>(); };
    {
        const auto got = Read(source, Passwords | Cookies | OpenTabs, helpers);
        CHECK(Logins(got) == kLogins && !asked && got.notes.empty());
        CHECK(got.cookies.size() == 7); // Not the partitioned one.
        const auto* cookie = FindCookie(got, ".shop.example", "secure");
        CHECK(cookie && cookie->value == "s3cure" && cookie->secure && cookie->httpOnly && cookie->sameSite == "None" && cookie->path == "/"
            && cookie->expires == 1827897840 + 3000000000);
        cookie = FindCookie(got, "shop.example", "sess");
        CHECK(cookie && cookie->value == "only-now" && !cookie->expires && cookie->sameSite == "Strict" && cookie->path == "/set");
        cookie = FindCookie(got, "shop.example", "plain");
        CHECK(cookie && cookie->sameSite.empty() && !cookie->secure);
        // The tab that was closed and Chromium's own pages are left out.
        CHECK(got.windows.size() == 1 && got.windows[0].tabs.size() == 2 && got.windows[0].selected == 1);
        CHECK(got.windows[0].tabs[0].url == "http://shop.example:8099/second?q=1#frag" && got.windows[0].tabs[1].url == "http://news.example:8099/set");
    }
    // Only what was chosen, and nothing after a cancel.
    CHECK(Read(source, OpenTabs, helpers).logins.empty() && Read(source, OpenTabs, helpers).cookies.empty());
    helpers.cancelled = [] { return true; };
    {
        const auto got = Read(source, Passwords | Cookies | OpenTabs, helpers);
        CHECK(got.logins.empty() && got.cookies.empty() && got.windows.empty());
    }
    helpers.cancelled = nullptr;
    // A cookie moved to another host does not open.
    CHECK(Execute(home / "Default/Cookies", "UPDATE cookies SET host_key = 'evil.example' WHERE name = 'secure'"));
    {
        const auto got = Read(source, Cookies, helpers);
        CHECK(got.cookies.size() == 6 && Tells(got, "1 cookie from Chromium was not imported: the saved data is damaged"));
    }
    // An expired one is not brought.
    CHECK(Execute(home / "Default/Cookies", "UPDATE cookies SET expires_utc = 13300000000000000 WHERE name = 'wide'"));
    CHECK(Read(source, Cookies, helpers).cookies.size() == 4);

    // The key in the keyring.
    const auto ring = work / "chromium-keyring";
    Lay(fixtures / "chromium-keyring", ring);
    const auto kept = At(Family::Chromium, ring / "Default", ring);
    const auto secret = ReadText(ring / "keyring-secret");
    std::string whose;
    helpers.keyring = [&](const std::string& application, const std::string& product) {
        ++asked;
        whose = application + "," + product;
        return std::vector<std::string>{"another secret", secret};
    };
    {
        const auto got = Read(kept, Passwords | Cookies, helpers);
        CHECK(Logins(got) == kLogins && got.cookies.size() == 7 && asked == 1 && whose == "chromium,Chromium" && got.notes.empty());
    }
    helpers.keyring = [](const std::string&, const std::string&) { return std::vector<std::string>{"wrong"}; };
    {
        const auto got = Read(kept, Passwords | Cookies, helpers);
        CHECK(got.logins.empty() && got.cookies.empty() && got.notes.size() == 2);
        CHECK(Tells(got, "3 passwords from Chromium were not imported: the desktop’s keyring did not give their key."));
    }
    helpers.keyring = nullptr;
    CHECK(Read(kept, Passwords, helpers).notes.size() == 1);
}

static std::string Seal(const std::string& key, const std::string& text)
{
    const std::string nonce = "twelve bytes";
    std::string sealed(text.size() + 16, '\0');
    int size = 0, ignored = 0;
    auto* context = EVP_CIPHER_CTX_new();
    EVP_EncryptInit_ex(context, EVP_aes_256_gcm(), nullptr, reinterpret_cast<const unsigned char*>(key.data()), reinterpret_cast<const unsigned char*>(nonce.data()));
    EVP_EncryptUpdate(context, reinterpret_cast<unsigned char*>(sealed.data()), &size, reinterpret_cast<const unsigned char*>(text.data()), int(text.size()));
    EVP_EncryptFinal_ex(context, reinterpret_cast<unsigned char*>(sealed.data()) + size, &ignored);
    EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_GET_TAG, 16, sealed.data() + text.size());
    EVP_CIPHER_CTX_free(context);
    return nonce + sealed;
}
static std::string Hex(const std::string& bytes)
{
    std::string hex;
    for (unsigned char byte : bytes) { hex += "0123456789ABCDEF"[byte >> 4]; hex += "0123456789ABCDEF"[byte & 15]; }
    return "X'" + hex + "'";
}

// Windows' layout, made here by its description: a key that Windows unlocks,
// values from before there was one, and those only the browser can open.
static void WindowsTests(const fs::path& work)
{
    const auto root = work / "local/Google/Chrome/User Data";
    const std::string key(32, 'k'), blob("\x01\x00\x00\x00\xd0\x8c\x9d\xdf", 8);
    char encoded[128] = {};
    const auto locked = "DPAPI" + blob + "key";
    EVP_EncodeBlock(reinterpret_cast<unsigned char*>(encoded), reinterpret_cast<const unsigned char*>(locked.data()), int(locked.size()));
    WriteText(root / "Local State", nlohmann::json{{"os_crypt", {{"encrypted_key", encoded}}},
        {"profile", {{"last_used", "Profile 1"}, {"info_cache", {{"Default", {{"name", "Home"}}}, {"Profile 1", {{"name", "Work"}}}}}}}}.dump());
    fs::create_directories(root / "Default");
    const std::string table = "CREATE TABLE logins (origin_url TEXT, username_value TEXT, password_value BLOB, signon_realm TEXT, "
                              "date_created INTEGER, blacklisted_by_user INTEGER, scheme INTEGER);";
    const auto row = [&](const std::string& url, const std::string& user, const std::string& sealed, int never = 0) {
        return "INSERT INTO logins VALUES('" + url + "', '" + user + "', " + Hex(sealed) + ", '', 1, " + std::to_string(never) + ", 0);";
    };
    CHECK(Execute(root / "Default/Login Data", table + row("https://a.example/in", "ann", "v10" + Seal(key, "new way")) + row("https://b.example/", "bob", blob + "old way")
        + row("https://c.example/", "cat", "v20whatever") + row("https://d.example/", "dan", "v20whatever") + row("https://e.example/", "", "", 1)
        + row("android://hash@com.example/", "app", "v10" + Seal(key, "an app")) + row("https://f.example/", "eve", "v10" + Seal(std::string(32, 'j'), "x"))));
    WriteText(root / "Default/Preferences", "{}");
    WriteText(root / "Profile 1/Bookmarks", "{}");
    WriteText(root / "Profile 2/readme", "not a profile");
    Folders folders;
    folders.local = work / "local";
    folders.roaming = work / "roaming";
    WriteText(work / "roaming/Mozilla/Firefox/profiles.ini", "[Profile0]\r\nName=default-release\r\nIsRelative=1\r\nPath=Profiles/abc.default\r\n");
    WriteText(work / "roaming/Mozilla/Firefox/Profiles/abc.default/cookies.sqlite", "");
    const auto sources = FindSources(folders);
    CHECK(sources.size() == 3);
    const auto* home = Find(sources, "Google Chrome — Home");
    const auto* office = Find(sources, "Google Chrome — Work");
    CHECK(home && home->kinds == Passwords && !home->lastUsed && home->product == "Chrome");
    CHECK(office && office->kinds == BookmarksAndHistory && office->lastUsed && office->bookmarks.filename() == "Bookmarks");
    CHECK(Find(sources, "Firefox") && Find(sources, "Firefox")->kinds == Cookies);
    if (!home) return;
    auto helpers = Quiet();
    helpers.unprotect = [&](std::string_view sealed, std::string& clear) {
        if (!sealed.starts_with(blob)) return false;
        sealed.remove_prefix(blob.size());
        clear = sealed == "key" ? key : std::string(sealed);
        return true;
    };
    {
        const auto got = Read(*home, Passwords, helpers);
        CHECK(Logins(got) == "https://a.example ann new way\nhttps://b.example bob old way\n");
        CHECK(got.notes.size() == 2 && Tells(got, "2 passwords from Google Chrome were not imported: Google Chrome locks them so that only Google Chrome can open them. To bring them, export"));
        CHECK(Tells(got, "1 password from Google Chrome was not imported: the saved data is damaged"));
    }
    helpers.unprotect = [](std::string_view, std::string&) { return false; };
    {
        const auto got = Read(*home, Passwords, helpers);
        CHECK(got.logins.empty() && Tells(got, "4 passwords from Google Chrome were not imported: Windows could not unlock their key."));
    }
    // One password is "it".
    CHECK(Execute(root / "Default/Login Data", "DELETE FROM logins WHERE username_value <> 'cat';"));
    {
        const auto got = Read(*home, Passwords, helpers);
        CHECK(got.notes.size() == 1 && Tells(got, "1 password from Google Chrome was not imported: Google Chrome locks it so that only Google Chrome can open it. To bring it, export"));
    }
}

static void FirefoxTests(const fs::path& fixtures, const fs::path& work)
{
    const std::string primary = "the primary ✓";
    for (const std::string name : {"firefox", "firefox-72", "firefox-database"}) {
        const auto open = work / name, closed = work / (name + "-primary");
        Lay(fixtures / name, open);
        Lay(fixtures / (name + "-primary"), closed);
        auto helpers = Quiet();
        int asked = 0;
        bool first = false;
        helpers.primaryPassword = [&](bool again) -> std::optional<std::string> {
            if (!asked++) { first = !again; return "a guess"; }
            CHECK(again);
            return primary;
        };
        const auto plain = Read(At(Family::Firefox, open, work), Passwords, helpers);
        CHECK(Logins(plain) == kLogins && !asked && plain.notes.empty());
        const auto unlocked = Read(At(Family::Firefox, closed, work), Passwords, helpers);
        CHECK(Logins(unlocked) == kLogins && asked == 2 && first && unlocked.notes.empty());
        helpers.primaryPassword = [](bool) { return std::nullopt; };
        const auto refused = Read(At(Family::Firefox, closed, work), Passwords, helpers);
        CHECK(refused.logins.empty() && refused.notes.size() == 1 && refused.notes[0] == "3 passwords from Firefox were not imported: they need Firefox’s primary password.");
    }
    auto helpers = Quiet();
    const auto got = Read(At(Family::Firefox, work / "firefox", work), Cookies | OpenTabs, helpers);
    CHECK(got.logins.empty() && got.cookies.size() == 5 && got.notes.empty());
    const auto* cookie = FindCookie(got, ".shop.example", "secure");
    CHECK(cookie && cookie->value == "s3cure" && cookie->secure && cookie->httpOnly && cookie->sameSite == "None" && cookie->expires == 1827898223 + 3000000000);
    cookie = FindCookie(got, "news.example", "plain");
    CHECK(cookie && cookie->sameSite.empty());
    CHECK(got.windows.size() == 1 && got.windows[0].tabs.size() == 2 && got.windows[0].selected == 1);
    CHECK(got.windows[0].tabs[0].title == "shop.example /second?q=1 ä" && got.windows[0].tabs[0].url == "http://shop.example:8099/second?q=1#frag");
    // Older versions count the expiry in seconds.
    const auto older = Read(At(Family::Firefox, work / "firefox-72", work), Cookies, helpers);
    cookie = FindCookie(older, ".shop.example", "secure");
    CHECK(cookie && cookie->expires == 1827900132 + 3000000000);
    // A container's cookies stay out.
    CHECK(Execute(work / "firefox/cookies.sqlite", "UPDATE moz_cookies SET originAttributes = '^userContextId=2' WHERE name = 'plain'"));
    CHECK(Read(At(Family::Firefox, work / "firefox", work), Cookies, helpers).cookies.size() == 3);
    // A synced login that was changed here counts once, a deleted one not.
    CHECK(Execute(work / "firefox-database/logins.db", "INSERT INTO loginsM (origin, secFields, timeCreated, timePasswordChanged, guid, server_modified, is_overridden) "
        "SELECT 'https://synced.example', secFields, 1, 1, guid, 1, id = 1 FROM loginsL WHERE id < 3; UPDATE loginsL SET is_deleted = 1 WHERE id = 3"));
    const auto merged = Read(At(Family::Firefox, work / "firefox-database", work), Passwords, helpers);
    CHECK(merged.logins.size() == 3 && Logins(merged).find("https://synced.example bob@mail.example") != std::string::npos);
    WriteText(work / "firefox/logins.json", "{oops");
    CHECK(Tells(Read(At(Family::Firefox, work / "firefox", work), Passwords, helpers), "Firefox’s passwords could not be read: logins.json is damaged. Close Firefox"));
}

static void FalkonTests(const fs::path& fixtures, const fs::path& work)
{
    const auto settings = work / "settings";
    Lay(fixtures / "falkon", settings / "falkon");
    // Firefox's ports for air/OS and Haiku.
    WriteText(settings / "Mozilla/Firefox/profiles.ini", "[Install1]\nDefault=Profiles/two\n[Profile0]\nName=one\nPath=Profiles/one\nDefault=1\n"
        "[Profile1]\nName=two\nPath=Profiles/two\n[Profile2]\nName=gone\nPath=Profiles/gone\n");
    WriteText(settings / "Mozilla/Firefox/Profiles/one/places.sqlite", "");
    WriteText(settings / "Mozilla/Firefox/Profiles/two/cookies.sqlite", "");
    WriteText(settings / "Mozilla/Iceweasel/profiles.ini", "[Profile0]\nName=x\nPath=x\n");
    WriteText(settings / "Mozilla/Iceweasel/x/places.sqlite", "");
    Folders folders;
    folders.settings = settings;
    const auto sources = FindSources(folders);
    CHECK(sources.size() == 4 && Find(sources, "Iceweasel"));
    const auto* one = Find(sources, "Firefox — one");
    const auto* two = Find(sources, "Firefox — two");
    CHECK(one && !one->lastUsed && one->bookmarks.filename() == "places.sqlite" && two && two->lastUsed);
    const auto* falkon = Find(sources, "Falkon");
    CHECK(falkon && falkon->kinds == (Passwords | Cookies | OpenTabs) && falkon->lastUsed);
    if (!falkon) return;
    CHECK(Execute(falkon->folder / "browsedata.db", "INSERT INTO autofill (server, username, password, last_used) VALUES ('shop.example:8099', 'ann', 'pw1', 1), "
        "('bank.example', 'bob', 'pw2', 2), ('bank.example', 'bob', 'older', 1); INSERT INTO autofill_encrypted (server, password_encrypted) VALUES ('x.example', 'zz')"));
    const auto got = Read(*falkon, Passwords | Cookies | OpenTabs, Quiet());
    CHECK(Logins(got) == "http://shop.example:8099 ann pw1\nhttps://bank.example bob pw2\n");
    CHECK(got.cookies.size() == 3 && FindCookie(got, ".shop.example", "wide") && FindCookie(got, ".shop.example", "wide")->value == "all");
    CHECK(got.windows.size() == 1 && got.windows[0].tabs.size() == 2 && got.windows[0].selected == 1 && got.windows[0].tabs[1].title == "news.example /second?q=1 ä");
    CHECK(got.notes.size() == 1 && got.notes[0] == "1 password from Falkon was not imported: Falkon’s master password protects it. Export it in Falkon’s password manager.");
    // Its history is in the same database, beside the bookmarks.
    WriteText(falkon->folder / "bookmarks.json", R"({"roots":{"bookmark_bar":{"children":[{"type":"url","name":"Shop","url":"http://shop.example/"}],"name":"bar","type":"folder"}}})");
    summit::BookmarkImportOptions options;
    options.sqliteLibrary = kLibrary;
    summit::ImportedBookmarks imported;
    std::string error;
    CHECK(summit::ReadImport(falkon->folder / "bookmarks.json", options, imported, error) && imported.source == "Falkon" && imported.bookmarks.children.size() == 1);
    CHECK(imported.history.size() == 2 && imported.history[0].url == "http://news.example:8099/second?q=1" && imported.history[0].title == "news.example /second?q=1 ä"
        && imported.history[0].visited == 1797898753 && imported.history[0].visits == 1 && imported.history[0].visitTimes == std::vector<int64_t>{1797898753044000});
    options.history = false;
    CHECK(summit::ReadImport(falkon->folder / "bookmarks.json", options, imported, error) && imported.history.empty());
}

static void DiscoveryTests(const fs::path& work)
{
    const auto home = work / "home";
    const auto chromium = [&](const std::string& root) {
        WriteText(home / root / "Default/Preferences", "{}");
        WriteText(home / root / "Default/Login Data", "");
    };
    const auto firefox = [&](const std::string& root) {
        WriteText(home / root / "profiles.ini", "[Profile0]\nName=default\nIsRelative=1\nPath=p\n");
        WriteText(home / root / "p/cookies.sqlite", "");
    };
    chromium(".config/google-chrome");
    chromium(".var/app/com.brave.Browser/config/BraveSoftware/Brave-Browser");
    chromium("snap/chromium/common/chromium");
    chromium("snap/brave/12/.config/BraveSoftware/Brave-Browser");
    if (!summit::MakeTestSymlink("12", home / "snap/brave/current", true))
        fs::rename(home / "snap/brave/12", home / "snap/brave/current");
    firefox(".mozilla/firefox");
    firefox(".config/mozilla/firefox");
    firefox(".var/app/org.mozilla.firefox/.mozilla/firefox");
    firefox("snap/firefox/common/.mozilla/firefox");
    firefox(".var/app/app.zen_browser.zen/.zen");
    WriteText(home / ".config/opera/Login Data", "");
    WriteText(home / ".config/opera/Preferences", "{}");
    WriteText(home / ".config/vivaldi/Local State", "{\"profile\": 3}");
    WriteText(home / ".config/chromium/Local State", "not json");
    Folders folders;
    folders.home = home;
    folders.config = home / ".config";
    const auto sources = FindSources(folders);
    std::string labels;
    for (const auto& source : sources) labels += source.Label() + "\n";
    CHECK(labels == "Google Chrome\nChromium (Snap)\nBrave (Flatpak)\nBrave (Snap)\nOpera\nFirefox\nFirefox (Flatpak)\nFirefox (Snap)\nFirefox — p\nZen (Flatpak)\n");
    if (labels.find("Zen") == labels.npos) std::cerr << labels;
    CHECK(FindSources(Folders()).empty());
    // A profile that went away between the list and the import.
    auto gone = sources.at(0);
    fs::remove_all(gone.folder);
    const auto got = Read(gone, Passwords, Quiet());
    CHECK(got.logins.empty() && got.notes.size() == 1);
}

static std::string Command(uint8_t id, const std::string& payload)
{
    const auto size = payload.size() + 1;
    return std::string{char(size & 255), char(size >> 8), char(id)} + payload;
}
static std::string Number(uint32_t value) { return {char(value), char(value >> 8), char(value >> 16), char(value >> 24)}; }
static std::string Page(uint32_t tab, uint32_t index, std::string url, const std::string& title)
{
    std::string wide;
    for (char c : title) { wide += c; wide += '\0'; }
    const auto pad = [](std::string text) { text.resize((text.size() + 3) / 4 * 4); return text; };
    const auto body = Number(tab) + Number(index) + Number(uint32_t(url.size())) + pad(url) + Number(uint32_t(title.size())) + pad(wide);
    return Command(6, Number(uint32_t(body.size())) + body);
}

static void FormatTests(const fs::path& fixtures)
{
    // Two windows, history that was cut, a pinned tab, and an app's window.
    const auto two = [](uint32_t a, uint32_t b) { return Number(a) + Number(b); };
    std::string session = "SNSS" + Number(1);
    session += Command(9, two(1, 0)) + Command(9, two(2, 0)) + Command(9, two(3, 1));
    session += Command(0, two(1, 10)) + Command(0, two(1, 11)) + Command(0, two(2, 12)) + Command(0, two(3, 13));
    session += Command(2, two(10, 1)) + Command(2, two(11, 0));
    session += Page(10, 0, "https://a.example/", "A") + Page(10, 1, "https://b.example/", "B") + Page(10, 2, "https://c.example/", "C");
    session += Command(5, two(10, 2)) + Command(7, two(10, 1)) + Command(11, two(10, 1));
    session += Page(11, 0, "https://p.example/", "P") + Command(12, Number(11) + '\1');
    session += Page(12, 0, "https://w.example/", "W") + Page(13, 0, "https://app.example/", "App") + Command(8, two(1, 1));
    std::vector<Window> windows;
    CHECK(ParseChromiumSession(session, windows) && windows.size() == 2);
    CHECK(windows.size() == 2 && windows[0].tabs.size() == 2 && windows[0].selected == 1 && windows[0].tabs[0].pinned && windows[0].tabs[0].title == "P"
        && windows[0].tabs[1].url == "https://b.example/" && !windows[0].tabs[1].pinned && windows[1].tabs[0].title == "W");
    session[4] = 3; // Without its marker: still being written.
    windows.clear();
    CHECK(!ParseChromiumSession(session, windows) && windows.empty());

    CHECK(DecodeLz4(std::string("\x50hello", 6), 5) == "hello");
    CHECK(DecodeLz4(std::string("\x15" "a\x01\x00\x10" "b", 6), 11) == "aaaaaaaaaab");
    CHECK(!DecodeLz4(std::string("\x15" "a\x02\x00\x10" "b", 6), 11) && !DecodeLz4(std::string("\x15" "a\x00\x00\x10" "b", 6), 11));
    CHECK(!DecodeLz4(std::string("\x50hell", 5), 5) && !DecodeLz4("", 5) && !DecodeLz4(std::string("\x50hello", 6), size_t(-1)));

    // Cut short or damaged anywhere, a file is refused or read in part.
    const auto chromium = ReadText(fs::directory_iterator(fixtures / "chromium/Default/Sessions")->path());
    const auto firefox = ReadText(fixtures / "firefox/sessionstore.jsonlz4");
    const auto falkon = ReadText(fixtures / "falkon/profiles/default/session.dat");
    CHECK(chromium.size() > 1000 && firefox.size() > 1000 && falkon.size() > 1000);
    unsigned random = 1;
    for (size_t i = 0; i < 6000; ++i) {
        for (const auto& [whole, parse] : {std::pair{&chromium, &ParseChromiumSession}, {&firefox, &ParseFirefoxSession}, {&falkon, &ParseFalkonSession}}) {
            auto data = i < whole->size() ? whole->substr(0, i) : *whole;
            if (i % 2 || i >= whole->size())
                for (int k = 0; k < 3 && !data.empty(); ++k) { random = random * 1103515245 + 12345; data[(random >> 8) % data.size()] = char(random >> 20); }
            windows.clear();
            parse(data, windows);
            for (const auto& window : windows) if (window.tabs.empty() || window.selected >= window.tabs.size()) ++failures;
        }
    }
    ++checks;
}

static void DatabaseTests(const fs::path& work)
{
    // What a browser wrote last is in the log beside its database, which it
    // still has open.
    void* handle = dlopen(kLibrary, RTLD_NOW);
    auto open = reinterpret_cast<int (*)(const char*, void**)>(dlsym(handle, "sqlite3_open"));
    auto exec = reinterpret_cast<int (*)(void*, const char*, void*, void*, char**)>(dlsym(handle, "sqlite3_exec"));
    auto close = reinterpret_cast<int (*)(void*)>(dlsym(handle, "sqlite3_close"));
    void* running = nullptr;
    const auto path = work / u8"running ä.db";
    CHECK(open(reinterpret_cast<const char*>(path.u8string().c_str()), &running) == 0);
    CHECK(exec(running, "PRAGMA journal_mode = WAL; PRAGMA locking_mode = EXCLUSIVE; CREATE TABLE t (a, b); INSERT INTO t VALUES (X'00FF', 'late')", nullptr, nullptr, nullptr) == 0);
    std::string error, blob, text;
    {
        summit::ImportDatabase database(kLibrary);
        CHECK(database.Open(path, error) && database.HasTable("t") && !database.HasTable("u") && database.HasColumn("t", "b") && !database.HasColumn("t", "c"));
        CHECK(database.Query("SELECT a, b, NULL FROM t", [&](void* row) { blob = database.Text(row, 0); text = database.Text(row, 1) + database.Text(row, 2); }, error));
        CHECK(blob == std::string("\0\xff", 2) && text == "late" && !database.Query("SELECT x", [](void*) { }, error) && !error.empty());
        // Only this user can look into the folder of the copy.
        size_t copies = 0;
        for (const auto& entry : fs::directory_iterator(fs::temp_directory_path()))
            if (entry.path().filename().u8string().starts_with(u8"summit-import-")) {
                ++copies;
#ifndef _WIN32 // No such permissions: the user's temporary folder is private.
                CHECK((fs::status(entry.path()).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
            }
        CHECK(copies == 1);
    }
    close(running);
    summit::ImportDatabase missing(kLibrary), library("libsummit-no-such-thing.so");
    CHECK(!missing.Open(work / "none.db", error) && error.find("Could not copy none.db") == 0);
    CHECK(!library.Open(path, error) && error.find("SQLite") == 0);
    auto helpers = Quiet();
    helpers.sqliteLibrary = "libsummit-no-such-thing.so";
    WriteText(work / "bare/cookies.sqlite", "");
    const auto got = Read(At(Family::Firefox, work / "bare", work), Cookies, helpers);
    CHECK(got.notes.size() == 1 && got.notes[0].ends_with("so this database cannot be read."));
}

// WebKit's cookie jar on Windows, open in another connection as the network
// process has it.
static void CookieJar(const fs::path& work)
{
    void* handle = dlopen(kLibrary, RTLD_NOW);
    auto open = reinterpret_cast<int (*)(const char*, void**)>(dlsym(handle, "sqlite3_open"));
    auto exec = reinterpret_cast<int (*)(void*, const char*, void*, void*, char**)>(dlsym(handle, "sqlite3_exec"));
    auto close = reinterpret_cast<int (*)(void*)>(dlsym(handle, "sqlite3_close"));
    fs::create_directories(work);
    const auto path = work / u8"jär.sqlite";
    CookieCount count;
    std::string error;
    CHECK(!StoreCookies(path, {{"a", "1", "a.test", "/"}}, kLibrary, count, error) && !error.empty() && !fs::exists(path));
    void* engine = nullptr;
    CHECK(open(reinterpret_cast<const char*>(path.u8string().c_str()), &engine) == 0);
    const auto run = [&](const std::string& sql) { return exec(engine, sql.c_str(), nullptr, nullptr, nullptr) == 0; };
    // As CookieJarDB makes it.
    CHECK(run("PRAGMA journal_mode = WAL; CREATE TABLE Cookie (name TEXT NOT NULL, value TEXT, domain TEXT NOT NULL, path TEXT NOT NULL, expires INTEGER NOT NULL, "
        "size INTEGER NOT NULL, session INTEGER NOT NULL, httponly INTEGER NOT NULL DEFAULT 0, secure INTEGER NOT NULL DEFAULT 0, created REAL NOT NULL DEFAULT 0, "
        "samesite INTEGER NOT NULL DEFAULT 0, partitionkey TEXT NOT NULL DEFAULT '', lastupdated INTEGER NOT NULL DEFAULT CURRENT_TIMESTAMP, UNIQUE(name, domain, path, partitionkey));"
        "INSERT INTO Cookie (name, value, domain, path, expires, size, session) VALUES ('kept', 'mine', '.a.test', '/', 99999999999000, 8, 0), ('old', 'mine', 'a.test', '/', 1000, 7, 0), "
        "('now', 'mine', 'a.test', '/', 0, 7, 1)"));
    CHECK(!StoreCookies(path, {{"a", "1", "a.test", "/"}}, kLibrary, count, error) && error.find("format") != error.npos);
    CHECK(run("PRAGMA user_version = 3"));
    std::vector<Cookie> cookies {
        {"kept", "theirs", ".a.test", "/", "", 4102444800, false, false}, {"old", "theirs", "a.test", "/", "None", 4102444800, true, true},
        {"now", "theirs", "a.test", "/", "", 0, false, false}, {"quote'; DROP TABLE Cookie; --", "v'\"1", ".A.Test", "", "Strict", 0, true, false},
    };
    for (int i = 0; i < 450; ++i) cookies.push_back({"n" + std::to_string(i), "v", "many.test", "/x", "Lax", 4102444800, false, false});
    CHECK(StoreCookies(path, cookies, kLibrary, count, error) && count.added == 452 && count.kept == 2 && count.failed == 0);
    // The other connection sees them at once, and can write again.
    {
        summit::ImportDatabase jar(kLibrary);
        std::string rows;
        CHECK(jar.OpenInPlace(path, error));
        CHECK(jar.Query("SELECT name || '|' || value || '|' || domain || '|' || path || '|' || expires || '|' || size || '|' || session || '|' || httponly || '|' || secure || '|' || samesite || '|' || (created > 1000000000000) "
            "FROM Cookie WHERE domain != 'many.test' ORDER BY name", [&](void* row) { rows += jar.Text(row, 0) + "\n"; }, error));
        CHECK(rows == "kept|mine|.a.test|/|99999999999000|8|0|0|0|0|0\nnow|mine|a.test|/|0|7|1|0|0|0|0\n"
            "old|theirs|a.test|/|4102444800000|9|0|1|1|0|1\nquote'; DROP TABLE Cookie; --|v'\"1|.a.test|/|0|33|1|0|1|2|1\n");
    }
    CHECK(run("UPDATE Cookie SET value = 'x' WHERE name = 'n449'"));
    // What the engine would send (core/EngineCookies.h).
    CHECK(run("DELETE FROM Cookie; INSERT INTO Cookie (name, value, domain, path, expires, size, session, secure, partitionkey) VALUES "
        "('host', '1', 'www.shop.test', '/', 99999999999000, 5, 0, 0, ''), ('wide', '2', '.shop.test', '/', 0, 5, 1, 0, ''), ('deep', '3', '.shop.test', '/a/b', 99999999999000, 5, 0, 0, ''), "
        "('locked', '4', '.www.shop.test', '/', 99999999999000, 5, 0, 1, ''), ('late', '5', '.shop.test', '/', 1000, 5, 0, 0, ''), ('other', '6', 'shop.test', '/', 99999999999000, 5, 0, 0, ''), "
        "('part', '7', '.shop.test', '/', 99999999999000, 5, 0, 0, 'https://x.test'), ('bad', 'a;b', '.shop.test', '/', 99999999999000, 5, 0, 0, ''), ('evil', '8', 'notshop.test', '/', 99999999999000, 5, 0, 0, '')"));
    std::string header;
    CHECK(summit::CookieHeader(path, "https://WWW.shop.test:8443/a/b?q=/x", kLibrary, header, error) && header == "deep=3; host=1; wide=2; locked=4");
    CHECK(summit::CookieHeader(path, "http://www.shop.test/a/bc", kLibrary, header, error) && header == "host=1; wide=2");
    CHECK(summit::CookieHeader(path, "https://shop.test", kLibrary, header, error) && header == "wide=2; other=6");
    CHECK(!summit::CookieHeader(path, "https://a'b.test/", kLibrary, header, error) && header.empty());
    CHECK(!summit::CookieHeader(path, "file:///etc", kLibrary, header, error) && summit::CookieHeader(work / "none", "https://shop.test/", kLibrary, header, error) && header.empty());
    // Held by the other for longer than the wait: said, and nothing half done.
    CHECK(run("BEGIN IMMEDIATE"));
    count = {};
    CHECK(StoreCookies(path, {{"late", "1", "a.test", "/"}}, kLibrary, count, error) && count.failed == 1 && !count.added);
    CHECK(run("COMMIT"));
    close(engine);
}

static void PasswordFile()
{
    Imported got;
    std::string error;
    CHECK(ReadPasswordsCSV("\xEF\xBB\xBFname,url,username,password,note\r\nShop,https://shop.test/login,ann,\"a,\"\"b\"\"\nc\",\r\n\r\n"
        "Again,https://shop.test/,ann,other,\napp,android://x@com.example/,bob,pw,\nEmpty,https://none.test/,carl,,\nShort\nLast,http://last.test:8080/,,pw", got, error));
    CHECK(got.logins.size() == 2 && got.logins[0].origin == "https://shop.test" && got.logins[0].user == "ann" && got.logins[0].password == "a,\"b\"\nc");
    CHECK(got.logins.size() == 2 && got.logins[1].origin == "http://last.test:8080" && got.logins[1].user.empty() && got.logins[1].password == "pw");
    CHECK(got.notes.size() == 1 && got.notes[0].starts_with("2 rows were left out"));
    Imported firefox, none, other;
    CHECK(ReadPasswordsCSV("\"url\",\"username\",\"password\",\"httpRealm\"\n\"https://a.test\",\"u\",\"p\",\"\"", firefox, error) && firefox.logins.size() == 1);
    CHECK(!ReadPasswordsCSV("url,username,password\n", none, error) && error == "No accounts were found in the file.");
    CHECK(!ReadPasswordsCSV("<html>no</html>", other, error) && error.starts_with("This is not a password export"));
    CHECK(!ReadPasswordsCSV("", other, error));
}

static void Texts()
{
    summit::Profile profile;
    summit::ImportedBookmarks read;
    read.source = "Firefox";
    read.bookmarks.children.push_back({ 0, "A", "https://a.test/", false, 0, {} });
    summit::PageRecord page;
    page.url = "https://b.test/";
    page.visited = 1700000000;
    read.history.push_back(page);
    bool changed = false;
    CHECK(StoreBookmarks(profile, read, changed) == "Imported 1 bookmark, 1 folder from Firefox into the folder “Imported from Firefox” in Other Bookmarks. Added 1 page to History." && changed);
    CHECK(StoreBookmarks(profile, read, changed) == "Nothing new to import: every bookmark from Firefox is bookmarked already." && !changed);
    Source source;
    source.browser = "Firefox";
    Imported empty;
    std::vector<std::string> notes { "3 passwords from Firefox were not imported: …" };
    NoteMissing(source, Passwords | Cookies, empty, notes);
    CHECK(notes.size() == 2 && notes[1] == "Firefox has no cookies to import.");
}

// The default search engine (#827), in the shape Chromium 159 and Firefox 162
// write it, with only the fields that matter.
static void SearchEngineTests(const fs::path& work)
{
    int number = 0;
    const auto chromium = [&](const std::string& data, const char* browser = "Google Chrome", const char* file = "Preferences") {
        Source source;
        source.browser = browser;
        source.folder = work / ("engine-" + std::to_string(++number));
        WriteText(source.folder / file, data);
        return ReadSearchEngine(source);
    };
    const auto provider = [](const std::string& fields) { return "{\"default_search_provider_data\":{\"template_url_data\":{" + fields + "}}}"; };
    auto found = chromium(provider(R"("short_name":"Google","keyword":"google.com","prepopulate_id":1,"url":"{google:baseURL}search?q={searchTerms}&{google:RLZ}{google:originalQueryForSuggestion}sourceid=chrome&ie={inputEncoding}")"));
    CHECK(found.engine && found.engine->id == "google" && found.engine->name == "Google" && found.engine->address.empty() && found.note.empty());
    found = chromium(provider(R"("short_name":"Kagi","keyword":"kagi.com","prepopulate_id":0,"url":"https://kagi.com/search?q={searchTerms}","suggestions_url":"https://kagi.com/api/autosuggest?q={searchTerms}")"));
    CHECK(found.engine && found.engine->id.empty() && found.engine->name == "Kagi" && found.engine->address == "https://kagi.com/search?q=%s");
    // A Google search with settings of its own is not Summit's.
    found = chromium(provider(R"("short_name":"Google Web","prepopulate_id":0,"url":"https://www.google.com/search?udm=14&q={searchTerms}")"));
    CHECK(found.engine && found.engine->id.empty() && found.engine->address == "https://www.google.com/search?udm=14&q=%s");
    found = chromium(provider(R"("short_name":"DDG","prepopulate_id":0,"url":"https://duckduckgo.com/?q={searchTerms}")"));
    CHECK(found.engine && found.engine->id == "duckduckgo" && found.engine->name == "DuckDuckGo");
    // One that only claims to be Google's.
    found = chromium(provider(R"("short_name":"Google","prepopulate_id":1,"url":"https://google.example/search?q={searchTerms}")"));
    CHECK(found.engine && found.engine->id.empty() && found.engine->address == "https://google.example/search?q=%s");
    // Not taken over, and said.
    found = chromium(provider(R"("short_name":"Office","url":"http://search.office.test/?q={searchTerms}")"));
    CHECK(!found.engine && found.note == "Google Chrome searches with “Office”, which was left out: its address is not secure (https).");
    for (const char* url : {"https://a.test/", "https://{searchTerms}.test/", "https://a.test/?q={searchTerms}&p={searchTerms}", "javascript:alert({searchTerms})", "https://me@a.test/?q={searchTerms}"}) {
        found = chromium(provider("\"short_name\":\"Odd\",\"url\":\"" + std::string(url) + "\""));
        CHECK(!found.engine && found.note.starts_with("Google Chrome searches with “Odd”, which Summit cannot use."));
    }
    found = chromium(provider(R"("short_name":"Form","url":"https://a.test/?q={searchTerms}","search_url_post_params":"q={searchTerms}")"));
    CHECK(!found.engine && !found.note.empty());
    // Never changed; damaged; none.
    found = chromium("{\"profile\":{}}");
    CHECK(found.engine && found.engine->id == "google");
    found = chromium("{}", "Microsoft Edge");
    CHECK(found.engine && found.engine->id == "bing");
    CHECK(!chromium("{}", "Vivaldi").engine && !chromium("{\"default_search").engine && !chromium("[1]").engine);
    CHECK(!chromium("{}", "Google Chrome", "Other").engine);
    for (const char* odd : {"{\"default_search_provider_data\":7}", "{\"default_search_provider_data\":{\"template_url_data\":[]}}"}) chromium(odd);
    found = chromium(provider("\"short_name\":5,\"url\":{}"));
    CHECK(!found.engine && found.note.empty());
    // Windows keeps it in the other file.
    found = chromium(provider(R"("short_name":"Kagi","url":"https://kagi.com/search?q={searchTerms}")"), "Google Chrome", "Secure Preferences");
    CHECK(found.engine && found.engine->name == "Kagi");

    const auto firefox = [&](const std::string& json, bool whole = true) {
        std::string file("mozLz40\0", 8);
        for (int i = 0; i < 4; ++i) file += char(json.size() >> (8 * i) & 255);
        // One sequence of literals.
        file += '\xF0';
        for (auto rest = json.size() - 15;; rest -= 255) {
            file += char(std::min<size_t>(rest, 255));
            if (rest < 255) break;
        }
        file += json;
        Source source;
        source.browser = "Firefox";
        source.family = Family::Firefox;
        source.folder = work / ("engine-" + std::to_string(++number));
        WriteText(source.folder / "search.json.mozlz4", whole ? file : file.substr(0, file.size() / 2));
        return ReadSearchEngine(source);
    };
    const auto file = [](const std::string& meta) {
        return R"({"version":13,"engines":[{"id":"google","_name":"Google","_isConfigEngine":true,"_metaData":{}},{"id":"ecosia","_name":"Ecosia","_isConfigEngine":true},)"
            R"x({"id":"wikipedia-de","_name":"Wikipedia (de)","_isConfigEngine":true},)x"
            R"({"id":"5a6e","_name":"Mojeek","_metaData":{"alias":"mj"},"_urls":[{"params":[],"rels":["suggestions"],"template":"https://a.test/s?q={searchTerms}","type":"application/x-suggestions+json"},)"
            R"({"params":[{"name":"q","value":"{searchTerms}"},{"name":"enc","value":"{inputEncoding}"}],"template":"https://www.mojeek.com/search"}]},)"
            R"({"id":"77","_name":"Form","_urls":[{"params":[{"name":"q","value":"{searchTerms}"}],"template":"https://a.test/","method":"POST"}]}],"metaData":)" + meta + "}";
    };
    found = firefox(file(R"({"defaultEngineId":"","appDefaultEngineId":"google"})"));
    CHECK(found.engine && found.engine->id == "google");
    found = firefox(file(R"({"defaultEngineId":"5a6e","appDefaultEngineId":"google"})"));
    CHECK(found.engine && found.engine->id.empty() && found.engine->name == "Mojeek" && found.engine->address == "https://www.mojeek.com/search?q=%s&enc=UTF-8");
    found = firefox(file(R"({"defaultEngineId":"ecosia"})"));
    CHECK(found.engine && found.engine->address == "https://www.ecosia.org/search?q=%s");
    found = firefox(file(R"({"defaultEngineId":"wikipedia-de"})"));
    CHECK(!found.engine && found.note == "Firefox searches with “Wikipedia (de)”, which Summit does not know. It can be added in " SUMMIT_SETTINGS ".");
    found = firefox(file(R"({"current":"Google"})"));
    CHECK(found.engine && found.engine->id == "google");
    CHECK(!firefox(file(R"({"defaultEngineId":"77"})")).engine && !firefox(file(R"({"defaultEngineId":"none"})")).engine && !firefox(file("7")).engine);
    CHECK(!firefox(file(R"({"defaultEngineId":"google"})"), false).engine);

    // Taking it over.
    summit::Profile profile;
    profile.ApplySearchSettings();
    const FoundEngine kagi{"", "Kagi", "https://kagi.com/search?q=%s"}, google{"google", "Google", ""};
    CHECK(!UsesSearchEngine(profile, kagi) && !UsesSearchEngine(profile, google) && UsesSearchEngine(profile, {"duckduckgo", "DuckDuckGo", ""}));
    CHECK(UseSearchEngine(profile, kagi).empty() && UsesSearchEngine(profile, kagi) && profile.customEngines.size() == 1);
    CHECK(summit::CurrentSearchEngine().name == "Kagi" && summit::CurrentSearchEngine(true).id == "duckduckgo" && profile.privateSearchEngine == "duckduckgo");
    CHECK(UseSearchEngine(profile, google).empty() && profile.searchEngine == "google" && profile.privateSearchEngine == "duckduckgo");
    // The same engine again, not another one.
    CHECK(UseSearchEngine(profile, kagi).empty() && profile.customEngines.size() == 1 && summit::CurrentSearchEngine().name == "Kagi");
    CHECK(!UseSearchEngine(profile, {"", "Plain", "http://a.test/?q=%s"}).empty() && !UseSearchEngine(profile, {"gone", "Gone", ""}).empty());
    CHECK(profile.customEngines.size() == 1 && summit::CurrentSearchEngine().name == "Kagi");
    summit::Profile().ApplySearchSettings();
}

// Arc on Windows (#827): favorites, pinned tabs and folders, open tabs.
static void ArcTests(const fs::path& work)
{
    const auto arc = work / "arclocal/Packages/TheBrowserCompany.Arc_abc123/LocalCache/Local/Arc";
    WriteText(arc / "StorableSidebar.json", R"json({"version":1,"firebaseSyncState":{},"sidebar":{"containers":[{"global":{}},{
"topAppsContainerIDs":[{"default":true},"FAV",{"custom":{"_0":{"directoryBasename":"Profile 1","machineID":"m"}}},"FAV1"],
"spaces":["S1",{"id":"S1","title":"Home","profile":{"default":true},"containerIDs":["unpinned","U1","pinned","P1"],"newContainerIDs":[{"unpinned":{"_0":{"shared":{}}}},"U1",{"pinned":{}},"P1"]},
"S2",{"id":"S2","title":"Work","profile":{"custom":{"_0":{"directoryBasename":"Profile 1","machineID":"m"}}},"containerIDs":["pinned","P2","unpinned","U2"]},
"S3",{"id":"S3","profile":{"default":true},"newContainerIDs":[{"pinned":{}},"P3",{"unpinned":{}},"U3"]}],
"items":["FAV",{"id":"FAV","parentID":null,"childrenIds":["f1"],"title":null,"data":{"itemContainer":{"containerType":{"topApps":{"_0":{"default":true}}}}}},
"f1",{"id":"f1","parentID":"FAV","childrenIds":[],"title":null,"data":{"tab":{"savedURL":"https://mail.example/","savedTitle":"Mail","timeLastActiveAt":1}}},
"FAV1",{"id":"FAV1","parentID":null,"childrenIds":[],"data":{"itemContainer":{}}},
"P1",{"id":"P1","childrenIds":["p1","folder","split"],"data":{"itemContainer":{}}},
"p1",{"id":"p1","parentID":"P1","childrenIds":[],"title":"My news","data":{"tab":{"savedURL":"https://news.example/","savedTitle":"News"}}},
"folder",{"id":"folder","parentID":"P1","childrenIds":["p2","note","folder"],"title":"Reading","data":{"list":{}}},
"p2",{"id":"p2","parentID":"folder","childrenIds":[],"title":null,"data":{"tab":{"savedURL":"https://read.example/a","savedTitle":"An article"}}},
"note",{"id":"note","parentID":"folder","childrenIds":[],"title":"Note","data":{"note":{}}},
"split",{"id":"split","parentID":"P1","childrenIds":["l","r"],"title":null,"data":{"splitView":{"layoutOrientation":"horizontal"}}},
"l",{"id":"l","parentID":"split","childrenIds":[],"data":{"tab":{"savedURL":"https://left.example/","savedTitle":"Left"}}},
"r",{"id":"r","parentID":"split","childrenIds":[],"data":{"tab":{"savedURL":"https://right.example/","savedTitle":"Right"}}},
"U1",{"id":"U1","childrenIds":["o1","o2"],"data":{"itemContainer":{}}},
"o1",{"id":"o1","parentID":"U1","childrenIds":[],"data":{"tab":{"savedURL":"https://open.example/1","savedTitle":"Open 1"}}},
"o2",{"id":"o2","parentID":"U1","childrenIds":[],"data":{"tab":{"savedURL":"arc://settings","savedTitle":"Settings"}}},
"P2",{"id":"P2","childrenIds":["w1"],"data":{"itemContainer":{}}},
"w1",{"id":"w1","parentID":"P2","childrenIds":[],"title":"Wiki","data":{"tab":{"savedURL":"https://wiki.example/","savedTitle":"x"}}},
"U2",{"id":"U2","childrenIds":[],"data":{"itemContainer":{}}},
"P3",{"id":"P3","childrenIds":[],"data":{"itemContainer":{}}},
"U3",{"id":"U3","childrenIds":[],"data":{"itemContainer":{}}},
"late",{"id":"late","parentID":"U3","childrenIds":[],"data":{"tab":{"savedURL":"https://open.example/3","savedTitle":"Open 3"}}}]}]}})json");
    WriteText(arc / "User Data/Default/Preferences", "{}");
    WriteText(arc / "User Data/Default/History", "");
    WriteText(arc / "User Data/Profile 1/Preferences", "{}");
    WriteText(work / "arclocal/Packages/Another.App_1/readme", "x");
    Folders folders;
    folders.local = work / "arclocal";
    const auto sources = FindSources(folders);
    CHECK(sources.size() == 2);
    const auto* home = Find(sources, "Arc — Default");
    const auto* office = Find(sources, "Arc — Profile 1");
    CHECK(home && home->lastUsed && home->kinds == (BookmarksAndHistory | OpenTabs) && office && !office->lastUsed);
    if (!home || !office) return;
    const auto show = [](const summit::BookmarkNode& folder) {
        std::string text;
        std::function<void(const summit::BookmarkNode&)> add = [&](const auto& node) {
            for (const auto& child : node.children) {
                text += child.title + (child.folder ? "(" : "=" + child.url);
                if (child.folder) { add(child); text += ")"; }
                text += " ";
            }
        };
        add(folder);
        return text;
    };
    summit::BookmarkImportOptions options;
    options.sqliteLibrary = kLibrary;
    summit::ImportedBookmarks read;
    std::vector<std::string> notes;
    std::string error;
    // The empty History is no database: said, and the rest comes.
    CHECK(ReadBookmarks(*home, options, read, error, notes) && error.empty() && read.source == "Arc");
    CHECK(show(read.bookmarks) == "Favorites(Mail=https://mail.example/ ) Home(My news=https://news.example/ Reading(An article=https://read.example/a ) "
        "Left=https://left.example/ Right=https://right.example/ ) ");
    CHECK(!notes.empty() && notes.back() == "1 item in Arc’s sidebar isn’t a web page (a note or an easel, for example) and was left out.");
    const auto got = Read(*home, OpenTabs, Quiet());
    CHECK(got.notes.empty() && got.windows.size() == 2 && got.windows[0].tabs.size() == 2 && got.windows[0].selected == 1);
    if (got.windows.size() == 2 && got.windows[0].tabs.size() == 2) {
        CHECK(got.windows[0].tabs[0].pinned && got.windows[0].tabs[0].url == "https://mail.example/" && !got.windows[0].tabs[1].pinned);
        CHECK(got.windows[1].tabs.size() == 1 && got.windows[1].tabs[0].title == "Open 3");
    }
    notes.clear();
    CHECK(ReadBookmarks(*office, options, read, error, notes) && notes.empty() && show(read.bookmarks) == "Work(Wiki=https://wiki.example/ ) ");
    CHECK(Read(*office, OpenTabs, Quiet()).windows.empty());
    // Damaged, or of a form that is not known: said.
    for (const auto* broken : { "{", "[]", "{\"sidebar\":{\"containers\":[{\"items\":5,\"spaces\":[1]}]}}" }) {
        WriteText(arc / "StorableSidebar.json", broken);
        notes.clear();
        ReadBookmarks(*office, options, read, error, notes);
        CHECK(notes.size() == 1 && notes[0] == "The pinned tabs of Arc could not be read. Close it and import again.");
        CHECK(Read(*office, OpenTabs, Quiet()).notes.size() == 1);
    }
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const fs::path fixtures = fs::path(argv[1]) / "tests/fixtures/browser-import";
    if (void* handle = dlopen(kLibrary, RTLD_NOW)) dlclose(handle);
    else { std::cout << "SQLite is not installed: skipped\n"; return 0; }
    const fs::path work = summit::MakeTestFolder("summit-browser-import-tests");
    if (work.empty()) return 2;
    const auto tmp = work / "tmp";
    fs::create_directory(tmp);
    // Count only this process's database copies, even when other imports
    // run concurrently. Windows chooses TMP before TEMP and ignores TMPDIR.
#ifdef _WIN32
    if (_wputenv_s(L"TMP", tmp.c_str()) || _wputenv_s(L"TEMP", tmp.c_str())) return 2;
#else
    if (setenv("TMPDIR", tmp.c_str(), 1)) return 2;
#endif
    if (!fs::equivalent(fs::temp_directory_path(), tmp)) return 2;
    ChromiumTests(fixtures, work);
    WindowsTests(work);
    FirefoxTests(fixtures, work);
    FalkonTests(fixtures, work);
    DiscoveryTests(work);
    FormatTests(fixtures);
    DatabaseTests(work);
    CookieJar(work / "jar");
    PasswordFile();
    Texts();
    SearchEngineTests(work);
    ArcTests(work);
    // No copy of a database stays behind.
    CHECK(fs::is_empty(work / "tmp"));
    fs::remove_all(work);
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
