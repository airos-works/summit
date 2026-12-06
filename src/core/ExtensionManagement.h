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
// words of Summit's permission prompt, the riskiest first (all websites,
// debugger, native applications, proxy, privacy settings, management).
std::vector<std::string> ExtensionPermissionWarnings(const nlohmann::json& manifest);
// Site access (#446). The patterns to grant an extension that asks for
// requested (host permissions and content-script matches) so that it may
// read and change host: "https://host/*" and "http://host/*" where a
// requested pattern covers them; empty when it does not ask for that site.
std::vector<std::string> ExtensionSiteGrantPatterns(const std::vector<std::string>& requested, const std::string& host);
// How the granted patterns compare with the requested ones: "click" (none:
// it gets a site when used there), "all" (every requested one, or all sites),
// else "sites".
std::string ExtensionSiteAccessMode(const std::vector<std::string>& requested, const std::vector<std::string>& granted);
// Who the manifest says made it (author, developer.name), or empty.
std::string ExtensionPublisher(const nlohmann::json& manifest);
// What a permission lets an extension do, for prompts; nullptr when Summit
// has no words for it.
const char* ExtensionPermissionDescription(const char* permission);
}
