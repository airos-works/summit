#include "UploadFolder.h"

#include <algorithm>

namespace summit {
namespace fs = std::filesystem;

namespace {
std::string Utf8(const fs::path& path)
{
    const auto text = path.generic_u8string();
    return { text.begin(), text.end() };
}
}

UploadFolder ReadUploadFolder(const fs::path& folder, size_t most, const std::atomic<bool>* stop)
{
    UploadFolder result;
    std::vector<std::pair<fs::path, std::string>> folders { { folder, {} } };
    while (!folders.empty()) {
        const auto [path, inside] = std::move(folders.back());
        folders.pop_back();
        std::error_code error;
        for (fs::directory_iterator entry(path, error), end; !error && entry != end; entry.increment(error)) {
            if (stop && *stop) return result;
            const auto name = Utf8(entry->path().filename());
            if (name.empty() || name.front() == '.') continue;
            std::error_code ignored;
            const auto type = entry->symlink_status(ignored).type();
            if (type == fs::file_type::directory) folders.push_back({ entry->path(), inside + name + '/' });
            else if (type == fs::file_type::regular) {
                if (result.files.size() == most) {
                    result.more = true;
                    return result;
                }
                result.files.push_back(inside + name);
            }
        }
    }
    std::sort(result.files.begin(), result.files.end());
    return result;
}

UploadFolderQuestion AskToUploadFolder(std::string_view name, size_t files, std::string_view site)
{
    return { "Upload this folder?", "“" + std::string(name) + "” holds " + std::to_string(files) + (files == 1 ? " file. " : " files. ")
            + (site.empty() ? "This page" : std::string(site)) + " gets everything in it, with the names of the files and folders. Hidden files and links are left out.",
        "Upload", "Cancel" };
}

UploadFolderQuestion UploadFolderTooBig(std::string_view name, size_t most)
{
    return { "This folder holds too many files", "“" + std::string(name) + "” holds more than " + std::to_string(most)
            + " files. That is more than Summit can give to a page. You can choose a smaller folder.",
        "Choose Another Folder", "Cancel" };
}

} // namespace summit
