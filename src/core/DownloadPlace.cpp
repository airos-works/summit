#include "DownloadPlace.h"

#include <atomic>
#include <chrono>
#include <fstream>

namespace summit::downloads {
namespace {

std::filesystem::path FromUTF8(const std::string& text)
{
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::string ToUTF8(const std::filesystem::path& path)
{
    const auto text = path.u8string();
    return { text.begin(), text.end() };
}

} // namespace

std::string FolderProblem(const std::filesystem::path& folder)
{
    std::error_code code;
    const auto status = std::filesystem::status(folder, code);
    if (!folder.is_absolute() || status.type() == std::filesystem::file_type::not_found || status.type() == std::filesystem::file_type::none) return "is not there";
    if (!std::filesystem::is_directory(status)) return "is not a folder";
    // Rights say little about a drive mounted read-only or a sandbox: a file
    // is made and taken away again.
    static std::atomic<unsigned> count { 0 };
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto probe = folder / (".summit-" + std::to_string(now) + "-" + std::to_string(++count));
    if (std::filesystem::exists(probe, code)) return { };
    bool made = false;
    {
        std::ofstream file(probe, std::ios::binary);
        made = file.good();
    }
    if (!made) return "cannot be written to";
    std::filesystem::remove(probe, code);
    return { };
}

Place PlaceFor(const std::string& chosen, const std::filesystem::path& usual)
{
    Place place { usual, { } };
    if (!chosen.empty()) {
        const auto folder = FromUTF8(chosen);
        const auto problem = FolderProblem(folder);
        if (problem.empty()) return { folder, { } };
        place.problem = "The folder for downloads, " + chosen + ", " + problem + ". This file goes to " + ToUTF8(usual) + ".";
    }
    std::error_code ignored;
    std::filesystem::create_directories(usual, ignored);
    return place;
}

} // namespace summit::downloads
