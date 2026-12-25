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

std::string FitFileName(std::string_view name, size_t bytes, unsigned number)
{
    const std::string counter = number < 2 ? "" : " (" + std::to_string(number) + ")";
    if (counter.size() >= bytes) return {};
    bytes -= counter.size();
    std::string_view extension;
    const auto dot = name.rfind('.');
    if (dot != name.npos && dot && name.size() - dot < bytes) {
        extension = name.substr(dot);
        name = name.substr(0, dot);
        bytes -= extension.size();
    }
    if (name.size() > bytes) {
        while (bytes && (static_cast<unsigned char>(name[bytes]) & 0xc0) == 0x80) --bytes;
        name = name.substr(0, bytes);
        while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.remove_suffix(1);
    }
    // Even a very long extension must not leave a hidden file.
    return std::string(name.empty() ? "_" : name) + counter + std::string(extension);
}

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
