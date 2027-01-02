// Spaces (#629): the list's editing rules, which tabs a strip shows, and
// the profile and session form.
#include "core/Profile.h"
#include "core/Spaces.h"
#include "core/SpaceSwipe.h"
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace summit;

static unsigned checks = 0;
static void Check(bool value, const char* label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

int main()
{
    // A profile without spaces has one, which every tab is in.
    SpaceMap spaces;
    SpaceContainers containers;
    auto list = OrderedSpaces(spaces, containers);
    Check(list.size() == 1 && list[0].id.empty() && list[0].space.name == kDefaultSpaceName, "default space");
    Check(TabInSpace(list, "", "", false, 0) && TabInSpace(list, "gone", "other", false, 7), "everything in the only space");
    Check(NeighbourSpace(list, "", 1).empty(), "one space: no neighbour");
    Check(!PreferredSpaceTab({}), "empty space needs a new tab");
    Check(PreferredSpaceTab({{7, 0, false}, {2, 0, false}}) == 7, "first when no tab has been selected");
    Check(PreferredSpaceTab({{7, 5, false}, {2, 9, false}, {3, 10, true}}) == 2, "last selected local tab before favourites");
    Check(PreferredSpaceTab({{7, 5, true}, {2, 9, true}}) == 2, "most recent shared tab as fallback");
    SpaceMap palette;
    for (unsigned i = 0; i < 9; ++i) {
        auto color = UnusedSpaceColor(palette);
        Check(ValidSpaceColor(color) && !palette.contains(color), "a different colour on creation");
        palette[color].color = color;
    }
    Check(UnusedSpaceColor(palette).empty(), "no tint when all colours are in use");

    // The first space added makes Home real first, so open tabs stay in it.
    std::string home;
    const auto work = AddSpace(spaces, "  Work\n", "blue", "", &home);
    Check(!work.empty() && home == kDefaultSpaceID && spaces.size() == 2, "first space adds Home");
    Check(spaces.at(work).name == "Work" && spaces.at(work).color == "blue", "name trimmed, colour kept");
    const auto play = AddSpace(spaces, "Play", "magenta", "🎮");
    Check(spaces.at(play).color.empty() && spaces.at(play).icon == "🎮", "unknown colour dropped, emoji icon kept");
    Check(AddSpace(spaces, "   ", "", "").empty(), "empty name refused");
    list = OrderedSpaces(spaces, containers);
    Check(list.size() == 3 && list[0].id == home && list[1].id == work && list[2].id == play, "order of adding");

    // Tabs: "" and unknown spaces are the first space's.
    Check(TabInSpace(list, home, "", false, 0) && !TabInSpace(list, work, "", false, 0), "empty space is Home");
    Check(TabInSpace(list, "", "removed", false, 0), "unknown space is the first");
    Check(TabInSpace(list, work, work, false, 0) && !TabInSpace(list, play, work, false, 0), "a tab shows in its space alone");

    Check(HasSpace(list, home) && HasSpace(list, play) && !HasSpace(list, "") && !HasSpace(list, "removed")
        && !HasSpace(OrderedSpaces({}, {}), ""), "which ids name a space");

    // Pinned tabs: in every space while no space has their container, else
    // in the spaces with it.
    Check(TabInSpace(list, play, work, true, 0) && TabInSpace(list, work, "", true, 5), "pins everywhere without containers");
    containers[work] = 5;
    list = OrderedSpaces(spaces, containers);
    Check(TabInSpace(list, work, "", true, 5) && !TabInSpace(list, play, "", true, 5), "a pin of Work's container in Work only");
    Check(TabInSpace(list, play, "", true, 0) && !TabInSpace(list, work, "", true, 0), "a pin without container where spaces have none");
    Check(TabInSpace(list, work, "", true, 9) && TabInSpace(list, play, "", true, 9), "a pin of another container everywhere");

    // Switching wraps around.
    Check(NeighbourSpace(list, home, 1) == work && NeighbourSpace(list, play, 1) == home, "next wraps");
    Check(NeighbourSpace(list, home, -1) == play && NeighbourSpace(list, "", -1) == play, "previous wraps");

    // Editing.
    Check(RenameSpace(spaces, work, "Office") && spaces.at(work).name == "Office", "rename");
    Check(!RenameSpace(spaces, work, "") && !RenameSpace(spaces, "nope", "X"), "rename refused");
    Check(SetSpaceColor(spaces, work, "red") && !SetSpaceColor(spaces, work, "chartreuse") && SetSpaceColor(spaces, work, ""), "recolour");
    Check(SetSpaceIcon(spaces, work, "W") && SpaceMark(spaces.at(work)) == "W", "icon");
    Check(SpaceMark(spaces.at(home)) == "H" && SpaceMark(Space { "élan" }) == "é" && SpaceMark(Space { "zed" }) == "Z", "marks");
    Check(MoveSpace(spaces, play, -1), "move earlier");
    list = OrderedSpaces(spaces, containers);
    Check(list[1].id == play && list[2].id == work, "reordered");
    Check(!MoveSpace(spaces, home, -1) && !MoveSpace(spaces, work, 1), "no move past the ends");
    const auto deleted = ResolveSpace(list, play);
    containers[play] = 7;
    Check(RemoveSpace(spaces, containers, play) && RestoreSpace(spaces, containers, { play, deleted.space, 7 })
        && OrderedSpaces(spaces, containers)[1].id == play && spaces[play] == deleted.space && containers[play] == 7, "a deletion undone");
    Check(!RestoreSpace(spaces, containers, deleted), "not twice");
    containers.erase(play);
    Check(RemoveSpace(spaces, containers, work) && !containers.contains(work) && spaces.size() == 2, "delete forgets its container");
    list = OrderedSpaces(spaces, containers);
    Check(TabInSpace(list, home, work, false, 0), "a deleted space's tabs go to the first");
    Check(RemoveSpace(spaces, containers, play) && !RemoveSpace(spaces, containers, home) && spaces.size() == 1, "never the last space");
    for (int i = 0; i < 40; ++i) AddSpace(spaces, "S" + std::to_string(i), "", "");
    Check(spaces.size() == kMaxSpaces, "at most kMaxSpaces");

    // What a tab names once the list has changed.
    {
        SpaceMap map;
        Check(SpaceAfterChange(OrderedSpaces(map, {}), "").empty() && SpaceAfterChange(OrderedSpaces(map, {}), "gone").empty(),
            "without spaces: none");
        const auto added = AddSpace(map, "Added", "", "");
        // Home is a real space now, and need not stay the first.
        Check(MoveSpace(map, added, -1) && OrderedSpaces(map, {})[0].id == added, "Home is second");
        Check(SpaceAfterChange(OrderedSpaces(map, {}), "") == kDefaultSpaceID, "tabs from before are Home's, wherever it is");
        Check(SpaceAfterChange(OrderedSpaces(map, {}), added) == added, "a space that is there stays");
        Check(SpaceAfterChange(OrderedSpaces(map, {}), "gone") == added, "a deleted space's tabs go to the first");
        Check(RemoveSpace(map, containers, kDefaultSpaceID) && SpaceAfterChange(OrderedSpaces(map, {}), "") == added
            && SpaceAfterChange(OrderedSpaces(map, {}), kDefaultSpaceID) == added, "without Home: the first");
    }

    // The profile keeps the list, the containers and Compact Mode; a
    // window keeps its tabs' spaces, its space and its modes.
    Profile profile;
    std::string first;
    const auto office = AddSpace(profile.spaces, "Office", "cyan", "", &first);
    profile.spaceContainers[office] = 4;
    profile.spaceContainers["gone"] = 2;
    profile.spaceContainerSources = {{first, office}, {office, ""}, {"gone", office}};
    const auto targets = NewTabContainers(profile.spaces, profile.spaceContainers, profile.spaceContainerSources);
    Check(targets == SpaceContainers{{first, 4}}, "choose another store while its own space opts out");
    Check(NewTabContainers(profile.spaces, {{first, 1}, {office, 4}}, {{first, office}, {office, first}})
        == SpaceContainers{{first, 4}, {office, 1}}, "choices are direct, never chained");
    Check(NewTabContainers(profile.spaces, profile.spaceContainers, {{first, "gone"}})
        == SpaceContainers{{office, 4}}, "removed stores cannot receive new tabs");
    profile.compactMode = true;
    WindowSession window;
    window.tabs = { { "https://a.test/", "A" }, { "https://b.test/", "B" } };
    window.tabSpaces = { "", office };
    window.space = office;
    window.focus = true;
    profile.windows.push_back(window);
    WebApp app { "app1", "App", "https://app.test/", "https://app.test/", "" };
    app.focusMode = true;
    profile.webApps.push_back(app);
    auto json = nlohmann::json::parse(profile.Serialize());
    json["spaces"]["BAD id!"] = { { "name", "x" } };
    std::string error;
    auto read = Profile::FromJSON(json, error);
    Check(error.empty(), "profile reads");
    Check(read.spaces == profile.spaces && read.spaceContainers.size() == 1 && read.spaceContainers.at(office) == 4, "spaces kept, bad ids dropped");
    Check(read.spaceContainerSources == SpaceContainerSources{{first, office}, {office, ""}}, "local container choices kept");
    auto damaged = json;
    damaged["spaceContainerSources"] = {{first, 23}, {office, "gone"}};
    Check(Profile::FromJSON(damaged, error).spaceContainerSources.empty(), "invalid container choices ignored");
    Check(read.compactMode, "compact mode kept");
    Check(read.windows.size() == 1 && read.windows[0].tabSpaces == window.tabSpaces && read.windows[0].space == office, "session spaces kept");
    Check(read.windows[0].focus && !read.windows[0].compact, "session modes kept");
    Check(read.webApps.size() == 1 && read.webApps[0].focusMode, "web app focus mode kept");

    // What a newer Summit saved stays in the file when this one saves it.
    {
        auto newer = nlohmann::json::parse(profile.Serialize());
        newer["fromTheFuture"] = { { "colors", { "#102030" } }, { "on", true } };
        newer["alsoNew"] = 7;
        auto older = Profile::FromJSON(newer, error);
        Check(error.empty() && older.homeURL == profile.homeURL, "a profile with unknown names reads");
        older.homeURL = "https://home.test/";
        const auto saved = nlohmann::json::parse(older.Serialize());
        Check(saved.at("fromTheFuture") == newer.at("fromTheFuture") && saved.at("alsoNew") == 7, "unknown names are kept");
        Check(saved.at("homeURL") == "https://home.test/" && saved.at("spaces") == newer.at("spaces"), "known names are this version's");
        Check(nlohmann::json::parse(profile.Serialize()).size() + 2 == saved.size(), "nothing else is added");
        Check(profile.newerSettings.empty() && read.newerSettings.empty(), "own names are not taken for a newer version's");
        newer["fromTheFuture"] = std::string(Profile::kMaxNewerSettings, 'x');
        Check(Profile::FromJSON(newer, error).newerSettings.empty() && error.empty(), "too much of it is left out");
    }

    // The sideways swipe over the sidebar: one space per swipe, not from a
    // scroll up or down.
    {
        SpaceSwipe swipe;
        Check(!swipe.Moved(20, 1, true, 1000) && swipe.Sideways() && swipe.Moved(25, 1, true, 1010) == 1, "a swipe right");
        Check(!swipe.Moved(80, 0, true, 1020) && !swipe.Moved(80, 0, true, 1200) && swipe.Sideways(), "one space per swipe");
        swipe.Ended();
        Check(swipe.Moved(-45, 0, true, 1210) == -1, "a swipe left after the fingers left");
        Check(swipe.Moved(-45, 0, true, 1600) == -1, "a pause ends a swipe");
        swipe.Ended();
        Check(!swipe.Moved(2, 20, true, 1700) && !swipe.Moved(90, 0, true, 1710) && !swipe.Sideways() , "a scroll down stays one");
        swipe.Ended();
        Check(!swipe.Moved(0, 1, false, 3000) && swipe.Moved(1, 0, false, 3010) == 1, "a tilted wheel's notch");
        Check(!swipe.Moved(1, 0, false, 3100) && swipe.Moved(1, 0, false, 3600) == 1, "a held tilt pauses");
        Check(!swipe.Moved(0.5, 0, false, 5000) && swipe.Moved(0.5, 0, false, 5010) == 1, "smooth wheels' fractions");
        Check(!swipe.Moved(60, 0, true, 5020), "a swipe whose first event looked like a wheel's");
    }

    std::cout << checks << " spaces checks passed\n";
    return 0;
}
