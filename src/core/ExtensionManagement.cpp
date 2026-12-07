#include "core/ExtensionManagement.h"
#include "core/ExtensionPackage.h"
#include "core/LinkPrivacy.h"
#include <algorithm>
#include <cctype>
#include <cstring>

namespace summit {
namespace {
using json = nlohmann::json;

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

std::string stringField(const json& object, const char* name)
{
    auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

// "__MSG_name__" from _locales/<default_locale>/messages.json (names ignore case).
std::string localized(const std::filesystem::path& package, const json& manifest, const std::string& value)
{
    if (value.size() < 8 || value.rfind("__MSG_", 0) != 0 || value.compare(value.size() - 2, 2, "__") != 0) return value;
    const auto key = lower(value.substr(6, value.size() - 8));
    const auto locale = stringField(manifest, "default_locale");
    if (locale.empty() || locale.find('/') != std::string::npos || locale.find("..") != std::string::npos) return value;
    auto data = ReadExtensionPackageFile(package, "_locales/" + locale + "/messages.json", 1024 * 1024);
    if (!data) return value;
    try {
        const auto messages = json::parse(*data);
        for (auto& [name, message] : messages.items())
            if (lower(name) == key && message.is_object()) return stringField(message, "message");
    } catch (const std::exception&) { }
    return value;
}

bool isHostPattern(const std::string& value)
{
    return value == "<all_urls>" || value.find("://") != std::string::npos;
}
}

const char* ExtensionPermissionDescription(const char* permission)
{
    struct Description { const char* name; const char* text; };
    static constexpr Description descriptions[] {
        { "tabs", "See open tabs and their addresses" },
        { "history", "Read and change browsing history" },
        { "bookmarks", "Read and change bookmarks" },
        { "tabGroups", "See and manage tab groups" },
        { "topSites", "Read a list of your most visited websites" },
        { "readingList", "Read and change entries in the Reading List" },
        { "pageCapture", "Save the pages of tabs it can access" },
        { "desktopCapture", "Capture the content of your screen" },
        { "tabCapture", "Capture the content of tabs" },
        { "contentSettings", "Change which sites may use JavaScript, pop-ups, notifications, your location, camera and microphone" },
        { "browserSettings", "Read and change browser settings" },
        { "system.storage", "Identify and eject storage devices" },
        { "downloads", "Manage downloads" },
        { "cookies", "Access cookies on permitted sites" },
        { "clipboardRead", "Read the clipboard" },
        { "clipboardWrite", "Write to the clipboard" },
        { "notifications", "Show notifications" },
        { "nativeMessaging", "Communicate with installed applications" },
        { "debugger", "Control pages in tabs: read and change them, click and type in them" },
        { "webRequest", "Observe requests to permitted sites" },
        { "proxy", "Control the browser's proxy settings" },
        { "scripting", "Run scripts on permitted sites" },
        { "userScripts", "Run user scripts you add on permitted sites" },
        { "management", "Manage your other extensions" },
        { "privacy", "Change privacy settings" },
        // The engine asks before an extension turns one of Summit's
        // protections off (privacy.*.set, #449).
        { "privacy:websites.trackingProtectionMode", "Turn off Summit's tracker and ad blocking" },
        { "privacy:websites.resistFingerprinting", "Turn off fingerprinting protection" },
        { "privacy:websites.thirdPartyCookiesAllowed", "Turn off cross-site tracking prevention (allow third-party cookies)" },
        { "geolocation", "Know your location" },
        { "storage", "Store extension data" },
        // Firefox 140's data collection permissions.
        { "data_collection:authenticationInfo", "Share authentication information with the developer" },
        { "data_collection:bookmarksInfo", "Share bookmarks with the developer" },
        { "data_collection:browsingActivity", "Share browsing activity with the developer" },
        { "data_collection:financialAndPaymentInfo", "Share financial and payment information with the developer" },
        { "data_collection:healthInfo", "Share health information with the developer" },
        { "data_collection:locationInfo", "Share location information with the developer" },
        { "data_collection:personalCommunications", "Share personal communications with the developer" },
        { "data_collection:personallyIdentifyingInfo", "Share personally identifying information with the developer" },
        { "data_collection:searchTerms", "Share search terms with the developer" },
        { "data_collection:websiteActivity", "Share website activity with the developer" },
        { "data_collection:websiteContent", "Share website content with the developer" },
        { "data_collection:technicalAndInteraction", "Share technical and interaction data with the developer" },
        { "data_collection:none", "Collects no data" },
    };
    for (auto& description : descriptions)
        if (!std::strcmp(permission, description.name)) return description.text;
    return nullptr;
}

std::vector<std::string> ExtensionPermissionWarnings(const json& manifest)
{
    std::vector<std::string> warnings, hosts;
    bool allSites = false;
    auto addHost = [&](const std::string& pattern) {
        if (pattern == "<all_urls>" || pattern.rfind("*://*/", 0) == 0 || pattern.rfind("http://*/", 0) == 0 || pattern.rfind("https://*/", 0) == 0) {
            allSites = true;
            return;
        }
        const auto start = pattern.find("://");
        if (start == std::string::npos) return;
        auto host = pattern.substr(start + 3, pattern.find('/', start + 3) - start - 3);
        if (host.rfind("*.", 0) == 0) host = "all " + host.substr(2) + " sites";
        if (!host.empty() && std::find(hosts.begin(), hosts.end(), host) == hosts.end()) hosts.push_back(host);
    };
    const bool mv3 = manifest.value("manifest_version", 2) >= 3;
    if (auto permissions = manifest.find("permissions"); permissions != manifest.end() && permissions->is_array()) {
        for (auto& item : *permissions) {
            if (!item.is_string()) continue;
            const auto name = item.get<std::string>();
            if (isHostPattern(name)) {
                if (!mv3) addHost(name);
                continue;
            }
            // Chrome warns of what reaches the user's data, not of storage.
            if (name == "storage" || name == "unlimitedStorage") continue;
            if (auto* text = ExtensionPermissionDescription(name.c_str())) warnings.emplace_back(text);
        }
    }
    if (auto permissions = manifest.find("host_permissions"); mv3 && permissions != manifest.end() && permissions->is_array())
        for (auto& item : *permissions)
            if (item.is_string()) addHost(item.get<std::string>());
    if (auto scripts = manifest.find("content_scripts"); scripts != manifest.end() && scripts->is_array())
        for (auto& script : *scripts)
            if (auto matches = script.find("matches"); script.is_object() && matches != script.end() && matches->is_array())
                for (auto& item : *matches)
                    if (item.is_string()) addHost(item.get<std::string>());
    // The riskiest first (#446); the rest keep the table's order.
    static constexpr const char* risky[] { "debugger", "nativeMessaging", "proxy", "privacy", "management", "userScripts", "webRequest" };
    auto rank = [](const std::string& text) {
        for (size_t i = 0; i < std::size(risky); ++i)
            if (auto* description = ExtensionPermissionDescription(risky[i]); description && text == description) return i;
        return std::size(risky);
    };
    std::stable_sort(warnings.begin(), warnings.end(), [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
    std::vector<std::string> result;
    if (allSites) result.emplace_back("Read and change all your data on all websites");
    else if (hosts.size() == 1) result.push_back("Read and change your data on " + hosts[0]);
    else if (!hosts.empty()) {
        std::string text = "Read and change your data on a number of websites:";
        for (auto& host : hosts) text += " " + host + (&host == &hosts.back() ? "" : ",");
        result.push_back(text);
    }
    if (auto url = ExtensionStartupURL(manifest); !url.empty())
        result.push_back("Open " + url + " when Summit starts");
    result.insert(result.end(), warnings.begin(), warnings.end());
    return result;
}

json ExtensionManagementInfo(const InstalledExtension& installation, const std::filesystem::path& package, bool running,
    const std::string& baseURL)
{
    json manifest = json::object();
    if (auto data = ReadExtensionPackageFile(package, "manifest.json", 4 * 1024 * 1024)) {
        try {
            manifest = json::parse(*data);
        } catch (const std::exception&) { }
        if (!manifest.is_object()) manifest = json::object();
    }
    std::error_code error;
    const bool unpacked = !package.empty() && std::filesystem::is_directory(package, error);
    const auto name = installation.name.empty() ? localized(package, manifest, stringField(manifest, "name")) : installation.name;
    auto shortName = localized(package, manifest, stringField(manifest, "short_name"));
    json info = {
        { "id", installation.identifier },
        { "name", name },
        { "shortName", shortName.empty() ? name : shortName },
        { "description", localized(package, manifest, stringField(manifest, "description")) },
        { "version", installation.version },
        { "mayDisable", true },
        { "enabled", installation.enabled && running },
        { "isApp", false },
        { "type", manifest.contains("theme") ? "theme" : "extension" },
        { "installType", unpacked ? "development" : "normal" },
        { "offlineEnabled", false },
        { "permissions", json::array() },
        { "hostPermissions", json::array() },
    };
    if (!installation.enabled || !running) info["disabledReason"] = "unknown";
    if (auto versionName = stringField(manifest, "version_name"); !versionName.empty()) info["versionName"] = versionName;
    if (auto homepage = stringField(manifest, "homepage_url"); !homepage.empty()) info["homepageUrl"] = homepage;
    if (!installation.updateURL.empty()) info["updateUrl"] = installation.updateURL;
    std::string options;
    if (auto ui = manifest.find("options_ui"); ui != manifest.end() && ui->is_object()) options = stringField(*ui, "page");
    if (options.empty()) options = stringField(manifest, "options_page");
    info["optionsUrl"] = !options.empty() && !baseURL.empty() ? baseURL + (baseURL.back() == '/' ? "" : "/") + (options[0] == '/' ? options.substr(1) : options) : "";
    json icons = json::array();
    if (auto list = manifest.find("icons"); list != manifest.end() && list->is_object() && !baseURL.empty()) {
        for (auto& [size, path] : list->items()) {
            if (!path.is_string() || size.empty() || !std::all_of(size.begin(), size.end(), ::isdigit)) continue;
            auto file = path.get<std::string>();
            icons.push_back({ { "size", std::stoi(size.substr(0, 6)) },
                { "url", baseURL + (baseURL.back() == '/' ? "" : "/") + (!file.empty() && file[0] == '/' ? file.substr(1) : file) } });
        }
    }
    if (!icons.empty()) info["icons"] = icons;
    const bool mv3 = manifest.value("manifest_version", 2) >= 3;
    if (auto permissions = manifest.find("permissions"); permissions != manifest.end() && permissions->is_array()) {
        for (auto& item : *permissions) {
            if (!item.is_string()) continue;
            const auto value = item.get<std::string>();
            if (isHostPattern(value)) {
                if (!mv3) info["hostPermissions"].push_back(value);
            } else info["permissions"].push_back(value);
        }
    }
    if (auto permissions = manifest.find("host_permissions"); mv3 && permissions != manifest.end() && permissions->is_array())
        for (auto& item : *permissions)
            if (item.is_string()) info["hostPermissions"].push_back(item);
    return info;
}

std::vector<std::string> ExtensionSiteGrantPatterns(const std::vector<std::string>& requested, const std::string& host)
{
    std::vector<std::string> result;
    if (host.empty() || host.find_first_of("/*: ") != std::string::npos) return result;
    for (const char* scheme : { "https", "http" }) {
        const std::string url = std::string(scheme) + "://" + host + "/";
        if (std::any_of(requested.begin(), requested.end(), [&](const std::string& pattern) {
                auto parsed = linkprivacy::ParseMatchPattern(pattern);
                if (!parsed) return false;
                parsed->path = "/*";
                return parsed->Matches(url);
            }))
            result.push_back(std::string(scheme) + "://" + host + "/*");
    }
    return result;
}

std::string ExtensionSiteAccessMode(const std::vector<std::string>& requested, const std::vector<std::string>& granted)
{
    auto web = [](const std::string& pattern) { return pattern.rfind("file:", 0) != 0; };
    if (std::none_of(granted.begin(), granted.end(), web)) return "click";
    auto everything = [](const std::string& pattern) {
        return pattern == "<all_urls>" || pattern == "*://*/*";
    };
    if (std::any_of(granted.begin(), granted.end(), everything)) return "all";
    // Granted patterns are whole origins ("https://example.com/*").
    auto origin = [](std::string pattern) {
        if (auto slash = pattern.find('/', pattern.find("://") == std::string::npos ? 0 : pattern.find("://") + 3); slash != std::string::npos)
            pattern = pattern.substr(0, slash) + "/*";
        return pattern;
    };
    for (const auto& pattern : requested)
        if (web(pattern) && std::find(granted.begin(), granted.end(), origin(pattern)) == granted.end()) return "sites";
    return "all";
}

std::string ExtensionPublisher(const json& manifest)
{
    std::string name;
    if (auto developer = manifest.find("developer"); developer != manifest.end() && developer->is_object())
        name = stringField(*developer, "name");
    if (name.empty()) {
        if (auto author = manifest.find("author"); author != manifest.end()) {
            if (author->is_string()) name = author->get<std::string>();
            else if (author->is_object()) name = stringField(*author, "email");
        }
    }
    return name.size() > 200 ? name.substr(0, 200) : name;
}
}
