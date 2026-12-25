// The settings are found under "settings" and "preferences", whichever of the
// two a front end calls them (core/Wording.h; built once for each).
#include "core/Commands.h"
#include "core/SettingsIndex.h"
#include <iostream>

using namespace summit;

static int failures = 0;
static void Expect(bool right, const std::string& what)
{
    if (right) return;
    ++failures;
    std::cerr << "FAIL " << what << "\n";
}

int main()
{
    const auto* command = commands::Find("preferences");
    Expect(command && command->label == SUMMIT_SETTINGS, "the command has the front end's word");
    for (const std::string typed : { "settings", "preferences", "Settings", "Preferences", "setti", "prefer" }) {
        const auto rows = commands::Suggest(typed, {}, {}, 0, 5, [](std::string_view) { return true; });
        Expect(!rows.empty() && rows.front().command == "preferences", "the address field, \"" + typed + "\": " + (rows.empty() ? "nothing" : rows.front().command));
        for (const auto platform : { settings::kAirOS, settings::kGNOME, settings::kKDE, settings::kWindows })
            Expect(!settings::Search(typed, platform).empty(), "the search in the settings, \"" + typed + "\", platform " + std::to_string(platform));
    }
    if (failures) std::cerr << failures << " failed\n";
    return failures ? 1 : 0;
}
