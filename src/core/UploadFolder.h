#pragma once
// A page that asks for a whole folder (#887): which files it gets, and what
// the person is asked before it does.
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

struct UploadFolder {
    // Paths inside the folder with "/", in order. Links are left out, as they
    // can lead out of it, and hidden files and folders, as the engine does.
    std::vector<std::string> files;
    bool more = false; // than most: files is not all of it
};

// Can take long on a slow drive: not on the main thread. stop ends it early.
UploadFolder ReadUploadFolder(const std::filesystem::path&, size_t most, const std::atomic<bool>* stop = nullptr);

struct UploadFolderQuestion {
    std::string title, text, confirm, cancel;
};
// name: the folder's; site: the host that gets it, or "".
UploadFolderQuestion AskToUploadFolder(std::string_view name, size_t files, std::string_view site);
// The folder holds more than Summit gives to a page.
UploadFolderQuestion UploadFolderTooBig(std::string_view name, size_t most);

} // namespace summit
