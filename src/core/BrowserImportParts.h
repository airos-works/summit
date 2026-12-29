#pragma once
#include "BrowserImport.h"
#include <map>

// What BrowserImport's files share. Not for front ends.
namespace summit::importing {
constexpr uintmax_t kMaxFile = 256 * 1024 * 1024;
constexpr int64_t kWindowsEpoch = 11644473600; // 1601 to 1970, seconds
constexpr size_t kMaxTabs = 2000;

bool ReadWhole(const std::filesystem::path& path, std::string& data);
bool IsUTF8(std::string_view text);
std::string FromUTF16(std::string_view bytes, bool bigEndian);
bool WebPage(std::string_view url);
// "1 password", "12 passwords".
std::string Count(size_t count, const char* one, const char* many);

// Ciphers; keys and clear text are the caller's to erase.
enum class Block { AES128, AES256, TripleDES };
std::string DeriveKey(bool sha256, std::string_view password, std::string_view salt, int rounds, size_t size);
std::string Sha1(std::string_view data);
std::string HmacSha1(std::string_view key, std::string_view data);
std::string Sha256(std::string_view data);
std::string Sha384(std::string_view data);
// CBC with its padding checked and removed.
std::optional<std::string> OpenCbc(Block block, std::string_view key, std::string_view iv, std::string_view data);
// AES-256-GCM; the tag is the last 16 bytes of data.
std::optional<std::string> OpenGcm(std::string_view key, std::string_view nonce, std::string_view data, std::string_view header = {});

// Collects logins, one per origin and user: the first one added stays.
class LoginList {
public:
    explicit LoginList(Imported& into) : fInto(into) { }
    // False for an address that is not a website's (an app's, say).
    bool Add(std::string_view url, std::string user, std::string password);
private:
    Imported& fInto;
    std::map<std::pair<std::string, std::string>, bool> fKnown;
};

struct Job {
    const Source& source;
    const Helpers& helpers;
    Imported& out;
    bool Cancelled() const { return helpers.cancelled && helpers.cancelled(); }
    void Note(std::string text) { out.notes.push_back(std::move(text)); }
    // "Chrome’s passwords could not be read: … Close Chrome and try again."
    void CouldNotRead(const char* what, const std::string& error);
};
void ReadChromium(Job& job, uint32_t kinds);
void ReadChromiumCookies(Job& job);
void ReadFirefox(Job& job, uint32_t kinds);
void ReadFalkon(Job& job, uint32_t kinds);
bool ParseArdiaSession(std::string_view, std::vector<Window>&);
bool ParseArdiaBookmarks(std::string_view, BookmarkNode&);
void ReadArdiaTabs(Job&);
// What a browser's own files say of its search engine: the address with %s,
// or `known`, one of Summit's ids. Nothing when it has no name.
struct EngineEntry {
    std::string name, address, known;
};
// An OpenSearch template with %s for the text; what other braces hold is a
// browser's own, and most of it stands for nothing.
std::string PlainTemplate(std::string_view text);
EngineEntry ReadChromiumEngine(const Source& source);
EngineEntry ReadFirefoxEngine(const Source& source);
// A "mozLz40" file.
std::optional<std::string> OpenMozLz4(std::string_view data);
// What Arc's sidebar holds of the source's profile; nothing when it cannot be
// read. left: things that are no page.
struct ArcSidebar {
    std::vector<BookmarkNode> bookmarks; // folders: the favorites, each space's pinned tabs
    std::vector<Window> windows;         // each space's open tabs
    size_t left = 0;
};
std::optional<ArcSidebar> ReadArcSidebar(const Source& source);
struct ZenSidebar {
    std::vector<Window> windows;
    std::vector<BookmarkNode> bookmarks;
    bool recovered = false;
    bool skippedLocked = false;
};
std::vector<std::filesystem::path> ZenSessions(const std::filesystem::path& profile);
std::optional<ZenSidebar> ParseZenSidebar(std::string_view json);
std::optional<ZenSidebar> ReadZenSidebar(const Source&, const std::function<bool()>& cancelled = {});
// The newest session files of a profile, best first.
std::vector<std::filesystem::path> ChromiumSessions(const std::filesystem::path& profile, bool* encrypted = nullptr);
std::vector<std::filesystem::path> FirefoxSessions(const std::filesystem::path& profile);
}
