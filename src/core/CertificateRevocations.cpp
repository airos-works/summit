#include "CertificateRevocations.h"
#include "ExtensionIdentity.h"
#include "ExtensionPackage.h"
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>

namespace summit::revocations {
namespace {
using nlohmann::json;
// Chromium's kCrlSetPublicKeySHA256 (chrome/browser/component_updater/
// crl_set_component_installer.cc), independent of Summit's list key.
constexpr Hash componentKey {
    0x75, 0xda, 0xf8, 0xcb, 0x77, 0x68, 0x40, 0x33, 0x65, 0x4c, 0x97,
    0xe5, 0xc5, 0x1b, 0xcd, 0x81, 0x7b, 0x1e, 0xeb, 0x11, 0x2c, 0xe1,
    0xa4, 0x33, 0x8c, 0xf5, 0x72, 0x5e, 0xed, 0xb8, 0x43, 0x97
};
constexpr size_t maxEntries = 2'000'000;
constexpr int64_t interval = 6 * 60 * 60;
constexpr int64_t retry = 30 * 60;
constexpr std::string_view magic = "SUMCRL01";
constexpr size_t headerSize = 88;

bool digest(const void* bytes, size_t size, Hash& out)
{
    unsigned length = 0;
    return EVP_Digest(bytes, size, out.data(), &length, EVP_sha256(), nullptr) == 1 && length == out.size();
}

std::string hex(const Hash& hash)
{
    std::string out;
    constexpr char digits[] = "0123456789abcdef";
    for (auto byte : hash) {
        out += digits[byte >> 4];
        out += digits[byte & 15];
    }
    return out;
}

bool decode(std::string_view encoded, Hash& hash)
{
    if (encoded.size() != 44 || encoded.back() != '=' || encoded.find('=') != 43) return false;
    unsigned char out[33];
    if (EVP_DecodeBlock(out, reinterpret_cast<const unsigned char*>(encoded.data()), encoded.size()) != 33) return false;
    std::memcpy(hash.data(), out, hash.size());
    return true;
}

uint32_t little(const char* p, unsigned size = 4)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < size; ++i) value |= uint32_t(static_cast<unsigned char>(p[i])) << (i * 8);
    return value;
}

// Domain-separated SHA-256 keys. K blocks an SPKI, R a serial under one
// issuer's SPKI, S restricts a subject and A permits a key for that subject.
// The second field is always 32 bytes. An unsigned serial has no sign pad.
bool add(Index& index, char kind, const Hash& hash, std::string_view suffix = {})
{
    if (suffix.size() > 255 || index.entries.size() >= maxEntries) return false;
    unsigned char key[1 + 32 + 255];
    key[0] = kind;
    std::memcpy(key + 1, hash.data(), hash.size());
    if (!suffix.empty()) std::memcpy(key + 33, suffix.data(), suffix.size());
    return digest(key, 33 + suffix.size(), index.entries.emplace_back());
}

struct Current {
    uint32_t sequence = 0;
    std::string digest;
};

Current installed(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    char header[headerSize];
    if (!in.read(header, sizeof(header)) || std::memcmp(header, magic.data(), magic.size())) return {};
    const auto count = little(header + 12);
    Current result { little(header + 8), {} };
    // Do not advertise a damaged copy as already downloaded. Remember its
    // sequence even if it needs to be reinstalled.
    if (!count || count > maxEntries) return result;
    std::vector<Hash> entries(count);
    Hash checksum, source;
    const size_t size = entries.size() * sizeof(Hash);
    if (!in.read(reinterpret_cast<char*>(entries.data()), size) || in.peek() != EOF
        || !digest(entries.data(), size, checksum) || std::memcmp(header + 56, checksum.data(), 32)) return result;
    std::memcpy(source.data(), header + 24, source.size());
    result.digest = hex(source);
    return result;
}
}

std::optional<Index> Parse(std::string_view data, int64_t now)
{
    if (data.size() < 2 || data.size() > (32u << 20)) return {};
    const auto length = little(data.data(), 2);
    data.remove_prefix(2);
    if (!length || length > data.size()) return {};
    Index index;
    const auto header = json::parse(data.substr(0, length), nullptr, false);
    data.remove_prefix(length);
    if (!header.is_object() || header.value("ContentType", json()) != "CRLSet"
        || header.value("Version", json()) != 0 || header.value("DeltaFrom", json(0)) != 0) return {};
    auto number = [&](const char* field) -> uint64_t {
        const auto it = header.find(field);
        return it != header.end() && it->is_number_unsigned() ? it->get<uint64_t>() : 0;
    };
    const auto sequence = number("Sequence"), expires = number("NotAfter"), parents = number("NumParents");
    if (!sequence || sequence > UINT32_MAX || !parents || parents > 65536 || expires > INT64_MAX
        || static_cast<int64_t>(expires) <= now) return {};
    index.sequence = sequence;
    index.expires = expires;
    for (const char* field : { "BlockedSPKIs", "BlockedInterceptionSPKIs" }) {
        auto items = header.find(field);
        if (items == header.end() || items->is_null()) continue;
        if (!items->is_array()) return {};
        for (const auto& item : *items) {
            Hash key;
            if (!item.is_string() || !decode(item.get_ref<const std::string&>(), key) || !add(index, 'K', key)) return {};
        }
    }
    if (auto limited = header.find("LimitedSubjects"); limited != header.end() && !limited->is_null()) {
        if (!limited->is_object()) return {};
        for (const auto& [name, keys] : limited->items()) {
            Hash subject;
            if (!decode(name, subject) || !keys.is_array() || !add(index, 'S', subject)) return {};
            for (const auto& item : keys) {
                Hash key;
                if (!item.is_string() || !decode(item.get_ref<const std::string&>(), key)
                    || !add(index, 'A', subject, { reinterpret_cast<const char*>(key.data()), key.size() })) return {};
            }
        }
    }
    for (uint64_t n = 0; n < parents; ++n) {
        if (data.size() < 36) return {};
        Hash issuer;
        std::memcpy(issuer.data(), data.data(), issuer.size());
        const auto count = little(data.data() + 32);
        data.remove_prefix(36);
        if (count > maxEntries - index.entries.size() || count > data.size() / 2) return {};
        for (uint32_t i = 0; i < count; ++i) {
            if (data.empty()) return {};
            const auto size = static_cast<unsigned char>(data.front());
            data.remove_prefix(1);
            if (!size || size > data.size() || (size > 1 && !data.front()) || !add(index, 'R', issuer, data.substr(0, size))) return {};
            data.remove_prefix(size);
        }
    }
    if (!data.empty() || index.entries.empty()) return {};
    std::sort(index.entries.begin(), index.entries.end());
    index.entries.erase(std::unique(index.entries.begin(), index.entries.end()), index.entries.end());
    return index;
}

std::optional<Index> Verify(std::string_view crx, int64_t now)
{
    if (crx.size() > (32u << 20)) return {};
    auto archive = VerifiedCRXArchive(crx, componentKey);
    if (!archive) return {};
    auto data = ReadZipMember(*archive, "crl-set", 32u << 20);
    if (!data) return {};
    auto index = Parse(*data, now);
    if (!index || !digest(crx.data(), crx.size(), index->source)) return {};
    return index;
}

bool Install(const std::filesystem::path& path, const Index& index, std::string& error)
{
    const auto current = installed(path);
    if (index.sequence < current.sequence || (index.sequence == current.sequence && !current.digest.empty()
        && current.digest != hex(index.source))) {
        error = "Refused an older or conflicting certificate revocation set";
        return false;
    }
    Hash checksum;
    const auto size = index.entries.size() * sizeof(Hash);
    if (!index.sequence || index.entries.empty() || index.entries.size() > maxEntries
        || !digest(index.entries.data(), size, checksum)) {
        error = "Invalid certificate revocation index";
        return false;
    }
    const auto temporary = path.string() + ".new";
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    auto write = [&](uint64_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) out.put(static_cast<char>((value >> (8 * i)) & 255));
    };
    out.write(magic.data(), magic.size());
    write(index.sequence, 4);
    write(index.entries.size(), 4);
    write(index.expires, 8);
    out.write(reinterpret_cast<const char*>(index.source.data()), 32);
    out.write(reinterpret_cast<const char*>(checksum.data()), 32);
    out.write(reinterpret_cast<const char*>(index.entries.data()), size);
    out.close();
    std::error_code ec;
    if (out) std::filesystem::rename(temporary, path, ec);
    if (!out || ec) {
        std::filesystem::remove(temporary, ec);
        error = "Could not save the certificate revocation set";
        return false;
    }
    return true;
}

int64_t NextCheck(const std::filesystem::path& directory, int64_t now)
{
    std::error_code ec;
    int64_t last = 0;
    if (std::filesystem::is_regular_file(directory / kFile, ec)
        && (std::ifstream(directory / "crlset.checked") >> last) && last > 0 && last <= now && now - last < interval)
        return last + interval;
    return now + 10;
}

int64_t Refresh(const std::filesystem::path& directory, ListMirror& mirror, const ListMirror::Fetch& fetch,
    int64_t now, std::string& error)
{
    const auto path = directory / kFile;
    std::string previous = installed(path).digest;
    auto body = mirror.Get("crlset", fetch, now, error, {}, { {}, &previous });
    if (!body) {
        if (error.empty()) error = "Certificate revocation set unavailable";
        return now + retry;
    }
    if (!body->empty()) {
        auto index = Verify(*body, now);
        if (!index) {
            error = "Invalid or expired Chromium certificate revocation set";
            return now + retry;
        }
        if (!Install(path, *index, error)) return now + retry;
    }
    std::ofstream(directory / "crlset.checked") << now << '\n';
    return now + interval;
}
}
