// The desktop's list of recent files (recently-used.xbel in the user's data
// folder), which file dialogs and other programs write. Private windows'
// dialogs add nothing to it: what is written there all the same goes again,
// that entry alone. Entries from before the dialog, and those of ordinary
// windows, stay.
#pragma once

#include <filesystem>
#include <memory>
#include <set>
#include <string>

namespace summit::desktop {

class RecentFiles {
public:
    // The files in an XBEL list, as paths; and the list without some of them,
    // every other byte as it was.
    static std::set<std::string> Paths(const std::string& list);
    static std::string Without(const std::string& list, const std::set<std::string>& paths);
    // As that in the file. False when it could not be written.
    static bool Remove(const std::filesystem::path& file, const std::set<std::string>& paths);

    static std::filesystem::path File();

    // What is in the list now: before a dialog opens, or a file is handed to another program.
    RecentFiles();
    // Whether the list had it already.
    bool had(const std::string& path) const { return fBefore.count(path); }
    // Keeps the file out of the list for so long: whoever adds it may be another process.
    void keepOut(const std::string& path, unsigned seconds = 30) const;
    // Summit ends, its windows are closed: looks until three seconds after the
    // last file was named.
    static void Finish();

private:
    std::set<std::string> fBefore;
};

} // namespace summit::desktop
