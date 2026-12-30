#pragma once
#include "ExtensionCatalog.h"
#include <string_view>

namespace summit {
// For platforms whose extension loader requires an unpacked directory.
// The staged folder is private and remains uninstalled until user approval.
// For a store request, expectedID must be the requested Chrome ID or the
// GUID from Mozilla's verified metadata. For a local archive leave both empty.
struct SignedExtensionFolder {
    std::unique_ptr<StagedExtensionPackage> folder;
    InstalledExtension entry;
};
SignedExtensionFolder StageSignedExtension(const std::filesystem::path& root, const std::filesystem::path& archive,
    const std::string& store, const std::string& expectedID, const InstalledExtension* replacing = nullptr);
}
