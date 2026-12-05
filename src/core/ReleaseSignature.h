#pragma once
// Signed releases (#410): Summit installs an update, or the Tor component,
// only when the release's SHA256SUMS carries a minisign signature
// (SHA256SUMS.minisig) made with a release key whose public half is compiled
// in below. The signing key is kept offline by the owner and never on GitHub
// or a build machine; see docs/updates.md, "Signed releases", and
// tools/release/sign-release.sh.
#include <string>
#include <string_view>
#include <vector>

namespace summit {

// The public keys Summit accepts, as minisign writes them (the second line of
// minisign.pub, "RW..."). Empty until the owner creates the release key: then
// releases are accepted on their SHA-256 sums alone, as before. With a key,
// a release without a valid signature is refused. Two keys may be listed
// while the key is being replaced.
inline const std::vector<std::string>& ReleaseSigningKeys()
{
    static const std::vector<std::string> keys = {
        // The owner's step (docs/updates.md, "Signed releases"): paste the
        // public key line here, e.g.
        // "RWQf6LRCGA9i53mlYecO4IzT51TGPpvWucNSCh1CBM0QTaLn73Y7GFO3",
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
