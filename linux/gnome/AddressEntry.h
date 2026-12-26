#pragma once

#include <gtk/gtk.h>

namespace summit::gnome {

// A GtkEntry for addresses: while it doesn't have the focus and is too narrow
// for the host, it draws what AddressForRoom (core/PageAddress.h) leaves of the
// address (#1332). Its text, for screen readers too, stays the whole address.
GtkWidget* NewAddressEntry();

} // namespace summit::gnome
