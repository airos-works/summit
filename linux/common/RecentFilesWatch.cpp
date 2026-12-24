// Keeps private windows' files out of the desktop's list of recent files while
// others may still write it (RecentFiles.h).
#include "common/RecentFiles.h"

#include <glib.h>
#include <sys/stat.h>

#include <fstream>
#include <iterator>
#include <map>

namespace summit::desktop {

namespace {

struct Watch {
    std::map<std::string, gint64> until; // path, monotonic time
    struct stat seen { };
    gint64 newest = 0; // when a file was last named
    guint timer = 0;

    void look()
    {
        struct stat now;
        const auto file = RecentFiles::File();
        if (stat(file.c_str(), &now))
            return;
        if (now.st_ino == seen.st_ino && now.st_size == seen.st_size && now.st_mtim.tv_sec == seen.st_mtim.tv_sec && now.st_mtim.tv_nsec == seen.st_mtim.tv_nsec)
            return;
        std::set<std::string> paths;
        for (const auto& [path, end] : until)
            paths.insert(path);
        if (RecentFiles::Remove(file, paths))
            seen = now;
    }
};

Watch& TheWatch()
{
    static Watch watch;
    return watch;
}

} // namespace

std::filesystem::path RecentFiles::File() { return std::filesystem::path(g_get_user_data_dir()) / "recently-used.xbel"; }

RecentFiles::RecentFiles()
{
    std::ifstream in(File(), std::ios::binary);
    fBefore = Paths(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
}

void RecentFiles::keepOut(const std::string& path, unsigned seconds) const
{
    if (path.empty() || had(path))
        return;
    auto& watch = TheWatch();
    auto& until = watch.until[path];
    until = std::max(until, g_get_monotonic_time() + gint64(seconds) * G_USEC_PER_SEC);
    watch.newest = g_get_monotonic_time();
    watch.seen = { };
    watch.look();
    if (watch.timer)
        return;
    watch.timer = g_timeout_add(100, [](gpointer) -> gboolean {
        auto& watch = TheWatch();
        watch.look();
        std::erase_if(watch.until, [now = g_get_monotonic_time()](const auto& entry) { return entry.second < now; });
        if (!watch.until.empty())
            return G_SOURCE_CONTINUE;
        watch.timer = 0;
        return G_SOURCE_REMOVE;
    }, nullptr);
}

void RecentFiles::Finish()
{
    // Another process (the desktop's own dialog) writes its list a moment
    // after the dialog closed, and nobody looks once Summit is gone.
    auto& watch = TheWatch();
    while (!watch.until.empty()) {
        watch.look();
        if (g_get_monotonic_time() > watch.newest + 3 * G_USEC_PER_SEC)
            return;
        g_usleep(50000);
    }
}

} // namespace summit::desktop
