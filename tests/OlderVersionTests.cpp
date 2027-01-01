// A profile of this version that the one before it opened and saved: new
// settings come back. What that version does to the file is done by hand
// here: top-level names that it doesn't know stay, and inside a name that it
// knows it writes only what it has itself.
#include "core/Commands.h"
#include "core/Profile.h"
#include "core/Shortcuts.h"
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace summit;
using Json = nlohmann::json;

static unsigned checks = 0;
static void Check(bool value, const char* label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

static Json Older(const Profile& profile)
{
    auto file = Json::parse(profile.Serialize());
    const auto drop = [](Json& list, bool byCommand) {
        for (auto it = list.begin(); it != list.end();)
            it = commands::AddedIn2027(byCommand ? it.key() : it->get<std::string>()) ? list.erase(it) : std::next(it);
    };
    drop(file["shortcuts"]["keys"], true);
    drop(file["shortcuts"]["policies"], true);
    for (const char* part : { "strokes", "buttons" })
        if (file["mouse"].contains(part)) drop(file["mouse"][part], false);
    return file;
}

static Profile Read(const Json& file)
{
    std::string error;
    auto profile = Profile::FromJSON(file, error);
    Check(error.empty(), "the file reads");
    return profile;
}

int main()
{
    Profile profile;
    std::string home;
    const auto work = AddSpace(profile.spaces, "Work", "blue", "", &home);
    profile.spaceLocks.spaces = { work };
    profile.spaceLocks.minutes = 30;
    profile.spaceLocks.withScreen = false;
    profile.sidebarSide = "right";
    profile.smallWindowHours = 12;
    profile.tabPreferences.SetNewTabPlace(Profile::TabPreferences::Place::Top);
    profile.tabPreferences.newTabsInGroup = true;
    Check(shortcuts::Assign(profile.shortcuts, "pin-tab", "Mod+Shift+1").ok && shortcuts::Assign(profile.shortcuts, "find", "Mod+G").ok, "keys");
    shortcuts::SetPolicy(profile.shortcuts, "pin-tab", shortcuts::Policy::Browser);
    profile.mouse.strokes["RL"] = "unload-tab";
    profile.mouse.strokes["L"] = "close-tab";
    profile.mouse.buttons["6"] = "pane-left";

    auto back = Read(Older(profile));
    Check(back.spaceLocks.spaces == profile.spaceLocks.spaces && back.spaceLocks.minutes == 30 && !back.spaceLocks.withScreen, "space locks");
    Check(back.sidebarSide == "right" && back.smallWindowHours == 12, "sidebar and small windows");
    Check(back.tabPreferences == profile.tabPreferences, "new tabs");
    Check(back.shortcuts == profile.shortcuts && back.mouse == profile.mouse, "keys, gestures and buttons for new commands");

    // What was changed there wins.
    auto file = Older(profile);
    file["tabPreferences"]["newTabsNextToCurrent"] = true;
    file["mouse"]["buttons"]["6"] = "find";
    file["shortcuts"]["keys"]["reload"] = "Mod+Shift+1";
    back = Read(file);
    Check(back.tabPreferences.NewTabPlace() == Profile::TabPreferences::Place::Next, "next to the current tab, chosen there");
    Check(back.mouse.buttons.at("6") == "find" && back.mouse.strokes.at("RL") == "unload-tab", "a button used for something else there");
    Check(shortcuts::ShortcutFor(back.shortcuts, "reload").empty() != shortcuts::ShortcutFor(back.shortcuts, "pin-tab").empty(), "the same keys there: one command has them");

    // Without anything new nothing is added but the names.
    Check(Json::parse(Profile().Serialize()).at("addedCommands").empty(), "no commands apart");
    Check(Read({ { "version", 1 }, { "sidebarSide", "top" }, { "smallWindowHours", 7 }, { "spaceLocks", 5 }, { "addedCommands", { { "keys", 7 } } },
        { "windows", Json::array() }, { "bookmarks", Json::array() }, { "history", Json::array() } }).sidebarSide == "left", "unusable values");
    std::cout << checks << " checks passed\n";
    return 0;
}
