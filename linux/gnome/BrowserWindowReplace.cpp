// Summit for GNOME: the Find and Replace bar (#710). What it does is in
// common/ReplaceSession.cpp. docs/linux.md.
#include "Announce.h"
#include "BrowserWindow.h"

namespace summit::gnome {

namespace {

GtkWidget* BarButton(GtkWidget* box, const char* text, const char* icon, const char* name)
{
    auto* button = icon ? gtk_button_new_from_icon_name(icon) : gtk_button_new_with_label(text);
    if (icon) {
        gtk_widget_add_css_class(button, "flat");
        gtk_widget_set_tooltip_text(button, name);
        gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
    }
    gtk_box_append(GTK_BOX(box), button);
    return button;
}

GtkWidget* BarEntry(const char* name)
{
    auto* entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), name);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 12);
    gtk_widget_set_hexpand(entry, TRUE);
    return entry;
}

} // namespace

GtkWidget* BrowserWindow::buildReplaceBar()
{
    fReplaceBar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(fReplaceBar, "toolbar");
    auto* clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 760);
    gtk_widget_set_hexpand(clamp, TRUE);
    auto* rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

    auto* finding = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    fReplaceFind = BarEntry("Find in the field");
    gtk_box_append(GTK_BOX(finding), fReplaceFind);
    auto* previous = BarButton(finding, nullptr, "go-up-symbolic", "Previous Match");
    auto* next = BarButton(finding, nullptr, "go-down-symbolic", "Next Match");
    fReplaceCase = gtk_check_button_new_with_mnemonic("_Match Case");
    fReplaceWords = gtk_check_button_new_with_mnemonic("Whole _Words");
    // GTK's own name for them has the underscore.
    gtk_accessible_update_property(GTK_ACCESSIBLE(fReplaceCase), GTK_ACCESSIBLE_PROPERTY_LABEL, "Match Case", -1);
    gtk_accessible_update_property(GTK_ACCESSIBLE(fReplaceWords), GTK_ACCESSIBLE_PROPERTY_LABEL, "Whole Words", -1);
    gtk_box_append(GTK_BOX(finding), fReplaceCase);
    gtk_box_append(GTK_BOX(finding), fReplaceWords);
    gtk_box_append(GTK_BOX(rows), finding);

    auto* replacing = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    fReplaceWith = BarEntry("Replace with");
    gtk_box_append(GTK_BOX(replacing), fReplaceWith);
    auto* one = BarButton(replacing, "Replace", nullptr, nullptr);
    auto* all = BarButton(replacing, "Replace All", nullptr, nullptr);
    auto* undo = BarButton(replacing, "Undo", nullptr, nullptr);
    gtk_box_append(GTK_BOX(rows), replacing);

    fReplaceStatus = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(fReplaceStatus), 0);
    gtk_label_set_wrap(GTK_LABEL(fReplaceStatus), TRUE);
    gtk_widget_add_css_class(fReplaceStatus, "dim-label");
    gtk_box_append(GTK_BOX(rows), fReplaceStatus);
    adw_clamp_set_child(ADW_CLAMP(clamp), rows);
    gtk_box_append(GTK_BOX(fReplaceBar), clamp);
    auto* close = BarButton(fReplaceBar, nullptr, "window-close-symbolic", "Close");
    gtk_widget_set_valign(close, GTK_ALIGN_START);
    gtk_widget_set_visible(fReplaceBar, FALSE);

    auto connect = [this](GtkWidget* button, void (*run)(BrowserWindow*)) {
        g_object_set_data(G_OBJECT(button), "summit-run", reinterpret_cast<gpointer>(run));
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
            reinterpret_cast<void (*)(BrowserWindow*)>(g_object_get_data(G_OBJECT(button), "summit-run"))(self);
        }), this);
    };
    connect(previous, [](BrowserWindow* self) { self->fReplace.next(false); });
    connect(next, [](BrowserWindow* self) { self->fReplace.next(true); });
    connect(one, [](BrowserWindow* self) { self->fReplace.replace(); });
    connect(all, [](BrowserWindow* self) { self->fReplace.replaceAll(); });
    connect(undo, [](BrowserWindow* self) { self->fReplace.undoAll(); });
    connect(close, [](BrowserWindow* self) { self->showReplaceBar(false); });
    auto options = +[](BrowserWindow* self) {
        self->fReplace.setOptions(gtk_editable_get_text(GTK_EDITABLE(self->fReplaceFind)), gtk_editable_get_text(GTK_EDITABLE(self->fReplaceWith)),
            gtk_check_button_get_active(GTK_CHECK_BUTTON(self->fReplaceCase)), gtk_check_button_get_active(GTK_CHECK_BUTTON(self->fReplaceWords)));
    };
    for (auto* widget : { fReplaceFind, fReplaceWith })
        g_signal_connect_swapped(widget, "changed", G_CALLBACK(options), this);
    for (auto* widget : { fReplaceCase, fReplaceWords })
        g_signal_connect_swapped(widget, "toggled", G_CALLBACK(options), this);
    g_signal_connect(fReplaceFind, "activate", G_CALLBACK(+[](GtkEntry*, BrowserWindow* self) { self->fReplace.next(true); }), this);
    g_signal_connect(fReplaceWith, "activate", G_CALLBACK(+[](GtkEntry*, BrowserWindow* self) { self->fReplace.replace(); }), this);
    auto* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, BrowserWindow* self) -> gboolean {
        if (key == GDK_KEY_Escape) {
            self->showReplaceBar(false);
            return TRUE;
        }
        if ((key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) && (state & GDK_SHIFT_MASK)) {
            self->fReplace.next(false);
            return TRUE;
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(fReplaceBar, keys);

    fReplace.selected = [this](const std::string& text) {
        gtk_editable_set_text(GTK_EDITABLE(fReplaceFind), text.c_str());
        gtk_editable_select_region(GTK_EDITABLE(fReplaceFind), 0, -1);
    };
    fReplace.changed = [this, one, all, undo, previous, next](const summit::desktop::ReplaceSession::Status& status) {
        auto* focus = gtk_root_get_focus(GTK_ROOT(fWindow));
        const bool focused = focus && gtk_widget_is_ancestor(focus, fReplaceBar);
        gtk_label_set_text(GTK_LABEL(fReplaceStatus), status.text.c_str());
        gtk_widget_set_visible(fReplaceStatus, !status.text.empty());
        for (auto* button : { one, all })
            gtk_widget_set_sensitive(button, status.canReplace);
        for (auto* button : { previous, next })
            gtk_widget_set_sensitive(button, status.usable && !status.working);
        gtk_widget_set_visible(undo, status.canUndo);
        // The button that had the focus went: the bar keeps it.
        if (focused && (!gtk_widget_get_sensitive(focus) || !gtk_widget_get_visible(focus)))
            gtk_widget_grab_focus(fReplaceWith);
        Announce(GTK_ACCESSIBLE(fReplaceBar), status.text.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_LOW);
    };
    fReplace.tooLong = [this](int seconds) {
        confirmWithOption("Replace without Undo?",
            "The field is so large that replacing everything in a way that can be undone takes about " + std::to_string(seconds) + " seconds.",
            "Without Undo", {}, [this](bool yes, bool) { yes ? fReplace.replaceAll(true) : fReplace.stop(); });
    };
    return fReplaceBar;
}

void BrowserWindow::showReplaceBar(bool show)
{
    auto* tab = selectedTab();
    if (show && tab && tab->view()) {
        selectionSearch(nullptr);
        showFindBar(false);
        gtk_widget_set_visible(fReplaceBar, TRUE);
        fReplace.start(*tab);
        gtk_widget_grab_focus(fReplaceFind);
        return;
    }
    if (!gtk_widget_get_visible(fReplaceBar))
        return;
    gtk_widget_set_visible(fReplaceBar, FALSE);
    // The field in the page again.
    if (tab)
        if (auto* page = webWidget(*tab))
            gtk_widget_grab_focus(page);
    fReplace.end();
}

} // namespace summit::gnome
