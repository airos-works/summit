#pragma once
// Search in Preferences (#727): every single setting of the desktop front
// ends, so typing "adblock", "restore" or "dark" in Preferences lists the
// settings that match and choosing one goes there.
//
// How a front end uses it:
//  1. A search field in Preferences. While it is not empty, show the rows of
//     Search(text, kGNOME) (or its own platform) in place of the sections:
//     the title is setting->label, the second line SectionName(SectionOn(...)).
//     An empty result shows "No settings found".
//  2. Choosing a row opens the page that has SectionOn(*setting, platform)
//     (a "settings:<section>" of core/Commands without its prefix, as the
//     address field's settings rows open it; Linux: preferencesPage()),
//     scrolls the setting's row into view, focuses its control and
//     highlights it for about two seconds.
//  3. Finding the row:
//     - air/OS and Haiku: `id` is the name of the setting's view, so
//       FindView(id) in the section's content finds it.
//     - GNOME, KDE, Windows: name the row's widget by the id where it is
//       made (gtk_widget_set_name, setObjectName, a table of control ids),
//       or find it by its title, RowOn(*setting, platform): the text the
//       platform's own Preferences show, without the ":" or "…" after it.
//     - An id that starts with "sync:" is a row of core/SyncPanel, whose
//       Row::id is the rest ("sync:interval"); the page shows it only while
//       sync is set up. Where a row is not shown, open the section only.
//  4. A setting whose row is hidden just now (no VPN, no web app installed)
//     can be left out with `shown`.
// A new setting gets a line in SettingsIndex.cpp, with the platforms that show
// it; summit_settings_index checks every line against the front ends' sources,
// so a renamed or removed row needs its line changed too.
// Nothing here is saved, and what is typed is not remembered.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::commands { struct Command; }

namespace summit::settings {
enum Platform : uint32_t { kAirOS = 1, kGNOME = 2, kKDE = 4, kWindows = 8 };

struct Setting {
    std::string_view id;         // unique and stable
    std::string_view label;      // what the results show
    std::string_view section;    // a core/Commands "settings:<section>"
    std::string_view synonyms;   // other words for it, comma-separated
    uint32_t platforms = 0;      // which Preferences have it (0: none yet)
    // The title of its row where that is not the label (see RowOn).
    std::string_view airos = {}, gnome = {}, kde = {}, windows = {};
    // The section on Linux, where its page is another one than air/OS's.
    std::string_view linuxSection = {};
};

const std::vector<Setting>& All();
const Setting* Find(std::string_view id);
// The section the platform shows it in, and the title of its row there.
std::string_view SectionOn(const Setting&, Platform);
std::string_view RowOn(const Setting&, Platform);
// How well a row's text in the platform's Preferences ("_Port:", "&Import…")
// is the wanted one (RowOn): 2 the same, without mnemonics and the ":" or "…"
// after it; 1 starts with it; 0 is another row.
int RowMatch(std::string_view text, std::string_view wanted);
// "privacy" -> "Privacy", "data" -> "History and Data".
std::string_view SectionName(std::string_view section);

struct Found {
    const Setting* setting = nullptr;
    double score = 0;
};
// The platform's settings for typed text, best first: by name (label or row
// title), then other words, then all of a section whose name was typed.
// Several words match in any order ("tabs restore").
std::vector<Found> Search(std::string_view typed, Platform, size_t limit = 20,
    const std::function<bool(const Setting&)>& shown = {});

// Below the settings, under "Commands" (#1275): the commands of Preferences ›
// Shortcuts for the same text, by name, then other words. `shown` leaves out
// those the front end has no row for there. Choosing one goes to its row, where
// its keys can be changed; it does not run the command.
struct FoundCommand {
    const commands::Command* command = nullptr;
    double score = 0;
};
std::vector<FoundCommand> SearchCommands(std::string_view typed, size_t limit = 10,
    const std::function<bool(std::string_view id)>& shown = {});
// "2 settings and 1 command found", for screen readers and an empty result.
std::string FoundText(size_t settings, size_t commands);
}
