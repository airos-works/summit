#pragma once
// A widget's child, moved down as a whole without being laid out anew: the
// page below the bars while these slide away or come back (#732).
#include <gtk/gtk.h>

namespace summit::gnome {

GtkWidget* NewSlidePane(GtkWidget* child);
// In pixels from the top; the lower end is cut off.
void SetSlidePaneOffset(GtkWidget* pane, int offset);

} // namespace summit::gnome
