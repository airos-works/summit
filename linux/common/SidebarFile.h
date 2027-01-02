// Summit for Linux: Arc's sidebar from its file (#1039), for the page of the
// GNOME and KDE import windows. What is in the file and where it goes is
// core/SidebarImport's. Available with the profile's pins
// (#1030). Nothing is stored, loaded or fetched before store(); the file is
// opened once, to read, and neither its path nor what is in it is logged.
#pragma once

#include "core/SidebarImport.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace summit::desktop {

class SidebarFile : public std::enable_shared_from_this<SidebarFile> {
public:
    static bool wanted();
    static std::string label();      // its row in the list of browsers
    static std::string about();      // what to do; then
    static std::string places();     // where the file is, on two lines
    // Why it is none, when good() says no: a sentence or two.
    std::string problem() const;
    static constexpr const char* kParts[] = { "Favorites", "Spaces with their pinned tabs and folders", "Open tabs, loaded when you select them" };

    // Reads it in a thread of its own; read comes on the main loop.
    static std::shared_ptr<SidebarFile> open(const std::string& path, std::function<void()> read);
    bool good() const { return fSidebar.has_value(); }
    // A box for each of Arc's profiles, none when there is only one. What is
    // left of a long list is the last one's.
    static constexpr size_t kMostProfiles = 5;
    std::vector<std::string> profiles() const;
    struct Choice {
        std::vector<bool> profiles;
        std::array<bool, 3> parts { true, true, true }; // as kParts
        std::array<bool, 2> options { false, false }; // as kOptions
    };
    // Below the parts, off at first. The first is for the list of links, which
    // doesn't tell pinned tabs from open ones; the other for a file with
    // several profiles (#1364).
    static constexpr const char* kOptions[] = { "As open tabs instead of pinned tabs, without the folders", "A container for each profile after the first" };
    static constexpr const char* kContainersNote = "Its spaces keep their sign-ins apart.";
    bool hasOption(size_t option, const Choice&) const;
    std::string partLabel(size_t part, const Choice&) const; // with its number
    size_t count(size_t part, const Choice&) const;
    // What would come over, a line for each thing.
    std::string text(const Choice&) const;
    std::string summary() const; // of the whole file, to say it

    // Stores the choice; the open tabs go into the ordinary window used last
    // (this one if it is one), or a new one, which is in front then.
    void store(const Choice&, uint64_t window);
    bool stored() const { return fMark; }
    const std::string& said() const { return fSaid; }
    const std::vector<std::string>& notes() const { return fNotes; }
    bool canUndo() const { return fMark && !fDone.Summary().empty(); }
    uint64_t opened() const { return fOpened; } // that new window
    // Takes back what is still as it was imported, and says so. The file can
    // be imported again.
    std::string undo();

private:
    summit::importing::Sidebar chosen(const Choice&) const;
    std::optional<summit::importing::Sidebar> fSidebar;
    std::vector<std::string> fProfiles; // Arc's folders
    std::string fProblem;
    std::vector<std::string> fNotes;
    summit::importing::ProfileContainers fContainers; // made for this import
    summit::importing::StoredSidebar fDone;
    uint64_t fMark = 0, fOpened = 0;
    std::string fSaid;
};

} // namespace summit::desktop
