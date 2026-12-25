#pragma once
// Where downloads go (#954): the folder of Preferences, or the usual one when
// that is gone or cannot be written to. Profile::downloadFolder and
// Profile::askDownloadPlace hold the choice.
#include <filesystem>
#include <string>
#include <string_view>

namespace summit::downloads {

struct Place {
    std::filesystem::path folder;
    // What to tell the person, once a download: empty when it is the folder
    // they chose, or none was chosen.
    std::string problem;
};

// chosen: Profile::downloadFolder, empty for the usual one. usual is made when
// it is not there (a new account may have no Downloads yet); the chosen one is
// not: a drive that is not plugged in would get a folder in its place.
Place PlaceFor(const std::string& chosen, const std::filesystem::path& usual);

// Why files cannot be saved in the folder, as the end of "X …": "is not
// there", "is not a folder", "cannot be written to"; empty when they can.
// Preferences ask before they take it.
std::string FolderProblem(const std::filesystem::path& folder);

// Fit a sanitized UTF-8 leaf to the space left by the platform's temporary
// suffix. Keep the extension and put any collision number before it.
std::string FitFileName(std::string_view name, size_t bytes, unsigned number = 1);

} // namespace summit::downloads
