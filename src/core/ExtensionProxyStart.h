#pragma once
// An extension's proxy from the first request on. The engine keeps the
// value of chrome.proxy.settings with the extension's state, but knows it only
// once the extension runs, and tabs load before that. Until then the saved
// value counts, and it goes on counting when the extension cannot be loaded:
// its proxy is never left out without a word.
#include <nlohmann/json.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace summit::network {

struct SavedExtensionProxy {
    std::string name;
    uint64_t order = 0;       // of the installations: the newest one wins
    bool enabled = false;
    bool inPrivate = false;   // allowed in private windows
    enum class State { Waiting, Running, Failed } state = State::Waiting;
    nlohmann::json value;     // SavedProxyValue(), null for none
};

// The value in an extension's saved state, null when it has none or lacks the
// proxy permission now.
inline nlohmann::json SavedProxyValue(const nlohmann::json& state)
{
    auto object = [](const nlohmann::json& from, const char* key) {
        const auto found = from.is_object() ? from.find(key) : from.end();
        return found != from.end() && found->is_object() ? *found : nlohmann::json();
    };
    if (!object(object(state, "PermissionGrants"), "permissions").contains("proxy")) return {};
    return object(object(state, "ProxySettings"), "value");
}

// The one whose saved value counts now, or none: then what the engine reports
// does (running: the name of the extension whose value that is, "" for none).
// An extension that runs speaks for itself, also when it cleared its value.
inline const SavedExtensionProxy* SavedProxyInForce(const std::vector<SavedExtensionProxy>& extensions, bool privateSession, const std::string& running)
{
    const SavedExtensionProxy* saved = nullptr;
    uint64_t reported = 0;
    for (const auto& extension : extensions) {
        if (!extension.enabled || (privateSession && !extension.inPrivate)) continue;
        if (extension.state == SavedExtensionProxy::State::Running) {
            if (!running.empty() && extension.name == running && extension.order > reported) reported = extension.order;
        } else if (extension.value.is_object() && (!saved || extension.order > saved->order)) saved = &extension;
    }
    return saved && saved->order > reported ? saved : nullptr;
}

} // namespace summit::network
