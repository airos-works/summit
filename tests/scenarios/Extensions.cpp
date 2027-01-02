#include "Scenario.h"
#include "core/ExtensionIdentity.h"
#include "core/ExtensionManagement.h"
#include "core/ExtensionPrivacy.h"
#include "core/Profile.h"

namespace {
using namespace summit;
using nlohmann::json;

json Info(std::string file = "managed", const InstalledExtension& extension = {}, bool running = true,
    std::string base = "moz-extension://reader/")
{
    return ExtensionManagementInfo(extension, scenario::fixtures / "extensions" / (file + ".zip"), running, base);
}

SCENARIO(extension_localized_names)
{
    const auto info = Info();
    REQUIRE(info.at("name") == "Page tools");
    REQUIRE(info.at("shortName") == "Tools");
    REQUIRE(info.at("description") == "Read pages");
}

SCENARIO(extension_catalog_precedence)
{
    InstalledExtension saved;
    saved.name = "Installed name";
    saved.version = "1.2";
    saved.identifier = "reader@example.org";
    const auto info = Info("managed", saved);
    REQUIRE(info.at("name") == saved.name && info.at("version") == "1.2");
    REQUIRE(info.at("id") == saved.identifier && info.at("versionName") == "Early access");
}

SCENARIO(extension_disable_reason)
{
    InstalledExtension saved;
    REQUIRE(!Info().contains("disabledReason"));
    const auto stopped = Info("managed", saved, false);
    REQUIRE(stopped.at("enabled") == false && stopped.contains("disabledReason"));
    saved.enabled = false;
    REQUIRE(Info("managed", saved).at("enabled") == false);
}

SCENARIO(extension_options_precedence)
{
    REQUIRE(Info().at("optionsUrl") == "moz-extension://reader/settings.html");
    REQUIRE(Info("legacy-theme", {}, true, "moz-extension://theme").at("optionsUrl") == "moz-extension://theme/colors.html");
}

SCENARIO(extension_without_origin)
{
    const auto info = Info("managed", {}, true, "");
    REQUIRE(info.at("optionsUrl") == "" && !info.contains("icons"));
    REQUIRE(info.at("homepageUrl") == "https://site.example/");
}

SCENARIO(extension_icon_sizes)
{
    const auto icons = Info().at("icons");
    REQUIRE(icons.size() == 2);
    REQUIRE(icons[0].at("size") == 24 && icons[0].at("url") == "moz-extension://reader/badge.png");
    REQUIRE(icons[1].at("size") == 64 && icons[1].at("url") == "moz-extension://reader/large.png");
}

SCENARIO(extension_theme_metadata)
{
    const auto info = Info("legacy-theme");
    REQUIRE(info.at("type") == "theme" && info.at("installType") == "normal");
    REQUIRE(info.at("shortName") == "Pines");
    REQUIRE(!info.contains("updateUrl"));
}

SCENARIO(extension_missing_archive)
{
    InstalledExtension saved;
    saved.name = "Offline";
    saved.updateURL = "https://store.example/updates";
    const auto info = Info("absent", saved, false);
    REQUIRE(info.at("shortName") == saved.name && info.at("updateUrl") == saved.updateURL);
    REQUIRE(info.at("permissions").empty() && !info.contains("homepageUrl"));
}

SCENARIO(extension_v3_permission_split)
{
    const auto info = Info();
    REQUIRE(info.at("permissions") == json::array({"storage", "bookmarks"}));
    REQUIRE(info.at("hostPermissions") == json::array({"https://site.example/*"}));
}

SCENARIO(extension_v2_host_permissions)
{
    const auto info = Info("legacy-theme");
    REQUIRE(info.at("permissions") == json::array({"tabs"}));
    REQUIRE(info.at("hostPermissions") == json::array({"https://tree.example/*"}));
}

SCENARIO(extension_all_sites_warning)
{
    auto warnings = ExtensionPermissionWarnings({{"permissions", {"tabs", "https://one.example/*", "https://*/*"}}});
    REQUIRE(warnings.size() == 2 && warnings.front().find("all websites") != std::string::npos);
    REQUIRE(warnings.back() == ExtensionPermissionDescription("tabs"));
}

SCENARIO(extension_content_script_overlap)
{
    json manifest = {{"manifest_version", 3}, {"host_permissions", {"https://shop.example/*"}}};
    manifest["content_scripts"] = json::array({{{"matches", {"https://shop.example/items/*", "*://*.news.example/*"}}}});
    const auto warnings = ExtensionPermissionWarnings(manifest);
    REQUIRE(warnings.size() == 1);
    REQUIRE(warnings.front().ends_with("shop.example, all news.example sites"));
}

SCENARIO(extension_v3_old_permissions_ignored)
{
    json manifest = {{"manifest_version", 3}, {"permissions", {"<all_urls>", "storage", 3, "unlimitedStorage"}}};
    REQUIRE(ExtensionPermissionWarnings(manifest).empty());
    manifest["host_permissions"] = {"https://one.example/*"};
    const auto warnings = ExtensionPermissionWarnings(manifest);
    REQUIRE(warnings.size() == 1 && warnings.front().ends_with("one.example"));
}

SCENARIO(extension_warning_priority)
{
    auto warnings = ExtensionPermissionWarnings({{"permissions", {"tabs", "privacy", "bookmarks", "nativeMessaging", "proxy"}}});
    REQUIRE(warnings.size() == 5);
    REQUIRE(warnings[0] == ExtensionPermissionDescription("nativeMessaging"));
    REQUIRE(warnings[1] == ExtensionPermissionDescription("proxy"));
    REQUIRE(warnings[3] == ExtensionPermissionDescription("tabs") && warnings[4] == ExtensionPermissionDescription("bookmarks"));
}

SCENARIO(extension_startup_disclosure)
{
    json manifest;
    manifest["chrome_settings_overrides"]["startup_pages"] = {"", "https://home.example/", "https://other.example/"};
    manifest["permissions"] = {"history"};
    const auto warnings = ExtensionPermissionWarnings(manifest);
    REQUIRE(warnings.size() == 2 && warnings[0].find("https://home.example/") != std::string::npos);
}

SCENARIO(extension_grant_specific_origin)
{
    const auto grant = ExtensionSiteGrantPatterns({"https://*.example.org/news/*"}, "shop.example.org");
    REQUIRE(grant == std::vector<std::string>{"https://shop.example.org/*"});
    REQUIRE(ExtensionSiteGrantPatterns({"https://*.example.org/*"}, "example.net").empty());
}

SCENARIO(extension_grant_both_schemes)
{
    const auto grant = ExtensionSiteGrantPatterns({"*://*/*", "https://example.org/*"}, "example.org");
    REQUIRE(grant == std::vector<std::string>{"https://example.org/*", "http://example.org/*"});
}

SCENARIO(extension_site_access_levels)
{
    std::vector<std::string> requested{"https://example.com/feed/*", "https://work.example/*"};
    REQUIRE(ExtensionSiteAccessMode(requested, {"file:///*"}) == "click");
    REQUIRE(ExtensionSiteAccessMode(requested, {"https://example.com/*"}) == "sites");
    REQUIRE(ExtensionSiteAccessMode(requested, {"https://example.com/*", "https://work.example/*"}) == "all");
}

SCENARIO(extension_author_fallback)
{
    json manifest = {{"developer", {{"name", "Company"}}}, {"author", {{"email", "info@example.org"}}}};
    REQUIRE(ExtensionPublisher(manifest) == "Company");
    manifest.erase("developer");
    REQUIRE(ExtensionPublisher(manifest) == "info@example.org");
    manifest["author"] = std::string(201, 'a');
    REQUIRE(ExtensionPublisher(manifest).size() == 200);
}

SCENARIO(extension_gecko_id_migration)
{
    json manifest;
    manifest["applications"]["gecko"]["id"] = "old@example.org";
    REQUIRE(ExtensionIdentity(manifest, "local") == "old@example.org");
    manifest["browser_specific_settings"]["gecko"]["id"] = "new@example.org";
    REQUIRE(ExtensionIdentity(manifest, "local") == "new@example.org");
}

std::string Override(const char* key, json value, std::string name = "Tools")
{
    return json{{key, value}, {"controllers", {{key, name}}}}.dump();
}

SCENARIO(extension_privacy_defaults)
{
    Profile profile;
    profile.autoFill = false;
    profile.preventCrossSiteTracking = true;
    profile.network.gpc = true;
    const auto defaults = json::parse(ExtensionPrivacyDefaults(profile));
    REQUIRE(defaults.at("services.autofillAddressEnabled") == false && defaults.at("services.autofillCreditCardEnabled") == false);
    REQUIRE(defaults.at("websites.thirdPartyCookiesAllowed") == false && defaults.at("network.globalPrivacyControl") == true);
}

SCENARIO(extension_control_summary)
{
    const auto setting = "services.passwordSavingEnabled";
    SetExtensionPrivacyValues(Override(setting, false, "Wallet"), Override(setting, true, "Private"));
    const auto summary = ExtensionPrivacyControlSummary(Profile{});
    REQUIRE(summary.find("off") != std::string::npos && summary.find("Wallet") != std::string::npos);
    REQUIRE(summary.find("Private") == std::string::npos);
    REQUIRE(ExtensionPrivacyController(setting, true) == "Private");
}

SCENARIO(extension_control_removed)
{
    Profile profile;
    profile.savePasswords = true;
    SetExtensionPrivacyValues(Override("services.passwordSavingEnabled", false), "{}");
    REQUIRE(!SavePasswordsInForce(profile, false));
    SetExtensionPrivacyValues(R"({"services.passwordSavingEnabled":false})", "{}");
    REQUIRE(SavePasswordsInForce(profile, false) && ExtensionPrivacyControlSummary(profile).empty());
}

SCENARIO(extension_autofill_scope)
{
    Profile profile;
    profile.autoFill = true;
    SetExtensionPrivacyValues("{}", Override("services.autofillAddressEnabled", false));
    REQUIRE(AutoFillInForce(profile, false) && !AutoFillInForce(profile, true));
    SetExtensionPrivacyValues(Override("services.autofillCreditCardEnabled", false), "{}");
    REQUIRE(!AutoFillInForce(profile, false) && AutoFillInForce(profile, true));
}

SCENARIO(extension_private_tracking_floor)
{
    const auto allow = Override("websites.thirdPartyCookiesAllowed", true);
    SetExtensionPrivacyValues(allow, allow);
    REQUIRE(!PreventCrossSiteTrackingInForce(Profile{}, false));
    REQUIRE(PreventCrossSiteTrackingInForce(Profile{}, true));
}

SCENARIO(extension_blocking_level_restore)
{
    Profile profile;
    profile.contentBlocking = "off";
    SetExtensionPrivacyValues(Override("websites.trackingProtectionMode", true), "{}");
    REQUIRE(ContentBlockingInForce(profile, false) == "standard");
    SetExtensionPrivacyValues("{}", "{}");
    REQUIRE(ContentBlockingInForce(profile, false) == "off" && ContentBlockingInForce(profile, true) == "standard");
}

SCENARIO(extension_webrtc_profiles)
{
    Profile profile;
    profile.webrtcIPPolicy = "default";
    const auto setting = "network.webRTCIPHandlingPolicy";
    SetExtensionPrivacyValues(Override(setting, "default_public_interface_only"), Override(setting, "proxy_only"));
    REQUIRE(WebRTCIPPolicyInForce(profile, false) == 2);
    REQUIRE(WebRTCIPPolicyInForce(profile, true) == 3);
    SetExtensionPrivacyValues("{}", "{}");
    REQUIRE(WebRTCIPPolicyInForce(profile, false) == profile.WebRTCIPPolicyValue(false));
}
}
