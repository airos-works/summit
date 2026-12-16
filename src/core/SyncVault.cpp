#include "SyncVault.h"
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <algorithm>
#include <climits>
#include <memory>

namespace summit::sync {
namespace {
constexpr int kNonce = 12, kTag = 16;
constexpr auto kCryptoError = "Summit couldn’t encrypt the sync data.";
constexpr auto kInvalid = "Check the sync username and password. The encrypted data could also be damaged.";
using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;

unsigned char* Bytes(std::string& text) { return reinterpret_cast<unsigned char*>(text.data()); }
const unsigned char* Bytes(std::string_view text) { return reinterpret_cast<const unsigned char*>(text.data()); }
}

void Erase(std::string& value)
{
    OPENSSL_cleanse(value.data(), value.size());
    value.clear();
}

std::string RandomBytes(size_t size)
{
    if (!size || size > INT_MAX) throw Error(kCryptoError);
    std::string bytes(size, '\0');
    if (RAND_bytes(Bytes(bytes), static_cast<int>(size)) != 1) throw Error(kCryptoError);
    return bytes;
}

std::string Hex(std::string_view bytes)
{
    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(bytes.size() * 2);
    for (unsigned char byte : bytes) {
        hex += digits[byte >> 4];
        hex += digits[byte & 15];
    }
    return hex;
}

bool IsHex(std::string_view text, size_t length)
{
    return text.size() == length && text.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

std::string Hash(std::string_view bytes)
{
    std::array<unsigned char, SHA256_DIGEST_LENGTH> hash;
    if (!SHA256(Bytes(bytes), bytes.size(), hash.data())) throw Error(kCryptoError);
    return Hex({reinterpret_cast<const char*>(hash.data()), hash.size()});
}

std::string VaultID(std::string_view user)
{
    if (user.empty() || user.size() > 128 || user.front() == ' ' || user.back() == ' '
        || std::any_of(user.begin(), user.end(), [](unsigned char c) { return c < 0x20 || c == 127; }))
        throw Error("Enter a sync username without leading or trailing spaces.");
    return Hash("summit-sync/v1/user/" + std::string(user));
}

namespace {
std::string Domain(std::string_view vault, bool local)
{
    return std::string(local ? "summit-sync/v1/device/" : "summit-sync/v1/cloud/") + std::string(vault) + "/";
}
}

VaultKey::~VaultKey()
{
    OPENSSL_cleanse(fKey.data(), fKey.size());
}

void VaultKey::Derive(std::string_view password, std::string_view vault, std::string_view salt, bool local)
{
    if (salt.size() != kSaltSize || !IsHex(vault, 64)) throw Error(kInvalid);
    // All front ends supply UTF-8. Count characters, not their encoded byte length.
    if (password.size() > 1024 || password.find('\0') != password.npos
        || std::count_if(password.begin(), password.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; }) < 12)
        throw Error("Use a strong sync password of at least 12 characters.");
    fDomain.clear();
    std::string domain = Domain(vault, local);
    std::string input = domain + std::string(salt);
    // RFC 9106, second recommended profile. Lanes determine the result,
    // threads only how many the implementation evaluates at once.
    uint32_t passes = 3, memory = 65536, lanes = 4, threads = 1;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<char*>(password.data()), password.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, input.data(), input.size()),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &passes),
        OSSL_PARAM_construct_uint32("memcost", &memory),
        OSSL_PARAM_construct_uint32("lanes", &lanes),
        OSSL_PARAM_construct_uint32("threads", &threads),
        OSSL_PARAM_construct_end()
    };
    auto* algorithm = EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr);
    auto* context = algorithm ? EVP_KDF_CTX_new(algorithm) : nullptr;
    const bool ok = context && EVP_KDF_derive(context, fKey.data(), fKey.size(), params) == 1;
    EVP_KDF_CTX_free(context);
    EVP_KDF_free(algorithm);
    if (!ok) throw Error("Sync needs OpenSSL with Argon2id support and 64 MiB of available memory.");
    fDomain = std::move(domain);
}

std::string VaultKey::Export() const
{
    if (fDomain.empty()) throw Error(kCryptoError);
    return std::string(reinterpret_cast<const char*>(fKey.data()), fKey.size());
}

void VaultKey::Import(std::string_view key, std::string_view vault, bool local)
{
    if (key.size() != fKey.size() || !IsHex(vault, 64)) throw Error(kInvalid);
    std::copy(key.begin(), key.end(), fKey.begin());
    fDomain = Domain(vault, local);
}

std::string VaultKey::Seal(std::string_view name, std::string_view data) const
{
    if (fDomain.empty() || name.size() > 256 || data.empty() || data.size() > INT_MAX - 64) throw Error(kCryptoError);
    const std::string aad = fDomain + std::string(name);
    std::string out = RandomBytes(kNonce);
    out.resize(kNonce + data.size() + kTag);
    Cipher ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int size = 0, end = 0;
    if (!ctx || EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, fKey.data(), Bytes(out)) != 1
        || EVP_EncryptUpdate(ctx.get(), nullptr, &size, Bytes(aad), static_cast<int>(aad.size())) != 1
        || EVP_EncryptUpdate(ctx.get(), Bytes(out) + kNonce, &size, Bytes(data), static_cast<int>(data.size())) != 1
        || size != static_cast<int>(data.size())
        || EVP_EncryptFinal_ex(ctx.get(), Bytes(out) + kNonce + size, &end) != 1 || end
        || EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, kTag, Bytes(out) + kNonce + size) != 1)
        throw Error(kCryptoError);
    return out;
}

std::string VaultKey::Open(std::string_view name, std::string_view sealed) const
{
    if (fDomain.empty() || name.size() > 256 || sealed.size() <= kNonce + kTag || sealed.size() > INT_MAX) throw Error(kInvalid);
    const std::string aad = fDomain + std::string(name);
    std::string out(sealed.size() - kNonce - kTag, '\0');
    Cipher ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int size = 0, end = 0;
    if (!ctx || EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, fKey.data(), Bytes(sealed)) != 1
        || EVP_DecryptUpdate(ctx.get(), nullptr, &size, Bytes(aad), static_cast<int>(aad.size())) != 1
        || EVP_DecryptUpdate(ctx.get(), Bytes(out), &size, Bytes(sealed) + kNonce, static_cast<int>(out.size())) != 1
        || size != static_cast<int>(out.size())
        || EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, kTag, const_cast<unsigned char*>(Bytes(sealed) + kNonce + size)) != 1
        || EVP_DecryptFinal_ex(ctx.get(), Bytes(out) + size, &end) != 1 || end) {
        Erase(out);
        throw Error(kInvalid);
    }
    return out;
}
}
