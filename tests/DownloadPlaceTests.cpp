#include "core/DownloadPlace.h"
#include "TestPosix.h"

#include <fstream>
#include <iostream>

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
    Expect(FitFileName("notes.tar.gz", 20, 2) == "notes.tar (2).gz", "counter before final extension");
    Expect(FitFileName("map.pdf", 7) == "map.pdf", "exact fit");
    Expect(FitFileName("summary of work.pdf", 11) == "summary.pdf", "preserve file type");
    Expect(FitFileName("abc\xf0\x9f\x93\x83.pdf", 10) == "abc.pdf", "keep a whole code point");
    Expect(FitFileName("abc\xf0\x9f\x93\x83.pdf", 11, 2) == "abc (2).pdf", "leave room for numbering");
    Expect(FitFileName("draft 12345", 6) == "draft", "no trailing space after shortening");
    Expect(FitFileName("x.verylongextension", 12, 999).size() <= 12, "bound a long extension too");
    Expect(FitFileName("abc", 1, 2).empty(), "a counter that cannot fit");
    const fs::path base = summit::MakeTestFolder("summit-place");
    if (base.empty()) return 1;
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
