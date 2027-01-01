#pragma once
// The address field as a command palette (#631): browser commands,
// Preferences sections (settings search), the calculator and "*.new" quick
// create, as rows under the address field. The registry is shared by every
// front end, which maps each command's id to its own menu command and shows
// its live shortcut; a shortcut editor can key on the same ids.
// docs/browser-ui.md, "Commands in the address field".
#include "Profile.h"
#include "Suggest.h"
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::commands {
// What a command needs from the window it runs in.
enum Needs : uint32_t {
    kPage = 1,        // a web page in the selected tab
    kOrdinary = 2,    // an ordinary window: not private, not Tor
    kTor = 4,         // a Tor window
    kNotTor = 8,      // not a Tor window
};

struct Command {
    // Stable: front ends and saved picks (and a shortcut editor) key on it.
    // Preferences sections are "settings:<section>" (air/OS's section ids),
    // single settings "setting:<id>" (core/SettingsIndex's ids).
    std::string_view id;
    std::string_view label;
    // Other words for it, comma-separated: "pip, floating video".
    std::string_view synonyms;
    // The default shortcut, "Mod" being Command on air/OS and Ctrl on Linux
    // ("Mod+Shift+P"); empty for none. Front ends show their live one.
    std::string_view shortcut;
    uint32_t needs = 0;
};

// Every command, browser commands first, then Preferences sections and some
// single settings.
const std::vector<Command>& All();
// The other settings of core/SettingsIndex, each a row that goes to it (#952).
// Suggest and Find know them; they are no commands for keys and gestures.
const std::vector<Command>& Settings();
const Command* Find(std::string_view id);
// A command that Summit before January 2027 doesn't know. That version leaves
// out keys, gestures and buttons for it, so the profile has them apart as well.
bool AddedIn2027(std::string_view id);
inline bool IsSettings(const Command& command) { return command.id.starts_with("settings:"); }
// A row that goes to one setting in Preferences (#740): a front end offers
// those its Preferences show (SettingsIndex's Setting::platforms).
inline bool IsSetting(const Command& command) { return command.id.starts_with("setting:"); }
// Either: a row that opens Preferences.
inline bool OpensPreferences(const Command& command) { return IsSettings(command) || IsSetting(command); }
// "setting:pop-ups-tabs" -> "pop-ups-tabs".
inline std::string_view SettingID(const Command& command) { return IsSetting(command) ? command.id.substr(8) : std::string_view(); }
// "settings:privacy" -> "privacy".
inline std::string_view Section(const Command& command) { return IsSettings(command) ? command.id.substr(9) : std::string_view(); }

struct Where {
    bool page = true;
    bool privateWindow = false;
    bool tor = false;
};
bool Available(const Command&, const Where&);

// A VS Code-style fuzzy score of what was typed against a name, both without
// case (as Zen's): 1e6 for the whole name, 1e5 for its start, 5e4 for a
// word's start; otherwise 10 per character found in order, 15 more at a
// word's start, 20 times the run for consecutive ones, minus up to 10 per
// gap; 0 when a character is missing.
double Score(std::string_view typed, std::string_view name);

// Learning (#631): a pick is recorded per command and typed text (lower
// case, at most 24 UTF-8 bytes), and weighs less with a 30-day half-life.
using Picks = std::map<std::string, std::map<std::string, Profile::CommandPick>>;
void RecordPick(Picks&, std::string_view typed, std::string_view id, int64_t now);
double PickWeight(const Picks&, std::string_view typed, std::string_view id, int64_t now);

// A "*.new" site that makes a new document ("new doc" -> doc.new).
struct QuickCreate {
    std::string_view label, url, aliases;
};
const std::vector<QuickCreate>& QuickCreates();

// The rows for typed text, best first: the calculator's result (url is the
// result, title "= 14"), then quick create (url: the site) and commands
// (Suggestion::command: the id; title its label, label its shortcut as the
// front end gives it), at most `limit` of the latter two. `supported` says
// whether the front end has a command; `shortcut` gives its live shortcut.
// Settings (SettingsIndex) come behind commands that match as well, three at
// most; `supported` says which ones the front end has, without it none come.
// Related prefixes can change the order. Only a recent exact choice for a
// query that fits in the saved key can be `preferred` and run on Enter.
std::vector<Suggestion> Suggest(std::string_view typed, const Where&, const Picks&, int64_t now, size_t limit,
    const std::function<bool(std::string_view id)>& supported,
    const std::function<std::string(std::string_view id)>& shortcut = {});
}
