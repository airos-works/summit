#include "ReleaseSignature.h"
#include <openssl/evp.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>

namespace summit {
namespace {
std::optional<std::string> Base64(std::string_view text)
{
    static constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    while (!text.empty() && (text.back() == '\r' || text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    if (text.empty() || text.size() % 4) return std::nullopt;
    std::string out;
    uint32_t bits = 0;
    int count = 0;
    size_t padding = 0;
    for (size_t index = 0; index < text.size(); ++index) {
        const char c = text[index];
        if (c == '=') {
            if (index + 2 < text.size()) return std::nullopt;
            ++padding;
            bits <<= 6;
        } else {
            if (padding) return std::nullopt;
            const size_t value = alphabet.find(c);
            if (value == std::string_view::npos) return std::nullopt;
            bits = (bits << 6) | uint32_t(value);
        }
        if (++count == 4) {
            out.push_back(char((bits >> 16) & 0xff));
            out.push_back(char((bits >> 8) & 0xff));
            out.push_back(char(bits & 0xff));
            bits = 0;
            count = 0;
        }
    }
    out.resize(out.size() - padding);
    return out;
}

std::vector<std::string_view> Lines(std::string_view text)
{
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.push_back(line);
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return lines;
}

bool VerifyEd25519(const std::string& key, std::string_view message, std::string_view signature)
{
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pkey(
        EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, reinterpret_cast<const unsigned char*>(key.data()), key.size()),
        EVP_PKEY_free);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!pkey || !context || EVP_DigestVerifyInit(context.get(), nullptr, nullptr, nullptr, pkey.get()) != 1) return false;
    return EVP_DigestVerify(context.get(), reinterpret_cast<const unsigned char*>(signature.data()), signature.size(),
        reinterpret_cast<const unsigned char*>(message.data()), message.size()) == 1;
}

std::optional<std::string> Blake2b512(std::string_view message)
{
    std::array<unsigned char, 64> hash {};
    unsigned int length = 0;
    if (EVP_Digest(message.data(), message.size(), hash.data(), &length, EVP_blake2b512(), nullptr) != 1 || length != 64)
        return std::nullopt;
    return std::string(reinterpret_cast<const char*>(hash.data()), length);
}
}

bool VerifyMinisign(std::string_view message, std::string_view signatureFile, const std::vector<std::string>& publicKeys,
    std::string& error, std::string* trustedComment)
{
    // untrusted comment: ...
    // base64(algorithm "Ed"|"ED", key id (8), signature (64))
    // trusted comment: TEXT
    // base64(global signature (64) over signature || TEXT)
    const auto lines = Lines(signatureFile);
    if (lines.size() < 4 || !lines[0].starts_with("untrusted comment:") || !lines[2].starts_with("trusted comment: ")) {
        error = "The signature file is not in minisign's format.";
        return false;
    }
    const auto signature = Base64(lines[1]);
    const auto global = Base64(lines[3]);
    if (!signature || signature->size() != 74 || !global || global->size() != 64
        || (signature->compare(0, 2, "Ed") != 0 && signature->compare(0, 2, "ED") != 0)) {
        error = "The signature file is not in minisign's format.";
        return false;
    }
    const bool prehashed = signature->compare(0, 2, "ED") == 0;
    const std::string_view keyId = std::string_view(*signature).substr(2, 8);
    const std::string_view bytes = std::string_view(*signature).substr(10, 64);
    const std::string_view comment = lines[2].substr(std::strlen("trusted comment: "));
    for (const auto& text : publicKeys) {
        // "RW..." alone, or a whole minisign.pub.
        const auto keyLines = Lines(text);
        const auto key = Base64(keyLines.empty() ? std::string_view() : keyLines.back());
        if (!key || key->size() != 42 || key->compare(0, 2, "Ed") != 0 || std::string_view(*key).substr(2, 8) != keyId) continue;
        const std::string publicKey = key->substr(10, 32);
        std::optional<std::string> hashed;
        if (prehashed && !(hashed = Blake2b512(message))) {
            error = "BLAKE2b is not available.";
            return false;
        }
        if (!VerifyEd25519(publicKey, prehashed ? std::string_view(*hashed) : message, bytes)) {
            error = "The signature does not match the file.";
            return false;
        }
        if (!VerifyEd25519(publicKey, std::string(bytes) + std::string(comment), *global)) {
            error = "The signature's trusted comment was changed.";
            return false;
        }
        if (trustedComment) *trustedComment = std::string(comment);
        return true;
    }
    error = "The release was signed with a key Summit does not know.";
    return false;
}

}
