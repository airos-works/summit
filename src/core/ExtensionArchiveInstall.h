#pragma once
#include "ExtensionCatalog.h"
#include "ExtensionUpdateCheck.h"
#include <nlohmann/json.hpp>

namespace summit {

// The shared WebKit command bridge preserves repeated message fields as
// arrays. Only the first occurrence carries a scalar value.
std::string ExtensionField(const nlohmann::json&, const char* key);
bool ExtensionReplySucceeded(const nlohmann::json&);
std::string ExtensionReplyError(const nlohmann::json&);

struct ExtensionArchiveReview {
    InstalledExtension entry;
    std::string token;
    bool restrictedCSP = false;
    // Permissions the engine does not know, and access to local files, which
    // it does not get.
    std::vector<std::string> unrecognized;
    bool asksForFiles = false;
    // Returned by the engine for a particular, retained snapshot. Neither
    // this token nor any runtime grants are stored in the package catalog.
    nlohmann::json LoadRequest(const char* purpose, const ExtensionUpdateGrants* update = nullptr) const;
};

// Check the signature, identity, local blocklist, version and declared
// access before presenting an archive for approval. For an update the
// existing publisher and identity must still match. Throws on refusal.
ExtensionArchiveReview ReviewExtensionArchive(const nlohmann::json& prepared, const std::filesystem::path& archive,
    const std::filesystem::path& root, bool developerMode, const std::vector<InstalledExtension>& catalog,
    const InstalledExtension* replaced = nullptr);

// Only the approved snapshot may run at browser startup or re-enable.
ExtensionArchiveReview RestoreExtensionArchive(const nlohmann::json& prepared, const std::filesystem::path& root,
    const InstalledExtension&);
}
