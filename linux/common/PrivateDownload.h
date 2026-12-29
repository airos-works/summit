// Where a private or Tor window's download is while it runs (#788), and one
// that goes where the network process cannot write (#985): a hidden
// folder with a name that says nothing about the file, held by a lock that
// goes with this process. What a sudden stop leaves behind is known by its
// name and removed at the next start; nothing is written down about it.
#pragma once

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

namespace summit::desktop {

class PrivateDownload {
public:
    // A new one in FOLDER; null if it cannot be made there.
    static std::unique_ptr<PrivateDownload> Create(const std::filesystem::path& folder);
    // The folder for a file that goes to TARGET: DOWNLOADS, where the next
    // start looks, if the finished file can be moved from there; else its own.
    static std::filesystem::path FolderFor(const std::filesystem::path& target, const std::filesystem::path& downloads);
    // Removes what is still there.
    ~PrivateDownload();
    PrivateDownload(const PrivateDownload&) = delete;
    PrivateDownload& operator=(const PrivateDownload&) = delete;

    // The file the engine writes (it adds ".wkdownload" while it does).
    std::filesystem::path file() const;
    // Moves the finished file to TARGET, or to "name (2).ext" if that is
    // taken and OVERWRITE is false, without the address the engine put on it
    // (#787). Where it is now; empty with ERROR set if it could not be moved.
    std::filesystem::path keep(const std::filesystem::path& target, bool overwrite, std::string& error);

    // A copy of the file FROM in a new one in FOLDER, on another disk. Any
    // thread. Null when STOP is set meanwhile, or with ERROR when it could not
    // be written; nothing is left there then.
    static std::unique_ptr<PrivateDownload> Copy(const std::filesystem::path& from, const std::filesystem::path& folder,
        const std::atomic<bool>& stop, std::string& error);

    // Removes the folders in FOLDER that no running Summit holds.
    static void RemoveLeftovers(const std::filesystem::path& folder);

private:
    PrivateDownload(std::filesystem::path folder, int lock);
    std::filesystem::path fFolder;
    int fLock;
};

// Fit the suggested name and WebKit's temporary suffix in one directory
// entry. From the second copy on, include the number in "name (N).ext".
std::filesystem::path NumberedFile(const std::filesystem::path& target, int number);

} // namespace summit::desktop
