#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>

// The compiled code of sites' scripts, which the engine's network process can
// keep on disk (#1074): <folder>/<engine>/<session>/<site>/<script>, the session
// in hexadecimal digits and the site as SiteFolder() names it with the bytes of
// <folder>/salt (WebKit's SummitBytecodeCache.cpp). Engines before that had
// <engine>/<site>-<session>/<script>. They go with the cache; WebKit's own
// clearing does not know them.
namespace summit::desktop::scriptcache {

struct Removal {
    // Whose: a container's (0: the profile's own).
    uint32_t container = 0;
    // Only these sites, or, when there are none, all but the kept ones.
    std::set<std::string> sites, kept;
    // Only files used since then (seconds since 1970); 0: all.
    int64_t since = 0;
};

// Before the first page: tells the engine the folder, in the profile's cache.
// SUMMIT_BYTECODE_CACHE=0 turns it off and removes what an
// earlier start left.
void Start(const std::filesystem::path& cacheFolder);

// Of the folder Start() was given; nothing before that.
void Remove(const Removal&);

// Those of containers that are gone.
void RemoveContainers(const std::function<bool(uint32_t container)>& gone);

// Before what is cleared at quit: the engine can write no more in this run. It
// writes a script some seconds after it ran, in another process, and would do
// so behind the clearing. The folder gets another name, which Remove() then
// uses, and an empty file has its place. The next Start() takes both back.
void Seal();

// The work of Remove().
void RemoveIn(const std::filesystem::path& folder, const Removal&);
void RemoveContainersIn(const std::filesystem::path& folder, const std::function<bool(uint32_t container)>& gone);

// The site and container of a folder's name; none: not one of the engine's.
struct Owner {
    std::string site;
    uint32_t container = 0;
};
std::optional<Owner> OwnerOf(const std::string& folderName);

// The name of a site's folder: SHA-1 of the salt and the site, in capitals.
std::string SiteFolder(const std::string& salt, const std::string& site);

} // namespace summit::desktop::scriptcache
