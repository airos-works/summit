#include "ImportDatabase.h"
#include <cstdio>
#include <random>
#include <type_traits>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <sys/stat.h>

namespace summit {
namespace {
#ifdef _WIN32
void* Load(const std::string& name)
{
    // Windows' own SQLite, from its system folder only.
    const std::wstring wide(name.begin(), name.end());
    return LoadLibraryExW(wide.empty() ? L"winsqlite3.dll" : wide.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
}
void* Symbol(void* library, const char* name) { return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name)); }
void Unload(void* library) { FreeLibrary(static_cast<HMODULE>(library)); }
#else
void* Load(const std::string& name)
{
#ifdef __HAIKU__
    const char* standard = "/boot/system/lib/libsqlite3.so.0";
#elif defined(__APPLE__)
    const char* standard = "/usr/lib/libsqlite3.dylib";
#else
    const char* standard = "libsqlite3.so.0";
#endif
    return dlopen(name.empty() ? standard : name.c_str(), RTLD_NOW | RTLD_LOCAL);
}
void* Symbol(void* library, const char* name) { return dlsym(library, name); }
void Unload(void* library) { dlclose(library); }
#endif

// The size and time of a database and its log: the same before and after
// a copy, or the browser wrote in between.
std::string Stamp(const std::filesystem::path& source)
{
    std::string stamp;
    for (const char* suffix : {"", "-wal", "-journal"}) {
        auto path = source;
        path += suffix;
        std::error_code missing, ignored;
        const auto size = std::filesystem::file_size(path, missing);
        if (missing) stamp += "-,";
        else stamp += std::to_string(size) + ":"
            + std::to_string(static_cast<long long>(std::filesystem::last_write_time(path, ignored).time_since_epoch().count())) + ",";
    }
    return stamp;
}

bool MakePrivate(const std::filesystem::path& directory)
{
#ifdef _WIN32
    // The user's own temporary folder is private already.
    std::error_code code;
    return std::filesystem::create_directory(directory, code) && !code;
#else
    // Closed to others from the start: air/OS web processes run as another
    // account (#522).
    return mkdir(directory.c_str(), 0700) == 0;
#endif
}

}

std::string PathText(const std::filesystem::path& path)
{
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

int64_t FileTime(const std::filesystem::path& path)
{
#ifdef _WIN32
    struct _stat64 info;
    return _wstat64(path.c_str(), &info) == 0 ? info.st_mtime : 0;
#else
    struct stat info;
    return stat(path.c_str(), &info) == 0 ? info.st_mtime : 0;
#endif
}

ImportDatabase::ImportDatabase(const std::string& library)
{
    fLibrary = Load(library);
    if (!fLibrary) return;
    auto load = [this](auto& function, const char* name) {
        function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(Symbol(fLibrary, name));
        return function != nullptr;
    };
    fLoaded = load(fOpen, "sqlite3_open_v2") && load(fClose, "sqlite3_close") && load(fPrepare, "sqlite3_prepare_v2")
        && load(fStep, "sqlite3_step") && load(fFinalize, "sqlite3_finalize") && load(fInt64, "sqlite3_column_int64")
        && load(fBlob, "sqlite3_column_blob") && load(fBytes, "sqlite3_column_bytes") && load(fMessage, "sqlite3_errmsg")
        && load(fBindText, "sqlite3_bind_text") && load(fBindInt64, "sqlite3_bind_int64") && load(fBindDouble, "sqlite3_bind_double")
        && load(fBusyTimeout, "sqlite3_busy_timeout") && load(fChanges, "sqlite3_changes");
}

ImportDatabase::~ImportDatabase()
{
    if (fDatabase) fClose(fDatabase);
    if (fLibrary) Unload(fLibrary);
    std::error_code ignored;
    if (!fDirectory.empty()) std::filesystem::remove_all(fDirectory, ignored);
}

bool ImportDatabase::Copy(const std::filesystem::path& source, std::string& error)
{
    std::random_device random;
    char name[40];
    std::snprintf(name, sizeof name, "summit-import-%08x%08x", unsigned(random()), unsigned(random()));
    std::error_code code;
    const auto directory = std::filesystem::temp_directory_path(code) / name;
    if (code || !MakePrivate(directory)) {
        error = "Could not make a folder for the copy of " + PathText(source.filename()) + ".";
        return false;
    }
    fDirectory = directory;
    const auto copy = fDirectory / "copy.sqlite";
    for (int attempt = 0; attempt < 4; ++attempt) {
        const auto before = Stamp(source);
        constexpr auto replace = std::filesystem::copy_options::overwrite_existing;
        std::filesystem::copy_file(source, copy, replace, code);
        if (code) {
            error = "Could not copy " + PathText(source.filename()) + ": " + code.message();
            return false;
        }
        for (const char* suffix : {"-wal", "-journal"}) {
            auto from = source, to = copy;
            from += suffix;
            to += suffix;
            std::error_code ignored;
            std::filesystem::remove(to, ignored);
            if (std::filesystem::exists(from, ignored)) std::filesystem::copy_file(from, to, replace, ignored);
        }
        if (Stamp(source) == before) break;
    }
    return true;
}

bool ImportDatabase::Open(const std::filesystem::path& source, std::string& error)
{
    if (!fLoaded) { error = "SQLite (libsqlite3) is not installed, so this database cannot be read."; return false; }
    if (!Copy(source, error)) return false;
    // Writable, so SQLite can apply the log to the copy.
    constexpr int kReadWrite = 0x2;
    const auto path = (fDirectory / "copy.sqlite").u8string();
    if (fOpen(reinterpret_cast<const char*>(path.c_str()), &fDatabase, kReadWrite, nullptr) != 0) {
        error = fDatabase ? fMessage(fDatabase) : "could not open the database";
        return false;
    }
    return true;
}

bool ImportDatabase::OpenInPlace(const std::filesystem::path& path, std::string& error)
{
    if (!fLoaded) { error = "SQLite is not installed."; return false; }
    constexpr int kReadWrite = 0x2; // never makes the file
    const auto name = path.u8string();
    if (fOpen(reinterpret_cast<const char*>(name.c_str()), &fDatabase, kReadWrite, nullptr) != 0) {
        error = fDatabase ? fMessage(fDatabase) : "could not open the database";
        return false;
    }
    fBusyTimeout(fDatabase, 2000);
    return true;
}

bool ImportDatabase::Run(const std::string& sql, std::initializer_list<Value> values, int* changed, std::string& error)
{
    void* statement = nullptr;
    if (fPrepare(fDatabase, sql.c_str(), -1, &statement, nullptr) != 0) { error = fMessage(fDatabase); return false; }
    int index = 0, status = 0;
    for (const auto& value : values) {
        ++index;
        if (const auto* number = std::get_if<int64_t>(&value)) status = fBindInt64(statement, index, *number);
        else if (const auto* real = std::get_if<double>(&value)) status = fBindDouble(statement, index, *real);
        else {
            // Alive until the statement is finalized: not copied.
            const auto text = std::get<std::string_view>(value);
            status = fBindText(statement, index, text.data() ? text.data() : "", int(text.size()), nullptr);
        }
        if (status) break;
    }
    constexpr int kDone = 101, kRow = 100;
    if (!status) while ((status = fStep(statement)) == kRow) { }
    const bool ok = status == kDone;
    if (!ok) error = fMessage(fDatabase);
    else if (changed) *changed = fChanges(fDatabase);
    fFinalize(statement);
    return ok;
}

bool ImportDatabase::Query(const std::string& sql, const std::function<void(void*)>& row, std::string& error)
{
    void* statement = nullptr;
    if (fPrepare(fDatabase, sql.c_str(), -1, &statement, nullptr) != 0) { error = fMessage(fDatabase); return false; }
    constexpr int kRow = 100, kDone = 101;
    int status;
    while ((status = fStep(statement)) == kRow) row(statement);
    if (status != kDone) error = fMessage(fDatabase);
    fFinalize(statement);
    return status == kDone;
}

bool ImportDatabase::HasTable(const std::string& name)
{
    bool found = false;
    std::string ignored;
    return Query("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = '" + name + "'", [&](void*) { found = true; }, ignored) && found;
}

bool ImportDatabase::HasColumn(const std::string& table, const std::string& name)
{
    bool found = false;
    std::string ignored;
    return Query("PRAGMA table_info(" + table + ")", [&](void* row) { found |= Text(row, 1) == name; }, ignored) && found;
}

std::string ImportDatabase::Text(void* statement, int column)
{
    // The blob first: asking for it after the size could convert the value.
    const auto* data = static_cast<const char*>(fBlob(statement, column));
    return data ? std::string(data, size_t(fBytes(statement, column))) : std::string();
}
}
