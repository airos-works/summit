#pragma once
// Cookies from the engine's own store where its API cannot give them:
// WebKit's C API on Windows has no call for it. For Summit's requests to a
// site as the browser would make them (live folders, #737).
#include <filesystem>
#include <string>

namespace summit {

// The Cookie header the engine would send to url as a page of its own site:
// the cookies of the host and its domains that have not run out, the longest
// path first; none that are partitioned. jar: the store of the curl network
// backend (Cookies.sqlite), which another process may have open. False when
// it cannot be read or has an unknown form. Never log the header.
bool CookieHeader(const std::filesystem::path& jar, const std::string& url, const std::string& sqliteLibrary, std::string& header, std::string& error);

} // namespace summit
