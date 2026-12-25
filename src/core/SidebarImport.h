#pragma once
// Arc's sidebar file (#827, #1039): its spaces, favorites, pinned tabs in
// their folders and open tabs, as Summit's own. The file is
// StorableSidebar.json, which Arc keeps on Macs and on Windows; the user can
// bring it from another computer. No toolkit types.
#include "Pins.h"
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
};
constexpr const char* kSidebarFile = "StorableSidebar.json";
// Where to find the file, for the window that asks for it.
constexpr const char* kSidebarPlaces = "On a Mac it is in the Library folder of your home folder, under Application Support/Arc. "
    "On Windows it is in %LOCALAPPDATA%\\Packages, in the folder that starts with TheBrowserCompany.Arc, under LocalCache\\Local\\Arc.";

// Nothing when it is no such file. ReadSidebarFile may run on any thread.
std::optional<Sidebar> ParseSidebar(std::string_view text);
std::optional<Sidebar> ReadSidebarFile(const std::filesystem::path& file);

struct StoredSidebar {
    SpaceMap spaces; // what was added, for Undo
    PinMap pins;
    struct OpenTab {
        std::string url, title, space;
    };
    std::vector<OpenTab> tabs; // for the front end: unloaded tabs in their space
    std::vector<std::string> notes; // whole sentences for the user
    // "3 spaces, 12 pinned tabs, 2 folders and 5 open tabs", or empty.
    std::string Summary() const;
};
// Puts it into the profile, whose pins must be made (Profile::pinsKept;
// otherwise nothing happens). A space goes into the one that has its name, or
// becomes a new one. What an earlier import brought is not brought again, nor
// put back where it was, so the user's own order stays. open: the space and
// address of the tabs that are open.
StoredSidebar StoreSidebar(Profile& profile, const Sidebar& sidebar, const std::set<std::pair<std::string, std::string>>& open = {});
// Takes the spaces and pins out again, except those changed or used since.
bool UndoSidebar(Profile& profile, const StoredSidebar& stored);
}
