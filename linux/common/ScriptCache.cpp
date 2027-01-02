#include "ScriptCache.h"

#include <charconv>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <openssl/sha.h>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace summit::desktop::scriptcache {
namespace fs = std::filesystem;

namespace {
constexpr const char* kSealed = ".sealed";
constexpr const char* kFolderVariable = "WEBKIT_HAIKU_BYTECODE_CACHE";
// The engine numbers a container's session so (webExtensionContainerSessionID()).
constexpr uint64_t kContainerSessions = uint64_t { 1 } << 48;
fs::path gFolder;

std::vector<fs::path> EntriesOf(const fs::path& folder)
{
    std::vector<fs::path> entries;
    std::error_code error;
    for (fs::directory_iterator at(folder, error), end; !error && at != end; at.increment(error))
        entries.push_back(at->path());
    return entries;
}

// A session in hexadecimal digits: whose it is.
std::optional<uint32_t> ContainerOf(std::string_view digits)
{
    uint64_t session = 0;
    const char* end = digits.data() + digits.size();
    const auto read = std::from_chars(digits.data(), end, session, 16);
    if (read.ec != std::errc() || read.ptr != end)
        return std::nullopt;
    if (session > kContainerSessions && session - kContainerSessions <= UINT32_MAX)
        return static_cast<uint32_t>(session - kContainerSessions);
    return 0;
}

void RemoveSite(const fs::path& site, int64_t since)
{
    std::error_code ignored;
    if (since <= 0) {
        fs::remove_all(site, ignored);
        return;
    }
    // The engine sets a file's time when it is read, too.
    for (const auto& file : EntriesOf(site)) {
        struct stat info;
        if (!lstat(file.c_str(), &info) && info.st_mtime >= since)
            fs::remove(file, ignored);
    }
    // Only when nothing is left in it.
    rmdir(site.c_str());
}

std::set<std::string> SiteFolders(const std::string& salt, const std::set<std::string>& sites)
{
    std::set<std::string> folders;
    for (const auto& site : sites)
        folders.insert(SiteFolder(salt, site));
    return folders;
}
} // namespace

std::string SiteFolder(const std::string& salt, const std::string& site)
{
    const std::string text = salt + site;
    unsigned char digest[SHA_DIGEST_LENGTH];
    SHA1(reinterpret_cast<const unsigned char*>(text.data()), text.size(), digest);
    std::string name;
    for (const unsigned char byte : digest) {
        name += "0123456789ABCDEF"[byte >> 4];
        name += "0123456789ABCDEF"[byte & 15];
    }
    return name;
}

std::optional<Owner> OwnerOf(const std::string& name)
{
    const size_t dash = name.rfind('-');
    if (dash == std::string::npos || !dash || dash + 1 == name.size())
        return std::nullopt;
    const auto container = ContainerOf(std::string_view(name).substr(dash + 1));
    if (!container)
        return std::nullopt;
    return Owner { name.substr(0, dash), *container };
}

void RemoveIn(const fs::path& folder, const Removal& removal)
{
    std::ifstream file(folder / "salt", std::ios::binary);
    const std::string salt { std::istreambuf_iterator<char>(file), { } };
    const auto sites = SiteFolders(salt, removal.sites), kept = SiteFolders(salt, removal.kept);
    const auto stays = [&](const std::string& site, const std::set<std::string>& only, const std::set<std::string>& but) {
        return only.empty() ? but.contains(site) : !only.contains(site);
    };
    for (const auto& engine : EntriesOf(folder)) {
        for (const auto& entry : EntriesOf(engine)) {
            const auto name = entry.filename().string();
            if (const auto container = ContainerOf(name)) {
                for (const auto& site : *container == removal.container ? EntriesOf(entry) : std::vector<fs::path>()) {
                    if (!stays(site.filename().string(), sites, kept))
                        RemoveSite(site, removal.since);
                }
            } else if (const auto owner = OwnerOf(name); owner && owner->container == removal.container && !stays(owner->site, removal.sites, removal.kept))
                RemoveSite(entry, removal.since);
        }
    }
}

void RemoveContainersIn(const fs::path& folder, const std::function<bool(uint32_t)>& gone)
{
    for (const auto& engine : EntriesOf(folder))
        for (const auto& entry : EntriesOf(engine)) {
            const auto name = entry.filename().string();
            auto container = ContainerOf(name);
            if (const auto owner = container ? std::nullopt : OwnerOf(name))
                container = owner->container;
            if (container && *container && gone(*container))
                RemoveSite(entry, 0);
        }
}

void Start(const fs::path& cacheFolder)
{
    const char* setting = std::getenv("SUMMIT_BYTECODE_CACHE");
    const auto folder = cacheFolder / "compiled-scripts";
    auto sealed = folder;
    sealed += kSealed;
    std::error_code ignored;
    if (setting && std::strcmp(setting, "1")) {
        gFolder.clear();
        unsetenv(kFolderVariable);
        fs::remove_all(folder, ignored);
        fs::remove_all(sealed, ignored);
        return;
    }
    // The last run ended with Seal().
    if (fs::is_directory(sealed, ignored)) {
        fs::remove_all(folder, ignored);
        fs::rename(sealed, folder, ignored);
    } else if (!fs::is_directory(folder, ignored))
        fs::remove(folder, ignored);
    gFolder = folder;
    setenv(kFolderVariable, folder.c_str(), 1);
}

void Seal()
{
    if (gFolder.empty() || gFolder.extension() == kSealed)
        return;
    std::error_code ignored;
    auto sealed = gFolder;
    sealed += kSealed;
    fs::remove_all(sealed, ignored);
    fs::rename(gFolder, sealed, ignored);
    // A writer may have made the folder anew in between.
    for (int i = 0; i < 20; ++i) {
        const int file = open(gFolder.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (file >= 0) {
            close(file);
            break;
        }
        fs::remove_all(gFolder, ignored);
    }
    gFolder = sealed;
}

void Remove(const Removal& removal)
{
    if (!gFolder.empty())
        RemoveIn(gFolder, removal);
}

void RemoveContainers(const std::function<bool(uint32_t)>& gone)
{
    if (!gFolder.empty())
        RemoveContainersIn(gFolder, gone);
}

} // namespace summit::desktop::scriptcache
