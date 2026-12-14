#pragma once

#include <cstdint>
#include <ctime>
#include <utility>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

// Separate trust domain from software updates. Empty until provisioned (#526).
inline const std::vector<std::string>& ListSigningKeys()
{
    static const std::vector<std::string> keys;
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
    static std::optional<ListsManifest> Verify(std::string_view text, std::string_view signature,
        const std::vector<std::string>& keys, int64_t now, int64_t lastIssued, std::string& error);
};

// One instance per update pass. A missing or stale mirror permits a publisher
// fetch. An authentication failure leaves the last good local copy in place.
class ListMirror {
public:
    using Fetch = std::function<std::optional<std::string>(const std::string&)>;
    explicit ListMirror(std::filesystem::path directory, const std::vector<std::string>& keys = ListSigningKeys())
        : fDirectory(std::move(directory)), fKeys(keys) { }
    std::optional<std::string> Get(const std::string& name, const Fetch&, int64_t now, std::string& error);

    // The platform keeps its own proxy, cancellation and size limits. No
    // publisher validators are sent to the mirror or saved from it.
    template<class Download, class Request>
    bool Try(const std::string& name, Download& download, Request request, std::string& error)
    {
        auto body = Get(name, [&](const std::string& url) -> std::optional<std::string> {
            std::string failure;
            auto result = request(url, failure);
            if (!failure.empty() || result.status != 200) return std::nullopt;
            return std::move(result.body);
        }, std::time(nullptr), error);
        if (body) {
            download.status = 200;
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
