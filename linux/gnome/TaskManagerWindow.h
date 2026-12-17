// Summit for GNOME: the Task Manager (#640, docs/task-manager.md), as
// air/OS's Window › Task Manager: Summit's processes with their CPU and
// memory, refreshed every 2 s, with End Process, Unload and Reload.
#pragma once

#include <gtk/gtk.h>

namespace summit::gnome {

// Opens it, or brings the open one forward (one for all windows).
void ShowTaskManager(GtkWindow* parent);

} // namespace summit::gnome
