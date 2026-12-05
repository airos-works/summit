#include "core/ExtensionPrivacy.h"

#include "core/Profile.h"

#include <map>
#include <mutex>

#include <nlohmann/json.hpp>

namespace summit {

namespace {
std::mutex gMutex;
std::map<std::string, bool> gValues[2];
std::map<std::string, std::string> gControllers[2];

void Read(std::map<std::string, bool>& values, std::map<std::string, std::string>& controllers, const std::string& text)
{
    values.clear();
    controllers.clear();
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return;
    for (const auto& [name, value] : json.items())
        if (value.is_boolean()) values[name] = value.get<bool>();
    if (auto found = json.find("controllers"); found != json.end() && found->is_object())
        for (const auto& [name, value] : found->items())
            if (value.is_string()) controllers[name] = value.get<std::string>();
}
}

std::string ExtensionPrivacyDefaults(const Profile& profile)
{
    return nlohmann::json({
        {"services.passwordSavingEnabled", profile.savePasswords},
        {"services.autofillEnabled", profile.autoFill},
        {"services.autofillAddressEnabled", profile.autoFill},
        {"services.autofillCreditCardEnabled", profile.autoFill},
        {"websites.thirdPartyCookiesAllowed", !profile.preventCrossSiteTracking},
        {"websites.resistFingerprinting", profile.fingerprintingProtection},
        {"websites.trackingProtectionMode", profile.contentBlocking != "off"},
        {"network.globalPrivacyControl", profile.network.gpc},
        // HTTPS-First tries https and falls back; Firefox's HTTPS-Only never does.
        {"network.httpsOnlyMode", false},
    }).dump();
}

void SetExtensionPrivacyValues(const std::string& regularJSON, const std::string& privateJSON)
{
    std::lock_guard lock(gMutex);
    Read(gValues[0], gControllers[0], regularJSON);
    Read(gValues[1], gControllers[1], privateJSON);
}

std::string ExtensionPrivacyController(const char* name, bool privateWindow)
{
    std::lock_guard lock(gMutex);
    const auto& controllers = gControllers[privateWindow ? 1 : 0];
    const auto found = controllers.find(name);
    return found == controllers.end() ? std::string() : found->second;
}

std::string ExtensionPrivacyControlSummary(const Profile& profile)
{
    struct Setting { const char* name; const char* label; bool on; };
    const Setting settings[] = {
        {"websites.trackingProtectionMode", "Tracker and ad blocking", ContentBlockingInForce(profile, false) != "off"},
        {"websites.thirdPartyCookiesAllowed", "Prevent cross-site tracking", PreventCrossSiteTrackingInForce(profile, false)},
        {"websites.resistFingerprinting", "Fingerprinting protection", FingerprintingProtectionInForce(profile, false)},
        {"services.passwordSavingEnabled", "Offer to save passwords", SavePasswordsInForce(profile, false)},
        {"services.autofillEnabled", "AutoFill", AutoFillInForce(profile, false)},
    };
    std::string summary;
    for (const auto& setting : settings) {
        const auto controller = ExtensionPrivacyController(setting.name, false);
        if (controller.empty()) continue;
        summary += std::string(summary.empty() ? "" : "\n") + setting.label + ": " + (setting.on ? "on" : "off") + ", set by the extension " + controller + ".";
    }
    return summary;
}

bool ExtensionPrivacyValue(const char* name, bool fallback, bool privateWindow)
{
    std::lock_guard lock(gMutex);
    const auto& values = gValues[privateWindow ? 1 : 0];
    const auto found = values.find(name);
    return found == values.end() ? fallback : found->second;
}

bool SavePasswordsInForce(const Profile& profile, bool privateWindow)
{
    return ExtensionPrivacyValue("services.passwordSavingEnabled", profile.savePasswords, privateWindow);
}

bool AutoFillInForce(const Profile& profile, bool privateWindow)
{
    // Addresses and cards are one choice in Summit: off when any is off.
    return ExtensionPrivacyValue("services.autofillEnabled", profile.autoFill, privateWindow)
        && ExtensionPrivacyValue("services.autofillAddressEnabled", profile.autoFill, privateWindow)
        && ExtensionPrivacyValue("services.autofillCreditCardEnabled", profile.autoFill, privateWindow);
}

// Private windows keep cross-site tracking prevention and fingerprinting
// protection on, and block at least at the Standard level, whatever the
// profile or an extension says (#463), as Firefox's private windows are
// stricter than its normal ones.
bool PreventCrossSiteTrackingInForce(const Profile& profile, bool privateWindow)
{
    if (privateWindow) return true;
    return !ExtensionPrivacyValue("websites.thirdPartyCookiesAllowed", !profile.preventCrossSiteTracking, privateWindow);
}

bool FingerprintingProtectionInForce(const Profile& profile, bool privateWindow)
{
    if (privateWindow) return true;
    return ExtensionPrivacyValue("websites.resistFingerprinting", profile.fingerprintingProtection, privateWindow);
}

std::string ContentBlockingInForce(const Profile& profile, bool privateWindow)
{
    const bool on = privateWindow || ExtensionPrivacyValue("websites.trackingProtectionMode", profile.contentBlocking != "off", privateWindow);
    if (!on) return "off";
    return profile.contentBlocking == "off" ? "standard" : profile.contentBlocking;
}

} // namespace summit
