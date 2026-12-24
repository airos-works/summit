// Summit for GNOME: a window above other programs' windows. Only X11 lets a
// program ask for it.
#pragma once

#include <gtk/gtk.h>

namespace summit::gnome {

bool CanKeepAbove();
// For a window that is shown; the window manager forgets it when it is hidden.
void KeepAbove(GtkWidget* window, bool above);

} // namespace summit::gnome
