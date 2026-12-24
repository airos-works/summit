#include "gnome/KeepAbove.h"

#if defined(SUMMIT_HAS_X11) && defined(GDK_WINDOWING_X11)
#include <gdk/x11/gdkx.h>
#endif

namespace summit::gnome {

bool CanKeepAbove()
{
#if defined(SUMMIT_HAS_X11) && defined(GDK_WINDOWING_X11)
    return GDK_IS_X11_DISPLAY(gdk_display_get_default());
#else
    return false;
#endif
}

void KeepAbove(GtkWidget* window, bool above)
{
#if defined(SUMMIT_HAS_X11) && defined(GDK_WINDOWING_X11)
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    auto* display = gtk_widget_get_display(window);
    auto* surface = gtk_native_get_surface(GTK_NATIVE(window));
    if (!GDK_IS_X11_DISPLAY(display) || !surface)
        return;
    Display* x = gdk_x11_display_get_xdisplay(display);
    XEvent event {};
    event.xclient.type = ClientMessage;
    event.xclient.window = gdk_x11_surface_get_xid(surface);
    event.xclient.message_type = gdk_x11_get_xatom_by_name_for_display(display, "_NET_WM_STATE");
    event.xclient.format = 32;
    event.xclient.data.l[0] = above ? 1 : 0; // add or remove
    event.xclient.data.l[1] = static_cast<long>(gdk_x11_get_xatom_by_name_for_display(display, "_NET_WM_STATE_ABOVE"));
    event.xclient.data.l[3] = 1; // an application
    XSendEvent(x, gdk_x11_display_get_xrootwindow(display), False, SubstructureRedirectMask | SubstructureNotifyMask, &event);
    XFlush(x);
    G_GNUC_END_IGNORE_DEPRECATIONS
#endif
}

} // namespace summit::gnome
