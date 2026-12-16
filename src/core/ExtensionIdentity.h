#pragma once
#include <nlohmann/json.hpp>
#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace summit {
// An engine-verified CRX signer identity takes precedence for CRX packages.
// The optional value must come from package verification, not manifest data.
// Otherwise a declared Gecko identity takes precedence for cross-browser manifests.
// Otherwise a Chrome manifest key determines the ID; unkeyed local packages
// retain the caller's installation identity. Malformed declarations throw.
std::string ExtensionIdentity(const nlohmann::json& manifest, std::string_view localIdentity, std::string_view verifiedCRXIdentity = { });
// Whether a CRX3 package carries a proof with the Chrome Web Store's
// publisher key, as Chrome requires of packages from the store. The engine
// checks every proof's signature (a package with one that fails is not
// prepared); this only finds whose keys they are.
bool CRXHasWebStorePublisherProof(std::string_view crx);

// For a data component with a pinned SHA-256 public key. Returns a view
// of the signed ZIP only, tied to the lifetime of the input.
std::optional<std::string_view> VerifiedCRXArchive(std::string_view crx,
    const std::array<unsigned char, 32>& expectedKey);

// What the engine reported about a prepared package, for the store checks.
struct ExtensionPackageFacts {
    // "chrome" (the Chrome Web Store), "firefox" (addons.mozilla.org) for a
    // store install or update, else empty (a package the person chose).
    std::string store;
    // The identity it loads under (ExtensionIdentity).
    std::string identity;
    // verified_crx_id, and the package's first bytes (its CRX3 header).
    std::string verifiedCRX;
    std::string_view crxHeader;
    // xpi_signature ("verified", "invalid" or empty), xpi_signer, xpi_signature_error.
    std::string xpiSignature, xpiSigner, xpiError;
    // A new installation outside developer mode: the package needs the
    // Chrome Web Store's or Mozilla's signature (#443).
    bool storeSignatureRequired = false;
};
// Why the package must be refused, or empty (#443), on all platforms: a
// Mozilla signature that does not verify or names another add-on; from the
// Chrome Web Store, a CRX3 signature for this identity with the store's
// publisher proof; from addons.mozilla.org, Mozilla's signature for this
// add-on (Firefox refuses unsigned add-ons); outside developer mode
// (storeSignatureRequired), one of those two signatures.
std::string ExtensionPackageProblem(const ExtensionPackageFacts&);
}
