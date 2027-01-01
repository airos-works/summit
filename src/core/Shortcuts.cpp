#include "Shortcuts.h"
#include <algorithm>
#include <array>
#include <mutex>

namespace summit::shortcuts {
namespace {
#if defined(__HAIKU__)
#define SUMMIT_SELECT_ALL "Select all"
#define SUMMIT_SWITCHING_TABS "Switching tabs"
#else
#define SUMMIT_SELECT_ALL "Select All"
#define SUMMIT_SWITCHING_TABS "Switching Tabs"
#endif

constexpr std::array kNamedKeys { "Tab", "Space", "Up", "Down", "Left", "Right", "Home", "End", "PageUp", "PageDown",
    "Delete", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12" };

// The keys the system keeps (Helium protects the same few): the editor
// refuses them for a command.
struct Kept {
    std::string_view keys, what;
};
constexpr std::array kKept {
    Kept { "Mod+C", "Copy" }, Kept { "Mod+X", "Cut" }, Kept { "Mod+V", "Paste" }, Kept { "Mod+Q", "Quit" },
    Kept { "Mod+A", SUMMIT_SELECT_ALL }, Kept { "Mod+Z", "Undo" }, Kept { "Mod+Shift+Z", "Redo" },
    Kept { "Mod+Tab", SUMMIT_SWITCHING_TABS }, Kept { "Mod+Shift+Tab", SUMMIT_SWITCHING_TABS },
};

// Zen's defaults (CONFLICT_DEFAULT_BY_ID), as far as Summit's keys went to
// the page before #642: what Summit always kept (new and closed tabs and
// windows, #465) stays Summit's; what sites commonly give a meaning of
// their own (find, reload, zoom, save, print) is the page's; everything
// else asks with "press again".
constexpr std::array kBrowserFirst { "new-tab", "new-window", "new-private-window", "new-tor-window", "close-tab",
    "reopen-closed-tab" };
constexpr std::array kPageFirst { "find", "reload", "zoom-in", "zoom-out", "actual-size", "save-page", "print" };

std::string Upper(std::string_view text)
{
    std::string upper(text);
    for (char& c : upper)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return upper;
}

bool Same(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    return Upper(a) == Upper(b);
}
}

std::string_view PolicyName(Policy policy)
{
    switch (policy) {
    case Policy::Browser: return "browser";
    case Policy::Page: return "page";
    case Policy::Ask: return "ask";
    }
    return "ask";
}

std::optional<Policy> ParsePolicy(std::string_view name)
{
    if (name == "browser") return Policy::Browser;
    if (name == "page") return Policy::Page;
    if (name == "ask") return Policy::Ask;
    return std::nullopt;
}

std::optional<Keys> Parse(std::string_view text)
{
    if (text.empty()) return std::nullopt;
    // "Mod++": the last part is the key, which may be "+" itself.
    std::string_view key;
    std::string_view mods;
    if (text.size() >= 2 && text.ends_with("++")) {
        key = "+";
        mods = text.substr(0, text.size() - 2);
    } else {
        const size_t plus = text.rfind('+');
        if (plus == std::string_view::npos) return std::nullopt;
        key = text.substr(plus + 1);
        mods = text.substr(0, plus);
    }
    if (key.empty()) return std::nullopt;
    Keys keys;
    bool mod = false;
    while (!mods.empty()) {
        const size_t plus = mods.find('+');
        const std::string_view part = mods.substr(0, plus);
        if (Same(part, "Mod")) mod = true;
        else if (Same(part, "Shift")) keys.shift = true;
        else if (Same(part, "Option") || Same(part, "Alt")) keys.option = true;
        else if (Same(part, "Ctrl") || Same(part, "Control")) keys.control = true;
        else return std::nullopt;
        mods = plus == std::string_view::npos ? std::string_view() : mods.substr(plus + 1);
    }
    if (!mod) return std::nullopt;
    if (key.size() == 1) {
        const char c = key[0];
        if (c <= ' ' || c > '~') return std::nullopt;
        keys.key = Upper(key);
        return keys;
    }
    for (const char* name : kNamedKeys)
        if (Same(key, name)) {
            keys.key = name;
            return keys;
        }
    return std::nullopt;
}

std::string Format(const Keys& keys)
{
    std::string text = "Mod+";
    if (keys.shift) text += "Shift+";
    if (keys.option) text += "Option+";
    if (keys.control) text += "Ctrl+";
    return text + keys.key;
}

std::string Normalize(std::string_view text)
{
    const auto keys = Parse(text);
    return keys ? Format(*keys) : std::string();
}

std::vector<const commands::Command*> Editable()
{
    std::vector<const commands::Command*> list;
    for (const auto& command : commands::All())
        if (!commands::IsSettings(command) && !commands::IsSetting(command)) list.push_back(&command);
    return list;
}

bool IsEditable(std::string_view id)
{
    const auto* command = commands::Find(id);
    return command && !commands::IsSettings(*command) && !commands::IsSetting(*command);
}

namespace {
std::mutex gDefaultsLock;
std::map<std::string, std::string>& FrontEndDefaults()
{
    static std::map<std::string, std::string> defaults;
    return defaults;
}
std::map<std::string, std::string>& FrontEndKept()
{
    static std::map<std::string, std::string> kept;
    return kept;
}
}

void SetFrontEndDefaults(std::map<std::string, std::string> defaults)
{
    std::lock_guard lock(gDefaultsLock);
    for (auto& [id, keys] : defaults) keys = Normalize(keys);
    FrontEndDefaults() = std::move(defaults);
}

std::string DefaultShortcut(std::string_view id)
{
    {
        std::lock_guard lock(gDefaultsLock);
        if (auto it = FrontEndDefaults().find(std::string(id)); it != FrontEndDefaults().end()) return it->second;
    }
    const auto* command = commands::Find(id);
    return command ? Normalize(command->shortcut) : std::string();
}

std::string ShortcutFor(const Profile::ShortcutSettings& settings, std::string_view id)
{
    if (auto it = settings.keys.find(std::string(id)); it != settings.keys.end()) return it->second;
    auto keys = DefaultShortcut(id);
    for (const auto& [other, chosen] : settings.keys)
        if (!chosen.empty() && chosen == keys) return {};
    return keys;
}

bool Customized(const Profile::ShortcutSettings& settings, std::string_view id)
{
    return settings.keys.contains(std::string(id));
}

Policy DefaultPolicy(std::string_view id)
{
    if (std::find(kBrowserFirst.begin(), kBrowserFirst.end(), id) != kBrowserFirst.end()) return Policy::Browser;
    if (std::find(kPageFirst.begin(), kPageFirst.end(), id) != kPageFirst.end()) return Policy::Page;
    return Policy::Ask;
}

Policy PolicyFor(const Profile::ShortcutSettings& settings, std::string_view id)
{
    if (auto it = settings.policies.find(std::string(id)); it != settings.policies.end())
        if (auto policy = ParsePolicy(it->second)) return *policy;
    return DefaultPolicy(id);
}

std::string CommandWith(const Profile::ShortcutSettings& settings, std::string_view shortcut, std::string_view except)
{
    const std::string wanted = Normalize(shortcut);
    if (wanted.empty()) return {};
    for (const auto* command : Editable())
        if (command->id != except && ShortcutFor(settings, command->id) == wanted) return std::string(command->id);
    return {};
}

std::string CommandKeptFromExtensions(const Profile::ShortcutSettings& settings, std::string_view shortcut)
{
    const std::string wanted = Normalize(shortcut);
    if (wanted.empty()) return {};
    for (const auto* command : Editable()) {
        if ((command->needs & commands::kTor) && !Customized(settings, command->id)) continue;
        if (ShortcutFor(settings, command->id) == wanted) return std::string(command->id);
    }
    return {};
}

std::string_view Protected(std::string_view shortcut)
{
    const std::string keys = Normalize(shortcut);
    for (const auto& kept : kKept)
        if (keys == kept.keys) return kept.what;
    // Command+1 to 9 select tabs (not menu items, so not in the registry).
    if (keys.size() == 5 && keys.starts_with("Mod+") && keys[4] >= '1' && keys[4] <= '9') return SUMMIT_SWITCHING_TABS;
    return {};
}

void SetFrontEndKept(std::map<std::string, std::string> kept)
{
    std::map<std::string, std::string> normalized;
    for (auto& [keys, what] : kept) normalized[Normalize(keys)] = std::move(what);
    std::lock_guard lock(gDefaultsLock);
    FrontEndKept() = std::move(normalized);
}

std::string KeptFor(std::string_view shortcut)
{
    if (const auto kept = Protected(shortcut); !kept.empty()) return std::string(kept);
    std::lock_guard lock(gDefaultsLock);
    const auto it = FrontEndKept().find(Normalize(shortcut));
    return it == FrontEndKept().end() ? std::string() : it->second;
}

std::string ConflictText(const Profile::ShortcutSettings& settings, std::string_view id, std::string_view shortcut)
{
    const std::string other = CommandWith(settings, shortcut, id);
    if (other.empty()) return {};
    const auto* command = commands::Find(other);
    return "Saving removes it from " + std::string(command ? command->label : std::string_view(other)) + ".";
}

namespace {
void SetKeys(Profile::ShortcutSettings& settings, std::string_view id, const std::string& keys)
{
    if (keys == DefaultShortcut(id)) settings.keys.erase(std::string(id));
    else settings.keys[std::string(id)] = keys;
}
}

Assignment Assign(Profile::ShortcutSettings& settings, std::string_view id, std::string_view shortcut)
{
    Assignment result;
    if (!IsEditable(id)) {
        result.error = "There is no such command.";
        return result;
    }
    const std::string keys = Normalize(shortcut);
    if (!shortcut.empty() && keys.empty()) {
        result.error = "Use the shortcut key with a letter, a digit or another key, and Shift, Option or Control if you like.";
        return result;
    }
    if (const auto kept = KeptFor(keys); !kept.empty()) {
        result.error = "These keys are kept for " + kept + ".";
        return result;
    }
    if (!keys.empty()) {
        result.takenFrom = CommandWith(settings, keys, id);
        if (!result.takenFrom.empty()) SetKeys(settings, result.takenFrom, "");
    }
    SetKeys(settings, id, keys);
    result.ok = true;
    return result;
}

void Reset(Profile::ShortcutSettings& settings, std::string_view id)
{
    settings.keys.erase(std::string(id));
    settings.policies.erase(std::string(id));
    // Its own keys back: a command given them since loses them.
    const std::string keys = DefaultShortcut(id);
    if (const std::string other = CommandWith(settings, keys, id); !other.empty()) SetKeys(settings, other, "");
}

void SetPolicy(Profile::ShortcutSettings& settings, std::string_view id, Policy policy)
{
    if (!IsEditable(id)) return;
    if (policy == DefaultPolicy(id)) settings.policies.erase(std::string(id));
    else settings.policies[std::string(id)] = std::string(PolicyName(policy));
}

void ResetAll(Profile::ShortcutSettings& settings)
{
    settings.keys.clear();
    settings.policies.clear();
}

// Arc's keys on a Mac, its Command being Mod. Those with Control alone are
// Ctrl's where Mod is Ctrl, as in Arc for Windows.
static constexpr std::pair<std::string_view, std::string_view> kArcKeys[] = {
    { "new-tab", "Mod+T" }, { "close-tab", "Mod+W" }, { "reopen-closed-tab", "Mod+Shift+T" }, { "new-window", "Mod+N" }, { "new-private-window", "Mod+Shift+N" },
    { "pin-tab", "Mod+D" }, { "clear-space", "Mod+Shift+K" }, { "previous-tab", "Mod+Option+Up" }, { "next-tab", "Mod+Option+Down" },
    { "previous-space", "Mod+Option+Left" }, { "next-space", "Mod+Option+Right" }, { "compact-mode", "Mod+S" }, { "new-small-window", "Mod+Option+N" },
    { "focus-address", "Mod+L" }, { "copy-address", "Mod+Shift+C" }, { "copy-markdown", "Mod+Shift+Option+C" }, { "find", "Mod+F" }, { "find-replace", "Mod+Option+F" },
    { "jump-to-selection", "Mod+J" }, { "back", "Mod+[" }, { "forward", "Mod+]" }, { "reload", "Mod+R" }, { "capture-area", "Mod+Shift+2" },
    { "save-page", "Mod+Shift+S" }, { "print", "Mod+P" }, { "show-history", "Mod+Y" }, { "downloads", "Mod+Shift+J" }, { "extensions", "Mod+E" },
    { "view-source", "Mod+Option+U" }, { "developer-tools", "Mod+Option+I" }, { "zoom-in", "Mod++" }, { "zoom-out", "Mod+-" }, { "actual-size", "Mod+0" }, { "preferences", "Mod+," },
    { "split-view", "Ctrl+Shift+=" }, { "next-pane", "Ctrl+Shift+]" }, { "previous-pane", "Ctrl+Shift+[" },
    { "space-1", "Ctrl+1" }, { "space-2", "Ctrl+2" }, { "space-3", "Ctrl+3" }, { "space-4", "Ctrl+4" }, { "space-5", "Ctrl+5" }, { "space-6", "Ctrl+6" }, { "space-7", "Ctrl+7" },
    { "space-8", "Ctrl+8" }, { "space-9", "Ctrl+9" },
};

PresetPlan PlanArcPreset(const Profile::ShortcutSettings& settings, const std::function<bool(std::string_view)>& offered)
{
    PresetPlan plan { {}, {}, settings };
    for (const auto& [id, arc] : kArcKeys) {
        if (offered && !offered(id)) continue;
        std::string keys(arc);
#if !defined(__HAIKU__)
        if (keys.starts_with("Ctrl+")) keys.replace(0, 4, "Mod");
#endif
        keys = Normalize(keys);
        if (keys.empty()) plan.left.push_back({ std::string(id), std::string(arc), "Summit’s shortcuts need the Command key." });
        else if (ShortcutFor(plan.settings, id) != keys)
            if (const auto done = Assign(plan.settings, id, keys); !done.ok) plan.left.push_back({ std::string(id), keys, done.error });
    }
    for (const auto* command : Editable()) {
        // What the front end doesn't have isn't there to be told of.
        if (offered && !offered(command->id)) continue;
        auto from = ShortcutFor(settings, command->id), to = ShortcutFor(plan.settings, command->id);
        if (from != to) plan.changes.push_back({ std::string(command->id), std::move(from), std::move(to) });
    }
    return plan;
}

void Sanitize(Profile::ShortcutSettings& settings)
{
    for (auto it = settings.keys.begin(); it != settings.keys.end();) {
        const std::string keys = Normalize(it->second);
        if (!IsEditable(it->first) || (!it->second.empty() && keys.empty()) || !Protected(keys).empty()) {
            it = settings.keys.erase(it);
            continue;
        }
        it->second = keys;
        ++it;
    }
    for (auto it = settings.policies.begin(); it != settings.policies.end();)
        it = !IsEditable(it->first) || !ParsePolicy(it->second) ? settings.policies.erase(it) : std::next(it);
    // Two commands with the same keys: those the user chose win over a default
    // (a newer Summit's may be the same); of two chosen ones (a hand-edited
    // profile) the first keeps them.
    std::vector<std::string> seen;
    const auto chosen = settings.keys;
    for (const bool custom : { true, false }) {
        for (const auto* command : Editable()) {
            if (chosen.contains(std::string(command->id)) != custom) continue;
            const std::string keys = ShortcutFor(settings, command->id);
            if (keys.empty()) continue;
            if (std::find(seen.begin(), seen.end(), keys) != seen.end()) SetKeys(settings, command->id, "");
            else seen.push_back(keys);
        }
    }
}

void PressAgain::PageUsed(std::string_view id, std::string_view shortcut, int64_t nowMs)
{
    fId = id;
    fShortcut = Normalize(shortcut);
    fAt = nowMs;
}

std::string PressAgain::Take(std::string_view shortcut, int64_t nowMs)
{
    if (fId.empty() || Normalize(shortcut) != fShortcut) return {};
    std::string id = std::exchange(fId, std::string());
    return nowMs - fAt <= kPressAgainMs && nowMs >= fAt ? id : std::string();
}

std::string PressAgainText(std::string_view keysLabel, std::string_view commandLabel)
{
    return "Press " + std::string(keysLabel) + " again to " + std::string(commandLabel);
}
}
