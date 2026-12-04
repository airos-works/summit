// Privacy settings extensions may control (chrome.privacy, browser.privacy;
// #378): the user's own values, given to the engine, and the values in force
// that it answers with (the controlling extensions' over the user's).
#pragma once

#include <optional>
#include <string>

namespace summit {

struct Profile;

// The user's values as BWebKitContext::SetExtensionPrivacyDefaults wants them.
std::string ExtensionPrivacyDefaults(const Profile& profile);
// From BWebKitContext::SetExtensionPrivacyHandler: JSON objects of setting
// name -> boolean, for normal and for private windows.
void SetExtensionPrivacyValues(const std::string& regularJSON, const std::string& privateJSON);
// The value in force, or the user's (fallback) while the engine gave none.
bool ExtensionPrivacyValue(const char* name, bool fallback, bool privateWindow);

// The user's choices with the values in force applied.
bool SavePasswordsInForce(const Profile& profile, bool privateWindow);
bool AutoFillInForce(const Profile& profile, bool privateWindow);
bool PreventCrossSiteTrackingInForce(const Profile& profile, bool privateWindow);
bool FingerprintingProtectionInForce(const Profile& profile, bool privateWindow);
// "off", "standard" or "aggressive": an extension can turn tracker blocking
// off, or on at the standard level.
std::string ContentBlockingInForce(const Profile& profile, bool privateWindow);

} // namespace summit
