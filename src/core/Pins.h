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
#include <optional>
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
    // The pin as it was when the places were worked out. For what goes
    // through a list of places that it keeps: a change by Undo, a sync or
    // another window can remove pins before that list is worked out again, and
    // the profile then has none with this id.
    Pin pin;
    bool operator==(const PlacedPin&) const = default;
};
// All of them as the sidebar shows them: the favourites, then each space's in
// the order of the spaces, a folder before what is in it.
std::vector<PlacedPin> PlacePins(const PinMap&, const std::vector<SpaceEntry>&);
// Those of one space (or kFavorites), without what is in the closed folders.
// selected: the pin whose tab is selected, which stays in sight below the
// folder that is closed around it, as a closed group's selected tab does.
std::vector<PlacedPin> PinRows(const std::vector<PlacedPin>&, const std::string& space, const std::set<std::string>& closed = {}, const std::string& selected = {});
// Whether a pin's tab is somewhere else than the pin's address (#1357): its row
// then has a mark ("PAGE, not on its pinned page" for a screen reader), and a
// click on its icon goes back. Not another page: one that is the same for
// DuplicateKey, by http or https, with or without "www."; and what the site
// adds by itself, a query or an app's "#/" route where the pin has none, or
// more parameters beside all of the pin's. Another path, or another value of a
// parameter that the pin has, is another page.
bool LeftPin(std::string_view pin, std::string_view page);
// Whether other devices get it: a folder or a web page, not a file, a page of
// an extension or one of Summit's own.
bool PinTravels(const Pin&);
// What a pin is called: its name, the page's title, or its address.
std::string PinLabel(const Pin&);
// What a screen reader says of a folder: "Reading, folder, 3 tabs". Whether
// it is open is for the toolkit's own state, or for a reader without one.
std::string PinFolderSays(const std::string& title, size_t pages);

// Editing. before: the pin to put it in front of, empty for the end. False or
// empty when nothing changed: the list is full, there is no such pin or
// folder, the address is a script's.
std::string AddPin(PinMap&, const std::vector<SpaceEntry>&, Pin, const std::string& before = {});
// AddPin for an import's many, each at the end of its place: the list is gone
// through once, not for each of them. Nothing else changes the pins meanwhile.
class ManyPins {
public:
    ManyPins(PinMap& pins, const std::vector<SpaceEntry>& spaces);
    bool Add(const std::string& id, Pin pin);
private:
    struct Place {
        std::string space;
        int depth = 0;
    };
    PinMap& fPins;
    const std::vector<SpaceEntry>& fSpaces;
    std::map<std::string, Place> fFolders;
    std::map<std::pair<std::string, std::string>, int64_t> fLast; // by space and folder
};
// A page of a pin's tab was loaded, or got another title: a pin that was made
// before its page had one takes the first, once. No step of Undo. Not every
// title: "(3) Inbox" would change, and sync, all day.
// HTTP error documents can have a title of their own. Never keep it as
// the name of the requested page. Zero is a load without an HTTP response.
bool TitlePin(PinMap&, const std::string& id, const std::string& url, const std::string& title, int httpStatus = 0);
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
// Where a drag would drop: the rows as they are shown (or the favorites'
// tiles, each a row without depth, its folders closed), the row the pointer is
// over and how far it is through it, from 0 to 1. The rows' numbers: parent
// (-1: the top) and before (-1: the end). The upper part of a row is before it
// and the lower after it; the middle of a folder is into it. dragged: the row
// that is dragged (-1: a tab); what is in it is no place for it: nothing.
struct PinRowShape {
    int depth = 0;
    bool folder = false, closed = false;
};
struct PinDrop {
    int parent = -1, before = -1;
    bool into = false; // the folder is lit, else a line is drawn:
    size_t line = 0;   // above this row, or below the last one,
    int depth = 0;     // that far in
    bool operator==(const PinDrop&) const = default;
};
std::optional<PinDrop> PinDropAt(const std::vector<PinRowShape>& rows, size_t row, double share, int dragged = -1);
// One place up or down among those in the same folder. False at the end.
bool ShiftPin(PinMap&, const std::vector<SpaceEntry>&, const std::string& id, bool down);
// Undo and Redo of what the user did, in any of the windows: each pin that a
// change touched, as it was before and after it (none: it was not there). A
// pin that somebody changed again since, in another window or on another
// device, stays as it is now, and so do all the others.
using PinChange = std::map<std::string, std::pair<std::optional<Pin>, std::optional<Pin>>>;
void AddPinChange(PinChange&, const PinMap& before, const PinMap& after);
bool StepPinChange(PinMap&, const PinChange&, bool redo);
// Drops what is no pin (no address, an id of another form, too many) and
// cleans names. For lists from a file or another device.
void NormalizePins(PinMap&);

// Ordinary desktop windows use the profile's pins.
// SUMMIT_PINS=0 runs the older session-only path for compatibility tests.
bool PinsWanted();

// The name of a container of this device, empty for one that is gone.
using ContainerName = std::function<std::string(uint32_t)>;
using ContainerNumber = std::function<uint32_t(const std::string&)>;
// A renamed container keeps its earlier names on this device, and a pin that
// says one still opens in it. NoteContainerNames: the list (without temporary
// ones) was before and is now; empty before: it was read for the first time.
// The names of deleted containers go, and those that one has now.
using ContainerNames = std::map<uint32_t, std::string>;
bool NoteContainerNames(std::map<std::string, uint32_t>& earlier, const ContainerNames& before, const ContainerNames& now);
// The container of that name, else the one that had it; 0: none.
uint32_t ContainerNamed(const std::string& name, const ContainerNames&, const std::map<std::string, uint32_t>& earlier);
// Where a pin opens. 0: in no container. kUnknownContainer: this device has
// none of the name it has (another device's, lost or deleted), and the person
// has not been asked: nothing is loaded before MissingContainerText
// (ContainerHistory.h) is answered. OpenPinWithoutContainer keeps the answer,
// on this device alone: the pin itself, which the others have too, stays as it
// is. ForgetPinAnswer: the person chose a container for the pin.
constexpr uint32_t kUnknownContainer = UINT32_MAX;
uint32_t ContainerOfPin(const std::string& id, const Pin&, const std::map<std::string, std::string>& withoutContainer, const ContainerNumber&);
// For the pin's tab, which was in container: what it opens in now. gone: that
// one is not there. A tab keeps its own where the pin names none.
uint32_t ContainerOfPinTab(uint32_t container, bool gone, const Pin&, uint32_t ofPin);
bool OpenPinWithoutContainer(Profile&, const std::string& id);
bool ForgetPinAnswer(Profile&, const std::string& id);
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

// A pin has a tab in a window only once it is used there: 300 of them would
// take seconds to open and as much memory as pages. Until then a front end
// draws it from the profile, and makes its tab, not loaded, for a click, a
// menu or a drag. A tab is given up again where nothing is lost by it.
struct PinnedTab {
    bool atPin = false;    // at its pin's own address
    bool onScreen = false; // selected, or in a tiling
    bool loaded = false;
    bool history = false;  // pages to go back to, or a scroll position or form text that is kept
    bool ownLook = false;  // a name or an icon of the tab's own
    bool values = false;   // of extensions
    bool muted = false;    // or a zoom or another setting of the tab alone
};
bool NeedsNoTab(const PinnedTab&);
// Takes the pinned tabs that need none out of a saved window.
void LeaveUnusedPins(WindowSession&, const PinMap&);
// Before the first window opens: MakePins(), then every saved window with
// AdoptPins() and LeaveUnusedPins(). True: the profile is to be saved.
bool LoadPins(Profile&, const ContainerName&);

// The other way, for the file: a tab for every pin, for older versions. In
// each window the pinned tabs are then the profile's pages, in their order. A
// tab whose pin is there keeps its page, a pin without a tab gets one that is
// not loaded, and a tab whose pin is gone goes, or becomes an ordinary one
// when it was at another address than its pin's. No more tabs than limit; the
// tabs that are there come before pins without one.
void FitPins(WindowSession&, const PinMap&, const std::vector<SpaceEntry>&, const ContainerNumber&, size_t limit = SIZE_MAX);
// Older versions open 512 tabs in a window and forget the rest, also the
// ordinary ones, which come last.
constexpr size_t kOlderTabs = 500;
// FitPins() for all windows that are saved, just before Profile::Serialize().
// Pins that no window has room for are in windows of their own
// (WindowSession::onlyPins): an older version opens those too, so that no pin
// is lost there, and this one drops them when it reads the file.
void WindowsForSaving(std::vector<WindowSession>&, const PinMap&, const std::vector<SpaceEntry>&, const ContainerNumber&);

// What versions without the profile's pins read of a window's pins (pinTargets,
// pinTitles, pinFolders, pinFolderOf), from its pinIDs (FitPins
// calls it). Such a version drops Profile::pins, and MakePins() makes
// them again from these keys. They therefore say what it cannot know, in names
// of folders that it shows and keeps: "Outer › Inner" is a folder in a
// folder, and "Work »" or "Work » Outer" is in the space Work, where a pin's
// container alone would not say so. A character that is not seen marks these
// signs, so that the same ones in a name that a person typed mean nothing. Lost on that way are empty folders, and
// the icon and color of a folder that holds only folders.
void KeepForOlder(WindowSession&, const PinMap&, const std::vector<SpaceEntry>&, const ContainerNumber&);

// What to do with an open window's pinned tabs when the pins changed. have:
// each tab's number and pin, in their order.
struct PinPlan {
    std::vector<int64_t> gone;  // tabs whose pin is no more
    std::vector<int64_t> order; // the other tabs as they are afterwards
    bool same = false;          // nothing to do
};
PinPlan PlanPins(const PinMap&, const std::vector<PlacedPin>&, const std::vector<std::pair<int64_t, std::string>>& have);
// What becomes of a tab whose pin is no more (PinPlan::gone): it closes, or
// stays as an ordinary tab of the window's space, so that nothing is lost that
// the user has open. A page that is loaded stays: it may play, record, hold
// typed text or be downloading.
struct GonePin {
    bool atPin = false;    // at its pin's own address
    bool onScreen = false; // selected, or in a tiling that is shown
    bool loaded = false;
};
bool ClosesWithPin(const GonePin&);
// The last ordinary tab that a window shows in its space was closed, or the
// tab of a pin beside which there is none: the pin that is selected then, so
// that a window with pins does not close with it. shown: the pages the
// sidebar has now, favorites first; used: those of them that have a tab, the
// one used last first; closed: the pin whose tab was closed, or empty. That is
// the pin used last, else the nearest one: the pages are above the tabs, so
// the last. Empty when the space shows no pins; the window may close.
std::string PinAfterClose(const std::vector<std::string>& shown, const std::vector<std::string>& used, const std::string& closed = {});
}
