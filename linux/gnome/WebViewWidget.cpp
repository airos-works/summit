// Summit for GNOME: the WPE Platform for GTK 4 (see WebViewWidget.h).
#include "WebViewWidget.h"

#include "common/Browser.h"
#include "common/CaretPlace.h"
#include "common/FrameFence.h"
#include "common/FrameStats.h"
#include "common/Keymap.h"
#include "common/PageDrops.h"
#include "common/PageMouse.h"
#include "common/PagePinch.h"
#include "common/PageCommands.h"
#include "core/LogText.h"

#include <epoxy/egl.h>
#include <gio/gio.h>
#include <wpe/wpe-platform.h>

#if GTK_CHECK_VERSION(4, 14, 0) && defined(GTK_ACCESSIBILITY_ATSPI)
#define SUMMIT_PAGE_ACCESSIBLE 1
#include <gtk/a11y/gtkatspi.h>
#endif

#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/wayland/gdkwayland.h>
#endif
#ifdef GDK_WINDOWING_X11
#include <gdk/x11/gdkx.h>
#include <adwaita.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

#ifndef EGL_DRM_RENDER_NODE_FILE_EXT
#define EGL_DRM_RENDER_NODE_FILE_EXT 0x3377
#endif

// ---------------------------------------------------------------- types

G_BEGIN_DECLS

// The engine's: the desktop's primary selection, as a clipboard (#804).
void webkit_summit_set_primary_selection(WPEClipboard*);

#define SUMMIT_TYPE_WPE_DISPLAY_GTK (summit_wpe_display_gtk_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEDisplayGtk, summit_wpe_display_gtk, SUMMIT, WPE_DISPLAY_GTK, WPEDisplay)

#define SUMMIT_TYPE_WPE_VIEW_GTK (summit_wpe_view_gtk_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEViewGtk, summit_wpe_view_gtk, SUMMIT, WPE_VIEW_GTK, WPEView)

#define SUMMIT_TYPE_WPE_TOPLEVEL_GTK (summit_wpe_toplevel_gtk_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEToplevelGtk, summit_wpe_toplevel_gtk, SUMMIT, WPE_TOPLEVEL_GTK, WPEToplevel)

#define SUMMIT_TYPE_WPE_SCREEN_GTK (summit_wpe_screen_gtk_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEScreenGtk, summit_wpe_screen_gtk, SUMMIT, WPE_SCREEN_GTK, WPEScreen)

#define SUMMIT_TYPE_WPE_CLIPBOARD_GTK (summit_wpe_clipboard_gtk_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEClipboardGtk, summit_wpe_clipboard_gtk, SUMMIT, WPE_CLIPBOARD_GTK, WPEClipboard)

#define SUMMIT_TYPE_WPE_IM_CONTEXT_GTK (summit_wpe_im_context_gtk_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEIMContextGtk, summit_wpe_im_context_gtk, SUMMIT, WPE_IM_CONTEXT_GTK, WPEInputMethodContext)

#define SUMMIT_TYPE_WPE_VIEW_ACCESSIBLE_GTK (summit_wpe_view_accessible_gtk_get_type())
G_DECLARE_FINAL_TYPE(SummitWPEViewAccessibleGtk, summit_wpe_view_accessible_gtk, SUMMIT, WPE_VIEW_ACCESSIBLE_GTK, GObject)

G_END_DECLS

struct _SummitWPEDisplayGtk {
    WPEDisplay parent;
    GdkDisplay* gdkDisplay;
    EGLDisplay eglDisplay;
    WPEDRMDevice* drmDevice;
    WPEBufferFormats* formats;
    GPtrArray* screens; // SummitWPEScreenGtk, in the order of gdk_display_get_monitors()
    gulong monitorsChangedId;
};

struct _SummitWPEViewGtk {
    WPEView parent;
    SummitWebViewWidget* widget; // not owned: the widget clears it when it goes
    // The last frame shown when the view lost its widget (a tab moving to
    // another window): its next widget shows it until the page draws again,
    // since a page that does not change draws nothing.
    GdkTexture* lastFrame;
    // The page's accessibility tree: the web process's AT-SPI root ("bus
    // name:path", wpe_view_accessible_bind), which the widget showing the
    // view embeds as its accessible child.
    char* plugID;
    GObject* accessible; // SummitWPEViewAccessibleGtk
    // The input method context the engine made with the view, before it had a
    // widget, and keeps with it through every later one (weak).
    SummitWPEIMContextGtk* imContext;
};

struct _SummitWPEViewAccessibleGtk {
    GObject parent;
    SummitWPEViewGtk* view; // not owned: the view outlives it
};

struct _SummitWPEToplevelGtk {
    WPEToplevel parent;
    GtkWindow* window; // weak
    GdkSurface* surface; // weak
    gulong windowSignals[4];
    gulong surfaceScaleId;
    // The page's title (wpe_toplevel_set_title), the window's own only for a
    // view in a window of its own (the Web Inspector's): tabs' windows have
    // the browser's titles.
    char* title;
    bool titlesWindow;
};

struct _SummitWPEScreenGtk {
    WPEScreen parent;
    GdkMonitor* monitor;
};

struct _SummitWPEClipboardGtk {
    WPEClipboard parent;
    GdkClipboard* clipboard;
    bool settingLocal; // a page's copy is on its way to GDK
    gulong changedId;
};

struct _SummitWPEIMContextGtk {
    WPEInputMethodContext parent;
    GtkIMContext* context;
    bool focused; // a text field of the page has the focus, and the page too
    bool composing; // it has text that is not committed yet
    GdkRectangle caret; // as the engine says it (CaretPlace.h)
    int caretOffsetX, caretOffsetY;
    // The text around the caret, for input methods that ask (byte offsets).
    char* surrounding;
    guint surroundingLength, surroundingCursor, surroundingSelection;
};

struct _SummitWebViewWidget {
    GtkWidget parent;
    WebKitWebView* webView; // null for a view without one (the Web Inspector's)
    WPEView* view;
    bool holdsView; // a reference to view (no web view keeps it)
    GtkWidget* offload; // GtkGraphicsOffload around picture
    GtkWidget* picture;
    GdkTexture* texture; // what picture shows (owned by picture)
    WPEBuffer* renderedPending; // painted at the next frame; then rendered
    gulong afterPaintId;
    GdkFrameClock* frameClock;
    summit::desktop::frames::FrameFence fence;
    GdkEvent* keyEvent; // the key being given to the engine, which asks the input method first
    double lastX, lastY;
    bool pointerInside;
    // Responsive Design Mode (#155): the page's size (0: the widget's), and
    // where the page is in the widget (centred over a grey background).
    int pageWidth, pageHeight;
    int pageX, pageY;
    summit::desktop::PageMouse* mouse; // gestures and extra buttons (#717)
    GdkDrag* drag; // what the page drags, for the desktop (#756)
    bool dragDropped; // it ended here
    // The page's accessibility tree, in the web process (the view's plugID).
    GtkAccessible* pageAccessible;
};

G_DEFINE_FINAL_TYPE(SummitWPEDisplayGtk, summit_wpe_display_gtk, WPE_TYPE_DISPLAY)
G_DEFINE_FINAL_TYPE(SummitWPEViewGtk, summit_wpe_view_gtk, WPE_TYPE_VIEW)
G_DEFINE_FINAL_TYPE(SummitWPEToplevelGtk, summit_wpe_toplevel_gtk, WPE_TYPE_TOPLEVEL)
G_DEFINE_FINAL_TYPE(SummitWPEScreenGtk, summit_wpe_screen_gtk, WPE_TYPE_SCREEN)
G_DEFINE_FINAL_TYPE(SummitWPEClipboardGtk, summit_wpe_clipboard_gtk, WPE_TYPE_CLIPBOARD)
G_DEFINE_FINAL_TYPE(SummitWPEIMContextGtk, summit_wpe_im_context_gtk, WPE_TYPE_INPUT_METHOD_CONTEXT)
static void summitWPEViewAccessibleGtkInterfaceInit(WPEViewAccessibleInterface*);
G_DEFINE_FINAL_TYPE_WITH_CODE(SummitWPEViewAccessibleGtk, summit_wpe_view_accessible_gtk, G_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE(WPE_TYPE_VIEW_ACCESSIBLE, summitWPEViewAccessibleGtkInterfaceInit))
static void summitWebViewWidgetAccessibleInterfaceInit(GtkAccessibleInterface*);
G_DEFINE_FINAL_TYPE_WITH_CODE(SummitWebViewWidget, summit_web_view_widget, GTK_TYPE_WIDGET,
    G_IMPLEMENT_INTERFACE(GTK_TYPE_ACCESSIBLE, summitWebViewWidgetAccessibleInterfaceInit))

static void summitWebViewWidgetPresentBuffer(SummitWebViewWidget*, WPEBuffer*, const WPERectangle*, guint);
static void summitWebViewWidgetSetPageAccessible(SummitWebViewWidget*, const char* plugID);
static void widgetClearPageAccessible(SummitWebViewWidget*);

// ---------------------------------------------------------------- screens

static void screenGtkUpdate(SummitWPEScreenGtk* screen)
{
    auto* wpeScreen = WPE_SCREEN(screen);
    GdkRectangle geometry;
    gdk_monitor_get_geometry(screen->monitor, &geometry);
    wpe_screen_set_position(wpeScreen, geometry.x, geometry.y);
    wpe_screen_set_size(wpeScreen, geometry.width, geometry.height);
    wpe_screen_set_physical_size(wpeScreen, gdk_monitor_get_width_mm(screen->monitor), gdk_monitor_get_height_mm(screen->monitor));
#if GTK_CHECK_VERSION(4, 14, 0)
    wpe_screen_set_scale(wpeScreen, gdk_monitor_get_scale(screen->monitor));
#else
    wpe_screen_set_scale(wpeScreen, gdk_monitor_get_scale_factor(screen->monitor));
#endif
    // mHz; WPE wants Hz x 1000 as well (wpe_screen_get_refresh_rate: "in mHz").
    wpe_screen_set_refresh_rate(wpeScreen, gdk_monitor_get_refresh_rate(screen->monitor));
}

static void screenGtkInvalidate(WPEScreen* wpeScreen)
{
    auto* screen = SUMMIT_WPE_SCREEN_GTK(wpeScreen);
    if (screen->monitor) {
        g_signal_handlers_disconnect_by_data(screen->monitor, screen);
        g_clear_object(&screen->monitor);
    }
    WPE_SCREEN_CLASS(summit_wpe_screen_gtk_parent_class)->invalidate(wpeScreen);
}

static void screenGtkDispose(GObject* object)
{
    auto* screen = SUMMIT_WPE_SCREEN_GTK(object);
    if (screen->monitor) {
        g_signal_handlers_disconnect_by_data(screen->monitor, screen);
        g_clear_object(&screen->monitor);
    }
    G_OBJECT_CLASS(summit_wpe_screen_gtk_parent_class)->dispose(object);
}

static void summit_wpe_screen_gtk_class_init(SummitWPEScreenGtkClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = screenGtkDispose;
    WPE_SCREEN_CLASS(klass)->invalidate = screenGtkInvalidate;
}

static void summit_wpe_screen_gtk_init(SummitWPEScreenGtk*) { }

static guint32 sNextScreenId = 1;

static SummitWPEScreenGtk* screenGtkNew(GdkMonitor* monitor)
{
    auto* screen = SUMMIT_WPE_SCREEN_GTK(g_object_new(SUMMIT_TYPE_WPE_SCREEN_GTK, "id", sNextScreenId++, nullptr));
    screen->monitor = GDK_MONITOR(g_object_ref(monitor));
    screenGtkUpdate(screen);
    auto update = +[](GdkMonitor*, GParamSpec*, gpointer data) { screenGtkUpdate(SUMMIT_WPE_SCREEN_GTK(data)); };
    g_signal_connect(monitor, "notify::geometry", G_CALLBACK(update), screen);
    g_signal_connect(monitor, "notify::scale", G_CALLBACK(update), screen);
    g_signal_connect(monitor, "notify::scale-factor", G_CALLBACK(update), screen);
    g_signal_connect(monitor, "notify::refresh-rate", G_CALLBACK(update), screen);
    return screen;
}

static SummitWPEScreenGtk* displayGtkScreenForMonitor(SummitWPEDisplayGtk* display, GdkMonitor* monitor)
{
    if (!monitor || !display->screens)
        return nullptr;
    for (guint i = 0; i < display->screens->len; ++i) {
        auto* screen = SUMMIT_WPE_SCREEN_GTK(g_ptr_array_index(display->screens, i));
        if (screen->monitor == monitor)
            return screen;
    }
    return nullptr;
}

static void displayGtkMonitorsChanged(GListModel* monitors, guint position, guint removed, guint added, SummitWPEDisplayGtk* display)
{
    for (guint i = 0; i < removed; ++i) {
        auto* screen = WPE_SCREEN(g_ptr_array_index(display->screens, position));
        g_object_ref(screen);
        g_ptr_array_remove_index(display->screens, position);
        wpe_display_screen_removed(WPE_DISPLAY(display), screen);
        g_object_unref(screen);
    }
    for (guint i = 0; i < added; ++i) {
        auto* monitor = GDK_MONITOR(g_list_model_get_item(monitors, position + i));
        auto* screen = screenGtkNew(monitor);
        g_object_unref(monitor);
        g_ptr_array_insert(display->screens, position + i, screen);
        wpe_display_screen_added(WPE_DISPLAY(display), WPE_SCREEN(screen));
    }
}

// ---------------------------------------------------------------- display

static EGLDisplay gtkEGLDisplay(GdkDisplay* display)
{
#ifdef GDK_WINDOWING_WAYLAND
    if (GDK_IS_WAYLAND_DISPLAY(display)) {
        if (auto egl = gdk_wayland_display_get_egl_display(display))
            return egl;
        // GTK draws with Vulkan, or has not set up GL: a connection of our own
        // to the same compositor finds the same GPU.
        auto* wlDisplay = gdk_wayland_display_get_wl_display(display);
        EGLDisplay egl = eglGetPlatformDisplayEXT(EGL_PLATFORM_WAYLAND_KHR, wlDisplay, nullptr);
        if (egl != EGL_NO_DISPLAY && eglInitialize(egl, nullptr, nullptr))
            return egl;
    }
#endif
#ifdef GDK_WINDOWING_X11
    if (GDK_IS_X11_DISPLAY(display)) {
        if (auto egl = gdk_x11_display_get_egl_display(display))
            return egl;
        EGLDisplay egl = eglGetPlatformDisplayEXT(EGL_PLATFORM_X11_KHR, gdk_x11_display_get_xdisplay(display), nullptr);
        if (egl != EGL_NO_DISPLAY && eglInitialize(egl, nullptr, nullptr))
            return egl;
    }
#endif
    return EGL_NO_DISPLAY;
}

// The GPU that draws the screen, from the EGL device behind GTK's display.
static WPEDRMDevice* drmDeviceForEGLDisplay(EGLDisplay eglDisplay)
{
    if (eglDisplay == EGL_NO_DISPLAY || !epoxy_has_egl_extension(eglDisplay, "EGL_EXT_device_query"))
        return nullptr;
    EGLDeviceEXT device = nullptr;
    if (!eglQueryDisplayAttribEXT(eglDisplay, EGL_DEVICE_EXT, reinterpret_cast<EGLAttrib*>(&device)) || !device)
        return nullptr;
    const char* extensions = eglQueryDeviceStringEXT(device, EGL_EXTENSIONS);
    if (!extensions || !epoxy_extension_in_string(extensions, "EGL_EXT_device_drm"))
        return nullptr;
    const char* primary = eglQueryDeviceStringEXT(device, EGL_DRM_DEVICE_FILE_EXT);
    const char* render = epoxy_extension_in_string(extensions, "EGL_EXT_device_drm_render_node")
        ? eglQueryDeviceStringEXT(device, EGL_DRM_RENDER_NODE_FILE_EXT) : nullptr;
    if (!primary && !render)
        return nullptr;
    return wpe_drm_device_new(primary, render);
}

static gboolean displayGtkConnect(WPEDisplay* wpeDisplay, GError** error)
{
    auto* display = SUMMIT_WPE_DISPLAY_GTK(wpeDisplay);
    display->gdkDisplay = gdk_display_get_default();
    if (!display->gdkDisplay) {
        g_set_error_literal(error, WPE_DISPLAY_ERROR, WPE_DISPLAY_ERROR_CONNECTION_FAILED, "GTK has no display");
        return FALSE;
    }
    g_object_ref(display->gdkDisplay);

    // SUMMIT_SOFTWARE_RENDERING=1: shared-memory frames, no GPU (for machines
    // whose GPU driver misbehaves).
    const char* software = g_getenv("SUMMIT_SOFTWARE_RENDERING");
    if (!software || strcmp(software, "1")) {
        display->eglDisplay = gtkEGLDisplay(display->gdkDisplay);
        display->drmDevice = drmDeviceForEGLDisplay(display->eglDisplay);
    }
    if (!display->drmDevice)
        g_message("Summit: no DRM device behind GTK's display; pages are drawn without the GPU");

    display->screens = g_ptr_array_new_with_free_func(g_object_unref);
    auto* monitors = gdk_display_get_monitors(display->gdkDisplay);
    displayGtkMonitorsChanged(monitors, 0, 0, g_list_model_get_n_items(monitors), display);
    display->monitorsChangedId = g_signal_connect(monitors, "items-changed", G_CALLBACK(displayGtkMonitorsChanged), display);
    return TRUE;
}

static WPEView* displayGtkCreateView(WPEDisplay* wpeDisplay)
{
    auto* view = WPE_VIEW(g_object_new(SUMMIT_TYPE_WPE_VIEW_GTK, "display", wpeDisplay, nullptr));
    // One toplevel per view: each tab's widget can be in a different window.
    auto* toplevel = WPE_TOPLEVEL(g_object_new(SUMMIT_TYPE_WPE_TOPLEVEL_GTK, "display", wpeDisplay, "max-views", 1, nullptr));
    wpe_view_set_toplevel(view, toplevel);
    g_object_unref(toplevel);
    return view;
}

static gpointer displayGtkGetEGLDisplay(WPEDisplay* wpeDisplay, GError** error)
{
    auto* display = SUMMIT_WPE_DISPLAY_GTK(wpeDisplay);
    if (display->eglDisplay == EGL_NO_DISPLAY) {
        g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "GTK's display has no EGL display");
        return nullptr;
    }
    return display->eglDisplay;
}

static WPEDRMDevice* displayGtkGetDRMDevice(WPEDisplay* wpeDisplay)
{
    return SUMMIT_WPE_DISPLAY_GTK(wpeDisplay)->drmDevice;
}

// What GTK can show without copying (GTK 4.14: its renderer's and the
// compositor's DMA-BUF formats), so the web process draws into one of them.
static WPEBufferFormats* displayGtkGetPreferredBufferFormats(WPEDisplay* wpeDisplay)
{
    auto* display = SUMMIT_WPE_DISPLAY_GTK(wpeDisplay);
    if (!display->drmDevice)
        return nullptr;
    if (display->formats)
        return WPE_BUFFER_FORMATS(g_object_ref(display->formats));
#if GTK_CHECK_VERSION(4, 14, 0)
    auto* formats = gdk_display_get_dmabuf_formats(display->gdkDisplay);
    gsize count = formats ? gdk_dmabuf_formats_get_n_formats(formats) : 0;
    if (!count)
        return nullptr;
    auto* builder = wpe_buffer_formats_builder_new(display->drmDevice);
    wpe_buffer_formats_builder_append_group(builder, display->drmDevice, WPE_BUFFER_FORMAT_USAGE_RENDERING);
    // GTK lists (format, modifier) pairs; WPE wants each format once with its modifiers.
    GHashTable* modifiers = g_hash_table_new_full(g_direct_hash, g_direct_equal, nullptr, reinterpret_cast<GDestroyNotify>(g_array_unref));
    GArray* order = g_array_new(FALSE, FALSE, sizeof(guint32));
    for (gsize i = 0; i < count; ++i) {
        guint32 fourcc;
        guint64 modifier;
        gdk_dmabuf_formats_get_format(formats, i, &fourcc, &modifier);
        auto* list = static_cast<GArray*>(g_hash_table_lookup(modifiers, GUINT_TO_POINTER(fourcc)));
        if (!list) {
            list = g_array_new(FALSE, FALSE, sizeof(guint64));
            g_hash_table_insert(modifiers, GUINT_TO_POINTER(fourcc), list);
            g_array_append_val(order, fourcc);
        }
        g_array_append_val(list, modifier);
    }
    for (guint i = 0; i < order->len; ++i) {
        guint32 fourcc = g_array_index(order, guint32, i);
        auto* list = static_cast<GArray*>(g_hash_table_lookup(modifiers, GUINT_TO_POINTER(fourcc)));
        for (guint j = 0; j < list->len; ++j)
            wpe_buffer_formats_builder_append_format(builder, fourcc, g_array_index(list, guint64, j));
    }
    g_array_unref(order);
    g_hash_table_unref(modifiers);
    display->formats = wpe_buffer_formats_builder_end(builder);
    return WPE_BUFFER_FORMATS(g_object_ref(display->formats));
#else
    return nullptr;
#endif
}

static guint displayGtkGetNScreens(WPEDisplay* wpeDisplay)
{
    auto* display = SUMMIT_WPE_DISPLAY_GTK(wpeDisplay);
    return display->screens ? display->screens->len : 0;
}

static WPEScreen* displayGtkGetScreen(WPEDisplay* wpeDisplay, guint index)
{
    auto* display = SUMMIT_WPE_DISPLAY_GTK(wpeDisplay);
    if (!display->screens || index >= display->screens->len)
        return nullptr;
    return WPE_SCREEN(g_ptr_array_index(display->screens, index));
}

static WPEClipboard* displayGtkGetClipboard(WPEDisplay* wpeDisplay);
static WPEClipboard* clipboardGtkNew(WPEDisplay*, GdkClipboard*);
static WPEInputMethodContext* displayGtkCreateInputMethodContext(WPEDisplay*, WPEView*);

static void displayGtkDispose(GObject* object)
{
    auto* display = SUMMIT_WPE_DISPLAY_GTK(object);
    if (display->monitorsChangedId && display->gdkDisplay) {
        g_signal_handler_disconnect(gdk_display_get_monitors(display->gdkDisplay), display->monitorsChangedId);
        display->monitorsChangedId = 0;
    }
    g_clear_pointer(&display->screens, g_ptr_array_unref);
    g_clear_object(&display->formats);
    g_clear_pointer(&display->drmDevice, wpe_drm_device_unref);
    g_clear_object(&display->gdkDisplay);
    G_OBJECT_CLASS(summit_wpe_display_gtk_parent_class)->dispose(object);
}

static void summit_wpe_display_gtk_class_init(SummitWPEDisplayGtkClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = displayGtkDispose;
    auto* displayClass = WPE_DISPLAY_CLASS(klass);
    displayClass->connect = displayGtkConnect;
    displayClass->create_view = displayGtkCreateView;
    displayClass->get_egl_display = displayGtkGetEGLDisplay;
    displayClass->get_drm_device = displayGtkGetDRMDevice;
    displayClass->get_preferred_buffer_formats = displayGtkGetPreferredBufferFormats;
    displayClass->get_n_screens = displayGtkGetNScreens;
    displayClass->get_screen = displayGtkGetScreen;
    displayClass->get_clipboard = displayGtkGetClipboard;
    displayClass->create_input_method_context = displayGtkCreateInputMethodContext;
}

static void summit_wpe_display_gtk_init(SummitWPEDisplayGtk* display)
{
    display->eglDisplay = EGL_NO_DISPLAY;
}

WPEDisplay* summit_wpe_display_gtk_get(void)
{
    static WPEDisplay* display;
    if (!display) {
        display = WPE_DISPLAY(g_object_new(SUMMIT_TYPE_WPE_DISPLAY_GTK, nullptr));
        GError* error = nullptr;
        if (!wpe_display_connect(display, &error)) {
            g_warning("Summit: cannot connect the engine to GTK: %s", summit::log::Plain(error->message));
            g_error_free(error);
        }
        wpe_display_set_primary(display);
        // What the middle button pastes, and selected text of pages (#804).
        if (auto* gdkDisplay = SUMMIT_WPE_DISPLAY_GTK(display)->gdkDisplay) {
            WPEClipboard* selection = clipboardGtkNew(display, gdk_display_get_primary_clipboard(gdkDisplay));
            webkit_summit_set_primary_selection(selection);
            g_object_unref(selection);
        }
    }
    return display;
}

// ---------------------------------------------------------------- clipboard

// Pages copy into the WPEClipboard (local content), which Summit offers to the
// desktop through GDK; what other applications copy is read through GDK.
static void clipboardGtkChanged(WPEClipboard* wpeClipboard, GPtrArray* formats, gboolean isLocal, WPEClipboardContent* content)
{
    auto* clipboard = SUMMIT_WPE_CLIPBOARD_GTK(wpeClipboard);
    if (isLocal && clipboard->clipboard && content) {
        GPtrArray* providers = g_ptr_array_new_with_free_func(g_object_unref);
        if (const char* text = wpe_clipboard_content_get_text(content))
            g_ptr_array_add(providers, gdk_content_provider_new_typed(G_TYPE_STRING, text));
        for (guint i = 0; formats && i < formats->len; ++i) {
            auto* format = static_cast<const char*>(g_ptr_array_index(formats, i));
            if (g_str_has_prefix(format, "text/plain"))
                continue;
            if (GBytes* bytes = wpe_clipboard_content_get_bytes(content, format))
                g_ptr_array_add(providers, gdk_content_provider_new_for_bytes(format, bytes));
        }
        if (providers->len) {
            auto* union_ = gdk_content_provider_new_union(reinterpret_cast<GdkContentProvider**>(providers->pdata), providers->len);
            // The union took the providers.
            g_ptr_array_set_free_func(providers, nullptr);
            clipboard->settingLocal = true;
            gdk_clipboard_set_content(clipboard->clipboard, union_);
            clipboard->settingLocal = false;
            g_object_unref(union_);
        }
        g_ptr_array_unref(providers);
    }
    WPE_CLIPBOARD_CLASS(summit_wpe_clipboard_gtk_parent_class)->changed(wpeClipboard, formats, isLocal, content);
}

struct ClipboardRead {
    GMainLoop* loop;
    GCancellable* cancellable;
    GBytes* bytes;
};

// The engine reads the clipboard synchronously (a paste happens inside the
// page's event); GDK reads asynchronously, so wait in a nested loop, as
// WebKitGTK does, for at most three seconds. The data must come through that
// loop too: when Summit itself copied, this thread also writes it, and a
// blocking read would wait for ever.
static GBytes* clipboardGtkRead(WPEClipboard* wpeClipboard, const char* format)
{
    auto* clipboard = SUMMIT_WPE_CLIPBOARD_GTK(wpeClipboard);
    if (!clipboard->clipboard)
        return nullptr;
    ClipboardRead read { g_main_loop_new(nullptr, FALSE), g_cancellable_new(), nullptr };
    const char* types[] = { format, nullptr };
    gdk_clipboard_read_async(clipboard->clipboard, types, G_PRIORITY_DEFAULT, read.cancellable, [](GObject* source, GAsyncResult* result, gpointer data) {
        auto* read = static_cast<ClipboardRead*>(data);
        GInputStream* stream = gdk_clipboard_read_finish(GDK_CLIPBOARD(source), result, nullptr, nullptr);
        if (!stream) {
            g_main_loop_quit(read->loop);
            return;
        }
        GOutputStream* memory = g_memory_output_stream_new_resizable();
        g_output_stream_splice_async(memory, stream, static_cast<GOutputStreamSpliceFlags>(G_OUTPUT_STREAM_SPLICE_CLOSE_SOURCE | G_OUTPUT_STREAM_SPLICE_CLOSE_TARGET),
            G_PRIORITY_DEFAULT, read->cancellable, [](GObject* source, GAsyncResult* result, gpointer data) {
                auto* read = static_cast<ClipboardRead*>(data);
                if (g_output_stream_splice_finish(G_OUTPUT_STREAM(source), result, nullptr) >= 0)
                    read->bytes = g_memory_output_stream_steal_as_bytes(G_MEMORY_OUTPUT_STREAM(source));
                g_main_loop_quit(read->loop);
            }, read);
        g_object_unref(memory);
        g_object_unref(stream);
    }, &read);
    guint timeout = g_timeout_add_seconds(3, [](gpointer data) -> gboolean {
        g_cancellable_cancel(G_CANCELLABLE(data));
        return G_SOURCE_CONTINUE;
    }, read.cancellable);
    g_main_loop_run(read.loop);
    g_source_remove(timeout);
    g_object_unref(read.cancellable);
    g_main_loop_unref(read.loop);
    return read.bytes;
}

static void clipboardGtkSystemChanged(GdkClipboard* gdkClipboard, SummitWPEClipboardGtk* clipboard)
{
    if (clipboard->settingLocal)
        return;
    GPtrArray* formats = g_ptr_array_new();
    gsize count = 0;
    // What Summit's own widgets copied (a link, a picture of a page) is known
    // by GType only: name the types that GDK makes of it.
    auto* available = gdk_content_formats_ref(gdk_clipboard_get_formats(gdkClipboard));
    if (gdk_clipboard_is_local(gdkClipboard))
        available = gdk_content_formats_union_serialize_mime_types(available);
    const char* const* mimeTypes = gdk_content_formats_get_mime_types(available, &count);
    for (gsize i = 0; i < count; ++i)
        g_ptr_array_add(formats, const_cast<char*>(g_intern_string(mimeTypes[i])));
    if (gdk_content_formats_contain_gtype(available, G_TYPE_STRING)
        && !g_ptr_array_find_with_equal_func(formats, "text/plain;charset=utf-8", g_str_equal, nullptr))
        g_ptr_array_add(formats, const_cast<char*>(g_intern_static_string("text/plain;charset=utf-8")));
    // The engine reads the list up to a null that is not counted in it.
    g_ptr_array_add(formats, nullptr);
    g_ptr_array_set_size(formats, static_cast<int>(formats->len) - 1);
    WPE_CLIPBOARD_GET_CLASS(clipboard)->changed(WPE_CLIPBOARD(clipboard), formats, FALSE, nullptr);
    g_ptr_array_unref(formats);
    gdk_content_formats_unref(available);
}

static void clipboardGtkDispose(GObject* object)
{
    auto* clipboard = SUMMIT_WPE_CLIPBOARD_GTK(object);
    if (clipboard->clipboard) {
        g_signal_handler_disconnect(clipboard->clipboard, clipboard->changedId);
        clipboard->clipboard = nullptr;
    }
    G_OBJECT_CLASS(summit_wpe_clipboard_gtk_parent_class)->dispose(object);
}

static void summit_wpe_clipboard_gtk_class_init(SummitWPEClipboardGtkClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = clipboardGtkDispose;
    WPE_CLIPBOARD_CLASS(klass)->changed = clipboardGtkChanged;
    WPE_CLIPBOARD_CLASS(klass)->read = clipboardGtkRead;
}

static void summit_wpe_clipboard_gtk_init(SummitWPEClipboardGtk*) { }

static WPEClipboard* clipboardGtkNew(WPEDisplay* wpeDisplay, GdkClipboard* gdkClipboard)
{
    auto* clipboard = SUMMIT_WPE_CLIPBOARD_GTK(g_object_new(SUMMIT_TYPE_WPE_CLIPBOARD_GTK, "display", wpeDisplay, nullptr));
    if (gdkClipboard) {
        clipboard->clipboard = gdkClipboard;
        clipboard->changedId = g_signal_connect(clipboard->clipboard, "changed", G_CALLBACK(clipboardGtkSystemChanged), clipboard);
        // The engine asks for the clipboard late, as a rule for the first paste:
        // say what is on it already.
        clipboardGtkSystemChanged(clipboard->clipboard, clipboard);
    }
    return WPE_CLIPBOARD(clipboard);
}

static WPEClipboard* displayGtkGetClipboard(WPEDisplay* wpeDisplay)
{
    auto* gdkDisplay = SUMMIT_WPE_DISPLAY_GTK(wpeDisplay)->gdkDisplay;
    return clipboardGtkNew(wpeDisplay, gdkDisplay ? gdk_display_get_clipboard(gdkDisplay) : nullptr);
}

// ---------------------------------------------------------------- input methods

static void imContextGtkCommit(GtkIMContext*, const char* text, SummitWPEIMContextGtk* context)
{
    g_signal_emit_by_name(context, "committed", text);
}

static void imContextGtkPreeditStart(GtkIMContext*, SummitWPEIMContextGtk* context)
{
    g_signal_emit_by_name(context, "preedit-started");
}

static SummitWebViewWidget* imContextGtkWidget(WPEInputMethodContext* wpeContext)
{
    auto* view = wpe_input_method_context_get_view(wpeContext);
    return view && SUMMIT_IS_WPE_VIEW_GTK(view) ? SUMMIT_WPE_VIEW_GTK(view)->widget : nullptr;
}

// The engine calls focus_in when a text field gets the focus while the view
// has it, and misses it when the view loses and gets the focus in the same
// moment. It speaks of the caret and of keys for a text field with the focus
// alone, so any of these says the same.
static void imContextGtkInField(WPEInputMethodContext* wpeContext)
{
    auto* widget = imContextGtkWidget(wpeContext);
    if (!SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext)->focused && widget && gtk_widget_has_focus(GTK_WIDGET(widget)) && wpe_view_get_has_focus(widget->view))
        WPE_INPUT_METHOD_CONTEXT_GET_CLASS(wpeContext)->focus_in(wpeContext);
}

static void imContextGtkPlaceCaret(SummitWPEIMContextGtk* context)
{
    auto* widget = imContextGtkWidget(WPE_INPUT_METHOD_CONTEXT(context));
    if (!widget || !context->context)
        return;
    // The page's coordinates; the widget's are offset in Responsive Design
    // Mode. Never outside the page.
    GdkRectangle area = context->caret;
    area.x = std::clamp(area.x + context->caretOffsetX, 0, std::max(wpe_view_get_width(widget->view) - area.width, 0)) + widget->pageX;
    area.y = std::clamp(area.y + context->caretOffsetY, 0, std::max(wpe_view_get_height(widget->view) - area.height, 0)) + widget->pageY;
    gtk_im_context_set_cursor_location(context->context, &area);
}

// Only while something is composed: nobody else needs the caret's place, and
// plain typing costs nothing.
static void imContextGtkAskCaret(SummitWPEIMContextGtk* context)
{
    auto* widget = imContextGtkWidget(WPE_INPUT_METHOD_CONTEXT(context));
    summit::desktop::AskCaretOffset(widget ? widget->webView : nullptr, G_OBJECT(context), [](GObject* object, int x, int y) {
        auto* context = SUMMIT_WPE_IM_CONTEXT_GTK(object);
        if (context->caretOffsetX == x && context->caretOffsetY == y)
            return;
        context->caretOffsetX = x;
        context->caretOffsetY = y;
        imContextGtkPlaceCaret(context);
    });
}

static void imContextGtkSetCursorArea(WPEInputMethodContext* wpeContext, int x, int y, int width, int height)
{
    auto* context = SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext);
    context->caret = { x, y, width, height };
    imContextGtkInField(wpeContext);
    imContextGtkPlaceCaret(context);
    if (context->composing)
        imContextGtkAskCaret(context);
}

static void imContextGtkPreeditChanged(GtkIMContext* gtkContext, SummitWPEIMContextGtk* context)
{
    g_autofree char* text = nullptr;
    gtk_im_context_get_preedit_string(gtkContext, &text, nullptr, nullptr);
    const bool composing = text && *text;
    // Nothing was composed and nothing is: an input method says so late, after
    // the text was given up.
    if (!composing && !context->composing)
        return;
    if (composing != context->composing) {
        context->composing = composing;
        if (composing)
            imContextGtkAskCaret(context);
    }
    g_signal_emit_by_name(context, "preedit-changed");
}

static void imContextGtkPreeditEnd(GtkIMContext*, SummitWPEIMContextGtk* context)
{
    context->composing = false;
    g_signal_emit_by_name(context, "preedit-finished");
}

static gboolean imContextGtkDeleteSurrounding(GtkIMContext*, int offset, int count, SummitWPEIMContextGtk* context)
{
    g_signal_emit_by_name(context, "delete-surrounding", offset, static_cast<guint>(count));
    return TRUE;
}

static void imContextGtkGetPreeditString(WPEInputMethodContext* wpeContext, gchar** text, GList** underlines, guint* cursorOffset)
{
    auto* context = SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext);
    char* preedit = nullptr;
    PangoAttrList* attributes = nullptr;
    int cursor = 0;
    gtk_im_context_get_preedit_string(context->context, &preedit, &attributes, &cursor);
    if (underlines) {
        *underlines = nullptr;
        if (attributes && preedit && *preedit) {
            PangoAttrIterator* iterator = pango_attr_list_get_iterator(attributes);
            do {
                if (!pango_attr_iterator_get(iterator, PANGO_ATTR_UNDERLINE))
                    continue;
                int start, end;
                pango_attr_iterator_range(iterator, &start, &end);
                if (end > static_cast<int>(strlen(preedit)))
                    end = strlen(preedit);
                auto startOffset = g_utf8_pointer_to_offset(preedit, preedit + start);
                auto endOffset = g_utf8_pointer_to_offset(preedit, preedit + end);
                *underlines = g_list_append(*underlines, wpe_input_method_underline_new(startOffset, endOffset));
            } while (pango_attr_iterator_next(iterator));
            pango_attr_iterator_destroy(iterator);
        }
    }
    if (attributes)
        pango_attr_list_unref(attributes);
    if (cursorOffset)
        *cursorOffset = cursor;
    if (text)
        *text = preedit;
    else
        g_free(preedit);
}

static gboolean imContextGtkRetrieveSurrounding(GtkIMContext* gtkContext, SummitWPEIMContextGtk* context)
{
    if (!context->surrounding)
        return FALSE;
    gtk_im_context_set_surrounding_with_selection(gtkContext, context->surrounding, static_cast<int>(context->surroundingLength),
        static_cast<int>(context->surroundingCursor), static_cast<int>(context->surroundingSelection));
    return TRUE;
}

// The engine asks for each key while a text field has the focus, and only
// then. A letter the input method merely passes on is a key of the page as
// ever (the engine sees it from the "committed" that comes with it), so the
// widget's key controller has no input method of its own: it would keep every
// letter from the page's key handlers.
static gboolean imContextGtkFilterKeyEvent(WPEInputMethodContext* wpeContext, WPEEvent*)
{
    imContextGtkInField(wpeContext);
    auto* widget = imContextGtkWidget(wpeContext);
    return widget && widget->keyEvent && gtk_im_context_filter_keypress(SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext)->context, widget->keyEvent);
}

// A password: the input method gets no text around the caret.
static bool imContextGtkSecret(WPEInputMethodContext* wpeContext)
{
    const auto purpose = wpe_input_method_context_get_input_purpose(wpeContext);
    return purpose == WPE_INPUT_PURPOSE_PASSWORD || purpose == WPE_INPUT_PURPOSE_PIN
        || (wpe_input_method_context_get_input_hints(wpeContext) & WPE_INPUT_HINT_PRIVATE);
}

static void imContextGtkContentType(SummitWPEIMContextGtk* context)
{
    static_assert(static_cast<int>(GTK_INPUT_PURPOSE_TERMINAL) == static_cast<int>(WPE_INPUT_PURPOSE_TERMINAL)
        && static_cast<int>(GTK_INPUT_PURPOSE_PASSWORD) == static_cast<int>(WPE_INPUT_PURPOSE_PASSWORD)
        && static_cast<int>(GTK_INPUT_HINT_INHIBIT_OSK) == static_cast<int>(WPE_INPUT_HINT_INHIBIT_OSK)
        && static_cast<int>(GTK_INPUT_HINT_PRIVATE) == static_cast<int>(WPE_INPUT_HINT_PRIVATE), "WPE has GTK's values");
    auto* wpeContext = WPE_INPUT_METHOD_CONTEXT(context);
    const auto purpose = wpe_input_method_context_get_input_purpose(wpeContext);
    int hints = wpe_input_method_context_get_input_hints(wpeContext);
    // The input method is not to learn from what is typed in a private or Tor window.
    auto* widget = imContextGtkWidget(wpeContext);
    if (auto* webView = widget ? widget->webView : nullptr) {
        if (auto* session = webkit_web_view_get_network_session(webView); session && webkit_network_session_is_ephemeral(session))
            hints |= GTK_INPUT_HINT_PRIVATE;
    }
    if (!(hints & GTK_INPUT_HINT_SPELLCHECK))
        hints |= GTK_INPUT_HINT_NO_SPELLCHECK;
    g_object_set(context->context, "input-purpose", purpose == WPE_INPUT_PURPOSE_SEARCH ? GTK_INPUT_PURPOSE_FREE_FORM : static_cast<GtkInputPurpose>(purpose),
        "input-hints", static_cast<GtkInputHints>(hints), nullptr);
    if (imContextGtkSecret(wpeContext))
        g_clear_pointer(&context->surrounding, g_free);
}

// The widget that shows the view now, or none.
static void viewGtkConnectInputMethod(SummitWPEViewGtk* view)
{
    if (!view->imContext)
        return;
    // GTK's input method holds its widget, which holds the page, whose input
    // method this is: only while the widget is realized, as in GTK's own
    // fields. Else none of them ever goes, and a closed tab keeps its process.
    auto* widget = view->widget && gtk_widget_get_realized(GTK_WIDGET(view->widget)) ? GTK_WIDGET(view->widget) : nullptr;
    gtk_im_context_set_client_widget(view->imContext->context, widget);
    if (widget)
        imContextGtkContentType(view->imContext);
}

static void imContextGtkFocusIn(WPEInputMethodContext* wpeContext)
{
    SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext)->focused = true;
    auto* context = SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext)->context;
    gtk_im_context_focus_in(context);
    // GTK leaves the on-screen keyboard to the program; the desktop decides.
    if (!(wpe_input_method_context_get_input_hints(wpeContext) & WPE_INPUT_HINT_INHIBIT_OSK))
        gtk_im_context_activate_osk(context, nullptr);
    summit::desktop::Browser::shared().textFieldFocused();
}

static void imContextGtkFocusOut(WPEInputMethodContext* wpeContext)
{
    SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext)->focused = false;
    gtk_im_context_focus_out(SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext)->context);
}

static void imContextGtkSetSurrounding(WPEInputMethodContext* wpeContext, const char* text, guint length, guint cursorIndex, guint selectionIndex)
{
    if (imContextGtkSecret(wpeContext))
        return;
    auto* context = SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext);
    g_free(context->surrounding);
    context->surrounding = g_strndup(text, length);
    context->surroundingLength = length;
    context->surroundingCursor = cursorIndex;
    context->surroundingSelection = selectionIndex;
    imContextGtkRetrieveSurrounding(context->context, context);
}

static void imContextGtkReset(WPEInputMethodContext* wpeContext)
{
    gtk_im_context_reset(SUMMIT_WPE_IM_CONTEXT_GTK(wpeContext)->context);
}

static void imContextGtkDispose(GObject* object)
{
    auto* context = SUMMIT_WPE_IM_CONTEXT_GTK(object);
    if (context->context) {
        g_signal_handlers_disconnect_by_data(context->context, context);
        gtk_im_context_set_client_widget(context->context, nullptr);
        g_clear_object(&context->context);
    }
    g_clear_pointer(&context->surrounding, g_free);
    G_OBJECT_CLASS(summit_wpe_im_context_gtk_parent_class)->dispose(object);
}

static void summit_wpe_im_context_gtk_class_init(SummitWPEIMContextGtkClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = imContextGtkDispose;
    auto* contextClass = WPE_INPUT_METHOD_CONTEXT_CLASS(klass);
    contextClass->get_preedit_string = imContextGtkGetPreeditString;
    contextClass->filter_key_event = imContextGtkFilterKeyEvent;
    contextClass->focus_in = imContextGtkFocusIn;
    contextClass->focus_out = imContextGtkFocusOut;
    contextClass->set_cursor_area = imContextGtkSetCursorArea;
    contextClass->set_surrounding = imContextGtkSetSurrounding;
    contextClass->reset = imContextGtkReset;
}

static void summit_wpe_im_context_gtk_init(SummitWPEIMContextGtk* context)
{
    context->context = gtk_im_multicontext_new();
    g_signal_connect(context->context, "commit", G_CALLBACK(imContextGtkCommit), context);
    g_signal_connect(context->context, "preedit-start", G_CALLBACK(imContextGtkPreeditStart), context);
    g_signal_connect(context->context, "preedit-changed", G_CALLBACK(imContextGtkPreeditChanged), context);
    g_signal_connect(context->context, "preedit-end", G_CALLBACK(imContextGtkPreeditEnd), context);
    g_signal_connect(context->context, "delete-surrounding", G_CALLBACK(imContextGtkDeleteSurrounding), context);
    g_signal_connect(context->context, "retrieve-surrounding", G_CALLBACK(imContextGtkRetrieveSurrounding), context);
    g_signal_connect(context, "notify::input-purpose", G_CALLBACK(+[](SummitWPEIMContextGtk* self, GParamSpec*, gpointer) {
        // Another purpose is another field, and a script moved the focus: the
        // engine says nothing else. Composing ends here; it would go on in the
        // field that was left, with a password's letters. The engine must not
        // change or end the text there, which would bring the focus back to
        // it, so it only forgets the text ("preedit-started"), and the text
        // stays.
        if (self->focused) {
            g_signal_handlers_block_matched(self->context, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, self);
            gtk_im_context_reset(self->context);
            g_signal_handlers_unblock_matched(self->context, G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr, self);
            if (self->composing) {
                self->composing = false;
                g_signal_emit_by_name(self, "preedit-started");
            }
        }
        imContextGtkContentType(self);
    }), nullptr);
    g_signal_connect(context, "notify::input-hints", G_CALLBACK(+[](SummitWPEIMContextGtk* self, GParamSpec*, gpointer) { imContextGtkContentType(self); }), nullptr);
}

static WPEInputMethodContext* displayGtkCreateInputMethodContext(WPEDisplay*, WPEView* view)
{
    auto* context = SUMMIT_WPE_IM_CONTEXT_GTK(g_object_new(SUMMIT_TYPE_WPE_IM_CONTEXT_GTK, "view", view, nullptr));
    if (SUMMIT_IS_WPE_VIEW_GTK(view)) {
        auto* gtkView = SUMMIT_WPE_VIEW_GTK(view);
        g_set_weak_pointer(&gtkView->imContext, context);
        viewGtkConnectInputMethod(gtkView);
    }
    return WPE_INPUT_METHOD_CONTEXT(context);
}

// ---------------------------------------------------------------- toplevel

static WPEToplevelState toplevelGtkState(SummitWPEToplevelGtk* toplevel)
{
    unsigned state = WPE_TOPLEVEL_STATE_NONE;
    if (toplevel->window) {
        if (gtk_window_is_fullscreen(toplevel->window))
            state |= WPE_TOPLEVEL_STATE_FULLSCREEN;
        if (gtk_window_is_maximized(toplevel->window))
            state |= WPE_TOPLEVEL_STATE_MAXIMIZED;
        if (gtk_window_is_active(toplevel->window))
            state |= WPE_TOPLEVEL_STATE_ACTIVE;
    }
    return static_cast<WPEToplevelState>(state);
}

static void toplevelGtkWindowStateChanged(GObject*, GParamSpec*, SummitWPEToplevelGtk* toplevel)
{
    wpe_toplevel_state_changed(WPE_TOPLEVEL(toplevel), toplevelGtkState(toplevel));
}

static void toplevelGtkWindowSizeChanged(GObject*, GParamSpec*, SummitWPEToplevelGtk* toplevel)
{
    if (!toplevel->window)
        return;
    int width = gtk_widget_get_width(GTK_WIDGET(toplevel->window));
    int height = gtk_widget_get_height(GTK_WIDGET(toplevel->window));
    if (width > 0 && height > 0)
        wpe_toplevel_resized(WPE_TOPLEVEL(toplevel), width, height);
}

static double surfaceScale(GdkSurface* surface)
{
#if GTK_CHECK_VERSION(4, 12, 0)
    return gdk_surface_get_scale(surface);
#else
    return gdk_surface_get_scale_factor(surface);
#endif
}

static void toplevelGtkSurfaceScaleChanged(GdkSurface* surface, GParamSpec*, SummitWPEToplevelGtk* toplevel)
{
    wpe_toplevel_scale_changed(WPE_TOPLEVEL(toplevel), surfaceScale(surface));
}

static void toplevelGtkSurfaceEnterMonitor(GdkSurface*, GdkMonitor*, SummitWPEToplevelGtk* toplevel)
{
    wpe_toplevel_screen_changed(WPE_TOPLEVEL(toplevel));
}

static void toplevelGtkUnbind(SummitWPEToplevelGtk* toplevel)
{
    if (toplevel->window) {
        for (auto& id : toplevel->windowSignals) {
            if (id)
                g_signal_handler_disconnect(toplevel->window, id);
            id = 0;
        }
        g_object_remove_weak_pointer(G_OBJECT(toplevel->window), reinterpret_cast<gpointer*>(&toplevel->window));
        toplevel->window = nullptr;
    }
    if (toplevel->surface) {
        g_signal_handlers_disconnect_by_data(toplevel->surface, toplevel);
        g_object_remove_weak_pointer(G_OBJECT(toplevel->surface), reinterpret_cast<gpointer*>(&toplevel->surface));
        toplevel->surface = nullptr;
    }
}

// Follows the window the view's widget is in (called when it is realized in one).
static void toplevelGtkBind(SummitWPEToplevelGtk* toplevel, GtkWindow* window)
{
    if (toplevel->window == window)
        return;
    toplevelGtkUnbind(toplevel);
    if (!window)
        return;
    toplevel->window = window;
    g_object_add_weak_pointer(G_OBJECT(window), reinterpret_cast<gpointer*>(&toplevel->window));
    if (toplevel->titlesWindow && toplevel->title)
        gtk_window_set_title(window, toplevel->title);
    toplevel->windowSignals[0] = g_signal_connect(window, "notify::fullscreened", G_CALLBACK(toplevelGtkWindowStateChanged), toplevel);
    toplevel->windowSignals[1] = g_signal_connect(window, "notify::maximized", G_CALLBACK(toplevelGtkWindowStateChanged), toplevel);
    toplevel->windowSignals[2] = g_signal_connect(window, "notify::is-active", G_CALLBACK(toplevelGtkWindowStateChanged), toplevel);
    toplevel->windowSignals[3] = g_signal_connect(window, "notify::default-width", G_CALLBACK(toplevelGtkWindowSizeChanged), toplevel);
    if (auto* surface = gtk_native_get_surface(GTK_NATIVE(window))) {
        toplevel->surface = surface;
        g_object_add_weak_pointer(G_OBJECT(surface), reinterpret_cast<gpointer*>(&toplevel->surface));
        g_signal_connect(surface, "notify::scale", G_CALLBACK(toplevelGtkSurfaceScaleChanged), toplevel);
        g_signal_connect(surface, "notify::scale-factor", G_CALLBACK(toplevelGtkSurfaceScaleChanged), toplevel);
        g_signal_connect(surface, "enter-monitor", G_CALLBACK(toplevelGtkSurfaceEnterMonitor), toplevel);
        wpe_toplevel_scale_changed(WPE_TOPLEVEL(toplevel), surfaceScale(surface));
    }
    toplevelGtkWindowSizeChanged(nullptr, nullptr, toplevel);
    wpe_toplevel_state_changed(WPE_TOPLEVEL(toplevel), toplevelGtkState(toplevel));
    wpe_toplevel_screen_changed(WPE_TOPLEVEL(toplevel));
}

static WPEScreen* toplevelGtkGetScreen(WPEToplevel* wpeToplevel)
{
    auto* toplevel = SUMMIT_WPE_TOPLEVEL_GTK(wpeToplevel);
    auto* display = SUMMIT_WPE_DISPLAY_GTK(wpe_toplevel_get_display(wpeToplevel));
    if (!toplevel->surface || !display)
        return nullptr;
    auto* monitor = gdk_display_get_monitor_at_surface(display->gdkDisplay, toplevel->surface);
    return WPE_SCREEN(displayGtkScreenForMonitor(display, monitor));
}

static gboolean toplevelGtkSetFullscreen(WPEToplevel* wpeToplevel, gboolean fullscreen)
{
    auto* toplevel = SUMMIT_WPE_TOPLEVEL_GTK(wpeToplevel);
    if (!toplevel->window)
        return FALSE;
    if (fullscreen)
        gtk_window_fullscreen(toplevel->window);
    else
        gtk_window_unfullscreen(toplevel->window);
    return TRUE;
}

static gboolean toplevelGtkSetMaximized(WPEToplevel* wpeToplevel, gboolean maximized)
{
    auto* toplevel = SUMMIT_WPE_TOPLEVEL_GTK(wpeToplevel);
    if (!toplevel->window)
        return FALSE;
    if (maximized)
        gtk_window_maximize(toplevel->window);
    else
        gtk_window_unmaximize(toplevel->window);
    return TRUE;
}

static gboolean toplevelGtkSetMinimized(WPEToplevel* wpeToplevel)
{
    auto* toplevel = SUMMIT_WPE_TOPLEVEL_GTK(wpeToplevel);
    if (!toplevel->window)
        return FALSE;
    gtk_window_minimize(toplevel->window);
    return TRUE;
}

static gboolean toplevelGtkResize(WPEToplevel* wpeToplevel, int width, int height)
{
    // window.resizeTo() (honoured only for windows that scripts opened; the
    // shell decides through the web view's "resize" handling).
    auto* toplevel = SUMMIT_WPE_TOPLEVEL_GTK(wpeToplevel);
    if (!toplevel->window)
        return FALSE;
    gtk_window_set_default_size(toplevel->window, width, height);
    return TRUE;
}

static void toplevelGtkSetTitle(WPEToplevel* wpeToplevel, const char* title)
{
    auto* toplevel = SUMMIT_WPE_TOPLEVEL_GTK(wpeToplevel);
    g_free(toplevel->title);
    toplevel->title = g_strdup(title);
    if (toplevel->titlesWindow && toplevel->window)
        gtk_window_set_title(toplevel->window, title);
}

static void toplevelGtkFinalize(GObject* object)
{
    g_free(SUMMIT_WPE_TOPLEVEL_GTK(object)->title);
    G_OBJECT_CLASS(summit_wpe_toplevel_gtk_parent_class)->finalize(object);
}

static void toplevelGtkDispose(GObject* object)
{
    toplevelGtkUnbind(SUMMIT_WPE_TOPLEVEL_GTK(object));
    G_OBJECT_CLASS(summit_wpe_toplevel_gtk_parent_class)->dispose(object);
}

static void summit_wpe_toplevel_gtk_class_init(SummitWPEToplevelGtkClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = toplevelGtkDispose;
    G_OBJECT_CLASS(klass)->finalize = toplevelGtkFinalize;
    auto* toplevelClass = WPE_TOPLEVEL_CLASS(klass);
    toplevelClass->set_title = toplevelGtkSetTitle;
    toplevelClass->get_screen = toplevelGtkGetScreen;
    toplevelClass->set_fullscreen = toplevelGtkSetFullscreen;
    toplevelClass->set_maximized = toplevelGtkSetMaximized;
    toplevelClass->set_minimized = toplevelGtkSetMinimized;
    toplevelClass->resize = toplevelGtkResize;
}

static void summit_wpe_toplevel_gtk_init(SummitWPEToplevelGtk*) { }

// ---------------------------------------------------------------- view

static gboolean viewGtkRenderBuffer(WPEView* wpeView, WPEBuffer* buffer, const WPERectangle* damage, guint nDamage, GError**)
{
    auto* view = SUMMIT_WPE_VIEW_GTK(wpeView);
    if (!view->widget) {
        g_clear_object(&view->lastFrame);
        // Not on screen yet: done with it at once, so the page keeps drawing.
        summit::desktop::frames::SkipFrame(wpeView, buffer);
        return TRUE;
    }
    static const bool trace = g_getenv("SUMMIT_TRACE_FRAMES");
    if (trace)
        g_message("Summit: frame %p %dx%d for widget %dx%d mapped %d damage %u", static_cast<void*>(view->widget), wpe_buffer_get_width(buffer),
            wpe_buffer_get_height(buffer), gtk_widget_get_width(GTK_WIDGET(view->widget)), gtk_widget_get_height(GTK_WIDGET(view->widget)),
            gtk_widget_get_mapped(GTK_WIDGET(view->widget)), nDamage);
    summitWebViewWidgetPresentBuffer(view->widget, buffer, damage, nDamage);
    return TRUE;
}

static void viewGtkSetCursorFromName(WPEView* wpeView, const char* name)
{
    auto* view = SUMMIT_WPE_VIEW_GTK(wpeView);
    if (!view->widget)
        return;
    if (!g_strcmp0(name, "none")) {
        gtk_widget_set_cursor_from_name(GTK_WIDGET(view->widget), "none");
        return;
    }
    gtk_widget_set_cursor_from_name(GTK_WIDGET(view->widget), name && *name ? name : "default");
}

static void viewGtkSetCursorFromBytes(WPEView* wpeView, GBytes* bytes, guint width, guint height, guint stride, guint hotspotX, guint hotspotY)
{
    auto* view = SUMMIT_WPE_VIEW_GTK(wpeView);
    if (!view->widget)
        return;
    GdkTexture* texture = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
    GdkCursor* fallback = gdk_cursor_new_from_name("default", nullptr);
    GdkCursor* cursor = gdk_cursor_new_from_texture(texture, hotspotX, hotspotY, fallback);
    gtk_widget_set_cursor(GTK_WIDGET(view->widget), cursor);
    g_object_unref(cursor);
    g_object_unref(fallback);
    g_object_unref(texture);
}

static gboolean viewGtkCanBeMapped(WPEView* wpeView)
{
    auto* view = SUMMIT_WPE_VIEW_GTK(wpeView);
    return view->widget && gtk_widget_get_mapped(GTK_WIDGET(view->widget));
}

// The page's accessibility tree: WebKit gives the view its web process's
// AT-SPI root, and the widget showing the view embeds it, so that a screen
// reader walking the window's tree reaches the page.
static void viewAccessibleGtkBind(WPEViewAccessible* accessible, const char* plugID)
{
    auto* view = SUMMIT_WPE_VIEW_ACCESSIBLE_GTK(accessible)->view;
    if (!view)
        return;
    g_free(view->plugID);
    view->plugID = g_strdup(plugID);
    if (view->widget)
        summitWebViewWidgetSetPageAccessible(view->widget, plugID);
}

static void summitWPEViewAccessibleGtkInterfaceInit(WPEViewAccessibleInterface* iface)
{
    iface->bind = viewAccessibleGtkBind;
}

static void summit_wpe_view_accessible_gtk_class_init(SummitWPEViewAccessibleGtkClass*) { }
static void summit_wpe_view_accessible_gtk_init(SummitWPEViewAccessibleGtk*) { }

static WPEViewAccessible* viewGtkGetAccessible(WPEView* wpeView)
{
    auto* view = SUMMIT_WPE_VIEW_GTK(wpeView);
    if (!view->accessible) {
        auto* accessible = SUMMIT_WPE_VIEW_ACCESSIBLE_GTK(g_object_new(SUMMIT_TYPE_WPE_VIEW_ACCESSIBLE_GTK, nullptr));
        accessible->view = view;
        view->accessible = G_OBJECT(accessible);
    }
    return WPE_VIEW_ACCESSIBLE(view->accessible);
}

static void viewGtkDispose(GObject* object)
{
    auto* view = SUMMIT_WPE_VIEW_GTK(object);
    summit::desktop::frames::Forget(WPE_VIEW(object));
    g_clear_object(&view->lastFrame);
    g_clear_weak_pointer(&view->imContext);
    if (view->accessible) {
        SUMMIT_WPE_VIEW_ACCESSIBLE_GTK(view->accessible)->view = nullptr;
        g_clear_object(&view->accessible);
    }
    g_clear_pointer(&view->plugID, g_free);
    G_OBJECT_CLASS(summit_wpe_view_gtk_parent_class)->dispose(object);
}

static void summit_wpe_view_gtk_class_init(SummitWPEViewGtkClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = viewGtkDispose;
    auto* viewClass = WPE_VIEW_CLASS(klass);
    viewClass->render_buffer = viewGtkRenderBuffer;
    viewClass->set_cursor_from_name = viewGtkSetCursorFromName;
    viewClass->set_cursor_from_bytes = viewGtkSetCursorFromBytes;
    viewClass->can_be_mapped = viewGtkCanBeMapped;
    viewClass->get_accessible = viewGtkGetAccessible;
}

static void summit_wpe_view_gtk_init(SummitWPEViewGtk*) { }

// ---------------------------------------------------------------- widget: frames

static void bufferReleased(gpointer data)
{
    auto* buffer = WPE_BUFFER(data);
    // A texture can outlive its view: GTK's last frame of a closed tab goes
    // after the page (#515).
    if (auto* weak = static_cast<GWeakRef*>(g_object_get_data(G_OBJECT(buffer), "summit-view"))) {
        if (auto* view = static_cast<WPEView*>(g_weak_ref_get(weak))) {
            wpe_view_buffer_released(view, buffer);
            g_object_unref(view);
        }
    }
    g_object_unref(buffer);
}

static GdkTexture* textureForBuffer(SummitWebViewWidget* widget, WPEBuffer* buffer, const WPERectangle* damage, guint nDamage)
{
    if (!g_object_get_data(G_OBJECT(buffer), "summit-view")) {
        auto* weak = g_new0(GWeakRef, 1);
        g_weak_ref_init(weak, widget->view);
        g_object_set_data_full(G_OBJECT(buffer), "summit-view", weak, +[](gpointer data) {
            g_weak_ref_clear(static_cast<GWeakRef*>(data));
            g_free(data);
        });
    }
    int width = wpe_buffer_get_width(buffer);
    int height = wpe_buffer_get_height(buffer);
#if GTK_CHECK_VERSION(4, 14, 0)
    if (WPE_IS_BUFFER_DMA_BUF(buffer)) {
        auto* dmabuf = WPE_BUFFER_DMA_BUF(buffer);
        GdkDmabufTextureBuilder* builder = gdk_dmabuf_texture_builder_new();
        gdk_dmabuf_texture_builder_set_display(builder, gtk_widget_get_display(GTK_WIDGET(widget)));
        gdk_dmabuf_texture_builder_set_width(builder, width);
        gdk_dmabuf_texture_builder_set_height(builder, height);
        gdk_dmabuf_texture_builder_set_fourcc(builder, wpe_buffer_dma_buf_get_format(dmabuf));
        gdk_dmabuf_texture_builder_set_modifier(builder, wpe_buffer_dma_buf_get_modifier(dmabuf));
        gdk_dmabuf_texture_builder_set_premultiplied(builder, TRUE);
        guint planes = wpe_buffer_dma_buf_get_n_planes(dmabuf);
        gdk_dmabuf_texture_builder_set_n_planes(builder, planes);
        for (guint i = 0; i < planes; ++i) {
            gdk_dmabuf_texture_builder_set_fd(builder, i, wpe_buffer_dma_buf_get_fd(dmabuf, i));
            gdk_dmabuf_texture_builder_set_stride(builder, i, wpe_buffer_dma_buf_get_stride(dmabuf, i));
            gdk_dmabuf_texture_builder_set_offset(builder, i, wpe_buffer_dma_buf_get_offset(dmabuf, i));
        }
        // What changed since the frame shown now, so GTK redraws only that.
        // Only against a frame of the same size: after a resize (a tile's
        // splitter, #336) GTK kept showing the old frame for every later one.
        if (widget->texture && damage && nDamage && gdk_texture_get_width(widget->texture) == width
            && gdk_texture_get_height(widget->texture) == height) {
            gdk_dmabuf_texture_builder_set_update_texture(builder, widget->texture);
            cairo_region_t* region = cairo_region_create();
            for (guint i = 0; i < nDamage; ++i) {
                cairo_rectangle_int_t rect { damage[i].x, damage[i].y, damage[i].width, damage[i].height };
                cairo_region_union_rectangle(region, &rect);
            }
            gdk_dmabuf_texture_builder_set_update_region(builder, region);
            cairo_region_destroy(region);
        }
        GError* error = nullptr;
        GdkTexture* texture = gdk_dmabuf_texture_builder_build(builder, bufferReleased, g_object_ref(buffer), &error);
        g_object_unref(builder);
        if (texture)
            return texture;
        static bool warned;
        if (!warned) {
            g_warning("Summit: GTK cannot show the engine's DMA-BUF frames (%s); copying them", error ? summit::log::Plain(error->message) : "?");
            warned = true;
        }
        g_clear_error(&error);
        g_object_unref(buffer); // the reference given to the failed build
    }
#endif
    GBytes* pixels = nullptr;
    gsize stride = 0;
    GdkMemoryFormat format = GDK_MEMORY_B8G8R8A8_PREMULTIPLIED;
    if (WPE_IS_BUFFER_SHM(buffer)) {
        pixels = g_bytes_ref(wpe_buffer_shm_get_data(WPE_BUFFER_SHM(buffer)));
        stride = wpe_buffer_shm_get_stride(WPE_BUFFER_SHM(buffer));
    } else {
        // Read back through EGL: the frame is copied now and the buffer can go.
        GError* error = nullptr;
        pixels = wpe_buffer_import_to_pixels(buffer, &error);
        if (pixels)
            pixels = g_bytes_ref(pixels);
        g_clear_error(&error);
        stride = width * 4;
        format = GDK_MEMORY_R8G8B8A8_PREMULTIPLIED;
    }
    if (!pixels)
        return nullptr;
    GdkTexture* texture = gdk_memory_texture_new(width, height, format, pixels, stride);
    g_bytes_unref(pixels);
    // The buffer is the engine's again once GTK lets go of the texture.
    g_object_weak_ref(G_OBJECT(texture), [](gpointer data, GObject*) { bufferReleased(data); }, g_object_ref(buffer));
    return texture;
}

static void widgetAfterPaint(GdkFrameClock*, SummitWebViewWidget* widget)
{
    g_signal_handler_disconnect(widget->frameClock, widget->afterPaintId);
    widget->afterPaintId = 0;
    g_clear_object(&widget->frameClock);
    if (auto* buffer = widget->renderedPending) {
        widget->renderedPending = nullptr;
        summit::desktop::frames::Shown(widget->view);
        summit::desktop::frames::Acknowledge(widget->view, buffer);
        g_object_unref(buffer);
    }
}

static void widgetFlushRendered(SummitWebViewWidget* widget)
{
    if (widget->afterPaintId) {
        g_signal_handler_disconnect(widget->frameClock, widget->afterPaintId);
        widget->afterPaintId = 0;
        g_clear_object(&widget->frameClock);
    }
    if (auto* buffer = widget->renderedPending) {
        widget->renderedPending = nullptr;
        summit::desktop::frames::Shown(widget->view);
        summit::desktop::frames::Acknowledge(widget->view, buffer);
        g_object_unref(buffer);
    }
}

static void widgetShowBuffer(SummitWebViewWidget* widget, WPEBuffer* buffer, const WPERectangle* damage, guint nDamage)
{
    GdkTexture* texture = textureForBuffer(widget, buffer, damage, nDamage);
    if (!texture) {
        summit::desktop::frames::SkipFrame(widget->view, buffer);
        return;
    }
    summit::desktop::frames::Delivered(widget->view);
    widget->renderedPending = WPE_BUFFER(g_object_ref(buffer));
    widget->texture = texture;
    gtk_picture_set_paintable(GTK_PICTURE(widget->picture), GDK_PAINTABLE(texture));
    g_object_unref(texture);
    // The engine draws the next frame once this one is on screen: after the
    // frame clock's paint, or at once when the widget is not shown.
    GdkFrameClock* clock = gtk_widget_get_mapped(GTK_WIDGET(widget)) ? gtk_widget_get_frame_clock(GTK_WIDGET(widget)) : nullptr;
    if (!clock) {
        widgetFlushRendered(widget);
        return;
    }
    widget->frameClock = GDK_FRAME_CLOCK(g_object_ref(clock));
    widget->afterPaintId = g_signal_connect(clock, "after-paint", G_CALLBACK(widgetAfterPaint), widget);
}

static void summitWebViewWidgetPresentBuffer(SummitWebViewWidget* widget, WPEBuffer* buffer, const WPERectangle* damage, guint nDamage)
{
    // A frame still waiting for its paint was replaced: it counts as shown.
    widgetFlushRendered(widget);
    // Out of view too, it is kept for when the page is back: the engine draws
    // no other one for a page that does not change.
    if (widget->fence.ready(widget->view, buffer, widget, [](void* data, WPEBuffer* ready) {
        auto* widget = SUMMIT_WEB_VIEW_WIDGET(data);
        // The damage rectangles were borrowed for render_buffer only.
        if (SUMMIT_WPE_VIEW_GTK(widget->view)->widget == widget)
            widgetShowBuffer(widget, ready, nullptr, 0);
        else
            summit::desktop::frames::SkipFrame(widget->view, ready);
    }))
        widgetShowBuffer(widget, buffer, damage, nDamage);
}

// ---------------------------------------------------------------- widget: input

static WPEModifiers wpeModifiers(GdkModifierType state)
{
    unsigned modifiers = 0;
    if (state & GDK_CONTROL_MASK)
        modifiers |= WPE_MODIFIER_KEYBOARD_CONTROL;
    if (state & GDK_SHIFT_MASK)
        modifiers |= WPE_MODIFIER_KEYBOARD_SHIFT;
    if (state & GDK_ALT_MASK)
        modifiers |= WPE_MODIFIER_KEYBOARD_ALT;
    if (state & (GDK_META_MASK | GDK_SUPER_MASK))
        modifiers |= WPE_MODIFIER_KEYBOARD_META;
    if (state & GDK_LOCK_MASK)
        modifiers |= WPE_MODIFIER_KEYBOARD_CAPS_LOCK;
    if (state & GDK_BUTTON1_MASK)
        modifiers |= WPE_MODIFIER_POINTER_BUTTON1;
    if (state & GDK_BUTTON2_MASK)
        modifiers |= WPE_MODIFIER_POINTER_BUTTON2;
    if (state & GDK_BUTTON3_MASK)
        modifiers |= WPE_MODIFIER_POINTER_BUTTON3;
    if (state & GDK_BUTTON4_MASK)
        modifiers |= WPE_MODIFIER_POINTER_BUTTON4;
    if (state & GDK_BUTTON5_MASK)
        modifiers |= WPE_MODIFIER_POINTER_BUTTON5;
    return static_cast<WPEModifiers>(modifiers);
}

// The buttons held after a button's event, as WPE wants them: GDK's state is
// the one before it. With the button still held the engine takes its release
// for one of several, and the page gets no pointerup.
static WPEModifiers withButton(WPEModifiers modifiers, guint button, bool down)
{
    constexpr unsigned buttons[] = { WPE_MODIFIER_POINTER_BUTTON1, WPE_MODIFIER_POINTER_BUTTON2, WPE_MODIFIER_POINTER_BUTTON3 };
    const unsigned held = button >= 1 && button <= 3 ? buttons[button - 1] : 0;
    return static_cast<WPEModifiers>(down ? modifiers | held : modifiers & ~held);
}

static WPEInputSource wpeInputSource(GdkEvent* event)
{
    GdkDevice* device = event ? gdk_event_get_device(event) : nullptr;
    switch (device ? gdk_device_get_source(device) : GDK_SOURCE_MOUSE) {
    case GDK_SOURCE_PEN:
        return WPE_INPUT_SOURCE_PEN;
    case GDK_SOURCE_KEYBOARD:
        return WPE_INPUT_SOURCE_KEYBOARD;
    case GDK_SOURCE_TOUCHSCREEN:
        return WPE_INPUT_SOURCE_TOUCHSCREEN;
    case GDK_SOURCE_TOUCHPAD:
        return WPE_INPUT_SOURCE_TOUCHPAD;
    case GDK_SOURCE_TRACKPOINT:
        return WPE_INPUT_SOURCE_TRACKPOINT;
    case GDK_SOURCE_TABLET_PAD:
        return WPE_INPUT_SOURCE_TABLET_PAD;
    default:
        return WPE_INPUT_SOURCE_MOUSE;
    }
}

// A GtkEventControllerLegacy event's position in the widget's coordinates.
static bool eventPosition(SummitWebViewWidget* widget, GdkEvent* event, double* x, double* y)
{
    double surfaceX, surfaceY;
    if (!gdk_event_get_position(event, &surfaceX, &surfaceY))
        return false;
    GtkNative* native = gtk_widget_get_native(GTK_WIDGET(widget));
    if (!native)
        return false;
    double originX, originY;
    gtk_native_get_surface_transform(native, &originX, &originY);
    graphene_point_t in = GRAPHENE_POINT_INIT(static_cast<float>(surfaceX - originX), static_cast<float>(surfaceY - originY));
    graphene_point_t out;
    if (!gtk_widget_compute_point(GTK_WIDGET(native), GTK_WIDGET(widget), &in, &out))
        return false;
    // The page's coordinates (offset in Responsive Design Mode).
    *x = out.x - widget->pageX;
    *y = out.y - widget->pageY;
    return true;
}

// Whether a point (the page's coordinates) is on the page.
static bool onPage(SummitWebViewWidget* widget, double x, double y)
{
    if (!widget->view)
        return false;
    return x >= 0 && y >= 0 && x < wpe_view_get_width(widget->view) && y < wpe_view_get_height(widget->view);
}

static void sendEvent(SummitWebViewWidget* widget, WPEEvent* event)
{
    summit::desktop::UpdateKeymapModifiers(wpe_view_get_display(widget->view), wpe_event_get_modifiers(event));
    // chrome.idle: input is activity.
    summit::desktop::Browser::shared().extensions().noteUserActivity();
    // A click or key press: the page's next download is the user's (#436).
    if (auto type = wpe_event_get_event_type(event); type == WPE_EVENT_POINTER_DOWN || type == WPE_EVENT_KEYBOARD_KEY_DOWN)
        summit::desktop::Browser::shared().noteUserGesture(widget->view);
    wpe_view_event(widget->view, event);
    wpe_event_unref(event);
}

// A right click held back for a gesture that was none (#717).
static void widgetSendClick(SummitWebViewWidget* widget, double x, double y, guint32 time, WPEInputSource source)
{
    widget->lastX = x;
    widget->lastY = y;
    const guint count = wpe_view_compute_press_count(widget->view, x, y, 3, time);
    for (bool down : { true, false })
        sendEvent(widget, wpe_event_pointer_button_new(down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP, widget->view, source, time,
            withButton(static_cast<WPEModifiers>(0), 3, down), 3, x, y, count));
}

static void widgetCancelGesture(SummitWebViewWidget* widget)
{
    if (widget->mouse->cancel())
        gtk_widget_queue_draw(GTK_WIDGET(widget));
}

// A move or the release of the drag the engine carries out in the page (#756).
static void widgetSendDrag(SummitWebViewWidget* widget, double x, double y, bool up)
{
    if (!widget->view)
        return;
    const auto time = static_cast<guint32>(g_get_monotonic_time() / 1000);
    summit::desktop::PageDrops::away(widget->webView, x < 0 && y < 0);
    sendEvent(widget, up ? wpe_event_pointer_button_new(WPE_EVENT_POINTER_UP, widget->view, WPE_INPUT_SOURCE_MOUSE, time, static_cast<WPEModifiers>(0), 1, x, y, 1)
                         : wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, widget->view, WPE_INPUT_SOURCE_MOUSE, time, WPE_MODIFIER_POINTER_BUTTON1, x, y, 0, 0));
    if (up)
        summit::desktop::PageDrops::away(widget->webView, false);
}

// Lets go there, once the page has answered about that place: its dragend
// says what became of the drag. At no place (-1, -1) the drag ended elsewhere,
// or Escape ended it, and nothing is dropped.
static void widgetEndDrag(SummitWebViewWidget* widget, double x, double y)
{
    widgetSendDrag(widget, x, y, false);
    if (!widget->webView)
        return;
    summit::desktop::PageDrops::settled(widget->webView, [widget = GTK_WIDGET(g_object_ref(widget)), x, y] {
        widgetSendDrag(SUMMIT_WEB_VIEW_WIDGET(widget), x, y, true);
        g_object_unref(widget);
    });
}

static void widgetDragEnded(GdkDrag* drag, SummitWebViewWidget* widget)
{
    if (widget->drag != drag)
        return;
    g_signal_handlers_disconnect_by_data(drag, widget);
    widget->drag = nullptr;
    // It ended elsewhere: so it ends for the page.
    if (!widget->dragDropped)
        widgetEndDrag(widget, -1, -1);
    summit::desktop::PageDrops::pressed();
    g_object_unref(drag);
}

// What the page drags is the desktop's drag too, for other windows and
// Summit's own tabs. Over the page the engine goes on with its own.
static bool widgetDragOut(SummitWebViewWidget* widget, GdkEvent* event)
{
    const auto& what = *summit::desktop::PageDrops::dragged(widget->webView);
    std::vector<GdkContentProvider*> kinds;
    const auto add = [&](const char* type, const std::string& data) {
        g_autoptr(GBytes) bytes = g_bytes_new(data.data(), data.size());
        kinds.push_back(gdk_content_provider_new_for_bytes(type, bytes));
    };
    if (!what.url.empty())
        add("text/uri-list", what.url + "\r\n");
    if (!what.html.empty())
        add("text/html", what.html);
    if (!what.text.empty()) {
        add("text/plain;charset=utf-8", what.text);
        add("text/plain", what.text);
    }
    g_autoptr(GdkContentProvider) content = gdk_content_provider_new_union(kinds.data(), kinds.size());
    auto* drag = gdk_drag_begin(gdk_event_get_surface(event), gdk_event_get_device(event), content,
        static_cast<GdkDragAction>((what.copy ? GDK_ACTION_COPY : 0) | (what.link ? GDK_ACTION_LINK : 0)), 0, 0);
    if (!drag)
        return false;
    if (!what.label.empty()) {
        std::string text = what.label;
        std::replace_if(text.begin(), text.end(), [](unsigned char c) { return c < ' '; }, ' ');
        auto* label = gtk_label_new(text.c_str());
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(label), 32);
        gtk_label_set_single_line_mode(GTK_LABEL(label), TRUE);
        auto* card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(card, "osd");
        gtk_widget_add_css_class(card, "toolbar");
        gtk_box_append(GTK_BOX(card), label);
        gtk_drag_icon_set_child(GTK_DRAG_ICON(gtk_drag_icon_get_for_drag(drag)), card);
        gdk_drag_set_hotspot(drag, -12, -8);
    }
    widget->drag = drag;
    widget->dragDropped = false;
    g_signal_connect_object(drag, "dnd-finished", G_CALLBACK(widgetDragEnded), widget, static_cast<GConnectFlags>(0));
    g_signal_connect_object(drag, "cancel", G_CALLBACK(+[](GdkDrag* drag, GdkDragCancelReason, SummitWebViewWidget* widget) {
        widgetDragEnded(drag, widget);
    }), widget, static_cast<GConnectFlags>(0));
    return true;
}

void summit_web_view_widget_page_position(SummitWebViewWidget* widget, double* x, double* y)
{
    *x -= widget->pageX;
    *y -= widget->pageY;
}

gboolean summit_web_view_widget_drag_goes_on(SummitWebViewWidget* widget, GdkDrop* over, double x, double y, gboolean drop)
{
    if (!widget->drag || gdk_drop_get_drag(over) != widget->drag)
        return FALSE;
    x -= widget->pageX;
    y -= widget->pageY;
    if (drop) {
        widgetEndDrag(widget, x, y);
        widget->dragDropped = true;
    } else
        widgetSendDrag(widget, x, y, false);
    return TRUE;
}

static gboolean widgetLegacyEvent(GtkEventControllerLegacy* controller, GdkEvent* event, SummitWebViewWidget* widget)
{
    if (!widget->view)
        return FALSE;
    auto type = gdk_event_get_event_type(event);
    guint32 time = gdk_event_get_time(event);
    auto modifiers = wpeModifiers(gdk_event_get_modifier_state(event));
    auto source = wpeInputSource(event);
    double x = 0, y = 0;
    switch (type) {
    case GDK_BUTTON_PRESS:
    case GDK_BUTTON_RELEASE: {
        if (!eventPosition(widget, event, &x, &y))
            return FALSE;
        // The grey around a page in Responsive Design Mode takes presses.
        if (type == GDK_BUTTON_PRESS && !onPage(widget, x, y))
            return TRUE;
        // Where menus open (summit_web_view_widget_get_pointer): a tap or a
        // click with no motion before it is there too.
        widget->lastX = x;
        widget->lastY = y;
        guint button = gdk_button_event_get_button(event);
        if (button <= 7 && type == GDK_BUTTON_PRESS && !gtk_widget_has_focus(GTK_WIDGET(widget)))
            gtk_widget_grab_focus(GTK_WIDGET(widget));
        if (type == GDK_BUTTON_PRESS) {
            summit::desktop::PageDrops::pressed();
            if (widget->mouse->pressed(widget->webView, button, x, y)) {
                gtk_widget_queue_draw(GTK_WIDGET(widget));
                return TRUE;
            }
        } else if (const auto release = widget->mouse->released(button); release.taken) {
            gtk_widget_queue_draw(GTK_WIDGET(widget));
            if (release.click)
                widgetSendClick(widget, release.x, release.y, time, source);
            else if (!release.command.empty()) {
                // (Which may close the tab.)
                g_object_ref(widget);
                gtk_widget_activate_action(GTK_WIDGET(widget), "win.run-command", "s", release.command.c_str());
                g_object_unref(widget);
            }
            return TRUE;
        }
        bool down = type == GDK_BUTTON_PRESS;
        guint count = down ? wpe_view_compute_press_count(widget->view, x, y, button, time) : wpe_view_get_press_count(widget->view, button);
        sendEvent(widget, wpe_event_pointer_button_new(down ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP, widget->view, source, time,
            withButton(modifiers, button, down), button, x, y, count));
        return TRUE;
    }
    case GDK_MOTION_NOTIFY: {
        if (!eventPosition(widget, event, &x, &y))
            return FALSE;
        double dx = widget->pointerInside ? x - widget->lastX : 0;
        double dy = widget->pointerInside ? y - widget->lastY : 0;
        widget->lastX = x;
        widget->lastY = y;
        widget->pointerInside = true;
        if (widget->mouse->moved(x, y)) {
            if (widget->mouse->drawing())
                gtk_widget_queue_draw(GTK_WIDGET(widget));
            return TRUE;
        }
        // (Meanwhile the pointer is the desktop's.)
        if (widget->drag)
            return TRUE;
        if ((gdk_event_get_modifier_state(event) & GDK_BUTTON1_MASK)
            && summit::desktop::PageDrops::dragged(widget->webView) && widgetDragOut(widget, event))
            return TRUE;
        sendEvent(widget, wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, widget->view, source, time, modifiers, x, y, dx, dy));
        return TRUE;
    }
    case GDK_ENTER_NOTIFY:
    case GDK_LEAVE_NOTIFY: {
        if (!eventPosition(widget, event, &x, &y)) {
            x = widget->lastX;
            y = widget->lastY;
        }
        bool enter = type == GDK_ENTER_NOTIFY;
        widget->pointerInside = enter;
        if (!enter)
            gtk_widget_set_tooltip_text(GTK_WIDGET(widget), nullptr);
        widget->lastX = x;
        widget->lastY = y;
        sendEvent(widget, wpe_event_pointer_move_new(enter ? WPE_EVENT_POINTER_ENTER : WPE_EVENT_POINTER_LEAVE, widget->view, source, time, modifiers, x, y, 0, 0));
        return FALSE;
    }
    case GDK_SCROLL: {
        widgetCancelGesture(widget);
        if (!eventPosition(widget, event, &x, &y)) {
            x = widget->lastX;
            y = widget->lastY;
        }
        double dx = 0, dy = 0;
        gboolean precise = FALSE;
        switch (gdk_scroll_event_get_direction(event)) {
        case GDK_SCROLL_UP: dy = -1; break;
        case GDK_SCROLL_DOWN: dy = 1; break;
        case GDK_SCROLL_LEFT: dx = -1; break;
        case GDK_SCROLL_RIGHT: dx = 1; break;
        case GDK_SCROLL_SMOOTH:
            gdk_scroll_event_get_deltas(event, &dx, &dy);
#if GTK_CHECK_VERSION(4, 8, 0)
            // Touchpads scroll by pixels; wheels (also high-resolution ones) by notches.
            precise = gdk_scroll_event_get_unit(event) == GDK_SCROLL_UNIT_SURFACE;
#endif
            break;
        }
        gboolean stop = gdk_scroll_event_is_stop(event);
        // WPE's deltas point the other way (as WPE's Wayland platform gives them).
        auto* wheel = wpe_event_scroll_new(widget->view, source, time, modifiers, -dx, -dy, precise, stop && !dx && !dy, x, y);
        // With Ctrl, it zooms (#740).
        if (summit::desktop::WheelZoom(widget->webView, widget->view, wheel))
            wpe_event_unref(wheel);
        else
            sendEvent(widget, wheel);
        return TRUE;
    }
    case GDK_TOUCH_BEGIN:
    case GDK_TOUCH_UPDATE:
    case GDK_TOUCH_END:
    case GDK_TOUCH_CANCEL: {
        if (!eventPosition(widget, event, &x, &y))
            return FALSE;
        auto id = GPOINTER_TO_UINT(gdk_event_get_event_sequence(event));
        WPEEventType wpeType = type == GDK_TOUCH_BEGIN ? WPE_EVENT_TOUCH_DOWN : type == GDK_TOUCH_UPDATE ? WPE_EVENT_TOUCH_MOVE
            : type == GDK_TOUCH_END ? WPE_EVENT_TOUCH_UP : WPE_EVENT_TOUCH_CANCEL;
        if (type == GDK_TOUCH_BEGIN && !gtk_widget_has_focus(GTK_WIDGET(widget)))
            gtk_widget_grab_focus(GTK_WIDGET(widget));
        sendEvent(widget, wpe_event_touch_new(wpeType, widget->view, WPE_INPUT_SOURCE_TOUCHSCREEN, time, modifiers, id, x, y));
        return TRUE;
    }
    case GDK_TOUCHPAD_PINCH: {
        // Zooms the page, unless the page wants it (#921).
        if (!eventPosition(widget, event, &x, &y))
            return FALSE;
        using summit::desktop::PadPhase;
        const auto phase = gdk_touchpad_event_get_gesture_phase(event);
        summit::desktop::PadPinched(widget->webView, phase == GDK_TOUCHPAD_GESTURE_PHASE_BEGIN ? PadPhase::Begin
            : phase == GDK_TOUCHPAD_GESTURE_PHASE_UPDATE ? PadPhase::Move : PadPhase::End,
            phase == GDK_TOUCHPAD_GESTURE_PHASE_UPDATE ? gdk_touchpad_event_get_pinch_scale(event) : 1, x, y);
        return TRUE;
    }
    default:
        return FALSE;
    }
    (void)controller;
}

static void sendKeyEvent(SummitWebViewWidget* widget, WPEEventType type, GdkEvent* event, guint keyval, guint keycode, GdkModifierType state)
{
    // The engine asks the input method while it takes the key.
    g_object_ref(widget);
    widget->keyEvent = event;
    sendEvent(widget, wpe_event_keyboard_new(type, widget->view, WPE_INPUT_SOURCE_KEYBOARD, event ? gdk_event_get_time(event) : GDK_CURRENT_TIME,
        wpeModifiers(state), keycode, keyval));
    widget->keyEvent = nullptr;
    g_object_unref(widget);
}

gboolean summit_web_view_widget_is_composing(SummitWebViewWidget* widget)
{
    if (!widget->view || !SUMMIT_IS_WPE_VIEW_GTK(widget->view))
        return FALSE;
    auto* context = SUMMIT_WPE_VIEW_GTK(widget->view)->imContext;
    return context && context->composing;
}

static gboolean widgetKeyPressed(GtkEventControllerKey* controller, guint keyval, guint keycode, GdkModifierType state, SummitWebViewWidget* widget)
{
    if (!widget->view)
        return FALSE;
    if (keyval == GDK_KEY_Escape && widget->mouse->cancel()) {
        gtk_widget_queue_draw(GTK_WIDGET(widget));
        return TRUE;
    }
#ifdef GDK_WINDOWING_X11
    // Escape comes here while the desktop's drag goes on, and GDK leaves it to
    // the program. A Wayland compositor ends the drag itself.
    if (keyval == GDK_KEY_Escape && widget->drag && GDK_IS_X11_DISPLAY(gdk_drag_get_display(widget->drag))) {
        g_signal_emit_by_name(widget->drag, "cancel", GDK_DRAG_CANCEL_USER_CANCELLED);
        return TRUE;
    }
#endif
    // Escape ends a drag inside the page, with nothing dropped.
    if (keyval == GDK_KEY_Escape && !widget->drag && summit::desktop::PageDrops::dragging(widget->webView)) {
        widgetEndDrag(widget, -1, -1);
        summit::desktop::PageDrops::pressed();
        return TRUE;
    }
    GdkEvent* event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
    sendKeyEvent(widget, WPE_EVENT_KEYBOARD_KEY_DOWN, event, keyval, keycode, state);
    return TRUE;
}

static void widgetKeyReleased(GtkEventControllerKey* controller, guint keyval, guint keycode, GdkModifierType state, SummitWebViewWidget* widget)
{
    if (!widget->view)
        return;
    GdkEvent* event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
    sendKeyEvent(widget, WPE_EVENT_KEYBOARD_KEY_UP, event, keyval, keycode, state);
}

static void widgetFocusEnter(GtkEventControllerFocus*, SummitWebViewWidget* widget)
{
    if (widget->view)
        wpe_view_focus_in(widget->view);
}

static void widgetFocusLeave(GtkEventControllerFocus*, SummitWebViewWidget* widget)
{
    widgetCancelGesture(widget);
    summit::desktop::StopPinch(widget->webView);
    if (widget->view)
        wpe_view_focus_out(widget->view);
}

// ---------------------------------------------------------------- widget: life

static void widgetMeasure(GtkWidget*, GtkOrientation, int, int* minimum, int* natural, int* minimumBaseline, int* naturalBaseline)
{
    // A page fits any size; the shell gives the widget its room.
    *minimum = 0;
    *natural = 0;
    *minimumBaseline = -1;
    *naturalBaseline = -1;
}

static void widgetSizeAllocate(GtkWidget* gtkWidget, int width, int height, int baseline)
{
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(gtkWidget);
    // Responsive Design Mode: the page's size, at most the widget's (the
    // window is never made bigger for it), centred.
    int pageWidth = widget->pageWidth > 0 ? std::min(widget->pageWidth, width) : width;
    int pageHeight = widget->pageHeight > 0 ? std::min(widget->pageHeight, height) : height;
    widget->pageX = (width - pageWidth) / 2;
    widget->pageY = (height - pageHeight) / 2;
    GskTransform* transform = nullptr;
    if (widget->pageX || widget->pageY) {
        graphene_point_t offset = GRAPHENE_POINT_INIT(static_cast<float>(widget->pageX), static_cast<float>(widget->pageY));
        transform = gsk_transform_translate(nullptr, &offset);
    }
    gtk_widget_allocate(widget->offload, pageWidth, pageHeight, -1, transform);
    if (widget->view && pageWidth > 0 && pageHeight > 0 && (wpe_view_get_width(widget->view) != pageWidth || wpe_view_get_height(widget->view) != pageHeight))
        wpe_view_resized(widget->view, pageWidth, pageHeight);
    // The page's menus are this widget's popovers: GTK leaves it to their
    // parent to size them again, without which a menu's last item was cut.
    for (auto* child = gtk_widget_get_first_child(gtkWidget); child; child = gtk_widget_get_next_sibling(child)) {
        if (GTK_IS_POPOVER(child))
            gtk_popover_present(GTK_POPOVER(child));
    }
}

// The gesture's trail, and what letting go would do (#717).
static void widgetDrawGesture(SummitWebViewWidget* widget, GtkSnapshot* snapshot)
{
    auto* gtkWidget = GTK_WIDGET(widget);
    const double width = gtk_widget_get_width(gtkWidget), height = gtk_widget_get_height(gtkWidget);
    GdkRGBA accent { 0.21f, 0.52f, 0.89f, 1 };
#if ADW_CHECK_VERSION(1, 6, 0)
    g_autoptr(GdkRGBA) chosen = adw_style_manager_get_accent_color_rgba(adw_style_manager_get_default());
    accent = *chosen;
#endif
    graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(width), static_cast<float>(height));
    cairo_t* cr = gtk_snapshot_append_cairo(snapshot, &bounds);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    // Seen on any page: white around the accent.
    for (const auto& [line, color] : { std::pair { 7.0, GdkRGBA { 1, 1, 1, 0.8f } }, std::pair { 4.0, accent } }) {
        cairo_new_path(cr);
        for (const auto& [x, y] : widget->mouse->points())
            cairo_line_to(cr, x + widget->pageX, y + widget->pageY);
        cairo_set_line_width(cr, line);
        gdk_cairo_set_source_rgba(cr, &color);
        cairo_stroke(cr);
    }
    if (const auto text = widget->mouse->label(); !text.empty()) {
        g_autoptr(PangoLayout) layout = gtk_widget_create_pango_layout(gtkWidget, text.c_str());
        int textWidth, textHeight;
        pango_layout_get_pixel_size(layout, &textWidth, &textHeight);
        const double x = std::round((width - textWidth) / 2), y = std::round(height * 0.8);
        const double radius = textHeight / 2.0 + 8;
        cairo_new_path(cr);
        cairo_arc(cr, x - 4, y + textHeight / 2.0, radius, G_PI / 2, 3 * G_PI / 2);
        cairo_arc(cr, x + textWidth + 4, y + textHeight / 2.0, radius, -G_PI / 2, G_PI / 2);
        cairo_close_path(cr);
        cairo_set_source_rgba(cr, 0.1, 0.1, 0.1, 0.85);
        cairo_fill(cr);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_move_to(cr, x, y);
        pango_cairo_show_layout(cr, layout);
    }
    cairo_destroy(cr);
}

static void widgetSnapshot(GtkWidget* gtkWidget, GtkSnapshot* snapshot)
{
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(gtkWidget);
    if (widget->pageWidth > 0 || widget->pageHeight > 0) {
        // The neutral background around the page.
        GdkRGBA grey { 0.55f, 0.55f, 0.57f, 1 };
        graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, static_cast<float>(gtk_widget_get_width(gtkWidget)), static_cast<float>(gtk_widget_get_height(gtkWidget)));
        gtk_snapshot_append_color(snapshot, &grey, &bounds);
    }
    gtk_widget_snapshot_child(gtkWidget, widget->offload, snapshot);
    if (widget->mouse->drawing())
        widgetDrawGesture(widget, snapshot);
}

// Whether the page's view is this widget's: a tab dragged to another window
// gets a new widget for its view while the drag icon keeps the old one, which
// then leaves the view alone.
static bool widgetOwnsView(SummitWebViewWidget* widget)
{
    return widget->view && SUMMIT_WPE_VIEW_GTK(widget->view)->widget == widget;
}

static void widgetRealize(GtkWidget* gtkWidget)
{
    GTK_WIDGET_CLASS(summit_web_view_widget_parent_class)->realize(gtkWidget);
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(gtkWidget);
    if (!widget->view)
        return;
    auto* toplevel = wpe_view_get_toplevel(widget->view);
    if (toplevel && SUMMIT_IS_WPE_TOPLEVEL_GTK(toplevel)) {
        auto* root = gtk_widget_get_root(gtkWidget);
        toplevelGtkBind(SUMMIT_WPE_TOPLEVEL_GTK(toplevel), GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr);
    }
    if (widgetOwnsView(widget))
        viewGtkConnectInputMethod(SUMMIT_WPE_VIEW_GTK(widget->view));
}

static void widgetUnrealize(GtkWidget* gtkWidget)
{
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(gtkWidget);
    if (widgetOwnsView(widget)) {
        if (auto* toplevel = wpe_view_get_toplevel(widget->view); toplevel && SUMMIT_IS_WPE_TOPLEVEL_GTK(toplevel))
            toplevelGtkUnbind(SUMMIT_WPE_TOPLEVEL_GTK(toplevel));
        if (auto* input = SUMMIT_WPE_VIEW_GTK(widget->view)->imContext)
            gtk_im_context_set_client_widget(input->context, nullptr);
    }
    GTK_WIDGET_CLASS(summit_web_view_widget_parent_class)->unrealize(gtkWidget);
}

// Whether the widget's window has its pages occluded (#619,
// summit_web_view_widget_set_window_occluded).
static bool widgetWindowOccluded(GtkWidget* gtkWidget)
{
    auto* root = gtk_widget_get_root(gtkWidget);
    return root && g_object_get_data(G_OBJECT(root), "summit-pages-occluded");
}

static void widgetMap(GtkWidget* gtkWidget)
{
    GTK_WIDGET_CLASS(summit_web_view_widget_parent_class)->map(gtkWidget);
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(gtkWidget);
    if (widget->view && !widgetWindowOccluded(gtkWidget))
        wpe_view_map(widget->view);
}

static void widgetUnmap(GtkWidget* gtkWidget)
{
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(gtkWidget);
    summit::desktop::StopPinch(widget->webView);
    widgetFlushRendered(widget);
    if (widgetOwnsView(widget))
        wpe_view_unmap(widget->view);
    GTK_WIDGET_CLASS(summit_web_view_widget_parent_class)->unmap(gtkWidget);
}

static void widgetDispose(GObject* object)
{
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(object);
    if (auto* drag = std::exchange(widget->drag, nullptr))
        g_object_unref(drag);
    widget->fence.cancel();
    widgetFlushRendered(widget);
    if (widgetOwnsView(widget) && widget->texture)
        g_set_object(&SUMMIT_WPE_VIEW_GTK(widget->view)->lastFrame, widget->texture);
    if (widget->picture) {
        gtk_picture_set_paintable(GTK_PICTURE(widget->picture), nullptr);
        widget->texture = nullptr;
    }
    widgetClearPageAccessible(widget);
    g_clear_pointer(&widget->offload, gtk_widget_unparent);
    widget->picture = nullptr;
    // A menu of the page that is still open, or closing: Reload Off the Record
    // in it takes the page, and this widget, away.
    while (auto* child = gtk_widget_get_first_child(GTK_WIDGET(widget)))
        gtk_widget_unparent(child);
    if (widget->view) {
        if (widgetOwnsView(widget)) {
            SUMMIT_WPE_VIEW_GTK(widget->view)->widget = nullptr;
            viewGtkConnectInputMethod(SUMMIT_WPE_VIEW_GTK(widget->view));
        }
        if (widget->holdsView)
            g_object_unref(widget->view);
        widget->view = nullptr;
    }
    g_clear_object(&widget->webView);
    G_OBJECT_CLASS(summit_web_view_widget_parent_class)->dispose(object);
}

static void widgetFinalize(GObject* object)
{
    delete SUMMIT_WEB_VIEW_WIDGET(object)->mouse;
    G_OBJECT_CLASS(summit_web_view_widget_parent_class)->finalize(object);
}

// page_frame (MCP): the frame the widget shows, or the one its view kept
// while it had no widget, read back as BGRA premultiplied.
static bool grabViewFrame(WPEView* wpeView, summit::desktop::frames::Picture& picture)
{
    if (!SUMMIT_IS_WPE_VIEW_GTK(wpeView))
        return false;
    auto* view = SUMMIT_WPE_VIEW_GTK(wpeView);
    GdkTexture* texture = view->widget && view->widget->texture ? view->widget->texture : view->lastFrame;
    if (!texture)
        return false;
    g_autoptr(GdkTextureDownloader) downloader = gdk_texture_downloader_new(texture);
    gdk_texture_downloader_set_format(downloader, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED);
    gsize stride = 0;
    g_autoptr(GBytes) bytes = gdk_texture_downloader_download_bytes(downloader, &stride);
    gsize size = 0;
    const auto* data = static_cast<const uint8_t*>(g_bytes_get_data(bytes, &size));
    picture.width = gdk_texture_get_width(texture);
    picture.height = gdk_texture_get_height(texture);
    picture.stride = static_cast<int>(stride);
    picture.pixels.assign(data, data + size);
    return true;
}

// ---------------------------------------------------------------- widget: accessibility

// The page's root, before the picture, as the widget's first accessible
// child (GTK 4.14's AT-SPI socket; WebKitGTK does the same).
//
// GTK embeds the socket (and stops hiding it) when its accessibility context
// is realized, which happens when its parent is set only if the parent's own
// context is realized: the widget's is realized once a screen reader first
// asks for it, often after the page is bound, and GTK has no call that tells.
// So each query for the widget's children sets the socket's parent again,
// which realizes it at the first query after the widget's own (and does
// nothing once it is).
static GtkAccessible* widgetGetFirstAccessibleChild(GtkAccessible* accessible)
{
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(accessible);
    if (widget->pageAccessible) {
        gtk_accessible_set_accessible_parent(widget->pageAccessible, nullptr, nullptr);
        gtk_accessible_set_accessible_parent(widget->pageAccessible, accessible, GTK_ACCESSIBLE(gtk_widget_get_first_child(GTK_WIDGET(widget))));
        return GTK_ACCESSIBLE(g_object_ref(widget->pageAccessible));
    }
    if (auto* child = gtk_widget_get_first_child(GTK_WIDGET(widget)))
        return GTK_ACCESSIBLE(g_object_ref(child));
    return nullptr;
}

static void summitWebViewWidgetAccessibleInterfaceInit(GtkAccessibleInterface* iface)
{
    iface->get_first_accessible_child = widgetGetFirstAccessibleChild;
}

static void widgetClearPageAccessible(SummitWebViewWidget* widget)
{
    if (!widget->pageAccessible)
        return;
    gtk_accessible_set_accessible_parent(widget->pageAccessible, nullptr, nullptr);
    g_clear_object(&widget->pageAccessible);
}

// plugID: "bus name:object path"; a unique bus name may come without its ':'.
static void summitWebViewWidgetSetPageAccessible(SummitWebViewWidget* widget, const char* plugID)
{
    widgetClearPageAccessible(widget);
    const char* path = plugID ? strchr(plugID, '/') : nullptr;
    if (!path || path == plugID || path[-1] != ':')
        return;
#if !defined(SUMMIT_PAGE_ACCESSIBLE)
    return; // GTK before 4.14 cannot embed another process's AT-SPI tree.
#else
    std::string busName(plugID, path - 1 - plugID);
    if (!g_dbus_is_name(busName.c_str()) && g_dbus_is_unique_name((":" + busName).c_str()))
        busName.insert(0, ":");
    if (!g_dbus_is_name(busName.c_str()) || !g_variant_is_object_path(path))
        return;
    GError* error = nullptr;
    widget->pageAccessible = gtk_at_spi_socket_new(busName.c_str(), path, &error);
    if (!widget->pageAccessible) {
        g_warning("Summit: the page's accessibility tree cannot be embedded: %s", error ? summit::log::Plain(error->message) : "unknown error");
        g_clear_error(&error);
        return;
    }
    gtk_accessible_set_accessible_parent(widget->pageAccessible, GTK_ACCESSIBLE(widget), GTK_ACCESSIBLE(gtk_widget_get_first_child(GTK_WIDGET(widget))));
#endif
}

static void summit_web_view_widget_class_init(SummitWebViewWidgetClass* klass)
{
    summit::desktop::frames::SetGrabber(grabViewFrame);
    G_OBJECT_CLASS(klass)->dispose = widgetDispose;
    G_OBJECT_CLASS(klass)->finalize = widgetFinalize;
    auto* widgetClass = GTK_WIDGET_CLASS(klass);
    widgetClass->measure = widgetMeasure;
    widgetClass->size_allocate = widgetSizeAllocate;
    widgetClass->snapshot = widgetSnapshot;
    widgetClass->realize = widgetRealize;
    widgetClass->unrealize = widgetUnrealize;
    widgetClass->map = widgetMap;
    widgetClass->unmap = widgetUnmap;
    gtk_widget_class_set_css_name(widgetClass, "summit-web-view");
    gtk_widget_class_set_accessible_role(widgetClass, GTK_ACCESSIBLE_ROLE_GROUP);
}

static void summit_web_view_widget_init(SummitWebViewWidget* widget)
{
    auto* gtkWidget = GTK_WIDGET(widget);
    widget->mouse = new summit::desktop::PageMouse;
    gtk_widget_set_focusable(gtkWidget, TRUE);
    gtk_widget_set_hexpand(gtkWidget, TRUE);
    gtk_widget_set_vexpand(gtkWidget, TRUE);
    gtk_widget_set_overflow(gtkWidget, GTK_OVERFLOW_HIDDEN);

    widget->picture = gtk_picture_new();
    gtk_picture_set_can_shrink(GTK_PICTURE(widget->picture), TRUE);
#if GTK_CHECK_VERSION(4, 8, 0)
    gtk_picture_set_content_fit(GTK_PICTURE(widget->picture), GTK_CONTENT_FIT_FILL);
#endif
    gtk_widget_set_can_target(widget->picture, FALSE);
#if GTK_CHECK_VERSION(4, 14, 0)
    // Frames go to the compositor as they are where it can show them (a
    // Wayland subsurface), without GTK drawing them into its own.
    widget->offload = gtk_graphics_offload_new(widget->picture);
#else
    widget->offload = widget->picture;
#endif
    gtk_widget_set_can_target(widget->offload, FALSE);
    gtk_widget_set_parent(widget->offload, gtkWidget);

    auto* legacy = gtk_event_controller_legacy_new();
    g_signal_connect(legacy, "event", G_CALLBACK(widgetLegacyEvent), widget);
    gtk_widget_add_controller(gtkWidget, legacy);

    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(widgetKeyPressed), widget);
    g_signal_connect(keys, "key-released", G_CALLBACK(widgetKeyReleased), widget);
    gtk_widget_add_controller(gtkWidget, keys);

    auto* focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "enter", G_CALLBACK(widgetFocusEnter), widget);
    g_signal_connect(focus, "leave", G_CALLBACK(widgetFocusLeave), widget);
    gtk_widget_add_controller(gtkWidget, focus);
}

static void watchPageTooltips(SummitWebViewWidget* widget)
{
    if (!g_signal_lookup("summit-tooltip-changed", WPE_TYPE_VIEW))
        return;
    g_signal_connect_object(widget->view, "summit-tooltip-changed", G_CALLBACK(+[](WPEView*, const char* text, SummitWebViewWidget* widget) {
        if (widgetOwnsView(widget))
            gtk_widget_set_tooltip_text(GTK_WIDGET(widget), widget->pointerInside && text && *text ? text : nullptr);
    }), widget, static_cast<GConnectFlags>(0));
}

GtkWidget* summit_web_view_widget_new(WebKitWebView* webView)
{
    g_return_val_if_fail(WEBKIT_IS_WEB_VIEW(webView), nullptr);
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(g_object_new(SUMMIT_TYPE_WEB_VIEW_WIDGET, nullptr));
    widget->webView = WEBKIT_WEB_VIEW(g_object_ref(webView));
    widget->view = webkit_web_view_get_wpe_view(webView);
    summit::desktop::WatchPinch(webView, widget->view);
    if (widget->view && SUMMIT_IS_WPE_VIEW_GTK(widget->view)) {
        auto* view = SUMMIT_WPE_VIEW_GTK(widget->view);
        // The page's last frame, from the widget it had (still there while
        // another window's tab bar lets go of it, or gone).
        GdkTexture* last = view->widget && view->widget->texture ? view->widget->texture : view->lastFrame;
        if (last) {
            widget->texture = last;
            gtk_picture_set_paintable(GTK_PICTURE(widget->picture), GDK_PAINTABLE(last));
        }
        g_clear_object(&view->lastFrame);
        view->widget = widget;
        watchPageTooltips(widget);
        if (view->plugID)
            summitWebViewWidgetSetPageAccessible(widget, view->plugID);
        viewGtkConnectInputMethod(view);
    } else {
        g_warning("Summit: the web view was not created on the GTK display");
        widget->view = nullptr;
    }
    return GTK_WIDGET(widget);
}

GtkWidget* summit_web_view_widget_new_for_view(WPEView* wpeView)
{
    g_return_val_if_fail(SUMMIT_IS_WPE_VIEW_GTK(wpeView), nullptr);
    auto* widget = SUMMIT_WEB_VIEW_WIDGET(g_object_new(SUMMIT_TYPE_WEB_VIEW_WIDGET, nullptr));
    widget->view = WPE_VIEW(g_object_ref(wpeView));
    widget->holdsView = true;
    auto* view = SUMMIT_WPE_VIEW_GTK(wpeView);
    g_clear_object(&view->lastFrame);
    view->widget = widget;
    watchPageTooltips(widget);
    viewGtkConnectInputMethod(view);
    if (view->plugID)
        summitWebViewWidgetSetPageAccessible(widget, view->plugID);
    if (auto* toplevel = wpe_view_get_toplevel(wpeView); toplevel && SUMMIT_IS_WPE_TOPLEVEL_GTK(toplevel))
        SUMMIT_WPE_TOPLEVEL_GTK(toplevel)->titlesWindow = true;
    return GTK_WIDGET(widget);
}

WebKitWebView* summit_web_view_widget_get_web_view(SummitWebViewWidget* widget)
{
    g_return_val_if_fail(SUMMIT_IS_WEB_VIEW_WIDGET(widget), nullptr);
    return widget->webView;
}

void summit_web_view_widget_get_pointer(SummitWebViewWidget* widget, double* x, double* y)
{
    g_return_if_fail(SUMMIT_IS_WEB_VIEW_WIDGET(widget));
    // The widget's coordinates (the page is offset in Responsive Design Mode).
    *x = widget->lastX + widget->pageX;
    *y = widget->lastY + widget->pageY;
}

void summit_web_view_widget_set_page_size(SummitWebViewWidget* widget, int width, int height)
{
    g_return_if_fail(SUMMIT_IS_WEB_VIEW_WIDGET(widget));
    if (widget->pageWidth == width && widget->pageHeight == height)
        return;
    widget->pageWidth = std::max(width, 0);
    widget->pageHeight = std::max(height, 0);
    gtk_widget_queue_allocate(GTK_WIDGET(widget));
    gtk_widget_queue_draw(GTK_WIDGET(widget));
}

void summit_web_view_widget_get_page_area(SummitWebViewWidget* widget, int* width, int* height)
{
    g_return_if_fail(SUMMIT_IS_WEB_VIEW_WIDGET(widget));
    *width = widget->view ? wpe_view_get_width(widget->view) : 0;
    *height = widget->view ? wpe_view_get_height(widget->view) : 0;
}

static void setOccludedBelow(GtkWidget* parent, bool occluded)
{
    for (auto* child = gtk_widget_get_first_child(parent); child; child = gtk_widget_get_next_sibling(child)) {
        if (SUMMIT_IS_WEB_VIEW_WIDGET(child)) {
            auto* widget = SUMMIT_WEB_VIEW_WIDGET(child);
            if (!widgetOwnsView(widget) || !gtk_widget_get_mapped(child))
                continue;
            if (occluded) {
                // As an unmap: the picture keeps the last frame, also one
                // that is still on the way.
                widgetFlushRendered(widget);
                wpe_view_unmap(widget->view);
            } else
                wpe_view_map(widget->view);
            continue;
        }
        setOccludedBelow(child, occluded);
    }
}

void summit_web_view_widget_set_window_occluded(GtkWindow* window, gboolean occluded)
{
    g_return_if_fail(GTK_IS_WINDOW(window));
    if (!!g_object_get_data(G_OBJECT(window), "summit-pages-occluded") == !!occluded)
        return;
    g_object_set_data(G_OBJECT(window), "summit-pages-occluded", occluded ? GINT_TO_POINTER(1) : nullptr);
    setOccludedBelow(GTK_WIDGET(window), occluded);
}

gboolean summit_web_view_widget_window_hidden_from_view(GtkWindow* window)
{
    g_return_val_if_fail(GTK_IS_WINDOW(window), FALSE);
    auto* surface = gtk_native_get_surface(GTK_NATIVE(window));
    if (!surface || !GDK_IS_TOPLEVEL(surface))
        return FALSE;
    auto state = gdk_toplevel_get_state(GDK_TOPLEVEL(surface));
    unsigned hidden = GDK_TOPLEVEL_STATE_MINIMIZED;
#if GTK_CHECK_VERSION(4, 12, 0)
    hidden |= GDK_TOPLEVEL_STATE_SUSPENDED;
#endif
    return (state & hidden) != 0;
}

void summit_web_view_widget_set_offload(SummitWebViewWidget* widget, gboolean enabled)
{
#if GTK_CHECK_VERSION(4, 14, 0)
    if (GTK_IS_GRAPHICS_OFFLOAD(widget->offload))
        gtk_graphics_offload_set_enabled(GTK_GRAPHICS_OFFLOAD(widget->offload), enabled ? GTK_GRAPHICS_OFFLOAD_ENABLED : GTK_GRAPHICS_OFFLOAD_DISABLED);
#else
    (void)widget;
    (void)enabled;
#endif
}
