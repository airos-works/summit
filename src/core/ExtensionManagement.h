#pragma once
#include "core/ExtensionCatalog.h"
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace summit {
// chrome.management's ExtensionInfo for an installed extension, from its
// catalog record and its package's manifest (the description localized
// with the default locale). baseURL is the running extension's (empty when
// it does not run: no icon or options addresses then). installType is
// "development" for an unpacked folder (loaded or imported from one), else
// "normal".
nlohmann::json ExtensionManagementInfo(const InstalledExtension&, const std::filesystem::path& package, bool running,
    const std::string& baseURL);
// The warnings Chrome shows for a manifest's permissions and sites, in the
// words of Summit's permission prompt.
std::vector<std::string> ExtensionPermissionWarnings(const nlohmann::json& manifest);
// What a permission lets an extension do, for prompts; nullptr when Summit
// has no words for it.
const char* ExtensionPermissionDescription(const char* permission);
}
