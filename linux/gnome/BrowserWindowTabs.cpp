// Summit for GNOME: tab names and icons (#712), Tidy Tabs (#723) and Undo
// Tab Change (#724) in the tab menu, the address field's commands and the
// keyboard. The tabs are Window's (common/TabChanges.cpp).
#include "BrowserWindow.h"

#include "core/SiteDefaults.h"
#include "core/TabOrganizer.h"

#include <cctype>
#include <string>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::gnome {

namespace {

Browser& browser()
{
    return Browser::shared();
}

GMenuItem* KeyItem(const std::string& label, const char* action, const char* key)
{
    auto* item = g_menu_item_new(label.c_str(), action);
    g_menu_item_set_attribute(item, "accel", "s", key);
    return item;
}

void AppendOwned(GMenu* menu, GMenuItem* item)
{
    g_menu_append_item(menu, item);
    g_object_unref(item);
}

// Whether the keyboard is in a field of the window that has an undo of its own.
bool InTextField(GtkWidget* window)
{
    auto* focus = gtk_root_get_focus(GTK_ROOT(window));
    return focus && (GTK_IS_EDITABLE(focus) || GTK_IS_TEXT(focus) || GTK_IS_TEXT_VIEW(focus));
}

} // namespace

void PresentWithField(AdwDialog* dialog, GtkWidget* parent, GtkWidget* field)
{
    // (Its button takes the focus when it appears.)
    g_signal_connect(field, "map", G_CALLBACK(+[](GtkWidget* field, gpointer) {
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, +[](gpointer field) -> gboolean {
            if (gtk_widget_get_mapped(GTK_WIDGET(field)))
                gtk_widget_grab_focus(GTK_WIDGET(field));
            return G_SOURCE_REMOVE;
        }, g_object_ref(field), g_object_unref);
    }), nullptr);
    adw_dialog_present(dialog, parent);
    adw_dialog_set_focus(dialog, field);
}

// A tab's chosen icon, drawn at twice its size on screen: an emoji as it
// is, letters white on a grey tile (seen on light and dark tab strips).
summit::desktop::Icon DrawTabIcon(const std::string& text)
{
    constexpr int size = 64;
    summit::desktop::Icon icon;
    icon.width = icon.height = size;
    icon.stride = size * 4;
    icon.pixels.assign(static_cast<size_t>(icon.stride) * size, 0);
    auto* surface = cairo_image_surface_create_for_data(icon.pixels.data(), CAIRO_FORMAT_ARGB32, size, size, icon.stride);
    auto* cairo = cairo_create(surface);
    const bool letters = g_unichar_isalnum(g_utf8_get_char(text.c_str())) && g_utf8_get_char(text.c_str()) < 0x2000
        && !strstr(text.c_str(), "\xE2\x83\xA3"); // a keycap is an emoji
    if (letters) {
        constexpr double radius = 14, end = size;
        cairo_new_sub_path(cairo);
        cairo_arc(cairo, end - radius, radius, radius, -G_PI / 2, 0);
        cairo_arc(cairo, end - radius, end - radius, radius, 0, G_PI / 2);
        cairo_arc(cairo, radius, end - radius, radius, G_PI / 2, G_PI);
        cairo_arc(cairo, radius, radius, radius, G_PI, 3 * G_PI / 2);
        cairo_close_path(cairo);
        cairo_set_source_rgb(cairo, 0x5f / 255.0, 0x63 / 255.0, 0x68 / 255.0);
        cairo_fill(cairo);
        cairo_set_source_rgb(cairo, 1, 1, 1);
    }
    auto* layout = pango_cairo_create_layout(cairo);
    auto* font = pango_font_description_from_string(letters ? "Sans Bold" : "Sans");
    pango_font_description_set_absolute_size(font, (letters ? 38 : 52) * PANGO_SCALE);
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
    pango_layout_set_text(layout, text.c_str(), -1);
    PangoRectangle ink, box;
    pango_layout_get_pixel_extents(layout, &ink, &box);
    const double width = std::max(1, ink.width), height = std::max(1, ink.height);
    const double room = letters ? size * 0.8 : size, scale = std::min({ 1.0, room / width, room / height });
    cairo_translate(cairo, (size - width * scale) / 2, (size - height * scale) / 2);
    cairo_scale(cairo, scale, scale);
    cairo_move_to(cairo, -ink.x, -ink.y);
    pango_cairo_show_layout(cairo, layout);
    g_object_unref(layout);
    cairo_destroy(cairo);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
    return icon;
}

void BrowserWindow::installTabActions()
{
    browser().drawTabIcon = DrawTabIcon;
    static const struct {
        const char* name;
        void (*run)(BrowserWindow*);
    } actions[] = {
        { "rename-tab", [](BrowserWindow* self) {
            if (auto* tab = self->menuTab())
                self->askTabName(tab->id());
        } },
        { "tab-icon", [](BrowserWindow* self) {
            if (auto* tab = self->menuTab())
                self->askTabIcon(tab->id());
        } },
        { "tab-details", [](BrowserWindow* self) {
            auto* tab = self->menuTab();
            if (!tab)
                return;
            // Once the menu is gone, which gives the focus back.
            struct Show {
                uint64_t window;
                uint64_t tab;
            };
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<Show> show(static_cast<Show*>(data));
                if (auto* self = BrowserWindow::fromWindowId(show->window))
                    self->withChrome([self, tab = show->tab] { self->showTabCard(tab, true); });
            }, new Show { self->fModel->id(), tab->id() });
        } },
        { "tidy-tabs", [](BrowserWindow* self) {
            if (auto message = self->fModel->tidyTabs(); !message.empty())
                self->notice(message);
        } },
        { "mute-site", [](BrowserWindow* self) {
            auto* tab = self->menuTab();
            if (!tab || !browser().canMuteSite(*tab)) {
                self->toast("Only a site of an ordinary window can be muted");
                return;
            }
            const bool mute = !browser().siteMuted(*tab);
            const std::string url = tab->url();
            browser().setSiteMuted(url, mute);
            self->toast((mute ? "Muted " : "Unmuted ") + summit::MuteSiteName(url) + (mute ? " in every tab" : ""));
        } },
        { "merge-windows", [](BrowserWindow* self) {
            const size_t moved = browser().mergeWindows(*self->fModel);
            self->toast(!moved ? std::string("There is no other window to merge")
                    : moved == 1 ? std::string("Moved 1 tab here") : "Moved " + std::to_string(moved) + " tabs here");
        } },
        { "undo-tabs", [](BrowserWindow* self) { self->undoTabs(false); } },
        { "redo-tabs", [](BrowserWindow* self) { self->undoTabs(true); } },
    };
    for (const auto& action : actions) {
        auto* simple = g_simple_action_new(action.name, nullptr);
        g_object_set_data(G_OBJECT(simple), "summit-run", reinterpret_cast<gpointer>(action.run));
        g_signal_connect(simple, "activate", G_CALLBACK(+[](GSimpleAction* simple, GVariant*, BrowserWindow* self) {
            if (self->fModel)
                reinterpret_cast<void (*)(BrowserWindow*)>(g_object_get_data(G_OBJECT(simple), "summit-run"))(self);
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(simple));
        g_object_unref(simple);
    }
    for (const char* name : { "tab-to-window", "tab-to-profile" }) {
        auto* simple = g_simple_action_new(name, G_VARIANT_TYPE_STRING);
        g_signal_connect(simple, "activate", G_CALLBACK(+[](GSimpleAction* simple, GVariant* parameter, BrowserWindow* self) {
            auto* tab = self->fModel ? self->menuTab() : nullptr;
            if (!tab)
                return;
            const std::string id = g_variant_get_string(parameter, nullptr);
            if (!strcmp(g_action_get_name(G_ACTION(simple)), "tab-to-window"))
                browser().moveToWindow(*tab, g_ascii_strtoull(id.c_str(), nullptr, 10));
            else if (auto error = browser().moveToProfile(*tab, id); !error.empty())
                self->toast(error);
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(simple));
        g_object_unref(simple);
    }
    // Ctrl+Z, Ctrl+Shift+Z and Ctrl+Y where nothing took them: the tabs'
    // own Undo and Redo. A page has them first (Browser::addTabKeysScript).
    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, BrowserWindow* self) -> gboolean {
        const auto held = state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK | GDK_SUPER_MASK);
        const guint letter = gdk_keyval_to_lower(key);
        const bool undo = letter == GDK_KEY_z && held == GDK_CONTROL_MASK;
        const bool redo = (letter == GDK_KEY_z && held == (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) || (letter == GDK_KEY_y && held == GDK_CONTROL_MASK);
        if (!self->fModel || (!undo && !redo) || InTextField(self->fWindow))
            return FALSE;
        self->undoTabs(redo);
        return TRUE;
    }), this);
    gtk_widget_add_controller(fWindow, keys);
    for (auto* strip : { fTabBar, fTabSidebar }) {
        auto* name = gtk_event_controller_key_new();
        g_signal_connect(name, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, BrowserWindow* self) -> gboolean {
            return key == GDK_KEY_F2 && !(state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) && self->renameFocused();
        }), this);
        gtk_widget_add_controller(strip, name);
    }
}

// The tab, pin or folder whose row or tile has the keyboard.
bool BrowserWindow::renameFocused()
{
    auto* widget = fModel ? gtk_window_get_focus(GTK_WINDOW(fWindow)) : nullptr;
    for (; widget && widget != fWindow; widget = gtk_widget_get_parent(widget)) {
        if (gtk_widget_get_parent(widget) == fTabList)
            widget = gtk_widget_get_first_child(widget); // the list's item
        if (!widget)
            break;
        if (g_object_get_data(G_OBJECT(widget), "summit-pin")) {
            renamePin(widget);
            return true;
        }
        auto* part = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(widget), "summit-tab-part"));
        const Tab* tab = tabOfWidget(part ? part : widget);
        if (!tab)
            continue;
        auto* title = part && !sidebarCollapsed() ? static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(part), "title")) : nullptr;
        if (!title)
            askTabName(tab->id());
        else
            editName(title, tab->displayTitle(), summit::TabLabel({}, tab->title(), tab->url()), "Tab name", [id = tab->id()](BrowserWindow& self, const std::string& name) {
                if (Tab* tab = self.fModel->find(id))
                    self.fModel->renameTab(*tab, name);
            });
        return true;
    }
    return false;
}

void BrowserWindow::editName(GtkWidget* label, const std::string& value, const std::string& own, const char* says,
    std::function<void(BrowserWindow&, const std::string&)> done)
{
    static bool styled = false;
    if (!std::exchange(styled, true)) {
        auto* provider = gtk_css_provider_new();
        gtk_css_provider_load_from_string(provider, "entry.summit-name { min-height: 24px; padding: 0 6px; margin: -2px 0; }");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(provider);
    }
    struct Edit {
        uint64_t window;
        GtkWidget *label, *item; // the list's item, which has the keyboard after it
        std::string before, typed;
        std::function<void(BrowserWindow&, const std::string&)> done;
        bool keep = false, focus = false, ended = false;
        ~Edit()
        {
            g_object_unref(label);
            g_object_unref(item);
        }
    };
    auto* row = gtk_widget_get_parent(label);
    auto* item = gtk_widget_get_ancestor(row, GTK_TYPE_LIST_VIEW);
    for (auto* widget = row; item && widget != item; widget = gtk_widget_get_parent(widget))
        if (gtk_widget_get_parent(widget) == item) {
            item = widget;
            break;
        }
    if (!item || g_object_get_data(G_OBJECT(label), "summit-editing"))
        return;
    closeTabCard(false);
    auto* entry = gtk_entry_new();
    gtk_widget_add_css_class(entry, "summit-name");
    gtk_editable_set_text(GTK_EDITABLE(entry), value.c_str());
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), own.c_str());
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 4);
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_widget_set_valign(entry, GTK_ALIGN_CENTER);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, says, -1);
    g_object_set_data(G_OBJECT(label), "summit-editing", entry);
    gtk_widget_set_visible(label, FALSE);
    if (auto* icon = gtk_widget_get_prev_sibling(label))
        gtk_widget_set_hexpand(icon, FALSE); // (bound to the title's being there)
    gtk_box_insert_child_after(GTK_BOX(row), entry, label);
    auto* edit = new Edit { fModel->id(), GTK_WIDGET(g_object_ref(label)), GTK_WIDGET(g_object_ref(item)), value, {}, std::move(done) };
    g_object_set_data_full(G_OBJECT(entry), "summit-edit", edit, +[](gpointer data) { delete static_cast<Edit*>(data); });
    // Once: Enter, Escape, or the keyboard went elsewhere, also because the
    // row did. What follows from it makes rows again, so not in the signal.
    static const auto end = +[](GtkWidget* entry, bool keep) {
        auto* edit = static_cast<Edit*>(g_object_get_data(G_OBJECT(entry), "summit-edit"));
        if (!edit || std::exchange(edit->ended, true))
            return;
        edit->typed = gtk_editable_get_text(GTK_EDITABLE(entry));
        edit->keep = keep && edit->typed != edit->before;
        auto* focus = gtk_widget_get_root(entry) ? gtk_root_get_focus(gtk_widget_get_root(entry)) : nullptr;
        edit->focus = focus && gtk_widget_is_ancestor(focus, entry);
        g_idle_add_full(G_PRIORITY_HIGH_IDLE, +[](gpointer data) -> gboolean {
            auto* entry = GTK_WIDGET(data);
            auto* edit = static_cast<Edit*>(g_object_get_data(G_OBJECT(entry), "summit-edit"));
            auto* self = BrowserWindow::fromWindowId(edit->window);
            g_object_set_data(G_OBJECT(edit->label), "summit-editing", nullptr);
            if (!self)
                return G_SOURCE_REMOVE;
            if (edit->focus && gtk_widget_get_mapped(edit->item))
                gtk_widget_grab_focus(edit->item);
            if (auto* row = gtk_widget_get_parent(entry)) {
                gtk_box_remove(GTK_BOX(row), entry);
                gtk_widget_set_visible(edit->label, !self->sidebarCollapsed());
            }
            if (edit->keep)
                edit->done(*self, edit->typed);
            return G_SOURCE_REMOVE;
        }, g_object_ref(entry), g_object_unref);
    };
    g_signal_connect(entry, "activate", G_CALLBACK(+[](GtkWidget* entry, gpointer) { end(entry, true); }), nullptr);
    auto* escape = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(escape, GTK_PHASE_CAPTURE);
    g_signal_connect(escape, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey* keys, guint key, guint, GdkModifierType, gpointer) -> gboolean {
        if (key != GDK_KEY_Escape)
            return FALSE;
        end(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys)), false);
        return TRUE;
    }), nullptr);
    gtk_widget_add_controller(entry, escape);
    // What the field does not use is not the list's: Up, Down, Menu.
    auto* rest = gtk_event_controller_key_new();
    g_signal_connect(rest, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, gpointer) -> gboolean {
        return key != GDK_KEY_Tab && key != GDK_KEY_ISO_Left_Tab;
    }), nullptr);
    gtk_widget_add_controller(entry, rest);
    auto* focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "leave", G_CALLBACK(+[](GtkEventControllerFocus* focus, gpointer) {
        end(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(focus)), true);
    }), nullptr);
    gtk_widget_add_controller(entry, focus);
    gtk_widget_grab_focus(entry);
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
}

void BrowserWindow::undoTabs(bool redo)
{
    const std::string what = redo ? fModel->redoTabsName() : fModel->undoTabsName();
    if (what.empty()) {
        notice(redo ? "No tab change to redo." : "No tab change to undo.");
        return;
    }
    redo ? fModel->redoTabs() : fModel->undoTabs();
}

void BrowserWindow::tabChangeUndone()
{
    // The message's Undo would do nothing more.
    if (fUndoToast)
        adw_toast_dismiss(fUndoToast);
}

void BrowserWindow::fillTabChangeMenus()
{
    g_menu_remove_all(fTabUndoMenu);
    if (const auto what = fModel->undoTabsName(); !what.empty())
        AppendOwned(fTabUndoMenu, KeyItem("Undo " + what, "win.undo-tabs", "<Control>z"));
    if (const auto what = fModel->redoTabsName(); !what.empty())
        AppendOwned(fTabUndoMenu, KeyItem("Redo " + what, "win.redo-tabs", "<Control><Shift>z"));
    g_menu_remove_all(fMuteMenu);
    if (const Tab* tab = menuTab(); tab && browser().canMuteSite(*tab))
        g_menu_append(fMuteMenu, browser().siteMuted(*tab) ? "Unmute Site" : "Mute Site", "win.mute-site");
    // Where the tab can go (#733).
    g_menu_remove_all(fTabMoveMenu);
    g_menu_append(fTabMoveMenu, "New Window", "win.tab-move-window");
    const Tab* tab = menuTab();
    if (tab && browser().canBeSmall(*tab))
        g_menu_append(fTabMoveMenu, "Small Window", "win.small-window");
    if (!tab)
        return;
    auto targets = [this](const char* label, const std::vector<Browser::TabTarget>& list, const char* action) {
        if (list.empty())
            return;
        auto* menu = g_menu_new();
        for (const auto& target : list) {
            // "_" is a letter of the title, not a mnemonic.
            std::string text;
            for (char c : target.label)
                text += c == '_' ? std::string("__") : std::string(1, c);
            auto* item = g_menu_item_new(text.c_str(), nullptr);
            g_menu_item_set_action_and_target(item, action, "s", target.id.c_str());
            AppendOwned(menu, item);
        }
        g_menu_append_submenu(fTabMoveMenu, label, G_MENU_MODEL(menu));
        g_object_unref(menu);
    };
    targets("Window", browser().windowsForTab(*tab), "win.tab-to-window");
    targets("Profile", browser().profilesForTab(*tab), "win.tab-to-profile");
    g_menu_remove_all(fMergeSection);
    if (browser().canMergeWindows(*fModel))
        g_menu_append(fMergeSection, "Merge All Windows", "win.merge-windows");
}

void BrowserWindow::askTabName(uint64_t id)
{
    Tab* tab = fModel->find(id);
    if (!tab)
        return;
    auto* dialog = adw_alert_dialog_new("Rename Tab", "Leave it empty for the page's title.");
    auto* entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), tab->name().c_str());
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), summit::TabLabel({}, tab->title(), tab->url()).c_str());
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, "Tab name", -1);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), entry);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "save", "_Rename", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-entry", entry);
    g_object_set_data(G_OBJECT(dialog), "summit-tab", GSIZE_TO_POINTER(static_cast<gsize>(id)));
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (g_strcmp0(response, "save") || !self->fModel)
            return;
        if (Tab* tab = self->fModel->find(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(dialog), "summit-tab"))))
            self->fModel->renameTab(*tab, gtk_editable_get_text(GTK_EDITABLE(g_object_get_data(G_OBJECT(dialog), "summit-entry"))));
    }), this);
    PresentWithField(ADW_DIALOG(dialog), GTK_WIDGET(fWindow), entry);
}

GtkWidget* IconChoice(GtkWidget* entry)
{
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    // GTK's own emoji chooser has all of them.
    g_object_set(entry, "show-emoji-icon", TRUE, nullptr);
    auto* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
    gtk_widget_set_halign(grid, GTK_ALIGN_CENTER);
    int place = 0;
    for (const auto& [emoji, name] : summit::desktop::kTabIconChoices) {
        auto* button = gtk_button_new_with_label(emoji);
        gtk_widget_add_css_class(button, "flat");
        gtk_widget_set_tooltip_text(button, name);
        gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
        g_signal_connect_object(button, "clicked", G_CALLBACK(+[](GtkButton* button, GtkEditable* entry) {
            gtk_editable_set_text(entry, gtk_button_get_label(button));
        }), entry, G_CONNECT_DEFAULT);
        gtk_grid_attach(GTK_GRID(grid), button, place % 6, place / 6, 1, 1);
        ++place;
    }
    gtk_box_append(GTK_BOX(box), entry);
    gtk_box_append(GTK_BOX(box), grid);
    return box;
}

void BrowserWindow::askTabIcon(uint64_t id)
{
    Tab* tab = fModel->find(id);
    if (!tab)
        return;
    auto* dialog = adw_alert_dialog_new("Change Tab Icon", "An emoji, or one or two letters.");
    auto* entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), tab->chosenIcon().c_str());
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "The site's icon");
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, "Tab icon", -1);
    auto* box = IconChoice(entry);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", nullptr);
    if (!tab->chosenIcon().empty())
        adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "site", "_Site's Icon", nullptr);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "save", "C_hange", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "save");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-entry", entry);
    g_object_set_data(G_OBJECT(dialog), "summit-tab", GSIZE_TO_POINTER(static_cast<gsize>(id)));
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, BrowserWindow* self) {
        if (!g_strcmp0(response, "cancel") || !self->fModel)
            return;
        const std::string typed = g_strcmp0(response, "save") ? "" : gtk_editable_get_text(GTK_EDITABLE(g_object_get_data(G_OBJECT(dialog), "summit-entry")));
        if (Tab* tab = self->fModel->find(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(dialog), "summit-tab"))))
            self->fModel->setTabIcon(*tab, typed);
    }), this);
    PresentWithField(ADW_DIALOG(dialog), GTK_WIDGET(fWindow), entry);
}

} // namespace summit::gnome
