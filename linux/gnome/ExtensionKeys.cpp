// Summit for GNOME: Preferences › Shortcuts › Extension Shortcuts (#952): the keys of
// the running extensions' commands, to record, to take away and to give back
// (common/ExtensionKeys.cpp, core/ExtensionShortcut.h).
#include "Announce.h"
#include "BrowserWindow.h"
#include "Preferences.h"

#include "common/Browser.h"
#include "common/Extensions.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Extensions;

namespace summit::gnome {
namespace {

using Binding = summit::ExtensionCommandBinding;

Extensions& Running() { return Browser::shared().extensions(); }

struct KeysGroup {
    GtkWidget* group = adw_preferences_group_new();
    std::vector<Binding> bindings;
    std::vector<GtkWidget*> rows;

    // Found again by a weak reference: the engine answers when it has saved.
    static void withGroup(const std::shared_ptr<GWeakRef>& weak, const std::string& said)
    {
        auto* group = static_cast<GObject*>(g_weak_ref_get(weak.get()));
        if (!group)
            return;
        if (auto* self = static_cast<KeysGroup*>(g_object_get_data(group, "summit-keys"))) {
            self->show();
            adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(self->group), said.c_str());
            Announce(GTK_ACCESSIBLE(self->group), said.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
        }
        g_object_unref(group);
    }
    void save(const Binding& binding, const std::optional<std::string>& shortcut)
    {
        auto weak = std::shared_ptr<GWeakRef>(new GWeakRef, [](GWeakRef* weak) {
            g_weak_ref_clear(weak);
            delete weak;
        });
        g_weak_ref_init(weak.get(), group);
        const auto label = ExtensionCommandLabel(binding);
        Running().setCommandKeys(binding.extension, binding.command, shortcut, [weak, label, shortcut](const std::string& error) {
            withGroup(weak, !error.empty() ? error : !shortcut ? label + " has its own keys again."
                    : shortcut->empty() ? label + " has no keys now." : label + ": " + *shortcut + ".");
        });
    }
    void show()
    {
        for (auto* row : rows)
            adw_preferences_group_remove(ADW_PREFERENCES_GROUP(group), row);
        rows.clear();
        bindings = Running().commands();
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group), bindings.empty() ? "No running extension has commands."
            : "Summit's own shortcuts come first: keys they use do nothing for an extension.");
        const bool can = Running().canSetCommandKeys();
        for (size_t i = 0; i < bindings.size(); ++i) {
            const auto& binding = bindings[i];
            auto* row = adw_action_row_new();
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), (ExtensionDisplayText(binding.extensionName) + ": " + ExtensionCommandLabel(binding)).c_str());
            const auto note = ExtensionKeysNote(binding, Extensions::keysLabel);
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row),
                ((binding.keys ? Extensions::keysLabel(*binding.keys) : std::string("None")) + (note.empty() ? "" : " · " + note)).c_str());
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
            rows.push_back(row);
            if (!can)
                continue;
            auto* record = gtk_button_new_with_label("Record Keys…");
            auto* clear = gtk_button_new_from_icon_name("edit-clear-symbolic");
            gtk_widget_set_tooltip_text(clear, "No Keys");
            gtk_widget_set_sensitive(clear, !binding.shortcut.empty());
            auto* reset = gtk_button_new_from_icon_name("edit-undo-symbolic");
            gtk_widget_set_tooltip_text(reset, "Reset to the Default");
            gtk_widget_set_sensitive(reset, binding.shortcut != binding.suggested);
            for (auto* button : { record, clear, reset }) {
                gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
                gtk_widget_add_css_class(button, "flat");
                g_object_set_data(G_OBJECT(button), "summit-at", GSIZE_TO_POINTER(i));
                adw_action_row_add_suffix(ADW_ACTION_ROW(row), button);
            }
            g_signal_connect(record, "clicked", G_CALLBACK(+[](GtkButton* button, KeysGroup* self) {
                self->record(self->bindings[GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-at"))]);
            }), this);
            g_signal_connect(clear, "clicked", G_CALLBACK(+[](GtkButton* button, KeysGroup* self) {
                self->save(self->bindings[GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-at"))], std::string());
            }), this);
            g_signal_connect(reset, "clicked", G_CALLBACK(+[](GtkButton* button, KeysGroup* self) {
                self->save(self->bindings[GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-at"))], std::nullopt);
            }), this);
        }
    }

    struct Capture {
        KeysGroup* self;
        Binding binding;
        std::string keys;
        GtkWidget* label;
        AdwAlertDialog* dialog;
    };
    // A dialog that takes the next keys pressed.
    void record(const Binding& binding)
    {
        auto* dialog = adw_alert_dialog_new(("New Keys for " + ExtensionCommandLabel(binding)).c_str(),
            "Press the keys, with Ctrl or Alt, and Shift if you like. Escape leaves them as they are.");
        adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "set", "_Set", nullptr);
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "set", ADW_RESPONSE_SUGGESTED);
        adw_alert_dialog_set_response_enabled(ADW_ALERT_DIALOG(dialog), "set", FALSE);
        adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
        auto* label = gtk_label_new("Waiting for keys…");
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
        gtk_widget_add_css_class(label, "title-3");
        adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), label);
        auto* capture = new Capture { this, binding, { }, label, ADW_ALERT_DIALOG(dialog) };
        g_object_set_data_full(G_OBJECT(dialog), "summit-capture", capture, [](gpointer data) { delete static_cast<Capture*>(data); });
        auto* keys = gtk_event_controller_key_new();
        gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
        g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey* controller, guint keyval, guint keycode, GdkModifierType state, Capture* capture) -> gboolean {
            if (keyval == GDK_KEY_Escape) {
                adw_dialog_close(ADW_DIALOG(capture->dialog));
                return TRUE;
            }
            // Modifiers alone wait for the key; plain keys still work the buttons.
            if (auto* event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller)); event && gdk_key_event_is_modifier(event))
                return FALSE;
            if (!(state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) && (keyval == GDK_KEY_Tab || keyval == GDK_KEY_ISO_Left_Tab || keyval == GDK_KEY_Return
                    || keyval == GDK_KEY_KP_Enter || keyval == GDK_KEY_space))
                return FALSE;
            const auto pressed = ExtensionKeys(keyval, keycode, state);
            capture->keys = pressed ? summit::ExtensionShortcutText(*pressed) : std::string();
            const auto text = capture->keys.empty()
                ? std::string("Use Ctrl or Alt, and Shift if you like, with a letter, a digit, an arrow, comma, period or space, or a function key.")
                : ExtensionKeysProblem(Running().commands(), capture->binding, *pressed,
                    [](const auto& keys) { return Running().keysUsedBy(keys); }, Extensions::keysLabel);
            gtk_label_set_text(GTK_LABEL(capture->label), text.empty() ? capture->keys.c_str() : text.c_str());
            adw_alert_dialog_set_response_enabled(capture->dialog, "set", text.empty());
            return TRUE;
        }), capture);
        gtk_widget_add_controller(GTK_WIDGET(dialog), keys);
        g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, Capture* capture) {
            if (!g_strcmp0(response, "set") && !capture->keys.empty())
                capture->self->save(capture->binding, capture->keys);
        }), capture);
        adw_dialog_present(ADW_DIALOG(dialog), group);
    }
};

} // namespace

void AddExtensionKeys(AdwPreferencesPage* page)
{
    auto* self = new KeysGroup;
    g_object_set_data_full(G_OBJECT(self->group), "summit-keys", self, [](gpointer data) { delete static_cast<KeysGroup*>(data); });
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(self->group), "Extension Shortcuts");
    self->show();
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(self->group));
}

} // namespace summit::gnome
