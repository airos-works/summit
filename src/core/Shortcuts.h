#pragma once
// Keyboard shortcuts the user sets (#642): Preferences › Shortcuts changes
// the keys of the commands in the registry (Commands.h), and says for each
// whether a page that uses the same keys may have them. Every front end
// applies the profile's choices to its own menus or accelerators; the rules
// (what a shortcut is, conflicts, protected keys, "press again") are here.
// docs/browser-ui.md, "Keyboard shortcuts".
#include "Commands.h"
#include "Profile.h"
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::shortcuts {
// When a page uses a command's keys (its scripts call preventDefault):
// Browser: the page never gets them. Page: the page's use wins (Summit's
// command runs only when the page leaves the keys alone). Ask: the page
// has them, and Summit says "Press ⌘L again to Focus Address": a second
// press within kPressAgainMs runs Summit's command.
enum class Policy { Browser, Page, Ask };
std::string_view PolicyName(Policy);
std::optional<Policy> ParsePolicy(std::string_view);
constexpr int64_t kPressAgainMs = 3000;

// Keys as the registry writes them: "Mod+Shift+Option+Ctrl+K" (Mod is
// Command on air/OS and Ctrl on Linux; Ctrl is air/OS's Control key). The
// key is an upper-case letter, a digit, punctuation ("+", "-", ",", "."),
// or a name: Tab, Space, Up, Down, Left, Right, Home, End, PageUp,
// PageDown, Delete, F1 to F12.
struct Keys {
    bool shift = false, option = false, control = false;
    std::string key;
    bool operator==(const Keys&) const = default;
};
// Mod is required; nullopt for anything else.
std::optional<Keys> Parse(std::string_view);
std::string Format(const Keys&);
// The text in its one spelling, or "" when it is no valid shortcut.
std::string Normalize(std::string_view);

// The commands the editor lists: browser commands (not Preferences sections).
std::vector<const commands::Command*> Editable();
bool IsEditable(std::string_view id);

// The front end's own keys where they differ from the registry's (air/OS's
// Copy Address is Mod+Option+C): the defaults for what follows. Once, at
// start; the registry's are used for the others.
void SetFrontEndDefaults(std::map<std::string, std::string>);
std::string DefaultShortcut(std::string_view id);
// The command's keys now: the user's, else the default ("" for none, also
// when the user gave the default's keys to another command).
std::string ShortcutFor(const Profile::ShortcutSettings&, std::string_view id);
bool Customized(const Profile::ShortcutSettings&, std::string_view id);
Policy DefaultPolicy(std::string_view id);
Policy PolicyFor(const Profile::ShortcutSettings&, std::string_view id);
// The editable command that has these keys now ("" for none), but except.
std::string CommandWith(const Profile::ShortcutSettings&, std::string_view shortcut, std::string_view except = {});
// The same for the keys of an extension's command: Summit's keys win over
// those. A command that only Tor windows have does not count with its default
// keys: no extension runs there.
std::string CommandKeptFromExtensions(const Profile::ShortcutSettings&, std::string_view shortcut);
// What the system keeps these keys for ("Copy"), or "".
std::string_view Protected(std::string_view shortcut);
// Keys that the front end's system uses itself (air/OS's screen reader), and
// for what: refused when somebody chooses them, but a choice made before
// stays as it is. Once, at start.
void SetFrontEndKept(std::map<std::string, std::string>);
// Protected's answer, or what the front end's system keeps the keys for.
std::string KeptFor(std::string_view shortcut);

struct Assignment {
    bool ok = false;
    // Why not: "⌘C is kept for Copy." (with the front end's key names).
    std::string error;
    // The command that had the keys and has none now.
    std::string takenFrom;
};
// Gives id the keys (empty: none). Protected keys are refused; a command
// that had them loses them (its keys become none). Extensions' commands
// are the caller's: Summit's keys win over theirs (ExtensionShortcuts).
Assignment Assign(Profile::ShortcutSettings&, std::string_view id, std::string_view shortcut);
// "Saving removes it from New Window." for the editor before it saves.
std::string ConflictText(const Profile::ShortcutSettings&, std::string_view id, std::string_view shortcut);
void Reset(Profile::ShortcutSettings&, std::string_view id);
void SetPolicy(Profile::ShortcutSettings&, std::string_view id, Policy);
// Every command's keys back to the registry's and every policy to its
// default.
void ResetAll(Profile::ShortcutSettings&);
// "Use Arc's shortcuts" (#1373): the keys of Arc for the commands that are
// here. Nothing is changed: show `changes` (also the commands that lose their
// keys) and `left`, and take over `settings` when the person agrees. Reset All
// goes back. offered: whether this front end has the command.
struct PresetPlan {
    struct Change {
        std::string id, from, to; // keys, "" for none
    };
    struct Left {
        std::string id, keys, why; // as Arc writes them: "Ctrl+1"; a sentence
    };
    std::vector<Change> changes;
    std::vector<Left> left;
    Profile::ShortcutSettings settings;
};
PresetPlan PlanArcPreset(const Profile::ShortcutSettings&, const std::function<bool(std::string_view id)>& offered);
// What survives a load: editable ids, valid keys, known policies.
void Sanitize(Profile::ShortcutSettings&);

// "Press again" (Zen's "use both"): the page used the keys of a command
// whose policy is Ask; the next press of the same keys within kPressAgainMs
// runs Summit's command and the page does not get it.
class PressAgain {
public:
    void PageUsed(std::string_view id, std::string_view shortcut, int64_t nowMs);
    // The command to run for a press of shortcut now ("" when it goes to
    // the page as usual); a hit is used up.
    std::string Take(std::string_view shortcut, int64_t nowMs);
    void Clear() { fId.clear(); }
private:
    std::string fId, fShortcut;
    int64_t fAt = 0;
};
// "Press ⌘L again to Focus Address" from the front end's label for the
// keys and the command's label.
std::string PressAgainText(std::string_view keysLabel, std::string_view commandLabel);
}
