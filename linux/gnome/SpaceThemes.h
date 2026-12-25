#pragma once
// Spaces' themes on GNOME (#1035): the column of the vertical tabs' sidebar,
// which draws one behind what is in it. src/core/SpaceTheme.h.
#include "core/SpaceTheme.h"

#include <gtk/gtk.h>

#include <optional>

namespace summit::gnome {
// A vertical box. Its texts, faded ones with the class dim-label, stay
// readable on the theme.
GtkWidget* NewThemeColumn();
// The desktop's own colours, light or dark, and changes with them; `preview`
// shows it in the light (false) or dark (true) colours whatever the desktop's
// are. True when the theme is shown weaker than it was chosen.
bool SetColumnTheme(GtkWidget* column, const std::optional<summit::SpaceTheme>&, std::optional<bool> preview = {});
}
