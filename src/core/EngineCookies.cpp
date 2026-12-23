#include "core/EngineCookies.h"
#include "core/ImportDatabase.h"

#include <algorithm>
#include <chrono>

namespace summit {

bool CookieHeader(const std::filesystem::path& jar, const std::string& url, const std::string& sqliteLibrary, std::string& header, std::string& error)
{
    header.clear();
    const auto scheme = url.find("://");
    const bool secure = url.starts_with("https://");
    if (scheme == url.npos || (!secure && !url.starts_with("http://"))) {
        error = "not a web address";
        return false;
    }
    const auto start = scheme + 3, end = std::min(url.find_first_of("/?#", start), url.size());
    auto host = url.substr(start, end - start);
    if (const auto port = host.find(':'); port != host.npos) host.resize(port);
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : char(c); });
    // Only these letters: the names go into the statement below.
    if (host.empty() || host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-_") != host.npos) {
        error = "not a host name";
        return false;
    }
    auto path = end < url.size() && url[end] == '/' ? url.substr(end, url.find_first_of("?#", end) - end) : std::string("/");
    // The host's own, and its domains' (kept with a dot in front).
    std::string domains = "'" + host + "'";
    if (host.find_first_not_of("0123456789.") != host.npos)
        for (size_t at = 0; at != host.npos; at = host.find('.', at + 1)) domains += ",'" + std::string(at ? "" : ".") + host.substr(at) + "'";
    // Before the engine's first cookie there is none to send.
    if (std::error_code missing; !std::filesystem::exists(jar, missing) && !missing) return true;
    ImportDatabase database(sqliteLibrary);
    if (!database.OpenInPlace(jar, error)) return false;
    int64_t version = -1;
    if (!database.Query("PRAGMA user_version", [&](void* row) { version = database.Int(row, 0); }, error)) return false;
    if (version != 3) {
        error = "the cookie store has a format this version does not know";
        return false;
    }
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    return database.Query("SELECT name, value, path FROM Cookie WHERE domain IN (" + domains + ") AND partitionkey = '' AND (session = 1 OR expires > "
            + std::to_string(now) + ")" + (secure ? "" : " AND secure = 0") + " ORDER BY length(path) DESC, created, rowid",
        [&](void* row) {
            const auto under = database.Text(row, 2);
            if (path != under && !(path.starts_with(under) && (under.ends_with('/') || path[under.size()] == '/'))) return;
            const auto cookie = database.Text(row, 0) + "=" + database.Text(row, 1);
            if (cookie.find_first_of("\r\n;") != cookie.npos) return;
            header += (header.empty() ? "" : "; ") + cookie;
        }, error);
}

} // namespace summit
