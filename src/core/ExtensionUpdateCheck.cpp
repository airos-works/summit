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

namespace {
// A match pattern's scheme and host: site grants are for whole origins.
struct Site {
    std::string scheme, host;
    bool all = false;
};

Site ParseSite(const std::string& pattern)
{
    if (pattern == "<all_urls>")
        return { "*", "*", true };
    const auto end = pattern.find("://");
    if (end == std::string::npos)
        return { };
    const auto host = end + 3;
    return { pattern.substr(0, end), pattern.substr(host, pattern.find('/', host) - host) };
}

bool IsFile(const std::string& pattern) { return pattern.rfind("file:", 0) == 0; }

bool SchemeCovers(const Site& a, const Site& b)
{
    return a.all || (!b.all && (a.scheme == b.scheme || (a.scheme == "*" && (b.scheme == "http" || b.scheme == "https"))));
}

bool HostCovers(const std::string& a, const std::string& b)
{
    if (a == "*" || a == b)
        return true;
    if (a.rfind("*.", 0) != 0 || b == "*")
        return false;
    // "*.example.com" is example.com and everything under it.
    return b == a.substr(2) || b.ends_with(a.substr(1));
}

// Every site of b is one of a's. Local files are no site.
bool Covers(const std::string& a, const std::string& b)
{
    if (IsFile(a) || IsFile(b))
        return a == b;
    const auto first = ParseSite(a), second = ParseSite(b);
    return !first.scheme.empty() && !second.scheme.empty() && SchemeCovers(first, second) && HostCovers(first.host, second.host);
}

bool Overlap(const std::string& a, const std::string& b)
{
    if (IsFile(a) || IsFile(b))
        return a == b;
    const auto first = ParseSite(a), second = ParseSite(b);
    return !first.scheme.empty() && !second.scheme.empty() && (SchemeCovers(first, second) || SchemeCovers(second, first))
        && (HostCovers(first.host, second.host) || HostCovers(second.host, first.host));
}
}

ExtensionUpdateGrants ExtensionGrantsForUpdate(const InstalledExtension& replaced, const std::vector<std::string>& permissions,
    const std::vector<std::string>& origins, const std::vector<std::pair<std::string, double>>& granted)
{
    auto contains = [](const std::vector<std::string>& list, const std::string& item) {
        return std::find(list.begin(), list.end(), item) != list.end();
    };
    ExtensionUpdateGrants grants;
    for (const auto& permission : ExtensionStartupPermissions(permissions)) {
        if (!contains(replaced.permissions, permission))
            grants.permissions.push_back(permission);
    }
    std::vector<std::string> lasting;
    for (const auto& [origin, expires] : granted) {
        if (expires <= 0)
            lasting.push_back(origin);
    }
    auto coveredBy = [](const std::vector<std::string>& patterns, const std::string& origin) {
        return std::any_of(patterns.begin(), patterns.end(), [&](const std::string& pattern) { return Covers(pattern, origin); });
    };
    const auto beyond = ExtensionAccessBeyond(replaced, { }, origins);
    for (const auto& origin : origins) {
        if (IsFile(origin) && !replaced.allowFileURLs)
            continue;
        if (coveredBy(lasting, origin)) {
            // Access it has: passed on when no grant that gives it stays.
            if (std::none_of(lasting.begin(), lasting.end(), [&](const std::string& grant) { return Covers(grant, origin) && coveredBy(origins, grant); }))
                grants.origins.push_back(origin);
            continue;
        }
        if (!contains(beyond, origin))
            continue;
        const bool withheld = std::any_of(replaced.origins.begin(), replaced.origins.end(), [&](const std::string& asked) {
            return Overlap(asked, origin) && !coveredBy(lasting, asked);
        });
        if (!withheld)
            grants.origins.push_back(origin);
    }
    return grants;
}

std::vector<std::pair<std::string, double>> ExtensionGrantedSites(const std::string& answerJSON)
{
    std::vector<std::pair<std::string, double>> sites;
    const auto answer = nlohmann::json::parse(answerJSON, nullptr, false);
    if (!answer.is_object())
        return sites;
    if (auto granted = answer.find("granted"); granted != answer.end() && granted->is_array()) {
        for (const auto& item : *granted) {
            if (!item.is_object())
                continue;
            const auto origin = item.find("origin"), expires = item.find("expires");
            if (origin != item.end() && origin->is_string())
                sites.emplace_back(origin->get<std::string>(), expires != item.end() && expires->is_number() ? expires->get<double>() : 0);
        }
    }
    return sites;
}

std::vector<std::string> ExtensionStartupPermissions(std::vector<std::string> required)
{
    std::erase(required, "userScripts");
    return required;
}
}
