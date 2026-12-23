// Summit for GNOME: small windows (#716), and the commands mouse gestures
// and the extra mouse buttons run (#717). What they do is in
// common/LinkRouting.cpp and common/PageMouse.cpp. docs/linux.md.
#include "BrowserWindow.h"
#include "KeepAbove.h"

using summit::desktop::Browser;

namespace summit::gnome {

void BrowserWindow::installLinkActions()
{
    static const struct {
        const char* name;
        bool address; // takes one
        void (*run)(BrowserWindow*, const char*);
    } actions[] = {
        { "small-window", false, [](BrowserWindow* self, const char*) {
            if (auto* tab = self->menuTab(); tab && Browser::shared().canBeSmall(*tab))
                Browser::shared().moveToSmallWindow(*tab);
        } },
        // For a quick search: a blank page, the address field ready.
        { "new-small-window", false, [](BrowserWindow* self, const char*) {
            if (!self->fModel->isTor())
                Browser::shared().openSmallWindow("about:blank", self->fModel->isPrivate(), 0);
        } },
        { "main-window", false, [](BrowserWindow* self, const char*) { Browser::shared().openInMainWindow(*self->fModel); } },
        { "open-small-window", true, [](BrowserWindow* self, const char* url) {
            auto* tab = self->selectedTab();
            Browser::shared().openSmallWindow(url, self->fModel->isPrivate(), tab ? tab->container() : 0);
        } },
        // A command of core/Commands, as a gesture or a mouse button runs it.
        { "run-command", true, [](BrowserWindow* self, const char* id) {
            if (const auto action = self->hasCommand(id) ? self->commandAction(id) : std::string(); !action.empty())
                gtk_widget_activate_action(self->fWindow, action.c_str(), nullptr);
        } },
        { "scroll-top", false, [](BrowserWindow* self, const char*) {
            if (auto* tab = self->selectedTab())
                Browser::shared().scrollToEnd(*tab, false);
        } },
        { "scroll-bottom", false, [](BrowserWindow* self, const char*) {
            if (auto* tab = self->selectedTab())
                Browser::shared().scrollToEnd(*tab, true);
        } },
    };
    for (const auto& action : actions) {
        auto* simple = g_simple_action_new(action.name, action.address ? G_VARIANT_TYPE_STRING : nullptr);
        g_object_set_data(G_OBJECT(simple), "summit-run", reinterpret_cast<gpointer>(action.run));
        g_signal_connect(simple, "activate", G_CALLBACK(+[](GSimpleAction* simple, GVariant* parameter, BrowserWindow* self) {
            if (self->fModel)
                reinterpret_cast<void (*)(BrowserWindow*, const char*)>(g_object_get_data(G_OBJECT(simple), "summit-run"))(self,
                    parameter ? g_variant_get_string(parameter, nullptr) : nullptr);
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(simple));
        g_object_unref(simple);
    }

    // A small window's way out of it, at the end of its bar.
    fMainWindowButton = gtk_button_new_from_icon_name("view-restore-symbolic");
    gtk_widget_set_tooltip_text(fMainWindowButton, "Open in Main Window");
    gtk_accessible_update_property(GTK_ACCESSIBLE(fMainWindowButton), GTK_ACCESSIBLE_PROPERTY_LABEL, "Open in Main Window", -1);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(fMainWindowButton), "win.main-window");
    if (auto* header = gtk_widget_get_ancestor(fMenuButton, ADW_TYPE_HEADER_BAR))
        adw_header_bar_pack_end(ADW_HEADER_BAR(header), fMainWindowButton);
    if (Browser::shared().canKeepAbove) {
        fKeepAboveButton = gtk_toggle_button_new();
        gtk_button_set_icon_name(GTK_BUTTON(fKeepAboveButton), "view-pin-symbolic");
        gtk_widget_set_tooltip_text(fKeepAboveButton, "Keep Above Other Windows");
        gtk_accessible_update_property(GTK_ACCESSIBLE(fKeepAboveButton), GTK_ACCESSIBLE_PROPERTY_LABEL, "Keep Above Other Windows", -1);
        g_signal_connect(fKeepAboveButton, "toggled", G_CALLBACK(+[](GtkToggleButton* button, BrowserWindow* self) {
            if (self->fModel)
                self->fModel->setKeepAbove(gtk_toggle_button_get_active(button));
        }), this);
        if (auto* header = gtk_widget_get_ancestor(fMenuButton, ADW_TYPE_HEADER_BAR))
            adw_header_bar_pack_end(ADW_HEADER_BAR(header), fKeepAboveButton);
        // The window manager forgets it while the window is hidden.
        g_signal_connect_after(fWindow, "map", G_CALLBACK(+[](GtkWidget* window, BrowserWindow* self) {
            if (self->fModel && self->fModel->keepsAbove())
                KeepAbove(window, true);
        }), this);
    }
    updateSmallWindow();
}

void BrowserWindow::updateSmallWindow()
{
    if (!fMainWindowButton)
        return;
    const bool small = fModel->small();
    gtk_widget_set_visible(fMainWindowButton, small);
    if (fKeepAboveButton) {
        gtk_widget_set_visible(fKeepAboveButton, small);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(fKeepAboveButton), fModel->keepsAbove());
    }
    if (small) {
        // Room for the address: what the menus have too.
        gtk_widget_set_visible(fBookmark, FALSE);
        gtk_widget_set_visible(fForward, FALSE);
        gtk_editable_set_width_chars(GTK_EDITABLE(fAddress), 16);
        gtk_widget_add_css_class(fWindow, "summit-small-window");
    }
    g_simple_action_set_enabled(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(fWindow), "main-window")), small);
}

void BrowserWindow::setKeepAbove(bool above)
{
    KeepAbove(fWindow, above);
    updateSmallWindow();
}

} // namespace summit::gnome
