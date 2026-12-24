#include "core/DownloadPlace.h"

#include <chrono>
#include <fstream>
#include <iostream>
#ifndef _WIN32
#include <unistd.h>
#endif

using namespace summit::downloads;
namespace fs = std::filesystem;

static int failures = 0;
static void Expect(bool right, const std::string& what)
{
    if (right) return;
    ++failures;
    std::cerr << "FAIL " << what << "\n";
}

int main()
{
    const fs::path base = fs::temp_directory_path() / ("summit-place-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path usual = base / "Downloads", own = base / u8"Größe 1";
    fs::create_directories(own);
    const auto text = [](const fs::path& path) { const auto u = path.u8string(); return std::string(u.begin(), u.end()); };
    auto place = PlaceFor("", usual);
    Expect(place.folder == usual && place.problem.empty() && fs::is_directory(usual), "none chosen: the usual one, made when it is not there");
    place = PlaceFor(text(own), usual);
    Expect(place.folder == own && place.problem.empty() && fs::is_empty(own), "the chosen one, and nothing is left in it");
    const fs::path gone = base / "stick" / "films";
    place = PlaceFor(text(gone), usual);
    Expect(place.folder == usual && place.problem.find("is not there") != std::string::npos && place.problem.find(text(gone)) != std::string::npos, "a folder that is gone: " + place.problem);
    Expect(!fs::exists(gone), "it is not made");
    std::ofstream(base / "file") << "x";
    Expect(PlaceFor(text(base / "file"), usual).problem.find("is not a folder") != std::string::npos, "a file");
    Expect(PlaceFor("films", usual).folder == usual, "not a whole path");
#ifndef _WIN32
    if (geteuid() != 0) { // root may write everywhere
        fs::permissions(own, fs::perms::owner_read | fs::perms::owner_exec);
        place = PlaceFor(text(own), usual);
        Expect(place.folder == usual && place.problem.find("cannot be written to") != std::string::npos, "a folder without the right to write");
        fs::permissions(own, fs::perms::owner_all);
    }
#endif
    fs::remove_all(base);
    if (!failures) std::cout << "download place: all right\n";
    return failures ? 1 : 0;
}
