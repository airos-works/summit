#pragma once
// Arc's sidebar file (#827, #1039): its spaces, favorites, pinned tabs in
// their folders and open tabs, as Summit's own. The file is
// StorableSidebar.json, which Arc keeps on Macs and on Windows; the user can
// bring it from another computer. Or the list of links that Arc exports for
// people (#1364), "Arc Data Export.md". No toolkit types.
#include "Pins.h"
#include "SpaceTheme.h"
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace summit { struct Profile; }
namespace summit::importing {
struct SidebarNode {
    std::string id; // Arc's
    bool folder = false;
    std::string url;
    std::string title;     // the user's name for it, or a folder's name
    std::string pageTitle;
    std::vector<SidebarNode> children;
};
struct SidebarSpace {
    std::string id, name;
    std::string icon;    // an emoji, or empty
    std::string color;   // one of the names that Space::color has, or empty
    std::optional<SpaceTheme> theme; // its gradient
    std::string profile; // the folder of Arc's profile: "Default", "Profile 1"
    std::vector<SidebarNode> pinned, open;
    size_t left = 0; // things in it that are no page: notes, easels
};
struct SidebarFavorites {
    std::vector<SidebarNode> pages;
    size_t left = 0;
};
struct Sidebar {
    std::map<std::string, SidebarFavorites> favorites; // by the profile's folder
    std::vector<SidebarSpace> spaces;                  // in Arc's order
    std::vector<SidebarNode> loose; // open tabs for the space on show (ChooseSidebar)
    size_t over = 0; // entries behind the last one that is read
    // From the list of links: everything is in `pinned`, and the window says
    // kListNote and offers SidebarChoice::asOpen.
    bool list = false;
    size_t deep = 0; // folders in too many others: what they hold is in the one around them
};
constexpr const char* kSidebarFile = "StorableSidebar.json";
constexpr const char* kSidebarList = "Arc Data Export.md";
constexpr const char* kListNote = "This file doesn’t tell favorites, pinned tabs and open tabs apart. They come as pinned tabs, unless you choose open tabs.";
// Where to find the file, for the window that asks for it.
constexpr const char* kSidebarPlaceOnMac = "On a Mac: Library/Application Support/Arc in your home folder";
constexpr const char* kSidebarPlaceOnWindows = "On Windows: %LOCALAPPDATA%\\Packages, a folder that starts with TheBrowserCompany.Arc, then LocalCache\\Local\\Arc";
constexpr uintmax_t kMaxSidebarFile = 32 * 1024 * 1024;

// Nothing when it is no such file; `error` then says why, in a sentence.
// ReadSidebarFile takes either file and may run on any thread.
std::optional<Sidebar> ParseSidebar(std::string_view text);
std::optional<Sidebar> ParseSidebarList(std::string_view markdown, std::string* error = nullptr);
std::optional<Sidebar> ReadSidebarFile(const std::filesystem::path& file, std::string* error = nullptr);

// What the user can choose from, before anything is stored.
struct SidebarContents {
    struct Space {
        std::string name, icon;
        size_t pinned = 0, folders = 0, open = 0;
        bool there = false; // it goes into the user's own space of that name
    };
    struct Part {
        std::string profile;
        size_t favorites = 0;
        std::vector<Space> spaces;
    };
    std::vector<Part> parts; // by Arc's profile
    size_t loose = 0;        // open tabs for the space on show
    size_t left = 0;         // what is no web page
    size_t Favorites() const, Spaces() const, Pinned() const, Folders() const, Open() const; // Open: loose too
    // "3 spaces, 12 pinned tabs and 2 folders", or "none".
    std::string SpacesText() const;
    // A line for each profile (when there are more), for its favorites and for each space.
    std::string Text() const;
};
SidebarContents ListSidebar(const Sidebar& sidebar, const SpaceMap& mine);
struct SidebarChoice {
    std::set<std::string> profiles; // Arc's, by their folder
    bool favorites = true, spaces = true, open = true;
    bool asOpen = false; // Sidebar::list: open tabs instead of pinned ones, without the folders
};
// Only that. Open tabs without the spaces go into the space on show.
Sidebar ChooseSidebar(const Sidebar& sidebar, const SidebarChoice& choice);

// Arc's profiles after the first that spaces here would be new for. When the
// person wants it, the front end makes a container for each and gives them to
// StoreSidebar. Only new spaces get one: a space of the user's own keeps its
// sign-ins. Favorites belong to no space and get none.
std::vector<std::string> ProfilesForContainers(const Sidebar& sidebar, const SpaceMap& mine);
using ProfileContainers = std::map<std::string, uint32_t>;

struct StoredSidebar {
    SpaceMap spaces; // what was added, for Undo
    PinMap pins;
    struct OpenTab {
        std::string url, title, space;
    };
    std::vector<OpenTab> tabs; // for the front end: unloaded tabs in their space
    std::vector<std::string> notes; // whole sentences for the user
    // "3 favorites, 2 new spaces, 12 pinned tabs, 2 folders and 5 open tabs", or empty.
    std::string Summary() const;
};
// Puts it into the profile, whose pins must be made (Profile::pinsKept;
// otherwise nothing happens). A space goes into the one that has its name, or
// becomes a new one. What an earlier import brought is not brought again, nor
// put back where it was, so the user's own order stays. open: the space and
// address of the tabs that are open (TabsOpenIn). shown: the space on show.
// room: how many more tabs the window takes.
// Nothing is loaded or asked for: the tabs are to open unloaded, and an icon
// comes when a page is.
constexpr size_t kMaxSidebarTabs = 500; // open tabs of one import
using OpenAddresses = std::set<std::pair<std::string, std::string>>;
OpenAddresses TabsOpenIn(const Profile& profile);
StoredSidebar StoreSidebar(Profile& profile, const Sidebar& sidebar, const OpenAddresses& open = {}, const std::string& shown = {},
    size_t room = kMaxSidebarTabs, const ProfileContainers& containers = {});
// Takes the spaces and pins out again, except those changed or used since.
bool UndoSidebar(Profile& profile, const StoredSidebar& stored);
}
