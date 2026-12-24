#include "ListsManifest.h"
#include "LogText.h"
#include "ReleaseSignature.h"
#include "TimeCompat.h"
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <cstdio>
#include <fstream>
#include <mutex>

namespace summit {
namespace {
constexpr int64_t week = 7 * 86400;
const std::string base = "https://github.com/airos-works/summit/releases/download/lists/";

bool MatchesDate(int64_t issued, const std::string& comment)
{
    const auto time = static_cast<std::time_t>(issued);
    std::tm utc {};
    char date[32];
    return gmtime_r(&time, &utc) && std::strftime(date, sizeof(date), "summit lists %Y-%m-%d", &utc)
        && comment == date;
}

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
    const std::vector<std::string>& keys, int64_t now, int64_t lastIssued, std::string& error, bool allowExpired)
{
    error = "Invalid lists manifest";
    if (text.size() > 256 * 1024 || signature.size() > 4096) return {};
    std::string comment;
    if (!VerifyMinisign(text, signature, keys, error, &comment)) return {};
    error = "Invalid lists manifest";
    try {
        const auto json = nlohmann::json::parse(text);
        ListsManifest result;
        if (!json.at("issued").is_number_unsigned()) return {};
        result.issued = json.at("issued").get<int64_t>();
        if (result.issued <= 0 || result.issued > now + 300 || result.issued < lastIssued
            || !MatchesDate(result.issued, comment)) {
            error = "List manifest clock or rollback check failed";
            return {};
        }
        const auto& lists = json.at("lists");
        if (!lists.is_array() || lists.empty()) return {};
        for (const auto& item : lists) {
            if (!item.at("fetched").is_number_unsigned() || !item.at("expires").is_number_unsigned()
                || !item.at("size").is_number_unsigned()) return {};
            auto name = item.at("name").get<std::string>();
            auto fetched = item.at("fetched").get<int64_t>();
            Entry entry {item.at("file").get<std::string>(), item.at("sha256").get<std::string>(),
                item.at("size").get<uint64_t>(), item.at("expires").get<int64_t>()};
            if (name.empty() || name.size() > 100 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != std::string::npos
                || entry.sha256.size() != 64
                || entry.sha256.find_first_not_of("0123456789abcdef") != std::string::npos
                || (!entry.file.empty() && entry.file != "list-" + name + "-" + entry.sha256.substr(0, 16))
                || !entry.size || entry.size > (96u << 20) || fetched <= 0 || fetched > result.issued
                || entry.expires != fetched + week || item.at("url").get<std::string>().rfind("https://", 0) != 0) return {};
            // A digest without a hosted copy relies on a publisher that
            // may replace its file before the next mirror refresh.
            if (auto refresh = item.find("publisherRefresh"); refresh != item.end()) {
                if (!entry.file.empty() || !refresh->is_number_unsigned()) return {};
                auto time = refresh->get<int64_t>();
                if (time <= fetched || time > entry.expires) return {};
                entry.expires = time;
            }
            if (!result.entries.emplace(name, entry).second) return {};
        }
        error.clear();
        if (!allowExpired && result.issued <= now - week) return {};
        return result;
    } catch (const nlohmann::json::exception&) {
        return {};
    }
}

std::optional<std::string> ListMirror::Get(const std::string& name, const Fetch& fetch, int64_t now, std::string& error,
    const std::string& publisher, CachedList current)
{
    error.clear();
    std::string priorDigest;
    if (current.verifiedDigest) priorDigest.swap(*current.verifiedDigest);
    if (fKeys.empty()) return {};
    if (!fAttempted) {
        fAttempted = true;
        auto text = fetch(base + "lists.json");
        auto signature = text ? fetch(base + "lists.json.minisig") : std::nullopt;
        if (text && signature) {
            // One browser owns the profile. Serialise its update threads so
            // a slow request cannot replace a newer successful update time.
            static std::mutex mutex;
            std::lock_guard guard(mutex);
            const auto path = fDirectory / "lists-issued";
            int64_t last = 0;
            std::error_code ec;
            std::filesystem::create_directories(fDirectory, ec);
            if (ec || (std::filesystem::exists(path, ec) && !(std::ifstream(path) >> last)) || ec)
                fFailure = "Could not read the list update time";
            else
                fManifest = ListsManifest::Verify(*text, *signature, fKeys, now, last, fFailure);
            if (fManifest && fManifest->issued > last) {
                auto temporary = path;
                temporary += ".new";
                std::ofstream out(temporary, std::ios::trunc);
                out << fManifest->issued << '\n';
                out.close();
                if (out) std::filesystem::rename(temporary, path, ec);
                if (!out || ec) {
                    std::filesystem::remove(temporary, ec);
                    fFailure = "Could not save the list update time";
                }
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
            // A bad hosted asset must never fall through to unsigned
            // downloads on a retry. For a digest-only subscription each
            // alternate publisher must match the very same signed hash.
            const bool direct = entry.file.empty();
            if (direct || !fRejected.contains(name)) {
                if (priorDigest == entry.sha256 || (current.bytes.size() == entry.size && Digest(current.bytes) == entry.sha256)) {
                    if (current.verifiedDigest) *current.verifiedDigest = entry.sha256;
                    return std::string {};
                }
                if (direct && !publisher.starts_with("https://")) {
                    error = "Signed list requires its HTTPS publisher";
                    return {};
                }
                if (auto body = fetch(direct ? publisher : base + entry.file)) {
                    if (body->size() == entry.size && Digest(*body) == entry.sha256) {
                        if (current.verifiedDigest) *current.verifiedDigest = entry.sha256;
                        return body;
                    }
                    fRejected.insert(name);
                } else if (direct) {
                    error = "Could not download the list from its publisher";
                    return {};
                }
            }
            if (fRejected.contains(name)) {
                error = "List does not match the signed manifest";
                return {};
            }
        }
    }
    std::fprintf(stderr, "Summit: mirror unavailable or stale for %s, trying publisher\n", log::Plain(name));
    return {};
}
}
