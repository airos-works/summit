// Summit for GNOME: the controls of common/PageTools.cpp: the Search button
// for selected text (#720), and the View menu's switches of automatic Picture
// in Picture (#719) and dark pages (#739). docs/linux.md.
#include "BrowserWindow.h"

#include "common/PageTools.h"

using summit::desktop::Browser;

namespace summit::gnome {

namespace {

Browser& browser()
{
    return Browser::shared();
}

struct SiteSwitch {
    const char* name;
    void (*set)(BrowserWindow*, summit::desktop::Tab*, bool on);
};

} // namespace

void BrowserWindow::installPageTools()
{
    static const SiteSwitch switches[] = {
        { "auto-pip-site", [](BrowserWindow*, summit::desktop::Tab* tab, bool on) {
            if (tab)
                browser().pageTools().allowPictureInPicture(*tab, on);
        } },
        { "dark-pages", [](BrowserWindow*, summit::desktop::Tab*, bool on) {
            browser().profile().darkPages.enabled = on;
            browser().applySettings();
            browser().saveSoon();
        } },
        { "dark-page-site", [](BrowserWindow*, summit::desktop::Tab* tab, bool on) {
            if (tab)
                browser().pageTools().setDarkens(*tab, on);
        } },
    };
    for (const auto& each : switches) {
        auto* action = g_simple_action_new_stateful(each.name, nullptr, g_variant_new_boolean(FALSE));
        g_object_set_data(G_OBJECT(action), "summit-switch", const_cast<SiteSwitch*>(&each));
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, BrowserWindow* self) {
            if (!self->fModel)
                return;
            g_autoptr(GVariant) state = g_action_get_state(G_ACTION(action));
            static_cast<const SiteSwitch*>(g_object_get_data(G_OBJECT(action), "summit-switch"))->set(self, self->selectedTab(), !g_variant_get_boolean(state));
            self->updatePageTools();
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(action));
        g_object_unref(action);
    }

    // Pictures of the page (#711).
    using Kind = summit::desktop::PagePictures::Kind;
    static const struct {
        const char* name;
        Kind kind;
    } captures[] = { { "capture-visible", Kind::Visible }, { "capture-page", Kind::Page }, { "capture-area", Kind::Area } };
    for (const auto& each : captures) {
        auto* action = g_simple_action_new(each.name, nullptr);
        g_object_set_data(G_OBJECT(action), "summit-kind", GINT_TO_POINTER(static_cast<int>(each.kind)));
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant*, BrowserWindow* self) {
            if (auto* tab = self->fModel ? self->selectedTab() : nullptr)
                browser().pageTools().pictures().start(*tab, static_cast<Kind>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(action), "summit-kind"))));
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(action));
        g_object_unref(action);
    }

    // Over the page, in the window's own interface: no page sees it or
    // presses it. It never has the focus, which would end the selection.
    auto* content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(content), gtk_image_new_from_icon_name("system-search-symbolic"));
    gtk_box_append(GTK_BOX(content), gtk_label_new("Search"));
    fSelectionSearch = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(fSelectionSearch), content);
    gtk_widget_add_css_class(fSelectionSearch, "osd");
    gtk_widget_add_css_class(fSelectionSearch, "pill");
    gtk_widget_add_css_class(fSelectionSearch, "summit-selection-search");
    gtk_widget_set_focusable(fSelectionSearch, FALSE);
    gtk_widget_set_focus_on_click(fSelectionSearch, FALSE);
    gtk_widget_set_halign(fSelectionSearch, GTK_ALIGN_START);
    gtk_widget_set_valign(fSelectionSearch, GTK_ALIGN_START);
    gtk_widget_set_visible(fSelectionSearch, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(fPageOverlay), fSelectionSearch);
    g_signal_connect(fSelectionSearch, "clicked", G_CALLBACK(+[](GtkButton*, BrowserWindow* self) {
        const std::string text = std::exchange(self->fSelectionText, {});
        gtk_widget_set_visible(self->fSelectionSearch, FALSE);
        if (auto* tab = self->selectedTab(); tab && !text.empty())
            browser().searchFor(*tab, text);
    }), this);
    static bool styled = false;
    if (!styled) {
        styled = true;
        auto* provider = gtk_css_provider_new();
        gtk_css_provider_load_from_string(provider, "button.pill.summit-selection-search { padding: 5px 12px; min-height: 0; }");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(provider);
    }

    // A press anywhere else, and the keys that open a menu, take it away.
    auto* events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(events, GTK_PHASE_CAPTURE);
    g_signal_connect(events, "event", G_CALLBACK(+[](GtkEventControllerLegacy*, GdkEvent* event, BrowserWindow* self) -> gboolean {
        if (!gtk_widget_get_visible(self->fSelectionSearch))
            return FALSE;
        const auto type = gdk_event_get_event_type(event);
        if (type == GDK_KEY_PRESS) {
            const auto key = gdk_key_event_get_keyval(event);
            if (key == GDK_KEY_Escape || key == GDK_KEY_Menu || key == GDK_KEY_F10)
                self->selectionSearch(nullptr);
        } else if (type == GDK_BUTTON_PRESS || type == GDK_TOUCH_BEGIN) {
            double x = 0;
            double y = 0;
            double left = 0;
            double top = 0;
            gdk_event_get_position(event, &x, &y);
            gtk_native_get_surface_transform(GTK_NATIVE(self->fWindow), &left, &top);
            auto* at = gtk_widget_pick(self->fWindow, x - left, y - top, GTK_PICK_DEFAULT);
            if (!at || (at != self->fSelectionSearch && !gtk_widget_is_ancestor(at, self->fSelectionSearch)))
                self->selectionSearch(nullptr);
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(fWindow, events);
    updatePageTools();
}

void BrowserWindow::copyPicture(const std::string& png)
{
    g_autoptr(GBytes) bytes = g_bytes_new(png.data(), png.size());
    // Offered as other types as well.
    g_autoptr(GdkTexture) texture = gdk_texture_new_from_bytes(bytes, nullptr);
    if (texture)
        gdk_clipboard_set_texture(gtk_widget_get_clipboard(fWindow), texture);
}

void BrowserWindow::copyText(const std::string& text)
{
    gdk_clipboard_set_text(gtk_widget_get_clipboard(fWindow), text.c_str());
}

void BrowserWindow::updatePageTools()
{
    auto* tab = fModel ? selectedTab() : nullptr;
    auto& tools = browser().pageTools();
    const bool web = tab && (tab->url().starts_with("http://") || tab->url().starts_with("https://"));
    auto set = [this](const char* name, bool enabled, bool on) {
        auto* action = g_action_map_lookup_action(G_ACTION_MAP(fWindow), name);
        if (!action)
            return;
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), enabled);
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(on));
    };
    const bool pictures = web && browser().profile().autoPictureInPicture.enabled;
    set("auto-pip-site", pictures, pictures && tools.pictureInPictureAllowed(*tab));
    set("dark-pages", true, browser().profile().darkPages.enabled);
    const bool dark = web && tools.darkPagesActive(*tab);
    // A private tab's site is not written to the profile.
    set("dark-page-site", dark && !tab->unrecorded(), dark && tools.darkens(*tab));
}

void BrowserWindow::selectionSearch(const summit::selectionsearch::Selection* selection)
{
    if (!fSelectionSearch)
        return;
    auto* tab = selection ? selectedTab() : nullptr;
    auto* page = tab ? webWidget(*tab) : nullptr;
    if (!page || !gtk_window_is_active(GTK_WINDOW(fWindow))) {
        fSelectionText.clear();
        gtk_widget_set_visible(fSelectionSearch, FALSE);
        return;
    }
    fSelectionText = selection->text;
    const std::string name = "Search for “" + summit::selectionsearch::Shortened(selection->text) + "”";
    gtk_accessible_update_property(GTK_ACCESSIBLE(fSelectionSearch), GTK_ACCESSIBLE_PROPERTY_LABEL, name.c_str(), -1);
    gtk_widget_set_tooltip_text(fSelectionSearch, name.c_str());
    // Its size is known only while it is visible.
    gtk_widget_set_visible(fSelectionSearch, TRUE);
    gtk_widget_set_margin_start(fSelectionSearch, 0);
    gtk_widget_set_margin_top(fSelectionSearch, 0);
    GtkRequisition size;
    gtk_widget_get_preferred_size(fSelectionSearch, nullptr, &size);
    const auto place = summit::selectionsearch::Place(*selection, gtk_widget_get_width(page), gtk_widget_get_height(page), size.width, size.height);
    const graphene_point_t origin = GRAPHENE_POINT_INIT(0, 0);
    graphene_point_t corner;
    if (!place || !gtk_widget_compute_point(page, fPageOverlay, &origin, &corner)) {
        selectionSearch(nullptr);
        return;
    }
    const int x = static_cast<int>(corner.x + place->x);
    gtk_widget_set_margin_start(fSelectionSearch,
        gtk_widget_get_direction(fPageOverlay) == GTK_TEXT_DIR_RTL ? std::max(0, gtk_widget_get_width(fPageOverlay) - x - size.width) : x);
    gtk_widget_set_margin_top(fSelectionSearch, static_cast<int>(corner.y + place->y));
}

} // namespace summit::gnome
