// Summit for GNOME: a message a screen reader reads out.

#pragma once

#include <gtk/gtk.h>

#include <cstring>

namespace summit::gnome {

// Without an accessibility bus GTK gives widgets a context meant for its own tests. GTK 4.14 (Ubuntu 24.04)
// calls a function that context does not have, and crashes. Nothing listens there, so nothing is said.
inline void Announce(GtkAccessible* from, const char* text, GtkAccessibleAnnouncementPriority priority)
{
    auto* context = gtk_accessible_get_at_context(from);
    if (!context)
        return;
    const bool heard = std::strcmp(G_OBJECT_TYPE_NAME(context), "GtkTestATContext");
    g_object_unref(context);
    if (heard)
        gtk_accessible_announce(from, text, priority);
}

} // namespace summit::gnome
