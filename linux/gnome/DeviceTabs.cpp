// Summit for GNOME: Tabs from Other Devices and Send to Device (#725). What
// they show and when is common/DeviceTabs.cpp's and core/SyncTabs.h's.
#include "BrowserWindow.h"

#include "core/Suggest.h"
#include "core/SyncTabs.h"

#include <memory>

using summit::desktop::Browser;

namespace summit::gnome {
namespace {

Browser& browser() { return Browser::shared(); }

struct TabsDialog {
    uint64_t window = 0;
    AdwDialog* dialog = nullptr;
    GtkWidget *page = nullptr, *stack = nullptr, *search = nullptr, *status = nullptr, *off = nullptr, *settings = nullptr;
    std::vector<GtkWidget*> groups;

    void fill()
    {
        for (auto* group : groups)
            adw_preferences_page_remove(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(group));
        groups.clear();
        const auto devices = browser().deviceTabs();
        const char* wanted = gtk_editable_get_text(GTK_EDITABLE(search));
        g_autofree char* folded = g_utf8_casefold(wanted, -1);
        auto matches = [&](const std::string& text) {
            g_autofree char* own = g_utf8_casefold(text.c_str(), -1);
            return strstr(own, folded) != nullptr;
        };
        for (const auto& device : devices) {
            std::vector<const summit::sync::SyncedTab*> shown;
            for (const auto& tab : device.tabs)
                if (!*folded || matches(tab.title) || matches(tab.url))
                    shown.push_back(&tab);
            if (*folded && shown.empty())
                continue;
            auto* group = adw_preferences_group_new();
            // Names and titles are what other devices wrote: never markup.
            g_autofree char* name = g_markup_escape_text(device.name.c_str(), -1);
            g_autofree char* detail = g_markup_escape_text(Browser::deviceDetail(device).c_str(), -1);
            adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), name);
            adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group), detail);
            auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
            gtk_widget_add_css_class(remove, "flat");
            gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
            gtk_widget_set_tooltip_text(remove, "Remove from List");
            gtk_accessible_update_property(GTK_ACCESSIBLE(remove), GTK_ACCESSIBLE_PROPERTY_LABEL, ("Remove " + device.name + " from the list").c_str(), -1);
            g_object_set_data_full(G_OBJECT(remove), "summit-device", g_strdup(device.id.c_str()), g_free);
            g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, TabsDialog* self) {
                if (auto* sync = browser().syncService())
                    sync->ForgetDevice(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-device")));
                self->fill();
            }), this);
            adw_preferences_group_set_header_suffix(ADW_PREFERENCES_GROUP(group), remove);
            for (const auto* tab : shown) {
                auto* row = adw_action_row_new();
                adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
                adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), (tab->title.empty() ? summit::ShortAddress(tab->url) : tab->title).c_str());
                adw_action_row_set_subtitle(ADW_ACTION_ROW(row), summit::ShortAddress(tab->url).c_str());
                adw_action_row_set_title_lines(ADW_ACTION_ROW(row), 1);
                adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(row), 1);
                gtk_widget_set_tooltip_text(row, tab->url.c_str());
                gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
                g_object_set_data_full(G_OBJECT(row), "summit-url", g_strdup(tab->url.c_str()), g_free);
                g_signal_connect(row, "activated", G_CALLBACK(+[](GtkWidget* row, TabsDialog* self) { self->open(row); }), this);
                adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
            }
            if (shown.empty()) {
                auto* row = adw_action_row_new();
                adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "No Open Tabs");
                gtk_widget_add_css_class(row, "dim-label");
                adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
            }
            adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(group));
            groups.push_back(group);
        }
        const bool on = browser().syncsTabs(), locked = browser().syncLocked();
        adw_status_page_set_title(ADW_STATUS_PAGE(off), locked ? "Sync Is Locked" : "Open Tabs Are Not Synced");
        adw_status_page_set_description(ADW_STATUS_PAGE(off), locked ? "Unlock Summit Sync to see the tabs of your other devices and send tabs to them."
            : "Set up Summit Sync and turn on “Open tabs” to see the tabs of your other devices and send tabs to them.");
        gtk_button_set_label(GTK_BUTTON(settings), locked ? "_Unlock Sync…" : "Sync _Settings");
        gtk_widget_set_sensitive(search, !devices.empty());
        gtk_stack_set_visible_child_name(GTK_STACK(stack), !on ? "off" : groups.empty() ? "empty" : "tabs");
        adw_status_page_set_title(ADW_STATUS_PAGE(status), devices.empty() ? "No Other Devices Yet" : "No Tabs Found");
        adw_status_page_set_description(ADW_STATUS_PAGE(status), devices.empty()
            ? "Turn on “Open tabs” in Summit Sync on your other devices. Their tabs show here after both have synced." : "Try a different search.");
    }

    void open(GtkWidget* row)
    {
        const std::string url = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-url"));
        adw_dialog_close(dialog);
        for (const auto& model : browser().windows())
            if (model->id() == window) {
                model->newTab(url, true, nullptr);
                break;
            }
    }
};

} // namespace

void BrowserWindow::showDeviceTabs()
{
    if (fModel->isPrivate()) {
        toast("Not in private windows.");
        return;
    }
    auto* state = new TabsDialog;
    state->window = fModel->id();
    auto* dialog = adw_dialog_new();
    state->dialog = dialog;
    adw_dialog_set_title(dialog, "Tabs from Other Devices");
    adw_dialog_set_content_width(dialog, 520);
    adw_dialog_set_content_height(dialog, 560);

    state->search = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(state->search), "Search tabs");
    gtk_accessible_update_property(GTK_ACCESSIBLE(state->search), GTK_ACCESSIBLE_PROPERTY_LABEL, "Search tabs", -1);
    gtk_widget_set_hexpand(state->search, TRUE);
    auto* clamp = adw_clamp_new();
    adw_clamp_set_child(ADW_CLAMP(clamp), state->search);
    for (auto* set : { gtk_widget_set_margin_bottom, gtk_widget_set_margin_start, gtk_widget_set_margin_end })
        set(clamp, 12);

    state->page = adw_preferences_page_new();
    state->status = adw_status_page_new();
    adw_status_page_set_icon_name(ADW_STATUS_PAGE(state->status), "computer-symbolic");
    auto* off = state->off = adw_status_page_new();
    adw_status_page_set_icon_name(ADW_STATUS_PAGE(off), "computer-symbolic");
    auto* settings = state->settings = gtk_button_new_with_mnemonic("Sync _Settings");
    gtk_widget_add_css_class(settings, "pill");
    gtk_widget_add_css_class(settings, "suggested-action");
    gtk_widget_set_halign(settings, GTK_ALIGN_CENTER);
    g_signal_connect(settings, "clicked", G_CALLBACK(+[](GtkButton*, TabsDialog* self) {
        adw_dialog_close(self->dialog);
        if (browser().preferencesOpener)
            browser().preferencesOpener("sync");
    }), state);
    adw_status_page_set_child(ADW_STATUS_PAGE(off), settings);

    state->stack = gtk_stack_new();
    gtk_stack_add_named(GTK_STACK(state->stack), state->page, "tabs");
    gtk_stack_add_named(GTK_STACK(state->stack), state->status, "empty");
    gtk_stack_add_named(GTK_STACK(state->stack), off, "off");
    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), clamp);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), state->stack);
    adw_dialog_set_child(dialog, view);
    g_signal_connect(state->search, "search-changed", G_CALLBACK(+[](GtkSearchEntry*, TabsDialog* self) { self->fill(); }), state);
    g_signal_connect(state->search, "stop-search", G_CALLBACK(+[](GtkSearchEntry*, TabsDialog* self) { adw_dialog_close(self->dialog); }), state);
    state->fill();
    g_signal_connect(dialog, "closed", G_CALLBACK(+[](AdwDialog*, TabsDialog* self) {
        g_signal_handlers_disconnect_by_data(self->search, self);
        g_idle_add_once([](gpointer data) { delete static_cast<TabsDialog*>(data); }, self);
    }), state);
    if (browser().syncsTabs())
        adw_dialog_set_focus(dialog, state->search);
    adw_dialog_present(dialog, GTK_WIDGET(fWindow));
}

void BrowserWindow::appendSendToDevice(GMenu* menu, const std::string& url, const std::string& title)
{
    if (fModel->isPrivate() || !summit::sync::CanSendTab(url))
        return;
    const auto devices = browser().deviceTabs();
    if (devices.empty())
        return;
    auto* sub = g_menu_new();
    for (const auto& device : devices) {
        // An underscore in a menu label marks its mnemonic.
        std::string label;
        for (char c : device.name)
            label += c == '_' ? std::string("__") : std::string(1, c);
        GMenuItem* item = g_menu_item_new(label.c_str(), nullptr);
        g_menu_item_set_action_and_target_value(item, "win.send-to-device", g_variant_new("(sss)", device.id.c_str(), url.c_str(), title.c_str()));
        g_menu_append_item(sub, item);
        g_object_unref(item);
    }
    g_menu_append_submenu(menu, "Send to Device", G_MENU_MODEL(sub));
    g_object_unref(sub);
}

void BrowserWindow::installDeviceActions()
{
    auto add = [this](const char* name, const GVariantType* type, void (*run)(BrowserWindow*, GVariant*)) {
        auto* action = g_simple_action_new(name, type);
        g_object_set_data(G_OBJECT(action), "summit-run", reinterpret_cast<gpointer>(run));
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant* target, BrowserWindow* self) {
            reinterpret_cast<void (*)(BrowserWindow*, GVariant*)>(g_object_get_data(G_OBJECT(action), "summit-run"))(self, target);
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(action));
        g_object_unref(action);
    };
    add("device-tabs", nullptr, [](BrowserWindow* self, GVariant*) { self->showDeviceTabs(); });
    add("send-to-device", G_VARIANT_TYPE("(sss)"), [](BrowserWindow* self, GVariant* target) {
        const char *device = nullptr, *url = nullptr, *title = nullptr;
        g_variant_get(target, "(&s&s&s)", &device, &url, &title);
        self->toast(browser().sendTab(device, url, title));
    });
}

} // namespace summit::gnome
