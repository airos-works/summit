#include "Browser.h"
#include <system_error>

// The engine's files are in the profile's Data folder (dataStore() in
// Browser.cpp, engine/windows/profile-folders.patch). This one is about files
// of older versions.
namespace summit::win {
namespace {
// Never through a link that something else put there.
bool plainFolder(const fs::path& folder)
{
    const DWORD attributes = GetFileAttributesW(folder.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}
}

void tidyEngineFolders(const fs::path& localAppData, const fs::path& data, bool firstProfile)
{
    const auto vendor = localAppData / L"Apple Computer", old = vendor / L"WebKit";
    if (!plainFolder(vendor) || !plainFolder(old)) return;
    std::error_code error;
    // The engine makes what it needs of them anew.
    for (const wchar_t* name : { L"AlternativeServices", L"ResourceMonitorThrottler", L"IsolatedSites" })
        if (plainFolder(old / name)) fs::remove_all(old / name, error);
    // The device identifiers that sites know stay the same, in the one profile
    // there was.
    if (firstProfile)
        for (const wchar_t* name : { L"DeviceIdHashSalts", L"MediaKeyStorage" }) {
            if (!plainFolder(old / name)) continue;
            if (fs::exists(data / name, error) || !MoveFileExW((old / name).c_str(), (data / name).c_str(), 0)) fs::remove_all(old / name, error);
        }
    // Only when nothing is left in them.
    RemoveDirectoryW(old.c_str());
    RemoveDirectoryW(vendor.c_str());
}
}
