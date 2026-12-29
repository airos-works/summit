#include "SiteIconStore.h"
#include "core/LogText.h"

#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>

namespace summit::desktop {
namespace {

constexpr const char* kMark = "summit-cleared";

std::filesystem::path FolderOf(WebKitNetworkSession* session)
{
    auto* manager = webkit_network_session_get_website_data_manager(session);
    const char* cache = webkit_website_data_manager_is_ephemeral(manager) ? nullptr : webkit_website_data_manager_get_base_cache_directory(manager);
    return cache && *cache ? std::filesystem::path(cache) / "icondatabase" : std::filesystem::path();
}

void Mark(const std::filesystem::path& folder)
{
    std::ofstream(folder / kMark) << "1\n";
}

// The engine deletes its rows and rebuilds the file, but in write-ahead mode
// the old pages stay in the log beside it. Copies the log into the database
// and cuts it to nothing. Off the main thread: it writes to the disk.
bool EmptyLog(const std::filesystem::path& database)
{
    // The library the engine itself uses.
    void* library = dlopen("libsqlite3.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!library)
        return false;
    struct Row {
        static int read(void* busy, int count, char** values, char**)
        {
            *static_cast<bool*>(busy) = !(count > 0 && values[0] && std::string(values[0]) == "0");
            return 0;
        }
    };
    auto* open = reinterpret_cast<int (*)(const char*, void**, int, const char*)>(dlsym(library, "sqlite3_open_v2"));
    auto* wait = reinterpret_cast<int (*)(void*, int)>(dlsym(library, "sqlite3_busy_timeout"));
    auto* run = reinterpret_cast<int (*)(void*, const char*, int (*)(void*, int, char**, char**), void*, char**)>(dlsym(library, "sqlite3_exec"));
    auto* close = reinterpret_cast<int (*)(void*)>(dlsym(library, "sqlite3_close"));
    bool busy = true;
    if (open && wait && run && close) {
        void* connection = nullptr;
        constexpr int kReadWrite = 2; // SQLITE_OPEN_READWRITE
        if (open(database.c_str(), &connection, kReadWrite, nullptr) == 0) {
            wait(connection, 1000);
            if (run(connection, "PRAGMA wal_checkpoint(TRUNCATE)", Row::read, &busy, nullptr) != 0)
                busy = true;
        }
        close(connection);
    }
    dlclose(library);
    return !busy;
}

void Prepare(const std::filesystem::path& folder)
{
    std::error_code error;
    if (std::filesystem::exists(folder / kMark, error))
        return;
    std::filesystem::remove_all(folder, error);
    if (error) {
        g_warning("Summit: the site icons could not be cleared: %s", log::Plain(error.message()));
        return;
    }
    std::filesystem::create_directories(folder, error);
    std::filesystem::permissions(folder, std::filesystem::perms::owner_all, error);
    Mark(folder);
}

struct Clearing {
    std::filesystem::path folder;
    std::function<void()> done;
};

} // namespace

void PrepareSiteIcons(WebKitNetworkSession* session)
{
    if (const auto folder = FolderOf(session); !folder.empty())
        Prepare(folder);
}

void PrepareContainerSiteIcons(const std::filesystem::path& folder)
{
    std::error_code error;
    for (std::filesystem::directory_iterator each(folder, error), end; !error && each != end; each.increment(error)) {
        const auto icons = each->path() / "icondatabase";
        std::error_code missing;
        if (std::filesystem::exists(icons, missing))
            Prepare(icons);
    }
}

void ClearSiteIcons(WebKitNetworkSession* session, std::function<void()> done)
{
    auto* database = webkit_website_data_manager_get_favicon_database(webkit_network_session_get_website_data_manager(session));
    const auto folder = FolderOf(session);
    if (!database || folder.empty()) {
        if (done)
            done();
        return;
    }
    std::error_code error;
    std::filesystem::remove(folder / kMark, error);
    webkit_favicon_database_clear(database);
    // Clearing does not say when it is done. A question is answered after it.
    webkit_favicon_database_get_page_icons(database, "https://summit.invalid/", nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
        if (auto* icons = webkit_favicon_database_get_page_icons_finish(WEBKIT_FAVICON_DATABASE(source), result, nullptr))
            webkit_image_list_unref(icons);
        GTask* task = g_task_new(nullptr, nullptr, [](GObject*, GAsyncResult*, gpointer data) {
            std::unique_ptr<Clearing> clearing(static_cast<Clearing*>(data));
            if (clearing->done)
                clearing->done();
        }, data);
        g_task_set_task_data(task, data, nullptr);
        g_task_run_in_thread(task, [](GTask* task, gpointer, gpointer data, GCancellable*) {
            const auto& folder = static_cast<Clearing*>(data)->folder;
            if (EmptyLog(folder / "WebpageIcons.db"))
                Mark(folder);
            else
                g_message("Summit: the site icons are cleared at the next start");
            g_task_return_boolean(task, TRUE);
        });
        g_object_unref(task);
    }, new Clearing { folder, std::move(done) });
}

}
