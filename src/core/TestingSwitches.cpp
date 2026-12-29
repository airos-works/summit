#include "core/TestingSwitches.h"

#include <cstdlib>
#include <stdlib.h>
#include <cstring>

namespace summit::testing {
namespace {

constexpr std::string_view kSwitches[] = {
    // Protections.
    "SUMMIT_TRACKING_PREVENTION", "SUMMIT_FINGERPRINTING_PROTECTION", "SUMMIT_HTTPS_FIRST",
    "SUMMIT_CONTENT_BLOCKER", "SUMMIT_CONTENT_BLOCKER_LISTS", "SUMMIT_AUTOFILL_INSECURE_CARDS",
    "SUMMIT_PASSKEY_FINGERPRINT", "SUMMIT_INSECURE_MEDIA_CAPTURE", "SUMMIT_WEBRTC_MDNS",
    "SUMMIT_XPI_SIGNATURE_CACHE", "WEBKIT_TLS_CAFILE_PEM", "CURL_COOKIE_JAR_PATH", "SUMMIT_KEYRING_SUFFIX",
    "SUMMIT_CT_LOG_LIST", "SUMMIT_LNA_PUBLIC_FOR_TESTING",
    "SUMMIT_GPU_PROCESS_WEBGL", "SUMMIT_GPU_PROCESS_WEBGPU", "WEBKIT_WEBGL_DISABLE_GBM",
    "SUMMIT_SITE_ISOLATION", "SUMMIT_TEST_POPUPS", "SUMMIT_PAGE_SCRIPTS", "SUMMIT_SECCOMP",
    // Other servers and binaries.
    "SUMMIT_UPDATE_API", "SUMMIT_UPDATE_INSTALLED", "SUMMIT_UPDATE_HAIKU_VERSION", "SUMMIT_UPDATE_DRY_RUN",
    "SUMMIT_TOR_DIR", "SUMMIT_TOR", "SUMMIT_IDENTITY_OAUTH_ENDPOINT", "SUMMIT_EXTENSION_DEVELOPER_MODE",
    "SUMMIT_EXTENSION_TEST_UPDATE", "SUMMIT_TEST_INSTALL", "SUMMIT_TEST_MOCK_CAPTURE", "SUMMIT_BLUETOOTH_TEST_BACKEND",
    "WEBKIT_EXEC_PATH", "WEBKIT_INJECTED_BUNDLE_PATH",
    // Remote control.
    "SUMMIT_MCP", "SUMMIT_MCP_TOKEN", "SUMMIT_MCP_PORT", "SUMMIT_MCP_LOCAL", "SUMMIT_MCP_PRIVATE", "SUMMIT_MCP_ASK",
    "SUMMIT_ENABLE_INPUT_SYNTHESIS",
    "SUMMIT_REMOTE_AUTOMATION",
    "SUMMIT_SCRIPTED_PROMPTS", "SUMMIT_INSPECTOR", "WEBKIT_INSPECTOR_SERVER", "WEBKIT_INSPECTOR_HTTP_SERVER",
    // Traces that write addresses out.
    "SUMMIT_NET_TRACE", "SUMMIT_NAV_TRACE", "SUMMIT_DRM_TRACE", "SUMMIT_PERMISSION_TRACE",
    "SUMMIT_WEBREQUEST_TRACE", "SUMMIT_DEVTOOLS_TRACE", "SUMMIT_CT_TRACE", "SUMMIT_LOG_NAMES",
};
// JSC_*: JavaScriptCore's options (the JIT among them) in every web process
// (#456).
constexpr std::string_view kPrefixes[] = { "SUMMIT_SAFE_BROWSING_", "SUMMIT_WEBAUTHN_", "JSC_" };

#ifdef _WIN32
// An empty value removes the variable.
void setenv(const char* name, const char* value, int) { _putenv_s(name, value); }
void unsetenv(const char* name) { _putenv_s(name, ""); }
#endif

std::vector<std::string> gActive;
std::vector<std::string> gIgnored;

bool Inside(const std::string& path, const std::string& folder)
{
    if (folder.empty() || path.size() < folder.size() || path.compare(0, folder.size(), folder)) return false;
    const auto separator = [](char c) {
#ifdef _WIN32
        if (c == '\\') return true;
#endif
        return c == '/';
    };
    return path.size() == folder.size() || separator(path[folder.size()]) || separator(folder.back());
}

} // namespace

bool IsTestingSwitch(std::string_view name)
{
    for (auto known : kSwitches)
        if (name == known) return true;
    for (auto prefix : kPrefixes)
        if (name.substr(0, prefix.size()) == prefix) return true;
    return false;
}

std::vector<std::string> GateEnvironment(bool releaseInstall, bool testingFlag, char** environment,
    const std::string& ownFolder)
{
    if (!releaseInstall || !environment) return {};
    std::vector<std::string> found;
    std::string otherPreferences;
    for (char** entry = environment; *entry; ++entry) {
        std::string_view text(*entry);
        const auto equals = text.find('=');
        if (equals == std::string_view::npos || !equals) continue;
        const std::string name(text.substr(0, equals));
        if (name == "SUMMIT_PREF_OFF") {
            // Only gate the comparison that moves WebGL back into the web
            // process. Keep independent opt-outs, including webgpu.
            std::string list = "," + std::string(text.substr(equals + 1)) + ",";
            constexpr std::string_view item = ",UseGPUProcessForWebGL,";
            size_t position = list.find(item);
            if (position == std::string::npos) continue;
            do {
                list.erase(position, item.size() - 1);
                position = list.find(item, position);
            } while (position != std::string::npos);
            if (list.size() > 2) otherPreferences = list.substr(1, list.size() - 2);
        } else if (!IsTestingSwitch(name)) continue;
        // The engine's own helpers beside the binary are no other binaries.
        if (name == "WEBKIT_EXEC_PATH" && Inside(std::string(text.substr(equals + 1)), ownFolder)) continue;
        found.push_back(name);
    }
    if (testingFlag) {
        gActive = found;
        return found;
    }
    // unsetenv changes environ: collected first.
    for (const auto& name : found) unsetenv(name.c_str());
    if (!otherPreferences.empty()) setenv("SUMMIT_PREF_OFF", otherPreferences.c_str(), 1);
    gIgnored = found;
    return {};
}

bool PageScriptEnabled(std::string_view name)
{
    const char* value = getenv("SUMMIT_PAGE_SCRIPTS");
    if (!value) return true;
    std::string_view list(value);
    while (!list.empty()) {
        const auto comma = list.find(',');
        if (list.substr(0, comma) == name) return true;
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
    }
    return false;
}

const std::vector<std::string>& ActiveSwitches() { return gActive; }
const std::vector<std::string>& IgnoredSwitches() { return gIgnored; }

} // namespace summit::testing
