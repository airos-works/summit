#include "core/ExtensionPrivacy.h"

#include "core/Profile.h"

#include <map>
#include <mutex>

#include <nlohmann/json.hpp>

namespace summit {

namespace {
std::mutex gMutex;
std::map<std::string, bool> gValues[2];

void Read(std::map<std::string, bool>& values, const std::string& text)
{
    values.clear();
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return;
    for (const auto& [name, value] : json.items())
        if (value.is_boolean()) values[name] = value.get<bool>();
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
    Read(gValues[0], regularJSON);
    Read(gValues[1], privateJSON);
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
