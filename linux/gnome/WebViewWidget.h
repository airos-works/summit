// Summit for GNOME: the engine (WPE WebKit) inside GTK 4.
//
// The engine draws each page in its web process into DMA-BUF (or, without a
// GPU, shared memory) buffers through the WPE Platform API. This file is the
// GTK platform for it: SummitWebViewWidget shows a page's buffers as GTK
// textures (zero-copy, and offloaded to the compositor where GTK can), and
// turns GTK's input, focus, size, scale and window state into WPE's.
// Linux has no WPE platform for GTK upstream (WebKitGTK is a separate port);
// Summit uses WPE on Linux as on Android, so both desktops and phones run the
// same engine build (docs/linux.md).
#pragma once

#include <gtk/gtk.h>
#include <wpe/webkit.h>

G_BEGIN_DECLS

#define SUMMIT_TYPE_WEB_VIEW_WIDGET (summit_web_view_widget_get_type())
G_DECLARE_FINAL_TYPE(SummitWebViewWidget, summit_web_view_widget, SUMMIT, WEB_VIEW_WIDGET, GtkWidget)

// The WPE display for GTK, made the engine's primary display on first use.
// Web views must be created with it ("display" property).
WPEDisplay* summit_wpe_display_gtk_get(void);

// A widget showing web_view, which must have been created on the GTK display.
// The widget holds a reference to it.
GtkWidget* summit_web_view_widget_new(WebKitWebView* web_view);
// A widget for a view no web view has (the Web Inspector's); its window
// takes the view's title. It keeps a reference to the view.
GtkWidget* summit_web_view_widget_new_for_view(WPEView* view);
// The widget's web view (null for one made from a view).
WebKitWebView* summit_web_view_widget_get_web_view(SummitWebViewWidget* widget);
// Where the pointer was last over the widget (for menus the page opens).
void summit_web_view_widget_get_pointer(SummitWebViewWidget* widget, double* x, double* y);
// Whether frames may go to the compositor as a subsurface (on by default).
// Off for tiles (#336): an offloaded frame did not follow a tile's resize.
// Responsive Design Mode (#155): the page at width x height (CSS pixels;
// 0 x 0: the widget's size), at most the widget's, centred over grey.
void summit_web_view_widget_set_page_size(SummitWebViewWidget* widget, int width, int height);
// The page's size now.
void summit_web_view_widget_get_page_area(SummitWebViewWidget* widget, int* width, int* height);
void summit_web_view_widget_set_offload(SummitWebViewWidget* widget, gboolean enabled);

G_END_DECLS
