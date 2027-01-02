#pragma once
// The few POSIX calls the unit tests use, on Windows too, and the name of the
// system's SQLite, which some of them write databases with.
#ifdef _WIN32
#include <core/TimeCompat.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <process.h>
#include <random>
#include <string>
#include <utility>
#include <windows.h>
namespace summit {
constexpr const char* kSqliteLibrary = "winsqlite3.dll";
}
using summit::gmtime_r;
using summit::localtime_r;
constexpr int RTLD_NOW = 0;
inline void* dlopen(const char* name, int) { return reinterpret_cast<void*>(LoadLibraryExA(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)); }
inline void* dlsym(void* library, const char* name) { return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name)); }
inline int dlclose(void* library) { return FreeLibrary(static_cast<HMODULE>(library)) ? 0 : -1; }
inline int getpid() { return _getpid(); }
inline int setenv(const char* name, const char* value, int)
{
    // The C library knows time zones by their rules only (and only the USA's
    // for summer time), not by name.
    constexpr std::pair<const char*, const char*> kZones[] = { { "UTC", "UTC0" }, { "America/New_York", "EST5EDT" },
        { "America/St_Johns", "NST3:30NDT" }, { "Asia/Kathmandu", "NPT-5:45" } };
    if (std::string(name) == "TZ") {
        for (const auto& [zone, rule] : kZones)
            if (std::string(value) == zone) value = rule;
    }
    return _putenv_s(name, value);
}
inline int unsetenv(const char* name) { return _putenv_s(name, ""); }
inline FILE* popen(const char* command, const char* mode) { return _popen(command, mode); }
inline int pclose(FILE* pipe) { return _pclose(pipe); }
// The tests' folder may be one that only POSIX systems have, as /tmp.
inline char* mkdtemp(char* path)
{
    const std::string base(path, std::string(path).size() - 6);
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(base).parent_path(), error);
    std::random_device random;
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::string name = base;
        for (int i = 0; i < 6; ++i) name += "abcdefghijklmnopqrstuvwxyz"[random() % 26];
        if (std::filesystem::create_directory(name, error)) {
            name.copy(path, name.size());
            return path;
        }
    }
    return nullptr;
}
#else
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <string>
#include <unistd.h>
namespace summit {
#ifdef __APPLE__
constexpr const char* kSqliteLibrary = "/usr/lib/libsqlite3.dylib";
#elif defined(__ANDROID__)
constexpr const char* kSqliteLibrary = "libsqlite.so";
#else
constexpr const char* kSqliteLibrary = "libsqlite3.so.0";
#endif
}
#endif

namespace summit {
// Windows without Developer Mode or the symlink privilege still runs the
// rest of the test. Unexpected fixture errors must remain failures.
inline bool MakeTestSymlink(const std::filesystem::path& target, const std::filesystem::path& link, bool directory = false)
{
    std::error_code error;
    if (directory) std::filesystem::create_directory_symlink(target, link, error);
    else std::filesystem::create_symlink(target, link, error);
#ifdef _WIN32
    if (error == std::error_code(ERROR_PRIVILEGE_NOT_HELD, std::system_category())) {
        std::fprintf(stderr, "No Windows symlink privilege, skipping link check for %s\n", link.filename().string().c_str());
        return false;
    }
#endif
    if (error) throw std::filesystem::filesystem_error("creating test symlink", target, link, error);
    return true;
}

// A new folder of the test's own; empty if there cannot be one. Not in /tmp by
// name: Android has none.
inline std::string MakeTestFolder(const std::string& name)
{
    std::error_code error;
    auto path = (std::filesystem::temp_directory_path(error) / (name + "-XXXXXX")).string();
    return !error && mkdtemp(path.data()) ? path : std::string();
}
}
