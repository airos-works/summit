#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace summit {
// A path as UTF-8 on every platform, and a file's time (seconds, 0 unknown).
std::string PathText(const std::filesystem::path& path);
int64_t FileTime(const std::filesystem::path& path);

// Reading another browser's SQLite database, for BookmarkIO and
// BrowserImport. SQLite is not linked: the system's library is loaded when
// an import needs it ("" for this platform's own).
//
// The browser that owns a database may be running and holding it, with its
// latest changes in the write-ahead log beside it. So a copy of both is
// read, in a folder only this user can open, and removed with this object.
class ImportDatabase {
public:
    explicit ImportDatabase(const std::string& library);
    ~ImportDatabase();
    ImportDatabase(const ImportDatabase&) = delete;
    ImportDatabase& operator=(const ImportDatabase&) = delete;

    bool Open(const std::filesystem::path& source, std::string& error);
    // Calls row(statement) for each row; the columns are read with the
    // functions below.
    bool Query(const std::string& sql, const std::function<void(void*)>& row, std::string& error);
    bool HasTable(const std::string& name);
    bool HasColumn(const std::string& table, const std::string& name);
    int64_t Int(void* statement, int column) { return fInt64(statement, column); }
    // Text or a blob, "" for NULL.
    std::string Text(void* statement, int column);

private:
    bool Copy(const std::filesystem::path& source, std::string& error);

    void* fLibrary = nullptr;
    void* fDatabase = nullptr;
    bool fLoaded = false;
    std::filesystem::path fDirectory;
    int (*fOpen)(const char*, void**, int, const char*) = nullptr;
    int (*fClose)(void*) = nullptr;
    int (*fPrepare)(void*, const char*, int, void**, const char**) = nullptr;
    int (*fStep)(void*) = nullptr;
    int (*fFinalize)(void*) = nullptr;
    long long (*fInt64)(void*, int) = nullptr;
    const void* (*fBlob)(void*, int) = nullptr;
    int (*fBytes)(void*, int) = nullptr;
    const char* (*fMessage)(void*) = nullptr;
};
}
