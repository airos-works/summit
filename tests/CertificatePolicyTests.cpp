// Exercise the exact lookup code shipped in the engine patch without a
// WebKit build. See tools/test_nss_roots.py for the host compile.
#define USE(feature) 1
#define WTF_ALLOW_UNSAFE_BUFFER_USAGE_BEGIN
#define WTF_ALLOW_UNSAFE_BUFFER_USAGE_END
#include "SummitCertificatePolicy.h"
#include <openssl/pem.h>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

using namespace WebCore::SummitCertificatePolicy;

static Hash entry(char type, const Hash& key, Bytes extra = {})
{
    std::vector<unsigned char> bytes { static_cast<unsigned char>(type) };
    bytes.insert(bytes.end(), key.begin(), key.end());
    if (!extra.empty()) bytes.insert(bytes.end(), extra.begin(), extra.end());
    Hash result;
    assert(digest(bytes, result));
    return result;
}

static std::vector<unsigned char> indexWith(std::vector<Hash> entries)
{
    std::sort(entries.begin(), entries.end());
    std::vector<unsigned char> bytes(headerSize);
    std::memcpy(bytes.data(), "SUMCRL01", 8);
    bytes[12] = static_cast<uint8_t>(entries.size());
    for (auto& hash : entries)
        bytes.insert(bytes.end(), hash.begin(), hash.end());
    Hash checksum;
    assert(digest(Bytes(bytes).subspan(headerSize), checksum));
    std::memcpy(bytes.data() + 56, checksum.data(), checksum.size());
    assert(validIndex(bytes));
    return bytes;
}

int main(int argc, char** argv)
{
    // No trust or network operation. Use two real DER structures, with
    // their roles, serial and issuance time supplied by the test.
    assert(argc == 2);
    auto* file = fopen(argv[1], "r");
    assert(file);
    auto* leaf = PEM_read_X509(file, nullptr, nullptr, nullptr);
    auto* anchor = PEM_read_X509(file, nullptr, nullptr, nullptr);
    fclose(file);
    assert(leaf && anchor && ASN1_INTEGER_set(X509_get_serialNumber(leaf), 128));
    std::array chain { leaf, anchor };
    Hash issuer, key, subject;
    assert(derDigest(X509_get_X509_PUBKEY(anchor), i2d_X509_PUBKEY, issuer));
    assert(derDigest(X509_get_X509_PUBKEY(leaf), i2d_X509_PUBKEY, key));
    assert(derDigest(X509_get_subject_name(leaf), i2d_X509_NAME, subject));
    const uint8_t serial[] { 0x80 };
    assert(!revoked({}, chain));
    assert(revoked(indexWith({ entry('R', issuer, serial) }), chain));
    assert(!revoked(indexWith({ entry('R', key, serial) }), chain));
    assert(revoked(indexWith({ entry('K', issuer) }), chain));
    assert(revoked(indexWith({ entry('K', key) }), chain));
    assert(revoked(indexWith({ entry('S', subject), entry('A', subject, issuer) }), chain));
    assert(!revoked(indexWith({ entry('S', subject), entry('A', subject, key) }), chain));
    auto damaged = indexWith({ entry('K', key) });
    damaged.back() ^= 1;
    assert(!validIndex(damaged));
    damaged.resize(headerSize);
    assert(!validIndex(damaged));

    Distrust cutoff;
    unsigned length = 0;
    assert(X509_digest(anchor, EVP_sha256(), cutoff.root.data(), &length) && length == 32);
    assert(!cutoff.setDate("20261301000000Z"));
    assert(cutoff.setDate("20261201000000Z"));
    auto after = [&](const char* utc) {
        assert(ASN1_TIME_set_string(X509_getm_notBefore(leaf), utc));
        return distrusted({ &cutoff, 1 }, chain);
    };
    assert(!after("261130235959Z"));
    assert(!after("261201000000Z"));
    assert(after("261201000001Z"));
    cutoff.root[0] ^= 1;
    assert(!after("261201000001Z"));
    X509_free(leaf);
    X509_free(anchor);
}
