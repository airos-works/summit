#pragma once
#include "BookmarkIO.h"
#include "CloudSync.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Bringing passwords, cookies and open tabs from another browser on this
// device (#726), next to BookmarkIO's bookmarks and history.
//
// How a front end uses it:
//  1. The import window lists FindSources(): one row per profile, Label() as
//     its text, and a check box for each kind in `kinds` (KindName). Finding
//     them reads names only. Nothing else is read before the user chose a
//     profile, chose what to bring and pressed Import.
//  2. For Bookmarks, call ReadBookmarks(), or ReadImport(source.bookmarks, …)
//     of BookmarkIO as for a chosen file, with imported.source = source.browser.
//  3. For the rest, call Read(source, kinds, helpers) in a thread of its
//     own: it copies databases and derives keys, and a helper may wait for
//     the user. The helpers are called in that thread.
//  4. Put what comes back away: logins into the platform's password store
//     as its "Import passwords" does (an account that is there already keeps
//     its password unless the user said to replace), cookies into the
//     ordinary window's cookie store (never a private or Tor one; a cookie
//     that is there already stays), windows as new windows or tabs, loaded
//     when they are first shown.
//  5. Show counts, then every line of `notes` as it is: what could not be
//     read and what the user can do. They never hold a secret or an address.
//  6. Let go of Imported at once; it wipes passwords and cookies.
//
// Never write any of it to a log or a file of your own.
namespace summit { struct Profile; }
namespace summit::importing {
enum Kind : uint32_t { Passwords = 1, Cookies = 2, OpenTabs = 4, BookmarksAndHistory = 8 };
// "Passwords", "Cookies (stay signed in)", "Open tabs", "Bookmarks and history".
const char* KindName(Kind kind);

enum class Family { Chromium, Firefox, Falkon, Ardia };

struct Source {
    std::string browser;  // "Google Chrome"
    std::string profile;  // "Work"; empty when the browser has only one
    Family family = Family::Chromium;
    uint32_t kinds = 0;   // what this profile has
    bool lastUsed = false; // the one to choose first
    std::filesystem::path folder;    // the profile's
    std::filesystem::path root;      // Chromium: where Local State is
    std::filesystem::path bookmarks; // for ReadImport
    // Linux, Chromium: whose key to ask the keyring for.
    std::string application, product;
    // Arc: the file with its favorites, pinned tabs and open tabs.
    std::filesystem::path sidebar {};
    // The Firefox family also includes Zen, with a separate session file.
    bool zen = false;
    // "Google Chrome — Work"
    std::string Label() const;
};

// Where this user's browsers keep their profiles. A folder that is empty is
// not looked in.
struct Folders {
    std::filesystem::path home;    // Linux: also Flatpak's and Snap's folders in it
    std::filesystem::path config;  // Linux: $XDG_CONFIG_HOME or ~/.config
    std::filesystem::path settings; // air/OS and Haiku: ~/config/settings
    std::filesystem::path local, roaming; // Windows: %LOCALAPPDATA%, %APPDATA%
    std::filesystem::path data {}; // Linux: $XDG_DATA_HOME or ~/.local/share
    static Folders Here();
};
// This user's browser profiles, in a fixed order of browsers.
std::vector<Source> FindSources(const Folders& folders = Folders::Here());

struct Helpers {
    // SQLite's library, "" for the system's own.
    std::string sqliteLibrary;
    // Linux: the secret(s) a Chromium browser saved in the desktop's
    // keyring. Secret Service: items with the attribute application =
    // `application` (schemas chrome_libsecret_os_crypt_password_v2 and
    // …_password), unlocked with the desktop's own prompt. KWallet: folder
    // "<product> Keys", entry "<product> Safe Storage". Empty when there is
    // none or the user refused. Asked once at most, only when needed.
    std::function<std::vector<std::string>(const std::string& application, const std::string& product)> keyring;
    // Windows: CryptUnprotectData without a prompt, for this user.
    std::function<bool(std::string_view sealed, std::string& clear)> unprotect;
    // Firefox with a primary password: ask for it, `again` after a wrong
    // one. nullopt when the user cancels: passwords are then left out.
    std::function<std::optional<std::string>(bool again)> primaryPassword;
    // Checked now and then; true stops the import.
    std::function<bool()> cancelled;
};

struct Cookie {
    std::string name, value;
    std::string domain; // ".example.com" for its subdomains too, else that host only
    std::string path;
    std::string sameSite; // "None", "Lax", "Strict", or "" when the site did not say
    int64_t expires = 0;  // seconds since 1970; 0 ends with the session
    bool secure = false, httpOnly = false;
};
struct Tab {
    std::string url, title; // the title can be empty: show the address
    bool pinned = false;
};
struct Window {
    std::vector<Tab> tabs;
    size_t selected = 0;
};

struct Imported {
    // One per origin and user, as the password store and Sync want them.
    std::vector<sync::Login> logins;
    // Left out: expired ones, and those kept apart for one site inside
    // another (partitioned) or for a Firefox container.
    std::vector<Cookie> cookies;
    // Only http and https pages.
    std::vector<Window> windows;
    std::vector<std::string> notes; // whole sentences for the user

    Imported() = default;
    Imported(Imported&&) = default;
    Imported& operator=(Imported&&) = delete;
    ~Imported();
};
Imported Read(const Source& source, uint32_t kinds, const Helpers& helpers);
// Step 2 for a browser's profile: ReadImport() of source.bookmarks, and what
// Arc or Zen pins, a folder for each space. Lines for the user go into notes.
bool ReadBookmarks(const Source& source, const BookmarkImportOptions& options, ImportedBookmarks& imported, std::string& error,
    std::vector<std::string>& notes);

// The search engine a browser searches with (#827): ReadSearchEngine() once
// Import was pressed (it reads two small files and may run on any thread).
// Show what it found by name, with a button to use it in Summit: nothing is
// changed without that, and nothing is shown when UsesSearchEngine() says that
// Summit has it already. `note` is a line for the notes: why an engine cannot
// be taken over.
struct FoundEngine {
    std::string id;      // one of Summit's own ("google"), or empty
    std::string name;    // "Kagi", for a sentence or a button
    std::string address; // https, with %s; empty with an id
};
struct EngineAnswer {
    std::optional<FoundEngine> engine;
    std::string note;
};
EngineAnswer ReadSearchEngine(const Source& source);
bool UsesSearchEngine(const Profile& profile, const FoundEngine& engine);
// Makes it Summit's: the engine of the user's own with this address, or a new
// one. Private windows keep the engine they had, also when that was "the same
// as in normal windows". Returns what went wrong, or "" (save the profile).
std::string UseSearchEngine(Profile& profile, const FoundEngine& engine);

// A password export (CSV) of a browser or a password manager: columns named
// url, username and password. False when no account is in it.
bool ReadPasswordsCSV(std::string_view text, Imported& imported, std::string& error);

// ---- Putting it away, for the front ends that share a way to ----

// Bookmarks into a folder of their own, and the history. Returns what came
// along, for the user ("" when neither was there).
std::string StoreBookmarks(Profile& profile, const ImportedBookmarks& read, bool& changed);
// "Firefox has no cookies to import.", for what was chosen and is not there
// unless a note says why.
void NoteMissing(const Source& source, uint32_t kinds, const Imported& imported, std::vector<std::string>& notes);
// "1 password", "3 passwords".
std::string CountText(size_t number, const char* one, const char* many);

// Cookies into the file where WebKit's curl network layer keeps them
// (CookieJarDB), for Windows: the engine has no call for it there. It reads
// the file for every request, so they count at once, also while it runs.
// False when the file is not there or not of the version known here; nothing
// was changed then.
struct CookieCount { size_t added = 0, kept = 0, failed = 0; };
bool StoreCookies(const std::filesystem::path& jar, const std::vector<Cookie>& cookies, const std::string& sqliteLibrary, CookieCount& count, std::string& error);

// The parts, for the tests. False or nullopt for damaged data.
bool ParseChromiumSession(std::string_view data, std::vector<Window>& windows);
bool ParseFirefoxSession(std::string_view data, std::vector<Window>& windows); // .jsonlz4
bool ParseFalkonSession(std::string_view data, std::vector<Window>& windows);  // session.dat
std::optional<std::string> DecodeLz4(std::string_view block, size_t size);
}
