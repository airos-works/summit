#include "Preferences.h"
#include "common/Browser.h"
#include "core/SyncPanel.h"

#include <map>
#include <memory>

namespace summit::gnome {
namespace {
using K = sync::RowKind;

struct SyncPage : std::enable_shared_from_this<SyncPage> {
    AdwPreferencesPage* page;
    sync::Service* service = desktop::Browser::shared().syncService();
    sync::Panel panel{service};
    std::map<std::string, GtkWidget*> fields;
    std::vector<AdwPreferencesGroup*> groups;
    unsigned generation = 0;
    guint timer = 0;

    explicit SyncPage(AdwPreferencesPage* view) : page(view) {}
    ~SyncPage() { if (timer) g_source_remove(timer); }

    std::string read(const std::string& id)
    {
        auto found = fields.find(id);
        if (found == fields.end()) return {};
        auto* field = found->second;
        if (ADW_IS_SWITCH_ROW(field)) return adw_switch_row_get_active(ADW_SWITCH_ROW(field)) ? "1" : "0";
        if (ADW_IS_COMBO_ROW(field)) {
            const auto index = adw_combo_row_get_selected(ADW_COMBO_ROW(field));
            if (index < std::size(sync::kProviders)) return sync::kProviders[index].id;
            return {};
        }
        return gtk_editable_get_text(GTK_EDITABLE(field));
    }

    void press(std::string action)
    {
        if (service != desktop::Browser::shared().syncService()) return;
        auto done = [weak = weak_from_this(), action, current = generation](bool allowed) {
            auto self = weak.lock();
            if (!allowed || !self || current != self->generation || self->service != desktop::Browser::shared().syncService()) return;
            self->panel.Press(action, [&](const auto& id) { return self->read(id); });
            if (action == "connect" || action == "authorize") {
                desktop::Browser::shared().syncSignInReady = [weak] {
                    auto state = weak.lock();
                    if (!state || !gtk_widget_get_mapped(GTK_WIDGET(state->page))) return;
                    auto* dialog = gtk_widget_get_ancestor(GTK_WIDGET(state->page), ADW_TYPE_PREFERENCES_DIALOG);
                    if (dialog) adw_dialog_close(ADW_DIALOG(dialog));
                };
            }
            // Rebuild after the signal finishes. A provider combo or
            // button may still be handling the click.
            if (action != "provider")
                for (const auto& [name, field] : self->fields)
                    if (ADW_IS_PASSWORD_ENTRY_ROW(field)) gtk_editable_set_text(GTK_EDITABLE(field), "");
        };
        if (panel.NeedsVerification(action, [&](const auto& id) { return read(id); }))
            RunWhenAllowed(GTK_WIDGET(page), "sync saved sign-ins", std::move(done));
        else done(true);
    }

    void refresh()
    {
        if (service != desktop::Browser::shared().syncService() || !panel.Refresh()) return;
        ++generation;
        fields.clear();
        for (auto* group : groups) adw_preferences_page_remove(page, group);
        groups.clear();
        for (const auto& row : panel.Rows()) {
            const auto* label = row.label.c_str();
            if (groups.empty() || row.kind == K::Heading) {
                auto* group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
                adw_preferences_page_add(page, group);
                groups.push_back(group);
                if (row.kind == K::Heading) {
                    g_autofree char* escaped = g_markup_escape_text(label, -1);
                    adw_preferences_group_set_title(group, escaped);
                    continue;
                }
            }
            GtkWidget* control;
            if (row.kind == K::Provider) {
                control = adw_combo_row_new();
                auto* providers = gtk_string_list_new(nullptr);
                guint selected = 0;
                for (guint index = 0; index < std::size(sync::kProviders); ++index) {
                    gtk_string_list_append(providers, sync::kProviders[index].name);
                    if (row.value == sync::kProviders[index].id) selected = index;
                }
                adw_combo_row_set_model(ADW_COMBO_ROW(control), G_LIST_MODEL(providers));
                g_object_unref(providers);
                adw_combo_row_set_selected(ADW_COMBO_ROW(control), selected);
                g_signal_connect(control, "notify::selected", G_CALLBACK(+[](AdwComboRow*, GParamSpec*, gpointer data) {
                    static_cast<SyncPage*>(data)->press("provider");
                }), this);
            } else if (row.kind == K::Choice) {
                control = adw_switch_row_new();
                adw_switch_row_set_active(ADW_SWITCH_ROW(control), row.value == "1");
            } else if (row.kind == K::Text || row.kind == K::Password) {
                control = row.kind == K::Password ? adw_password_entry_row_new() : adw_entry_row_new();
                if (row.kind == K::Text) gtk_editable_set_text(GTK_EDITABLE(control), row.value.c_str());
                adw_entry_row_set_input_hints(ADW_ENTRY_ROW(control),
                    static_cast<GtkInputHints>(GTK_INPUT_HINT_NO_SPELLCHECK | GTK_INPUT_HINT_PRIVATE));
            } else {
                control = adw_action_row_new();
                if (row.kind == K::Note) gtk_widget_add_css_class(control, "dim-label");
                if (row.kind == K::Problem) gtk_widget_add_css_class(control, "error");
                if (row.kind == K::Primary || row.kind == K::Button) {
                    if (row.kind == K::Primary) gtk_widget_add_css_class(control, "accent");
                    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(control), TRUE);
                    auto* arrow = gtk_image_new_from_icon_name("go-next-symbolic");
                    adw_action_row_add_suffix(ADW_ACTION_ROW(control), arrow);
                    g_object_set_data_full(G_OBJECT(control), "sync-action", g_strdup(row.id.c_str()), g_free);
                    g_signal_connect(control, "activated", G_CALLBACK(+[](AdwActionRow* row, gpointer data) {
                        static_cast<SyncPage*>(data)->press(static_cast<const char*>(g_object_get_data(G_OBJECT(row), "sync-action")));
                    }), this);
                }
            }
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(control), FALSE);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(control), label);
            adw_preferences_group_add(groups.back(), control);
            if (row.kind == K::Provider || row.kind == K::Choice || row.kind == K::Text || row.kind == K::Password)
                fields.emplace(row.id, control);
        }
        if (gtk_widget_get_mapped(GTK_WIDGET(page)) && fields.contains("username"))
            gtk_widget_grab_focus(fields.at("username"));
    }
};
}

void AddSyncPage(AdwPreferencesDialog* dialog)
{
    auto* page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
    adw_preferences_page_set_title(page, "Sync");
    adw_preferences_page_set_icon_name(page, "emblem-synchronizing-symbolic");
    auto state = std::make_shared<SyncPage>(page);
    state->refresh();
    state->timer = g_timeout_add(250, +[](gpointer data) -> gboolean {
        auto* state = static_cast<SyncPage*>(data);
        if (gtk_widget_get_mapped(GTK_WIDGET(state->page))) state->refresh();
        return G_SOURCE_CONTINUE;
    }, state.get());
    g_object_set_data_full(G_OBJECT(page), "sync-state", new std::shared_ptr<SyncPage>(state),
        [](gpointer data) { delete static_cast<std::shared_ptr<SyncPage>*>(data); });
    adw_preferences_dialog_add(dialog, page);
}
} // namespace summit::gnome
