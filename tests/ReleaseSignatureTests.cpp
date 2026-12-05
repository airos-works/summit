// Release signatures (#410): minisign's format, checked with OpenSSL. The
// fixtures were made with minisign 0.12 and a throwaway key whose secret half
// was deleted.
#include "core/ReleaseSignature.h"
#include <iostream>

namespace {
const char* kPublicKey = "untrusted comment: minisign public key 1148E44034C004BE\n"
    "RWS+BMA0QORIERbJ85CS4YuiDjWJk3nS8upidn1ZErwEY4cBElhFR6qW\n";
const char* kMessage = "abc  summit_tor-0.4.8-1-x86_64.hpkg\n";
const char* kSignature = "untrusted comment: signature from minisign secret key\n"
    "RUS+BMA0QORIEQw2HFi635yWQPXBT5OAJeFj0QXu2ToLS6OOYKo8uQ+SITZJGIwftVGOJJaLeW2UVhDc9iCLm0cYl6Foy1XPXgk=\n"
    "trusted comment: summit release test\n"
    "xf78TctxlpdvBhP0wG1hu5ypJaX8+J6bKDt7hFKUSbChwSr5vrvbI1/pgT5XUCqbjRYM6umV7UEGBHkKySmiBA==\n";
// The legacy unhashed form ("Ed"), made with another throwaway key.
const char* kLegacyKey = "RWQX1KltxTnkcb9EdBBM7foqaSeFWY2Cxb6yNg6+9zZzDCipTTJNIErp";
const char* kLegacyMessage = "5ef232565f8382d8774e581393b30dd187f4a756be138cf27d450cbda8b92bba  summit-0.1.0~git20261206.1000-1-x86_64.hpkg\n";
const char* kLegacySignature = "untrusted comment: signature from minisign secret key\n"
    "RWQX1KltxTnkcXT3K9T75+uW1dZNd90cOfm1DctYOLDN+xWEBgrAdSw55ciyOdgapGNsRkQ3ZltOoIOXdEgVkf+dBMDPcsWnSw0=\n"
    "trusted comment: timestamp:1796500000\tfile:SHA256SUMS\n"
    "ZlVtBo8Kkb47wljHDe8k/zAz8wPJSrKDB4QEIaAMTdCX0fYxwQBjQ3p2b2f/LldtHzpIBBVuS58RhMQ2ABLjAA==\n";
int failures = 0;
void check(bool ok, const char* what)
{
    if (!ok) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}
}

int main()
{
    using summit::VerifyMinisign;
    std::string error, comment;
    check(VerifyMinisign(kMessage, kSignature, {kPublicKey}, error, &comment) && comment == "summit release test", "valid signature");
    check(VerifyMinisign(kMessage, kSignature, {kLegacyKey, "RWS+BMA0QORIERbJ85CS4YuiDjWJk3nS8upidn1ZErwEY4cBElhFR6qW"}, error),
        "second of two keys");
    check(!VerifyMinisign("abd  summit_tor-0.4.8-1-x86_64.hpkg\n", kSignature, {kPublicKey}, error) && !error.empty(), "changed file");
    std::string forged = kSignature;
    forged.replace(forged.find("release test"), 12, "release tesT");
    check(!VerifyMinisign(kMessage, forged, {kPublicKey}, error), "changed trusted comment");
    check(!VerifyMinisign(kMessage, kSignature, {kLegacyKey}, error), "unknown key");
    check(!VerifyMinisign(kMessage, kSignature, {}, error), "no keys");
    check(!VerifyMinisign(kMessage, "untrusted comment: x\nnot base64\ntrusted comment: y\nzz\n", {kPublicKey}, error), "garbage");
    check(!VerifyMinisign(kMessage, "", {kPublicKey}, error), "empty");
    check(VerifyMinisign(kLegacyMessage, kLegacySignature, {kLegacyKey}, error, &comment) && comment == "timestamp:1796500000\tfile:SHA256SUMS",
        "legacy unhashed signature");
    check(summit::ReleaseSigningKeys().size() <= 2, "release keys");
    std::cout << (failures ? "FAILED" : "ok") << "\n";
    return failures ? 1 : 0;
}
