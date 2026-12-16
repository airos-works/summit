#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace summit {

// Runtime lists have their own key. Never accept it for software updates.
inline const std::vector<std::string>& ListSigningKeys()
{
    static const std::vector<std::string> keys { "RWT/3/1RL1cq71/VvLQ6AixC2xPPgJdi1ySVWOaIU/8hnky3AD+lwGJc" };
    return keys;
}

struct ListsManifest {
    struct Entry {
        std::string file, sha256;
        uint64_t size;
        int64_t expires;
    };
    int64_t issued = 0;
    std::map<std::string, Entry> entries;
    // Only the publisher needs to authenticate an expired prior release,
    // e.g. after downtime, to compare the sizes of replacement files.
    static std::optional<ListsManifest> Verify(std::string_view text, std::string_view signature,
        const std::vector<std::string>& keys, int64_t now, int64_t lastIssued, std::string& error, bool allowExpired = false);
};

struct CachedList {
    // Filter lists keep the original bytes. Safe Browsing stores a compiled
    // database, so retain the digest of the last verified source alongside it.
    std::string_view bytes {};
    std::string* verifiedDigest = nullptr;
};

// One instance per update pass. A missing or stale mirror permits a publisher
// fetch. An authentication failure leaves the last good local copy in place.
class ListMirror {
public:
    using Fetch = std::function<std::optional<std::string>(const std::string&)>;
    explicit ListMirror(std::filesystem::path directory, const std::vector<std::string>& keys = ListSigningKeys())
        : fDirectory(std::move(directory)), fKeys(keys) { }
    // A verified local copy is returned as an empty string (unchanged).
    // No result means try the publisher only if error is empty. A digest-only
    // entry fetches bytes from the caller's built-in URL, never a manifest URL.
    std::optional<std::string> Get(const std::string& name, const Fetch&, int64_t now, std::string& error,
        const std::string& publisher = {}, CachedList current = {});

    // The platform keeps its own proxy, cancellation and size limits. No
    // publisher validators are sent to the mirror or saved from it.
    template<class Download, class Request>
    bool Try(const std::string& name, Download& download, Request request, std::string& error,
        const std::string& publisher = {}, CachedList current = {})
    {
        auto body = Get(name, [&](const std::string& url) -> std::optional<std::string> {
            std::string failure;
            auto result = request(url, failure);
            if (!failure.empty() || result.status != 200) return std::nullopt;
            return std::move(result.body);
        }, std::time(nullptr), error, publisher, current);
        if (body) {
            download.status = body->empty() ? 304 : 200;
            download.body = std::move(*body);
        }
        return body.has_value() || !error.empty();
    }

private:
    std::filesystem::path fDirectory;
    std::vector<std::string> fKeys;
    bool fAttempted = false;
    std::optional<ListsManifest> fManifest;
    std::set<std::string> fRejected;
    std::string fFailure;
};
}
