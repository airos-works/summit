#include "ExtensionUpdateCheck.h"
#include "ExtensionStore.h"
#include "ExtensionStoreDownload.h"
#include "ExtensionUpdate.h"
#include <algorithm>
#include <nlohmann/json.hpp>

namespace summit {
void CheckExtensionStoreUpdate(ExtensionUpdateCheck& check, const ExtensionCatalog& catalog, const std::filesystem::path& downloadRoot,
    const std::atomic<bool>& cancelled)
{
    std::string text, error, expected;
    long status = 0;
    if (check.source == "chrome") {
        if (!FetchStoreText(ChromeUpdateCheckURL(check.identifier, check.version), 256 * 1024, cancelled, text, error))
            check.error = error;
        else {
            check.verdict = ChromeUpdateCheckVerdict(text, check.identifier);
            if (auto version = ChromeUpdateCheckVersion(text, check.identifier))
                check.newVersion = *version;
        }
    } else if (check.source == "firefox") {
        if (!FetchStoreText(FirefoxAddonURL(check.identifier), 2 * 1024 * 1024, cancelled, text, error, &status)) {
            if (status == 404) {
                check.unlisted = true;
                check.verdict = "removed";
            } else
                check.error = "Firefox Add-ons did not answer (" + error + ")";
        } else {
            try {
                const auto addon = nlohmann::json::parse(text);
                if (addon.at("guid").get<std::string>() != check.identifier)
                    check.error = "Firefox Add-ons answered for another add-on";
                else if (addon.value("is_disabled", false) || addon.value("status", std::string()) == "disabled")
                    check.verdict = "disabled";
                else
                    check.newVersion = addon.at("current_version").at("version").get<std::string>();
            } catch (const std::exception&) {
                check.error = "Firefox Add-ons sent an answer Summit cannot read";
            }
        }
    } else {
        check.error = "it does not come from the Chrome Web Store or Firefox Add-ons";
        return;
    }
    if (!check.error.empty() || check.newVersion.empty() || CompareExtensionVersions(check.newVersion, check.version) <= 0) {
        check.newVersion.clear();
        return;
    }
    const bool chrome = check.source == "chrome";
    ExtensionStoreItem item { chrome ? ExtensionStoreItem::Store::Chrome : ExtensionStoreItem::Store::Firefox, check.identifier,
        chrome ? "https://clients2.google.com/service/update2/crx?response=redirect&prodversion=130.0&acceptformat=crx3&x=id%3D"
                + check.identifier + "%26uc"
               : FirefoxAddonURL(check.identifier) };
    check.package = DownloadStoreExtension(item, downloadRoot, catalog, cancelled, expected, error);
    if (!check.package)
        check.error = error.empty() ? "the new version could not be downloaded" : error;
    else if (expected != check.identifier) {
        check.package.reset();
        check.error = "The store's package is for another extension";
    }
}

std::vector<std::string> ExtensionAccessBeyond(const InstalledExtension& approved, const std::vector<std::string>& permissions,
    const std::vector<std::string>& origins)
{
    std::vector<std::string> beyond;
    for (const auto& permission : permissions) {
        // Firefox's data_collection_permissions "none": a promise, not access.
        if (permission == "data_collection:none")
            continue;
        if (std::find(approved.permissions.begin(), approved.permissions.end(), permission) == approved.permissions.end())
            beyond.push_back(permission);
    }
    const bool everySite = std::any_of(approved.origins.begin(), approved.origins.end(), [](const std::string& pattern) {
        return pattern == "<all_urls>" || pattern == "*://*/*";
    });
    for (const auto& origin : origins) {
        if (std::find(approved.origins.begin(), approved.origins.end(), origin) != approved.origins.end())
            continue;
        const bool web = origin.rfind("http", 0) == 0 || origin.rfind("ws", 0) == 0 || origin.rfind("*://", 0) == 0;
        if (!(web && everySite))
            beyond.push_back(origin);
    }
    return beyond;
}
}
