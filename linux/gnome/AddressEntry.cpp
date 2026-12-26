#include "AddressEntry.h"

#include "core/PageAddress.h"

struct _SummitAddressEntry {
    GtkEntry parent;
};
G_DECLARE_FINAL_TYPE(SummitAddressEntry, summit_address_entry, SUMMIT, ADDRESS_ENTRY, GtkEntry)
G_DEFINE_FINAL_TYPE(SummitAddressEntry, summit_address_entry, GTK_TYPE_ENTRY)

static void summit_address_entry_snapshot(GtkWidget* widget, GtkSnapshot* snapshot)
{
    auto* text = GTK_WIDGET(gtk_editable_get_delegate(GTK_EDITABLE(widget)));
    auto* root = gtk_widget_get_root(widget);
    auto* focus = root ? gtk_root_get_focus(root) : nullptr;
    const int width = gtk_widget_get_width(text);
    const std::string address = gtk_editable_get_text(GTK_EDITABLE(widget));
    g_autoptr(PangoLayout) layout = gtk_widget_create_pango_layout(text, nullptr);
    int wide = 0, high = 0;
    const auto fits = [&](std::string_view part) {
        pango_layout_set_text(layout, part.data(), static_cast<int>(part.size()));
        pango_layout_get_pixel_size(layout, &wide, &high);
        return wide <= width;
    };
    const bool focused = focus && (focus == widget || gtk_widget_is_ancestor(focus, widget));
    const std::string shown = focused || width <= 0 ? address : summit::AddressForRoom(address, fits);
    if (shown == address) {
        GTK_WIDGET_CLASS(summit_address_entry_parent_class)->snapshot(widget, snapshot);
        return;
    }
    for (auto* child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child)) {
        if (child != text) {
            gtk_widget_snapshot_child(widget, child, snapshot);
            continue;
        }
        // Drawn all the same, or it would not tell of its next change.
        gtk_snapshot_push_opacity(snapshot, 0);
        gtk_widget_snapshot_child(widget, child, snapshot);
        gtk_snapshot_pop(snapshot);
    }
    graphene_point_t at;
    const graphene_point_t start = GRAPHENE_POINT_INIT(0, 0);
    if (!gtk_widget_compute_point(text, widget, &start, &at))
        return;
    fits(shown);
    if (gtk_widget_get_direction(text) == GTK_TEXT_DIR_RTL)
        at.x += static_cast<float>(width - wide);
    at.y += static_cast<float>((gtk_widget_get_height(text) - high) / 2);
    GdkRGBA ink;
    gtk_widget_get_color(text, &ink);
    gtk_snapshot_save(snapshot);
    gtk_snapshot_translate(snapshot, &at);
    gtk_snapshot_append_layout(snapshot, layout, &ink);
    gtk_snapshot_restore(snapshot);
}

static void summit_address_entry_init(SummitAddressEntry*)
{
}

static void summit_address_entry_class_init(SummitAddressEntryClass* klass)
{
    auto* widget = GTK_WIDGET_CLASS(klass);
    widget->snapshot = summit_address_entry_snapshot;
    // The focus came or went.
    widget->state_flags_changed = [](GtkWidget* widget, GtkStateFlags before) {
        GTK_WIDGET_CLASS(summit_address_entry_parent_class)->state_flags_changed(widget, before);
        gtk_widget_queue_draw(widget);
    };
}

namespace summit::gnome {

GtkWidget* NewAddressEntry()
{
    return GTK_WIDGET(g_object_new(summit_address_entry_get_type(), nullptr));
}

} // namespace summit::gnome
