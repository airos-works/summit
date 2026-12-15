// Exercise native Windows paths, replacement and recovery using only a
// temporary test profile. The normal Summit profile is never opened.
#include "core/Profile.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using summit::Profile;

static void check(bool ok, const std::string& message)
{
    if (!ok) throw std::runtime_error(message);
}

static void exercise(const fs::path& root)
{
    const auto path = root / L"プロフィル.json";
    auto fresh = Profile::LoadOrRestore(path);
    check(fresh.writable && fresh.restoredFrom.empty(), "Unexpected initial profile");
    auto& profile = fresh.profile;
    std::string error;
    for (bool enabled : {true, false, true}) {
        profile.checkForUpdates = enabled;
        check(profile.Save(path, error), error);
    }
    auto loaded = Profile::LoadOrRestore(path);
    check(loaded.error.empty() && loaded.profile.checkForUpdates, "Latest version missing");
    check(Profile::Backups(path).size() >= 2, "Expected previous and daily copies");

    // A failed replacement must leave the last good snapshot available.
    HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(lock != INVALID_HANDLE_VALUE, "Could not open profile for reading");
    profile.checkForUpdates = false;
    bool replaced = profile.Save(path, error);
    CloseHandle(lock);
    check(!replaced && !error.empty(), "Replacing a locked snapshot should report an error");
    check(Profile::LoadOrRestore(path).profile.checkForUpdates, "Lost the last good snapshot");

    std::ofstream(path) << "{incomplete";
    auto recovered = Profile::LoadOrRestore(path);
    check(recovered.writable && fs::exists(recovered.damagedCopy), "Damaged file missing");
    check(!recovered.profile.checkForUpdates && fs::exists(recovered.restoredFrom), "Previous copy missing");
    check(recovered.profile.Save(path, error), error);
    check(Profile::LoadOrRestore(path).error.empty(), "Failed to save recovered profile");
    for (const auto& entry : fs::directory_iterator(root))
        check(entry.path().filename().native().find(L".tmp-") == std::wstring::npos, "Temporary file left behind");
}

int main()
{
    auto root = fs::temp_directory_path() / (L"Summit-分類-" + std::to_wstring(GetCurrentProcessId()));
    if (!fs::create_directory(root)) return 2;
    int result = 0;
    try {
        exercise(root);
        std::cout << "Profile save, replacement and recovery passed.\n";
    } catch (const std::exception& error) {
        std::cerr << "Profile test failed: " << error.what() << '\n';
        result = 1;
    }
    fs::remove_all(root);
    return result;
}
