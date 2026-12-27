#pragma once

// Arc's sidebar from its file (#1039), for the import dialog. What is in the
// file and where it goes is core/SidebarImport's. Used
// with the profile's pins (#1030). Nothing is stored, loaded or fetched before
// store(); the file is opened once, to read, and neither its path nor what is
// in it is logged.
#include "core/SidebarImport.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace summit::win {

class Application;

class SidebarFile {
public:
    static constexpr const char* kNone = "This is no sidebar file of Arc’s, or there is nothing in it. Nothing was changed.";
    // Reads in a thread of its own; ready() says when that is over.
    explicit SidebarFile(const std::filesystem::path&);
    bool ready();
    bool good() const { return !names.empty(); }

    // A box for each of Arc's profiles, none when there is only one. What is
    // left of a long list is the last one's.
    static constexpr size_t kMostProfiles = 5, kParts = 3;
    std::vector<std::string> profiles() const;
    struct Choice {
        std::vector<bool> profiles; // empty: all
        std::array<bool, kParts> parts { true, true, true };
    };
    static const char* partName(size_t part);
    size_t count(size_t part, const Choice&) const;
    // What would come over, a line for each thing.
    std::string text(const Application&, const Choice&) const;
    std::string summary() const; // of the whole file, to say it

    // Stores the choice. The open tabs go into that window if it is an
    // ordinary one, else into the ordinary one used last or a new one.
    void store(Application&, int64_t window, const Choice&);
    bool stored() const { return mark; }
    const std::string& said() const { return result; }
    const std::vector<std::string>& notes() const { return done.notes; }
    bool canUndo() const { return mark && !done.Summary().empty(); }
    // Takes back what is still as it was imported, and says so. The file can
    // be imported again.
    std::string undo(Application&);

private:
    importing::Sidebar chosen(const Choice&) const;
    struct Reading {
        std::atomic<bool> over = false;
        std::optional<importing::Sidebar> sidebar; // the thread's until then
    };
    std::shared_ptr<Reading> reading;
    importing::Sidebar sidebar;
    std::vector<std::string> names; // Arc's folders
    importing::StoredSidebar done;
    uint64_t mark = 0;
    std::string result;
};

} // namespace summit::win
