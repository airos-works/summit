// The keys of extensions' commands (#952, Preferences › Shortcuts): what
// Summit itself uses, and new keys for a command, kept by the engine with the
// extension. See core/ExtensionShortcut.h.
#include "Extensions.h"

#include "Browser.h"
#include "core/Commands.h"
#include "core/Shortcuts.h"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cstring>

namespace summit::desktop {

namespace {

using Keys = summit::ExtensionShortcutKeys;

// Summit's own shortcuts that no command of the registry has, in both
// interfaces (gnome/main.cpp, kde/BrowserWindow.cpp buildMenus): Ctrl is
// Command, Alt Control.
bool FixedShortcut(const Keys& keys)
{
    const unsigned command = Keys::Command, shift = Keys::Command | Keys::Shift, alt = Keys::Control;
    struct Use {
        unsigned modifiers;
        const char* keys;
    };
    // Letters, digits and , . in each modifier set.
    static const Use uses[] = {
        { command, "tnwqrldfgpshu0123456789,=-" },
        { shift, "nprtoyagid" },
        { command | alt, "dr" },
        { alt, "d123456789" },
    };
    for (const auto& use : uses)
        if (keys.modifiers == use.modifiers && keys.key < 0x100 && strchr(use.keys, static_cast<int>(keys.key)))
            return true;
    // Tabs, history and the rest with special keys.
    if ((keys.modifiers == command || keys.modifiers == shift) && (keys.key == Keys::PageUp || keys.key == Keys::PageDown))
        return true;
    return (keys.modifiers == alt && (keys.key == Keys::Left || keys.key == Keys::Right || keys.key == Keys::Home))
        || (keys.modifiers == shift && keys.key == Keys::Delete);
}

// The keys as core/Shortcuts writes them ("Mod+Shift+K"); "" without Ctrl.
std::string RegistryKeys(const Keys& keys)
{
    if (!(keys.modifiers & Keys::Command))
        return { };
    auto name = summit::ExtensionShortcutText(keys);
    name = name.substr(name.rfind('+') + 1);
    if (name == "Comma")
        name = ",";
    else if (name == "Period")
        name = ".";
    summit::shortcuts::Keys own;
    own.shift = keys.modifiers & Keys::Shift;
    own.option = keys.modifiers & Keys::Control;
    own.key = name;
    return summit::shortcuts::Normalize(summit::shortcuts::Format(own));
}

} // namespace

std::string Extensions::keysUsedBy(const Keys& keys) const
{
    // The person's own keys for Summit's commands count (#642).
    if (const auto registry = RegistryKeys(keys); !registry.empty()) {
        const auto& settings = fBrowser.profile().shortcuts;
        if (const auto* command = summit::commands::Find(summit::shortcuts::CommandWith(settings, registry)))
            return std::string(command->label);
        if (const auto kept = summit::shortcuts::Protected(registry); !kept.empty())
            return std::string(kept);
    }
    return FixedShortcut(keys) ? "one of its own commands" : std::string();
}

std::string Extensions::keysLabel(const Keys& keys) { return summit::ExtensionShortcutText(keys); }

bool Extensions::canSetCommandKeys()
{
    if (!fReady)
        return false;
    // Of no extension: it changes nothing. An older engine does not know the
    // request, and says so at once.
    static const bool can = [this] {
        const uint64_t id = fNextRequest;
        const auto answer = call({ { "op", "setCommandShortcut" }, { "extension", "" }, { "command", "" } }, [](const nlohmann::json&) { });
        const bool known = !answer.contains("error");
        if (!known)
            fReplies.erase(id);
        return known;
    }();
    return can;
}

void Extensions::setCommandKeys(const std::string& extension, const std::string& command, const std::optional<std::string>& shortcut,
    std::function<void(const std::string& error)> done)
{
    if (!fReady)
        return done("The extensions have not started yet.");
    if (!canSetCommandKeys())
        return done("This version of the engine cannot change them.");
    nlohmann::json request { { "op", "setCommandShortcut" }, { "extension", extension }, { "command", command } };
    if (shortcut)
        request["shortcut"] = *shortcut;
    std::weak_ptr<bool> alive = fAlive;
    call(std::move(request), [this, alive, done = std::move(done)](const nlohmann::json& reply) {
        if (auto held = alive.lock(); !held || !*held)
            return;
        const int failed = reply.value("error", 0);
        auto why = reply.value("description", std::string());
        if (failed && why.empty())
            why = "error " + std::to_string(failed);
        refreshCommands([done, error = failed ? "The keys could not be changed: " + why : std::string()] { done(error); });
    });
}

} // namespace summit::desktop
