#pragma once
// Signed releases (#410): Summit installs an update, or the Tor component,
// only when the release's SHA256SUMS carries a minisign signature
// (SHA256SUMS.minisig) made with a release key whose public half is compiled
// in below. CI signs every release it publishes with that key, which is kept
// on the Summit build server only (airos-summit:/data2/signing, readable by
// the CI runner's user alone); see docs/updates.md, "Signed releases".
#include <string>
#include <string_view>
#include <vector>

namespace summit {

// The public keys Summit accepts, as minisign writes them (the second line of
// minisign.pub, "RW..."). A release without a valid signature by one of them
// is refused. Two keys may be listed while the key is being replaced.
inline const std::vector<std::string>& ReleaseSigningKeys()
{
    static const std::vector<std::string> keys = {
        // Summit release key 27F465C4E952772F, made 12 Dec 2026
        // (airos-summit:/data2/signing/summit-release.pub).
        "RWQvd1LpxGX0J0EqlvasMMYZlrBeGmBlsXqqv1cVCRGwQfdgzfuVevtO",
    };
    return keys;
}

// Checks a minisign signature (both the legacy "Ed" form, over the file
// itself, and the default prehashed "ED" form, over its BLAKE2b-512 hash)
// and its trusted comment's global signature against any of the public keys.
// Returns true and the trusted comment when it is valid; false and a reason.
bool VerifyMinisign(std::string_view message, std::string_view signatureFile, const std::vector<std::string>& publicKeys,
    std::string& error, std::string* trustedComment = nullptr);

}
