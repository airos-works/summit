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
// name -> value, for normal and for private windows, with "controllers": the
// name of the extension that controls each. Only settings named there count.
void SetExtensionPrivacyValues(const std::string& regularJSON, const std::string& privateJSON);
// The controlling extension's value, or the user's (fallback) when none has control.
bool ExtensionPrivacyValue(const char* name, bool fallback, bool privateWindow);
// The name of the extension whose value is in force for the setting, or "" (#449).
std::string ExtensionPrivacyController(const char* name, bool privateWindow);
// One line per setting an extension controls in normal windows ("Tracker and
// ad blocking: off, set by the extension NAME."), for Preferences; "" for none.
std::string ExtensionPrivacyControlSummary(const Profile& profile);

// The user's choices with the values in force applied.
bool SavePasswordsInForce(const Profile& profile, bool privateWindow);
bool AutoFillInForce(const Profile& profile, bool privateWindow);
bool PreventCrossSiteTrackingInForce(const Profile& profile, bool privateWindow);
bool FingerprintingProtectionInForce(const Profile& profile, bool privateWindow);
// "off", "standard" or "aggressive": an extension can turn tracker blocking
// off, or on at the standard level.
std::string ContentBlockingInForce(const Profile& profile, bool privateWindow);
// The engine's WebRTC IP handling policy (0-3, Profile::WebRTCIPPolicyValue)
// with an extension's privacy.network.webRTCIPHandlingPolicy applied (#339).
int WebRTCIPPolicyInForce(const Profile& profile, bool privateWindow);

} // namespace summit
