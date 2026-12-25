#include "core/UploadFolder.h"

#include <chrono>
#include <fstream>
#include <iostream>

using namespace summit;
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
    const fs::path base = fs::temp_directory_path() / ("summit-upload-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path photos = base / "photos";
    fs::create_directories(photos / "2024" / "May");
    fs::create_directories(photos / ".git");
    fs::create_directories(photos / "empty");
    fs::create_directories(base / "outside");
    for (const auto& file : { photos / "b.jpg", photos / "a 100%20.jpg", photos / "2024" / "May" / fs::path(u8"Größe.jpg"), photos / ".hidden", photos / ".git" / "config", base / "outside" / "secret" })
        std::ofstream(file) << "x";
    std::error_code links;
    fs::create_symlink(base / "outside" / "secret", photos / "link", links);
    if (!links) fs::create_directory_symlink(base / "outside", photos / "links", links);
    if (!links) fs::create_directory_symlink(photos, photos / "2024" / "round", links);

    const auto all = ReadUploadFolder(photos, 100);
    Expect(!all.more && all.files == std::vector<std::string> { "2024/May/Größe.jpg", "a 100%20.jpg", "b.jpg" }, "files with their paths; no links, nothing hidden");
    Expect(!ReadUploadFolder(photos, 3).more, "exactly as many as there may be");
    Expect(ReadUploadFolder(photos, 2).more, "more than there may be");
    Expect(ReadUploadFolder(photos / "empty", 5).files.empty(), "an empty folder");
    Expect(ReadUploadFolder(base / "none", 5).files.empty(), "no such folder");
    const std::atomic<bool> stop = true;
    Expect(ReadUploadFolder(photos, 100, &stop).files.empty(), "stopped");

    Expect(AskToUploadFolder("photos", 3, "example.com").text == "“photos” holds 3 files. example.com gets everything in it, with the names of the files and folders. Hidden files and links are left out.", "the question");
    Expect(AskToUploadFolder("x", 1, "").text.starts_with("“x” holds 1 file. This page gets"), "one file, a page without a host");
    Expect(UploadFolderTooBig("x", 50000).text.starts_with("“x” holds more than 50000 files."), "too many");

    fs::remove_all(base);
    return failures ? 1 : 0;
}
