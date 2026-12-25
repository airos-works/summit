#include "ScriptCache.h"

#include <charconv>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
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
} // namespace

std::optional<Owner> OwnerOf(const std::string& name)
{
    const size_t dash = name.rfind('-');
    if (dash == std::string::npos || !dash || dash + 1 == name.size())
        return std::nullopt;
    uint64_t session = 0;
    const char* end = name.data() + name.size();
    const auto read = std::from_chars(name.data() + dash + 1, end, session, 16);
    if (read.ec != std::errc() || read.ptr != end)
        return std::nullopt;
    Owner owner { name.substr(0, dash), 0 };
    if (session > kContainerSessions && session - kContainerSessions <= UINT32_MAX)
        owner.container = static_cast<uint32_t>(session - kContainerSessions);
    return owner;
}

void RemoveIn(const fs::path& folder, const Removal& removal)
{
    std::error_code ignored;
    for (const auto& engine : EntriesOf(folder)) {
        for (const auto& site : EntriesOf(engine)) {
            const auto owner = OwnerOf(site.filename().string());
            if (!owner || owner->container != removal.container)
                continue;
            if (removal.sites.empty() ? removal.kept.contains(owner->site) : !removal.sites.contains(owner->site))
                continue;
            if (removal.since <= 0) {
                fs::remove_all(site, ignored);
                continue;
            }
            // The engine sets a file's time when it is read, too.
            for (const auto& file : EntriesOf(site)) {
                struct stat info;
                if (!lstat(file.c_str(), &info) && info.st_mtime >= removal.since)
                    fs::remove(file, ignored);
            }
        }
    }
}

void Start(const fs::path& cacheFolder)
{
    const char* setting = std::getenv("SUMMIT_BYTECODE_CACHE");
    const auto folder = cacheFolder / "compiled-scripts";
    auto sealed = folder;
    sealed += kSealed;
    std::error_code ignored;
    if (!setting || std::strcmp(setting, "1")) {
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

} // namespace summit::desktop::scriptcache
