#include "ListsManifest.h"
#include "ReleaseSignature.h"
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <cstdio>
#include <fstream>

namespace summit {
namespace {
constexpr int64_t week = 7 * 86400;
const std::string base = "https://github.com/airos-works/summit/releases/download/lists/";

std::string Digest(std::string_view data)
{
    unsigned char hash[32];
    unsigned length = 0;
    if (!EVP_Digest(data.data(), data.size(), hash, &length, EVP_sha256(), nullptr) || length != 32) return {};
    const char* hex = "0123456789abcdef";
    std::string result;
    for (auto byte : hash) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}
}

std::optional<ListsManifest> ListsManifest::Verify(std::string_view text, std::string_view signature,
    const std::vector<std::string>& keys, int64_t now, int64_t lastIssued, std::string& error)
{
    error = "Invalid lists manifest";
    if (text.size() > 256 * 1024 || signature.size() > 4096) return {};
    std::string comment;
    if (!VerifyMinisign(text, signature, keys, error, &comment)) return {};
    error = "Invalid lists manifest";
    if (comment.rfind("summit lists ", 0) != 0) return {};
    try {
        const auto json = nlohmann::json::parse(text);
        ListsManifest result;
        result.issued = json.at("issued").get<int64_t>();
        if (result.issued <= 0 || result.issued > now + 300 || result.issued < lastIssued) {
            error = "List manifest clock or rollback check failed";
            return {};
        }
        const auto& lists = json.at("lists");
        if (!lists.is_array() || lists.empty()) return {};
        for (const auto& item : lists) {
            auto name = item.at("name").get<std::string>();
            auto fetched = item.at("fetched").get<int64_t>();
            Entry entry {item.at("file").get<std::string>(), item.at("sha256").get<std::string>(),
                item.at("size").get<uint64_t>(), item.at("expires").get<int64_t>()};
            if (name.empty() || name.size() > 100 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != std::string::npos
                || entry.file != "list-" + name || entry.sha256.size() != 64
                || entry.sha256.find_first_not_of("0123456789abcdef") != std::string::npos
                || !entry.size || entry.size > (96u << 20) || fetched <= 0 || fetched > result.issued
                || entry.expires != fetched + week || item.at("url").get<std::string>().rfind("https://", 0) != 0
                || !result.entries.emplace(name, entry).second) return {};
        }
        error.clear();
        return result;
    } catch (const nlohmann::json::exception&) {
        return {};
    }
}

std::optional<std::string> ListMirror::Get(const std::string& name, const Fetch& fetch, int64_t now, std::string& error)
{
    error.clear();
    if (fKeys.empty()) return {};
    if (!fAttempted) {
        fAttempted = true;
        auto text = fetch(base + "lists.json");
        auto signature = text ? fetch(base + "lists.json.minisig") : std::nullopt;
        if (text && signature) {
            const auto path = fDirectory / "lists-issued";
            int64_t last = 0;
            std::error_code ec;
            std::filesystem::create_directories(fDirectory, ec);
            if (ec || (std::filesystem::exists(path, ec) && !(std::ifstream(path) >> last)) || ec)
                fFailure = "Could not read the list update time";
            else
                fManifest = ListsManifest::Verify(*text, *signature, fKeys, now, last, fFailure);
            if (fManifest && fManifest->issued > last) {
                const auto temporary = path.string() + ".new";
                std::ofstream out(temporary, std::ios::trunc);
                out << fManifest->issued << '\n';
                out.close();
                if (!out || std::rename(temporary.c_str(), path.c_str()))
                    fFailure = "Could not save the list update time";
            }
        }
    }
    if (!fFailure.empty()) {
        error = fFailure;
        return {};
    }
    if (fManifest) {
        auto found = fManifest->entries.find(name);
        if (found != fManifest->entries.end() && found->second.expires > now) {
            const auto& entry = found->second;
            // A caller can have several upstream URLs. Once this asset
            // fails authentication, a retry must not silently downgrade
            // to an unsigned publisher copy during this update pass.
            if (!fRejected.contains(name)) {
                if (auto body = fetch(base + entry.file)) {
                    if (body->size() == entry.size && Digest(*body) == entry.sha256) return body;
                    fRejected.insert(name);
                }
            }
            if (fRejected.contains(name)) {
                error = "List does not match the signed manifest";
                return {};
            }
        }
    }
    std::fprintf(stderr, "Summit: mirror unavailable or stale for %s, trying publisher\n", name.c_str());
    return {};
}
}
