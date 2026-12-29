// Summit for GNOME: windows that go on after the graphics device is lost (GraphicsLoss.h, #899).
#include "GraphicsLoss.h"

#include <atomic>
#include <cstring>
#include <dlfcn.h>
#include <gtk/gtk.h>
#include <vector>

// In place of the Vulkan loader's, which it calls: GTK (4.22) ends the process when it lets go of a surface whose last
// picture is not done, and takes every answer but VK_SUCCESS for that. On a lost device no picture is on its way any
// more. As the functions of a shared library, the program's own comes first.
extern "C" __attribute__((visibility("default"))) int vkGetFenceStatus(void* device, void* fence)
{
    constexpr int kSuccess = 0, kDeviceLost = -4;
    static const auto next = reinterpret_cast<int (*)(void*, void*)>(dlsym(RTLD_NEXT, "vkGetFenceStatus"));
    const int result = next ? next(device, fence) : kDeviceLost;
    return result == kDeviceLost ? kSuccess : result;
}

namespace summit::gnome {

namespace {

std::atomic<bool> sLost { false }; // Once per process: what the old device still says later is no new loss.

void AddOpenPopovers(GtkWidget* parent, std::vector<GtkPopover*>& popovers)
{
    for (auto* child = gtk_widget_get_first_child(parent); child; child = gtk_widget_get_next_sibling(child)) {
        if (GTK_IS_POPOVER(child) && gtk_widget_get_mapped(child))
            popovers.push_back(GTK_POPOVER(g_object_ref(child)));
        AddOpenPopovers(child, popovers);
    }
}

gboolean DrawWithOpenGL(gpointer)
{
    auto* display = gdk_display_get_default();
    if (!display)
        return G_SOURCE_REMOVE;
    // GTK keeps the lost Vulkan device for as long as something of the display uses it, so a new Vulkan renderer would
    // get it again. For a new surface it asks the display for a renderer first (gsk_renderer_new_for_surface()), and
    // goes on to the others when that one cannot be had.
    g_object_set_data(G_OBJECT(display), "gsk-renderer", const_cast<char*>("gl"));

    std::vector<GtkWidget*> windows;
    auto* all = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(all); ++i) {
        auto* window = static_cast<GtkWidget*>(g_list_model_get_item(all, i));
        if (gtk_widget_get_realized(window))
            windows.push_back(window);
        else
            g_object_unref(window);
    }
    g_message("Summit: the graphics device is lost; %zu windows are drawn with OpenGL from now on", windows.size());

    // An open menu would not come back with its window, and would keep the keys to itself.
    std::vector<GtkPopover*> popovers;
    for (auto* window : windows)
        AddOpenPopovers(window, popovers);
    for (auto it = popovers.rbegin(); it != popovers.rend(); ++it) {
        gtk_popover_popdown(*it);
        g_object_unref(*it);
    }

    // A renderer stays with its surface.
    std::vector<GtkWidget*> shown;
    for (auto* window : windows) {
        if (gtk_widget_get_mapped(window))
            shown.push_back(window);
        gtk_widget_unmap(window);
    }
    for (auto* window : windows)
        gtk_widget_unrealize(window);
    for (auto* window : shown) {
        if (gtk_widget_get_visible(window)) {
            gtk_widget_realize(window);
            gtk_widget_map(window);
        }
    }
    for (auto* window : windows)
        g_object_unref(window);
    return G_SOURCE_REMOVE;
}

bool TellsOfLoss(const GLogField* fields, gsize count)
{
    bool fromToolkit = false, lost = false;
    for (gsize i = 0; i < count; ++i) {
        if (fields[i].length != -1 || !fields[i].value)
            continue;
        auto* value = static_cast<const char*>(fields[i].value);
        if (!strcmp(fields[i].key, "GLIB_DOMAIN"))
            fromToolkit = !strcmp(value, "Gsk") || !strcmp(value, "Gdk");
        else if (!strcmp(fields[i].key, "MESSAGE"))
            lost = strstr(value, "VK_ERROR_DEVICE_LOST");
    }
    return fromToolkit && lost;
}

GLogWriterOutput Write(GLogLevelFlags level, const GLogField* fields, gsize count, gpointer data)
{
    // In the middle of a drawing, and perhaps in another thread.
    if (TellsOfLoss(fields, count) && !sLost.exchange(true))
        g_idle_add_full(G_PRIORITY_HIGH, DrawWithOpenGL, nullptr, nullptr);
    return g_log_writer_default(level, fields, count, data);
}

} // namespace

void WatchGraphicsLoss()
{
    g_log_set_writer_func(Write, nullptr, nullptr);
}

} // namespace summit::gnome
