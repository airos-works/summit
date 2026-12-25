#pragma once
// Pinned tabs of the profile (#1030): favourites, which every space shows,
// and the pinned tabs of each space, in folders that can hold folders. The
// profile keeps them (Profile::pins, synced as one record per pin); every
// window shows the same ones and says in its session which of its tabs
// belongs to which pin (WindowSession::pinIDs). Pure rules, no toolkit
// types. docs/spaces.md.
#include "Spaces.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace summit {
struct ClosedPlace;
struct Profile;
struct WindowSession;

// The "space" of a pin that every space shows.
constexpr const char* kFavorites = "*";
constexpr size_t kMaxPins = 2000; // pages and folders together
constexpr int kMaxPinDepth = 8;   // folders around a page

struct Pin {
    bool folder = false;
    std::string url;       // a page's own address, which it returns to; only
                           // web pages reach other devices (PinTravels)
    std::string title;     // the user's name for it, or a folder's name
    std::string pageTitle; // the page's title when it was pinned, until it is open
    std::string icon, color;
    std::string space;     // a space's id, or kFavorites
    std::string parent;    // the folder it is in, empty at the top
    std::string container; // the container it opens in, by name; empty for none
    int64_t position = 0;  // among those in the same folder, then by id
    bool operator==(const Pin&) const = default;
};
using PinMap = std::map<std::string, Pin>;
using PinList = std::vector<std::pair<std::string, Pin>>;

// Where a pin is shown. Two devices can change folders at the same time, so
// that a folder is gone, is inside itself or is in too deep. Its pins are then
// shown at the top of their space. That is worked out here every time and
// never written, so that all devices show the same without another change to
// sync. What a folder holds is in the folder's space.
struct PlacedPin {
    std::string id;
    std::string space;  // kFavorites, or the id in the list of spaces (empty for the unsaved Home)
    std::string parent; // a folder that is there, or empty
    int depth = 0;
    bool operator==(const PlacedPin&) const = default;
};
// All of them as the sidebar shows them: the favourites, then each space's in
// the order of the spaces, a folder before what is in it.
std::vector<PlacedPin> PlacePins(const PinMap&, const std::vector<SpaceEntry>&);
// Those of one space (or kFavorites), without what is in the closed folders.
std::vector<PlacedPin> PinRows(const std::vector<PlacedPin>&, const std::string& space, const std::set<std::string>& closed = {});
// Whether other devices get it: a folder or a web page, not a file, a page of
// an extension or one of Summit's own.
bool PinTravels(const Pin&);
// What a pin is called: its name, the page's title, or its address.
std::string PinLabel(const Pin&);

// Editing. before: the pin to put it in front of, empty for the end. False or
// empty when nothing changed: the list is full, there is no such pin or
// folder, the address is a script's.
std::string AddPin(PinMap&, const std::vector<SpaceEntry>&, Pin, const std::string& before = {});
// Into another folder (empty: to the top of the space) or another place. What
// a folder holds moves with it.
bool CanMovePin(const PinMap&, const std::vector<SpaceEntry>&, const std::string& id, const std::string& space, const std::string& parent);
bool MovePin(PinMap&, const std::vector<SpaceEntry>&, const std::string& id, const std::string& space, const std::string& parent,
    const std::string& before = {});
// Removes a pin, a folder with all that is in it. What was removed, for Undo.
PinList RemovePin(PinMap&, const std::vector<SpaceEntry>&, const std::string& id);
// Removes a folder alone: what was in it takes its place.
PinList UngroupPin(PinMap&, const std::vector<SpaceEntry>&, const std::string& id);
// Undo: as they were. Pins made since then stay.
bool RestorePins(PinMap&, const PinList&);
// Drops what is no pin (no address, an id of another form, too many) and
// cleans names. For lists from a file or another device.
void NormalizePins(PinMap&);

// Whether this start shows the profile's pins (SUMMIT_PINS=1 in the
// environment, read once). Not for everybody yet: until all desktop front ends
// have them, a front end that is not asked for them calls none of the functions
// below and keeps the ids its tabs came with (WindowSession::pinIDs).
// FOR TEST PROFILES ONLY: MakePins() changes a profile for good. Its pins are
// then the profile's own, and are synced.
bool PinsWanted();

// The name of a container of this device, empty for one that is gone.
using ContainerName = std::function<std::string(uint32_t)>;
using ContainerNumber = std::function<uint32_t(const std::string&)>;
// Once per profile (Profile::pinsKept): makes pins of the pinned tabs that the
// windows have, and gives each of those tabs its pin's id. They become
// favourites, except where only one of several spaces showed them: there they
// become that space's. Folders that KeepForOlder() named go back to their
// places. The ids come from the contents, so that two devices
// that do this apart have one set together. False when it was done already.
bool MakePins(Profile&, const ContainerName&);
// Gives the pinned tabs of a window that have no pin's id one: that of a pin
// with their address and container that no other tab of the window has. add:
// one that has no such pin becomes one, as in MakePins(). For a window that a
// version without the profile's pins saved, or one from another browser (add);
// and for a closed window that opens again, where a pin that was removed since
// is not to come back (not add). True when pins were added.
bool AdoptPins(PinMap&, const std::vector<SpaceEntry>&, WindowSession&, const ContainerName&, bool add);

// The same for one tab that was closed and opens again (Reopen Closed Tab):
// the pin it was, from its own address and container, or its name where the
// page is pinned more than once. open: the pins that tabs of the window have.
// Empty when it was no pin, or that pin is open or was removed meanwhile: the
// tab then opens as an ordinary one of the window's space, not as a new pin.
std::string PinOfClosed(const PinMap&, const std::vector<SpaceEntry>&, const ClosedPlace&, const ContainerName&, const std::set<std::string>& open);

// Brings a saved window in line with the profile's pins: its pinned tabs are
// then the profile's pages, in their order. A tab whose pin is there keeps its
// page, a pin without a tab gets an unloaded one, and a tab whose pin is gone
// (removed in another window, or on another device) goes, or becomes an
// ordinary tab when it was at another address than its pin's.
void FitPins(WindowSession&, const PinMap&, const std::vector<SpaceEntry>&, const ContainerNumber&);

// What versions without the profile's pins read of a window's pins (pinTargets,
// pinTitles, pinFolders, pinFolderOf), from its pinIDs: to call before a
// session is saved. Such a version drops Profile::pins, and MakePins() makes
// them again from these keys. They therefore say what it cannot know, in names
// of folders that it shows and keeps: "Outer › Inner" is a folder in a
// folder, and "Work »" or "Work » Outer" is in the space Work, where a pin's
// container alone would not say so. A character that is not seen marks these
// signs, so that the same ones in a name that a person typed mean nothing. Lost on that way are empty folders, and
// the icon and color of a folder that holds only folders.
void KeepForOlder(WindowSession&, const PinMap&, const std::vector<SpaceEntry>&, const ContainerNumber&);

// FitPins() for an open window: what to do with its pinned tabs. have: each
// tab's number and pin, in their order.
struct PinPlan {
    std::vector<int64_t> gone;        // tabs whose pin is no more
    std::vector<std::string> missing; // pins to open an unloaded tab for
    std::vector<std::string> order;   // the pins of all tabs afterwards
    bool operator==(const PinPlan&) const = default;
    bool Empty(const std::vector<std::pair<int64_t, std::string>>& have) const;
};
PinPlan PlanPins(const PinMap&, const std::vector<PlacedPin>&, const std::vector<std::pair<int64_t, std::string>>& have);
// What becomes of a tab whose pin is no more (PinPlan::gone): it closes, or
// stays as an ordinary tab of the window's space, so that nothing is lost that
// the user has open: the page on the screen, another page than the pin's own,
// sound, a recording, text typed in a form, a download.
struct GonePin {
    bool atPin = false;    // at its pin's own address
    bool onScreen = false; // selected, or in a tiling that is shown
    bool playing = false, recording = false, typed = false, downloading = false;
};
bool ClosesWithPin(const GonePin&);
}
