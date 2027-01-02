#pragma once
// Spaces (#629): named sets of tabs in a window, as Arc's and Zen's. The
// profile keeps the list (shared by every window and synced as one record
// per space); each window shows one space at a time and each tab belongs to
// one. Pinned tabs belong to none: they show in every space with their
// container (docs/spaces.md). No toolkit types, so the rules are tested on
// the host.
#include "SpaceTheme.h"
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace summit {
// What is synced of a space: its name, its icon (an emoji or a short
// text, empty for the name's first letter), its colour (a tab group colour
// name: grey, blue, red, yellow, green, pink, purple, cyan, orange) and its
// place among the spaces.
struct Space {
    std::string name, icon, color;
    int32_t order = 0;
    // Its theme (#1035), whose nearest colour `color` then is. Saved and
    // synced beside the spaces, not in them: an older version writes a space
    // again without what it doesn't know.
    std::optional<SpaceTheme> theme {};
    // "Close tabs not used for" in this space (#1361): hours, 0 never, -1 as in
    // Settings. Kept and synced apart like the theme.
    int hours = -1;
    bool operator==(const Space&) const = default;
};
using SpaceMap = std::map<std::string, Space>;
// The container a space's new tabs open in is this device's (containers
// are not synced): kept apart, by space.
using SpaceContainers = std::map<std::string, uint32_t>;
// When the engine's named stores belong to spaces, a space can choose
// another space's store for new tabs without losing access to its own.
// An empty source opts out. The choice is local, just like the stores.
using SpaceContainerSources = std::map<std::string, std::string>;
SpaceContainerSources ValidSpaceContainerSources(const SpaceMap&, const SpaceContainers&, const SpaceContainerSources&);
SpaceContainers NewTabContainers(const SpaceMap&, const SpaceContainers&, const SpaceContainerSources&);

constexpr size_t kMaxSpaces = 32;
constexpr size_t kMaxSpaceName = 64, kMaxSpaceIcon = 16, kMaxSpaceID = 32;
// The space a profile without any has (and the one every tab is in until
// the user makes a second): not saved.
constexpr const char* kDefaultSpaceName = "Home";
// Its id once it is saved (AddSpace).
constexpr const char* kDefaultSpaceID = "home";

struct SpaceEntry {
    std::string id;
    Space space;
    uint32_t container = 0;
};
// The spaces in order (order, then name, then id); a profile without any
// has one, kDefaultSpaceName with an empty id.
std::vector<SpaceEntry> OrderedSpaces(const SpaceMap&, const SpaceContainers&);
// The space a tab or a window names, or the first space when that one is
// gone (deleted here or on another device) or empty.
const SpaceEntry& ResolveSpace(const std::vector<SpaceEntry>&, const std::string& id);
// Whether an id names one of the spaces: not the empty one of a profile
// without any.
bool HasSpace(const std::vector<SpaceEntry>&, const std::string& id);
// What a tab or a window that names a space names once the list has changed:
// the same space while it is there; Home for one that named none, now that
// Home is a real space (AddSpace); else the first space. The list is
// OrderedSpaces', never empty.
std::string SpaceAfterChange(const std::vector<SpaceEntry>&, const std::string& id);
// Whether a tab shows in a space's strip. A tab of a space shows in it
// alone. A pinned tab shows in the spaces with its container, or in every
// space when no space has its container (so pins without a container show
// everywhere until a space is given none).
bool TabInSpace(const std::vector<SpaceEntry>&, const std::string& active, const std::string& tabSpace,
    bool pinned, uint32_t tabContainer);
// The space before or after one (direction -1 or 1), wrapping around.
std::string NeighbourSpace(const std::vector<SpaceEntry>&, const std::string& from, int direction);

// The window supplies eligible tabs in strip order. Selection order is
// independent of background navigation, sound and memory-saver activity.
struct SpaceCandidate {
    int64_t id;
    uint64_t selectionOrder;
    bool shared;
};
int64_t PreferredSpaceTab(const std::vector<SpaceCandidate>&);
std::string UnusedSpaceColor(const SpaceMap&);

// Editing the profile's list. A profile without spaces gets its default
// one as a real space first, so that the tabs already open stay together
// in it: AddSpace returns the new space's id and, through home, that one's
// (the id empty tabs resolve to). Names are trimmed and cut; empty names,
// a full list and unknown ids change nothing (false or empty).
std::string AddSpace(SpaceMap&, const std::string& name, const std::string& color, const std::string& icon,
    std::string* home = nullptr);
bool RenameSpace(SpaceMap&, const std::string& id, const std::string& name);
// A colour chosen for itself ends the theme.
bool SetSpaceColor(SpaceMap&, const std::string& id, const std::string& color);
// Its colour becomes the theme's nearest. No colours in the theme: none, and
// the space keeps the colour.
bool SetSpaceTheme(SpaceMap&, const std::string& id, const SpaceTheme&);
// hours: one of kCloseUnusedChoices (TabHygiene.h), or -1 as in Settings.
bool SetSpaceHours(SpaceMap&, const std::string& id, int hours);
bool SetSpaceIcon(SpaceMap&, const std::string& id, const std::string& icon);
// Moves a space one place earlier or later (direction -1 or 1) and numbers
// the orders 0, 1, 2...
bool MoveSpace(SpaceMap&, const std::string& id, int direction);
// Never the last space: false. The deleted space's tabs go to the first
// remaining space (ResolveSpace does it); its container is forgotten.
bool RemoveSpace(SpaceMap&, SpaceContainers&, const std::string& id);
// Undoes a deletion: the space is back at its place, with its container (0:
// none). False when the id is taken or the list is full.
bool RestoreSpace(SpaceMap&, SpaceContainers&, const SpaceEntry&);
// A space's mark: its icon, else its name's first letter (UTF-8), upper case.
std::string SpaceMark(const Space&);
bool ValidSpaceColor(const std::string&);
// Cleans a list read from a profile or a sync record: ids of letters and
// digits, at most kMaxSpaces, names, icons and colours cut or dropped.
void NormalizeSpaces(SpaceMap&);
}
