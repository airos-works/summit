// Summit for GNOME: why a preference does not take what was typed (#839).
#pragma once

#include "Announce.h"

#include <adwaita.h>

#include <string>

namespace summit::gnome {

// Shows the sentence in a row under the entry row and has a screen reader say
// it, each time; nothing (empty) or typing on takes it away. True: refused.
// The row must be in its list already. Return again on a refused text, where
// the row has no "apply" to send, asks once more.
inline bool Refuse(AdwEntryRow* entry, const std::string& why)
{
    static constexpr const char* kKey = "summit-problem";
    auto* problem = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(entry), kKey));
    if (why.empty()) {
        gtk_widget_remove_css_class(GTK_WIDGET(entry), "error");
        if (problem)
            gtk_widget_set_visible(problem, FALSE);
        return false;
    }
    if (!problem) {
        auto* label = gtk_label_new(nullptr);
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_widget_add_css_class(label, "error");
        gtk_widget_add_css_class(label, "caption");
        gtk_widget_set_margin_start(label, 12);
        gtk_widget_set_margin_end(label, 12);
        gtk_widget_set_margin_top(label, 8);
        gtk_widget_set_margin_bottom(label, 8);
        problem = gtk_list_box_row_new();
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(problem), FALSE);
        gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(problem), FALSE);
        gtk_widget_set_focusable(problem, FALSE);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(problem), label);
        if (auto* list = gtk_widget_get_ancestor(GTK_WIDGET(entry), GTK_TYPE_LIST_BOX))
            gtk_list_box_insert(GTK_LIST_BOX(list), problem, gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(entry)) + 1);
        g_object_set_data(G_OBJECT(entry), kKey, problem);
        // They go together with their list. A list that drops the entry alone is made anew here.
        g_signal_connect(entry, "changed", G_CALLBACK(+[](AdwEntryRow* entry, gpointer) { Refuse(entry, {}); }), nullptr);
        g_signal_connect(entry, "entry-activated", G_CALLBACK(+[](AdwEntryRow* entry, gpointer) {
            if (gtk_widget_has_css_class(GTK_WIDGET(entry), "error"))
                g_signal_emit_by_name(entry, "apply");
        }), nullptr);
    }
    gtk_label_set_text(GTK_LABEL(gtk_list_box_row_get_child(GTK_LIST_BOX_ROW(problem))), why.c_str());
    gtk_widget_set_visible(problem, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(entry), "error");
    Announce(GTK_ACCESSIBLE(entry), why.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_HIGH);
    // Pressing Apply takes the focus out of the field: back to what is to be corrected, which also brings it into view.
    adw_entry_row_grab_focus_without_selecting(entry);
    return true;
}

} // namespace summit::gnome
