// Summit for GNOME: keyboard shortcuts the user sets (#642, core/Shortcuts.h,
// docs/browser-ui.md "Keyboard shortcuts"). The registry's commands keep the
// application's accelerators (main.cpp) until the user gives one other keys
// in Preferences › Shortcuts; those replace all of its accelerators, and no
// other action keeps them. "Mod" is Ctrl here.
//
// When a page uses the same keys: a few commands leave them to the page
// (common/PageKeys.h, BrowserWindow::offerKey), as chosen here for each. The
// others always have theirs: GTK takes accelerators before the page.
#include "Announce.h"
#include "BrowserWindow.h"
#include "ConfirmLoss.h"
#include "Preferences.h"
#include "common/Browser.h"
#include "common/PageKeys.h"
#include "core/Commands.h"
#include "core/Shortcuts.h"

#include <adwaita.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

using summit::desktop::Browser;
namespace shortcuts = summit::shortcuts;

namespace summit::gnome {

namespace {

struct NamedKey {
    const char* registry;
    guint keyval;
};
const NamedKey kNamedKeys[] = {
    { "Tab", GDK_KEY_Tab }, { "Space", GDK_KEY_space }, { "Up", GDK_KEY_Up }, { "Down", GDK_KEY_Down }, { "Left", GDK_KEY_Left },
    { "Right", GDK_KEY_Right }, { "Home", GDK_KEY_Home }, { "End", GDK_KEY_End }, { "PageUp", GDK_KEY_Page_Up },
    { "PageDown", GDK_KEY_Page_Down }, { "Delete", GDK_KEY_Delete }, { "F1", GDK_KEY_F1 }, { "F2", GDK_KEY_F2 }, { "F3", GDK_KEY_F3 },
    { "F4", GDK_KEY_F4 }, { "F5", GDK_KEY_F5 }, { "F6", GDK_KEY_F6 }, { "F7", GDK_KEY_F7 }, { "F8", GDK_KEY_F8 }, { "F9", GDK_KEY_F9 },
    { "F10", GDK_KEY_F10 }, { "F11", GDK_KEY_F11 }, { "F12", GDK_KEY_F12 },
};

// A key and modifiers as the registry writes them ("Mod+Shift+T"); "" when
// Ctrl is not held or the key has no registry name.
std::string ShortcutOf(guint keyval, GdkModifierType modifiers)
{
    if (!(modifiers & GDK_CONTROL_MASK))
        return {};
    if (keyval == GDK_KEY_ISO_Left_Tab)
        keyval = GDK_KEY_Tab;
    std::string key;
    for (const auto& named : kNamedKeys)
        if (named.keyval == keyval)
            key = named.registry;
    if (key.empty()) {
        // Shift gives the shifted character; the registry names the key.
        const gunichar character = gdk_keyval_to_unicode(gdk_keyval_to_lower(keyval));
        if (character <= ' ' || character > '~')
            return {};
        key = std::string(1, static_cast<char>(std::toupper(static_cast<int>(character))));
    }
    shortcuts::Keys keys;
    keys.shift = modifiers & GDK_SHIFT_MASK;
    keys.option = modifiers & GDK_ALT_MASK;
    keys.control = modifiers & (GDK_SUPER_MASK | GDK_META_MASK);
    keys.key = key;
    return shortcuts::Format(keys);
}

std::string AccelShortcut(const char* accel)
{
    guint keyval = 0;
    GdkModifierType modifiers {};
    if (!accel || !gtk_accelerator_parse(accel, &keyval, &modifiers))
        return {};
    return ShortcutOf(keyval, modifiers);
}

// "<Control><Shift>t" for "Mod+Shift+T".
std::string Accel(std::string_view shortcut)
{
    const auto keys = shortcuts::Parse(shortcut);
    if (!keys)
        return {};
    std::string accel = "<Control>";
    if (keys->shift)
        accel += "<Shift>";
    if (keys->option)
        accel += "<Alt>";
    if (keys->control)
        accel += "<Super>";
    for (const auto& named : kNamedKeys)
        if (keys->key == named.registry)
            return accel + gdk_keyval_name(named.keyval);
    const char character = static_cast<char>(std::tolower(static_cast<unsigned char>(keys->key[0])));
    const char* name = gdk_keyval_name(gdk_unicode_to_keyval(static_cast<gunichar>(static_cast<unsigned char>(character))));
    return name ? accel + name : std::string();
}

// The accelerators main.cpp gave each registry command's action, kept from
// the first application of the profile's keys.
std::map<std::string, std::vector<std::string>>& Defaults()
{
    static std::map<std::string, std::vector<std::string>> defaults;
    return defaults;
}

bool SameAccel(const char* a, const char* b)
{
    guint ka = 0, kb = 0;
    GdkModifierType ma {}, mb {};
    return gtk_accelerator_parse(a, &ka, &ma) && gtk_accelerator_parse(b, &kb, &mb) && gdk_keyval_to_lower(ka) == gdk_keyval_to_lower(kb)
        && ma == mb;
}

void SetAccels(GtkApplication* application, const std::string& action, const std::vector<std::string>& accels)
{
    std::vector<const char*> list;
    for (const auto& accel : accels)
        list.push_back(accel.c_str());
    list.push_back(nullptr);
    gtk_application_set_accels_for_action(application, action.c_str(), list.data());
}

// What GNOME's own shortcuts take before Summit sees them (switching
// workspaces, among others), as the person has them set (#1373).
void KeepSystemKeys()
{
    const char* desktop = g_getenv("XDG_CURRENT_DESKTOP");
    if (!desktop || !strstr(desktop, "GNOME"))
        return;
    std::map<std::string, std::string> kept;
    for (const char* id : { "org.gnome.desktop.wm.keybindings", "org.gnome.settings-daemon.plugins.media-keys" }) {
        g_autoptr(GSettingsSchema) schema = g_settings_schema_source_lookup(g_settings_schema_source_get_default(), id, TRUE);
        if (!schema)
            continue;
        g_autoptr(GSettings) settings = g_settings_new(id);
        g_auto(GStrv) keys = g_settings_schema_list_keys(schema);
        for (char** key = keys; *key; ++key) {
            g_autoptr(GVariant) value = g_settings_get_value(settings, *key);
            if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING_ARRAY))
                continue;
            g_auto(GStrv) accels = g_variant_dup_strv(value, nullptr);
            for (char** accel = accels; *accel; ++accel)
                if (const auto shortcut = AccelShortcut(*accel); !shortcut.empty())
                    kept.emplace(shortcut, strstr(*key, "workspace") ? "the desktop’s workspaces" : "the desktop");
        }
    }
    shortcuts::SetFrontEndKept(std::move(kept));
}

// ---------------------------------------------------------------- the page

struct Page {
    AdwPreferencesGroup* group = nullptr;
    GtkWidget* search = nullptr;
    GtkWidget* status = nullptr;
    GtkWidget* resetAll = nullptr;
    std::vector<std::pair<std::string, GtkWidget*>> rows;
    // What happens when a page uses a command's keys.
    std::vector<std::pair<std::string, GtkWidget*>> choices;
    bool refreshing = false;
};

// In the order of the choices' list.
constexpr shortcuts::Policy kPolicies[] = { shortcuts::Policy::Page, shortcuts::Policy::Ask, shortcuts::Policy::Browser };

void Refresh(Page* page);

void Saved(Page* page, const std::string& text)
{
    Browser::shared().saveSoon();
    if (auto* application = GTK_APPLICATION(g_application_get_default()))
        ApplyShortcuts(application);
    Browser::shared().shortcutsChanged();
    gtk_label_set_text(GTK_LABEL(page->status), text.c_str());
    Refresh(page);
}

std::string Label(std::string_view id)
{
    const auto* command = summit::commands::Find(id);
    return command ? std::string(command->label) : std::string(id);
}

void Refresh(Page* page)
{
    const auto& settings = Browser::shared().profile().shortcuts;
    const std::string filter = gtk_editable_get_text(GTK_EDITABLE(page->search));
    std::string lower = filter;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    bool anyCustom = false;
    for (const auto& [id, row] : page->rows) {
        const auto keys = shortcuts::ShortcutFor(settings, id);
        const bool custom = shortcuts::Customized(settings, id);
        anyCustom = anyCustom || custom;
        std::string subtitle = keys.empty() ? "None" : ShortcutLabel(keys);
        if (custom)
            subtitle += " (changed)";
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle.c_str());
        auto* clear = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(row), "summit-clear"));
        auto* reset = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(row), "summit-reset"));
        gtk_widget_set_sensitive(clear, !keys.empty());
        gtk_widget_set_sensitive(reset, custom);
        const auto* command = summit::commands::Find(id);
        std::string haystack = Label(id) + " " + (command ? std::string(command->synonyms) : std::string()) + " " + subtitle;
        std::transform(haystack.begin(), haystack.end(), haystack.begin(), [](unsigned char c) { return std::tolower(c); });
        gtk_widget_set_visible(row, lower.empty() || haystack.find(lower) != std::string::npos);
    }
    page->refreshing = true;
    for (const auto& [id, row] : page->choices) {
        const auto policy = shortcuts::PolicyFor(settings, id);
        anyCustom = anyCustom || settings.policies.contains(id);
        for (guint i = 0; i < G_N_ELEMENTS(kPolicies); ++i)
            if (kPolicies[i] == policy)
                adw_combo_row_set_selected(ADW_COMBO_ROW(row), i);
    }
    page->refreshing = false;
    gtk_widget_set_sensitive(page->resetAll, anyCustom);
}

// "Use Arc's shortcuts" (#1373): what would change, before anything does.
void UseArcKeys(Page* page, GtkWidget* anchor)
{
    auto plan = std::make_shared<shortcuts::PresetPlan>(shortcuts::PlanArcPreset(Browser::shared().profile().shortcuts,
        [](std::string_view id) { return !CommandAction(id).empty(); }));
    const auto named = [](const std::string& keys) { return keys.empty() ? std::string("None") : ShortcutLabel(keys); };
    const bool any = !plan->changes.empty();
    auto* dialog = adw_alert_dialog_new(any ? "Use Arc’s Shortcuts?" : "Nothing to Change",
        any ? "These keys change. Reset All gives every command its own keys back." : "Summit has Arc’s keys for every command that can have them.");
    adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "cancel", any ? "_Cancel" : "_Close");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    if (any) {
        adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "use", "_Use Them");
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "use", ADW_RESPONSE_SUGGESTED);
        adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "use");
    }
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    const auto group = [&](const char* title) {
        auto* made = adw_preferences_group_new();
        adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(made), title);
        gtk_box_append(GTK_BOX(box), made);
        return ADW_PREFERENCES_GROUP(made);
    };
    const auto row = [](AdwPreferencesGroup* group, const std::string& title, const std::string& subtitle) {
        auto* made = adw_action_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(made), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(made), title.c_str());
        adw_action_row_set_subtitle(ADW_ACTION_ROW(made), subtitle.c_str());
        adw_preferences_group_add(group, made);
    };
    if (any) {
        auto* changes = group("Keys That Change");
        for (const auto& change : plan->changes)
            row(changes, Label(change.id), "Now " + named(change.from) + ", then " + named(change.to));
    }
    if (!plan->left.empty()) {
        auto* left = group("Left as They Are");
        for (const auto& each : plan->left)
            row(left, Label(each.id) + " (" + named(each.keys) + ")", each.why);
    }
    if (any || !plan->left.empty()) {
        auto* scroll = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 420);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), box);
        adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), scroll);
    } else
        g_object_unref(g_object_ref_sink(box));
    struct Use {
        Page* page;
        std::shared_ptr<shortcuts::PresetPlan> plan;
    };
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, Use* use) {
        if (g_strcmp0(response, "use"))
            return;
        Browser::shared().profile().shortcuts = use->plan->settings;
        Saved(use->page, "Summit uses Arc’s shortcuts now.");
    }), new Use { page, plan }, [](gpointer data, GClosure*) { delete static_cast<Use*>(data); }, GConnectFlags(0));
    adw_dialog_present(ADW_DIALOG(dialog), anchor);
}

// Record Keys: a dialog that takes the next Ctrl shortcut pressed.
void Record(Page* page, const std::string& id, GtkWidget* anchor)
{
    auto* dialog = adw_alert_dialog_new(("New Keys for " + Label(id)).c_str(),
        "Press the keys, with Ctrl. Backspace removes the keys; Escape leaves them as they are.");
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "set", "_Set", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "set", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_response_enabled(ADW_ALERT_DIALOG(dialog), "set", FALSE);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    auto* label = gtk_label_new("Waiting for keys…");
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_justify(GTK_LABEL(label), GTK_JUSTIFY_CENTER);
    gtk_widget_add_css_class(label, "title-3");
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), label);
    struct Capture {
        Page* page;
        std::string id, keys;
        GtkWidget* label;
        AdwAlertDialog* dialog;
    };
    auto* capture = new Capture { page, id, {}, label, ADW_ALERT_DIALOG(dialog) };
    g_object_set_data_full(G_OBJECT(dialog), "summit-capture", capture, [](gpointer data) { delete static_cast<Capture*>(data); });
    auto* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state, gpointer data) -> gboolean {
        auto* capture = static_cast<Capture*>(data);
        if (keyval == GDK_KEY_Escape) {
            adw_dialog_close(ADW_DIALOG(capture->dialog));
            return TRUE;
        }
        // Modifiers alone wait for the key.
        if (keyval == GDK_KEY_Control_L || keyval == GDK_KEY_Control_R || keyval == GDK_KEY_Shift_L || keyval == GDK_KEY_Shift_R
            || keyval == GDK_KEY_Alt_L || keyval == GDK_KEY_Alt_R || keyval == GDK_KEY_Super_L || keyval == GDK_KEY_Super_R
            || keyval == GDK_KEY_Meta_L || keyval == GDK_KEY_Meta_R)
            return TRUE;
        auto& settings = Browser::shared().profile().shortcuts;
        if (keyval == GDK_KEY_BackSpace && !(state & GDK_CONTROL_MASK)) {
            capture->keys.clear();
            gtk_label_set_text(GTK_LABEL(capture->label), "None");
            adw_alert_dialog_set_response_enabled(capture->dialog, "set", TRUE);
            return TRUE;
        }
        const auto shortcut = ShortcutOf(keyval, state);
        std::string text;
        bool usable = false;
        if (shortcut.empty())
            text = "Use Ctrl with a letter, a digit or another key, and Shift or Alt if you like.";
        else if (const auto kept = shortcuts::KeptFor(shortcut); !kept.empty())
            text = ShortcutLabel(shortcut) + " is kept for " + std::string(kept) + ".";
        else {
            text = ShortcutLabel(shortcut);
            if (const auto conflict = shortcuts::ConflictText(settings, capture->id, shortcut); !conflict.empty())
                text += "\n" + conflict;
            usable = true;
        }
        capture->keys = usable ? shortcut : std::string();
        gtk_label_set_text(GTK_LABEL(capture->label), text.c_str());
        adw_alert_dialog_set_response_enabled(capture->dialog, "set", usable);
        return TRUE;
    }), capture);
    gtk_widget_add_controller(GTK_WIDGET(dialog), keys);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, gpointer) {
        if (g_strcmp0(response, "set"))
            return;
        auto* capture = static_cast<Capture*>(g_object_get_data(G_OBJECT(dialog), "summit-capture"));
        auto& settings = Browser::shared().profile().shortcuts;
        const auto result = shortcuts::Assign(settings, capture->id, capture->keys);
        if (!result.ok) {
            gtk_label_set_text(GTK_LABEL(capture->page->status), result.error.c_str());
            return;
        }
        std::string text = capture->keys.empty() ? Label(capture->id) + " has no keys now."
                                                  : Label(capture->id) + ": " + ShortcutLabel(capture->keys) + ".";
        if (!result.takenFrom.empty())
            text += " " + Label(result.takenFrom) + " has no keys now.";
        Saved(capture->page, text);
    }), nullptr);
    adw_dialog_present(ADW_DIALOG(dialog), anchor);
}

} // namespace

std::string ShortcutLabel(std::string_view shortcut)
{
    const auto accel = Accel(shortcut);
    guint keyval = 0;
    GdkModifierType modifiers {};
    if (accel.empty() || !gtk_accelerator_parse(accel.c_str(), &keyval, &modifiers))
        return std::string(shortcut);
    g_autofree char* label = gtk_accelerator_get_label(keyval, modifiers);
    return label ? label : std::string(shortcut);
}

void ApplyShortcuts(GtkApplication* application)
{
    auto& defaults = Defaults();
    // Every action's own accelerators, for those that lose keys to a command
    // and get them back.
    static std::map<std::string, std::vector<std::string>> originals;
    if (originals.empty()) {
        char** actions = gtk_application_list_action_descriptions(application);
        for (char** action = actions; action && *action; ++action) {
            char** accels = gtk_application_get_accels_for_action(application, *action);
            auto& list = originals[*action];
            for (char** at = accels; at && *at; ++at)
                list.push_back(*at);
            g_strfreev(accels);
        }
        g_strfreev(actions);
    }
    if (defaults.empty()) {
        // main.cpp's accelerators are the defaults; the registry's where
        // they differ (Copy Address is Ctrl+Shift+C here).
        std::map<std::string, std::string> frontEnd;
        for (const auto* command : shortcuts::Editable()) {
            const auto action = CommandAction(command->id);
            if (action.empty())
                continue;
            char** accels = gtk_application_get_accels_for_action(application, std::string(action).c_str());
            auto& list = defaults[std::string(action)];
            std::string first;
            for (char** at = accels; at && *at; ++at) {
                list.push_back(*at);
                if (first.empty())
                    first = AccelShortcut(*at);
            }
            g_strfreev(accels);
            if (first != shortcuts::Normalize(command->shortcut))
                frontEnd[std::string(command->id)] = first;
        }
        shortcuts::SetFrontEndDefaults(std::move(frontEnd));
        KeepSystemKeys();
        shortcuts::Sanitize(Browser::shared().profile().shortcuts);
    }
    const auto& settings = Browser::shared().profile().shortcuts;
    std::vector<std::string> taken;
    std::vector<std::string> customizedActions;
    for (const auto* command : shortcuts::Editable()) {
        const auto action = std::string(CommandAction(command->id));
        if (action.empty())
            continue;
        if (!shortcuts::Customized(settings, command->id)) {
            SetAccels(application, action, defaults[action]);
            continue;
        }
        const auto keys = shortcuts::ShortcutFor(settings, command->id);
        std::vector<std::string> accels;
        if (const auto accel = Accel(keys); !accel.empty()) {
            accels.push_back(accel);
            taken.push_back(accel);
        }
        SetAccels(application, action, accels);
        customizedActions.push_back(action);
    }
    // Where + is on the key of =, Zoom In's Ctrl++ is the same as Ctrl+Shift+=,
    // and the accelerators would prefer it (see BrowserWindow::plusKey).
    if (std::find(taken.begin(), taken.end(), "<Control><Shift>equal") != taken.end())
        taken.push_back("<Control>plus");
    // No other action keeps keys the user gave a command (and the others
    // have their own back when the user takes them away again).
    for (const auto& [action, own] : originals) {
        if (defaults.contains(action))
            continue;
        std::vector<std::string> kept;
        for (const auto& accel : own)
            if (std::none_of(taken.begin(), taken.end(), [&](const std::string& other) { return SameAccel(accel.c_str(), other.c_str()); }))
                kept.push_back(accel);
        SetAccels(application, action, kept);
    }
    for (const auto& [action, own] : defaults) {
        if (std::find(customizedActions.begin(), customizedActions.end(), action) != customizedActions.end())
            continue;
        std::vector<std::string> kept;
        for (const auto& accel : own)
            if (std::none_of(taken.begin(), taken.end(), [&](const std::string& other) { return SameAccel(accel.c_str(), other.c_str()); }))
                kept.push_back(accel);
        SetAccels(application, action, kept);
    }
}

GtkWidget* ShortcutRow(GtkWidget* preferences, std::string_view id)
{
    auto* page = static_cast<Page*>(g_object_get_data(G_OBJECT(preferences), "summit-shortcuts"));
    if (!page)
        return nullptr;
    // An older search on the page could hide it.
    gtk_editable_set_text(GTK_EDITABLE(page->search), "");
    Refresh(page);
    for (const auto& [command, row] : page->rows)
        if (command == id)
            return row;
    return nullptr;
}

void AddShortcutsPage(AdwDialog* dialog)
{
    auto* preferences = adw_preferences_page_new();
    adw_preferences_page_set_name(ADW_PREFERENCES_PAGE(preferences), "shortcuts");
    adw_preferences_page_set_title(ADW_PREFERENCES_PAGE(preferences), "Shortcuts");
    adw_preferences_page_set_icon_name(ADW_PREFERENCES_PAGE(preferences), "preferences-desktop-keyboard-shortcuts-symbolic");
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Keyboard Shortcuts");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group), "The keys of Summit's commands, in its menus and everywhere "
        "in its windows. Copy, Paste, Quit and switching tabs keep theirs. Summit's commands have their keys even where a page "
        "uses the same ones, except for the commands under When a Page Uses the Same Keys.");
    auto* page = new Page;
    page->group = ADW_PREFERENCES_GROUP(group);
    g_object_set_data_full(G_OBJECT(preferences), "summit-shortcuts", page, [](gpointer data) { delete static_cast<Page*>(data); });
    page->search = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(page->search), "Search commands or keys");
    NameField(page->search, "Search commands or keys");
    gtk_widget_set_valign(page->search, GTK_ALIGN_CENTER);
    adw_preferences_group_set_header_suffix(ADW_PREFERENCES_GROUP(group), page->search);
    g_signal_connect(page->search, "search-changed", G_CALLBACK(+[](GtkSearchEntry*, gpointer data) {
        Refresh(static_cast<Page*>(data));
    }), page);
    for (const auto* command : shortcuts::Editable()) {
        if (CommandAction(command->id).empty())
            continue;
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), std::string(command->label).c_str());
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        auto* record = gtk_button_new_with_label("Record Keys…");
        auto* clear = gtk_button_new_from_icon_name("edit-clear-symbolic");
        gtk_widget_set_tooltip_text(clear, "No Keys");
        auto* reset = gtk_button_new_from_icon_name("edit-undo-symbolic");
        gtk_widget_set_tooltip_text(reset, "Reset to the Default");
        for (auto* button : { record, clear, reset }) {
            gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
            gtk_widget_add_css_class(button, "flat");
            g_object_set_data_full(G_OBJECT(button), "summit-id", g_strdup(std::string(command->id).c_str()), g_free);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), button);
        }
        g_object_set_data(G_OBJECT(row), "summit-clear", clear);
        g_object_set_data(G_OBJECT(row), "summit-reset", reset);
        g_object_set_data(G_OBJECT(row), "summit-record", record);
        g_signal_connect(record, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
            Record(static_cast<Page*>(data), static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-id")), GTK_WIDGET(button));
        }), page);
        g_signal_connect(clear, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
            const std::string id = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-id"));
            shortcuts::Assign(Browser::shared().profile().shortcuts, id, "");
            Saved(static_cast<Page*>(data), Label(id) + " has no keys now.");
        }), page);
        g_signal_connect(reset, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
            const std::string id = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-id"));
            shortcuts::Reset(Browser::shared().profile().shortcuts, id);
            Saved(static_cast<Page*>(data), Label(id) + " has its own keys again.");
        }), page);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        page->rows.emplace_back(std::string(command->id), row);
    }
    auto* footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_top(footer, 12);
    page->status = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(page->status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(page->status), 0);
    gtk_widget_set_hexpand(page->status, TRUE);
    gtk_widget_add_css_class(page->status, "dim-label");
    page->resetAll = gtk_button_new_with_label("Reset All…");
    gtk_widget_set_valign(page->resetAll, GTK_ALIGN_CENTER);
    g_signal_connect(page->resetAll, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
        ConfirmLoss(GTK_WIDGET(button), "Reset All Shortcuts?", "Every command gets its own keys back.", "_Reset All", [data] {
            shortcuts::ResetAll(Browser::shared().profile().shortcuts);
            Saved(static_cast<Page*>(data), "Every command has its own keys again.");
        });
    }), page);
    gtk_box_append(GTK_BOX(footer), page->status);
    auto* arc = gtk_button_new_with_label("Use Arc’s Shortcuts…");
    gtk_widget_set_valign(arc, GTK_ALIGN_CENTER);
    g_signal_connect(arc, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) { UseArcKeys(static_cast<Page*>(data), GTK_WIDGET(button)); }), page);
    gtk_box_append(GTK_BOX(footer), arc);
    gtk_box_append(GTK_BOX(footer), page->resetAll);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), footer);
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(preferences), ADW_PREFERENCES_GROUP(group));
    auto* choices = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(choices), "When a Page Uses the Same Keys");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(choices), "Online editors have their own Find, Save and Print. "
        "Summit's commands stay in the menu, and F3 and F5 are always Summit's.");
    for (const auto id : summit::desktop::PageKeyCommands()) {
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), Label(id).c_str());
        const char* texts[] = { "The page's", "Press again for Summit's", "Summit's command", nullptr };
        auto* list = gtk_string_list_new(texts);
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(list));
        g_object_unref(list);
        g_object_set_data_full(G_OBJECT(row), "summit-id", g_strdup(std::string(id).c_str()), g_free);
        g_signal_connect(row, "notify::selected", G_CALLBACK(+[](GObject* row, GParamSpec*, gpointer data) {
            auto* page = static_cast<Page*>(data);
            const auto selected = adw_combo_row_get_selected(ADW_COMBO_ROW(row));
            if (page->refreshing || selected >= G_N_ELEMENTS(kPolicies))
                return;
            const std::string id = static_cast<const char*>(g_object_get_data(row, "summit-id"));
            shortcuts::SetPolicy(Browser::shared().profile().shortcuts, id, kPolicies[selected]);
            Saved(page, {});
        }), page);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(choices), row);
        page->choices.emplace_back(std::string(id), row);
    }
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(preferences), ADW_PREFERENCES_GROUP(choices));
    AddExtensionKeys(ADW_PREFERENCES_PAGE(preferences));
    AddPreferencesPage(dialog, ADW_PREFERENCES_PAGE(preferences));
    Refresh(page);
}

} // namespace summit::gnome
