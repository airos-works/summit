#pragma once
#include "OwnConnections.h"
#include "CertificateRevocations.h"
#include "ListsManifest.h"
#include "SafeBrowsing.h"
#include <nlohmann/json.hpp>
#include <atomic>
#include <ctime>

namespace summit::safebrowsing {
inline std::filesystem::path ListPath(const std::filesystem::path& directory, const Feed& feed)
{
    return directory / (std::string(feed.name) + ".bin");
}

// No URL from settings can redirect a download. Ignore validators belonging
// to a different publisher (including a test server).
inline void RestoreFeeds(std::vector<Feed>& feeds, const nlohmann::json& settings)
{
    const auto saved = settings.find("feeds");
    if (saved == settings.end() || !saved->is_object()) return;
    for (auto& feed : feeds) {
        const auto it = saved->find(feed.name);
        if (it == saved->end() || !it->is_object()) continue;
        auto field = [&](const char* key) {
            const auto item = it->find(key);
            return item != it->end() && item->is_string() ? item->get<std::string>() : std::string();
        };
        if (field("url") != feed.urls.front()) continue;
        feed.etag = field("etag");
        feed.lastModified = field("lastModified");
        feed.verifiedDigest = field("verifiedDigest");
        if (auto time = it->find("updated"); time != it->end() && time->is_number_integer()) feed.updated = time->get<int64_t>();
    }
}

inline nlohmann::json SaveFeeds(const std::vector<Feed>& feeds)
{
    auto saved = nlohmann::json::object();
    for (const auto& feed : feeds)
        saved[feed.name] = { { "url", feed.urls.front() }, { "etag", feed.etag }, { "lastModified", feed.lastModified },
            { "verifiedDigest", feed.verifiedDigest }, { "updated", feed.updated } };
    return saved;
}

// The same worker and transport, even with site warnings turned off.
template<class Download>
int64_t UpdateRevocations(const std::filesystem::path& directory, ListMirror& mirror,
    Download (*fetch)(const std::string&, const std::string&, const std::string&, bool,
        const std::atomic<bool>&, std::string&), const std::atomic<bool>& stopping, std::string& error)
{
    // Summit's own connections (#625): asked again in an hour.
    if (!OwnConnectionAllowed("revocations")) {
        error = OwnConnectionOffText("revocations");
        return std::time(nullptr) + 3600;
    }
    return revocations::Refresh(directory, mirror, [&](const std::string& url) -> std::optional<std::string> {
        if (stopping) return {};
        std::string failure;
        auto response = fetch(url, {}, {}, false, stopping, failure);
        if (stopping || !failure.empty() || response.status != 200) return {};
        return std::move(response.body);
    }, std::time(nullptr), error);
}

// Called on the list worker. Each port supplies its own network transport.
// The result names the successful publisher, or is empty for an unchanged
// list. Failure leaves the working list and its validators intact.
template<class Download>
std::optional<std::string> UpdateFeed(Feed& feed, const std::filesystem::path& directory, Database& database,
    ListMirror& mirror, Download (*fetch)(const std::string&, const std::string&, const std::string&, bool,
        const std::atomic<bool>&, std::string&), const std::atomic<bool>& stopping, std::string& error)
{
    // Summit's own connections (#625): the lists Summit has stay in use.
    if (!OwnConnectionAllowed("site-warnings")) {
        error = OwnConnectionOffText("site-warnings");
        return std::nullopt;
    }
    const auto path = ListPath(directory, feed);
    std::error_code code;
    const bool have = database.Count(feed.list) && std::filesystem::exists(path, code);
    std::string reasons;
    for (const auto& url : feed.urls) {
        if (stopping) return std::nullopt;
        std::string failure;
        const bool conditional = have && url == feed.urls.front();
        std::string digest = have ? feed.verifiedDigest : "";
        Download download;
        if (feed.custom || !mirror.Try(std::string("safe-") + feed.name, download, [&](const auto& address, auto& reason) {
                return fetch(address, "", "", false, stopping, reason);
            }, failure, url, { {}, &digest }))
            download = fetch(url, conditional ? feed.etag : "", conditional ? feed.lastModified : "", feed.custom, stopping, failure);
        if (stopping) return std::nullopt;
        if (failure.empty() && have && download.status == 304) return std::string();
        if (failure.empty() && download.status != 200) failure = "HTTP status " + std::to_string(download.status);
        HashList list;
        if (failure.empty()) {
            list = HashList(ParseList(download.body, feed.list));
            // A captive portal or a truncated list must not replace a working one.
            if (list.Size() < (feed.custom ? 1u : 1000u)) failure = "only " + std::to_string(list.Size()) + " entries";
        }
        if (stopping) return std::nullopt;
        if (failure.empty()) list.Save(path, failure);
        if (!failure.empty()) {
            reasons += (reasons.empty() ? "" : "; ") + url + ": " + failure;
            continue;
        }
        database.SetList(feed.list, std::move(list));
        feed.etag = url == feed.urls.front() ? download.etag : "";
        feed.lastModified = url == feed.urls.front() ? download.lastModified : "";
        feed.verifiedDigest = std::move(digest);
        feed.updated = std::time(nullptr);
        return url;
    }
    error = std::string("the ") + feed.name + " list could not be downloaded (" + reasons + ")";
    return std::nullopt;
}
}
