#include "PrivateDialogs.h"

#include <map>
#include <string>

namespace summit::gnome {

// GTK's dialog adds the file to its list a moment after it closed, and writes
// the list a quarter of a second later: taken out before that, it is on no
// disk. The desktop's own dialog (a portal) writes it in another process.
void PrivateDialogs::chose(GFile* file) const
{
    static std::map<std::string, gint64> waiting; // address, until when
    static guint timer = 0;
    g_autofree char* path = file ? g_file_get_path(file) : nullptr;
    if (!path || fBefore.had(path))
        return;
    fBefore.keepOut(path);
    g_autofree char* uri = g_file_get_uri(file);
    waiting[uri] = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    const GSourceFunc look = [](gpointer) -> gboolean {
        auto* manager = gtk_recent_manager_get_default();
        std::erase_if(waiting, [&](const auto& entry) {
            if (gtk_recent_manager_has_item(manager, entry.first.c_str()))
                gtk_recent_manager_remove_item(manager, entry.first.c_str(), nullptr);
            return entry.second < g_get_monotonic_time();
        });
        if (!waiting.empty())
            return G_SOURCE_CONTINUE;
        timer = 0;
        return G_SOURCE_REMOVE;
    };
    if (!timer)
        timer = g_timeout_add_full(G_PRIORITY_HIGH, 10, look, nullptr, nullptr);
}

} // namespace summit::gnome
