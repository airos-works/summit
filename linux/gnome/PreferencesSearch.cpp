// Summit for GNOME: search in Preferences (#727). core/SettingsIndex knows
// every setting and other words for it; what matches is listed in place of
// the pages, and choosing a row goes to the setting and highlights it. The
// commands that match follow, and lead to their rows in Shortcuts (#1275).
#include "Announce.h"
#include "BrowserWindow.h"
#include "Preferences.h"

#include "common/Browser.h"
#include "core/Commands.h"
#include "core/SettingsIndex.h"
#include "core/Shortcuts.h"

#include <string>
#include <vector>

namespace settings = summit::settings;

namespace summit::gnome {
namespace {

constexpr auto kResults = "summit-results", kSearch = "summit-search";

std::string PlainTitle(AdwPreferencesRow* row)
{
    const char* title = adw_preferences_row_get_title(row);
    g_autofree char* plain = nullptr;
    if (title && adw_preferences_row_get_use_markup(row) && pango_parse_markup(title, -1, 0, nullptr, &plain, nullptr, nullptr))
        return plain;
    return title ? title : "";
}

// The widget under root whose text is the wanted one: a row, a group's title
// or a button.
struct Match {
    GtkWidget* widget = nullptr;
    int quality = 0;
};
void FindRow(GtkWidget* root, std::string_view wanted, Match& best)
{
    if (!gtk_widget_get_visible(root))
        return;
    std::string text;
    if (ADW_IS_PREFERENCES_ROW(root))
        text = PlainTitle(ADW_PREFERENCES_ROW(root));
    else if (ADW_IS_PREFERENCES_GROUP(root)) {
        const char* title = adw_preferences_group_get_title(ADW_PREFERENCES_GROUP(root));
        text = title ? title : "";
    } else if (GTK_IS_BUTTON(root)) {
        const char* label = gtk_button_get_label(GTK_BUTTON(root));
        text = label ? label : "";
    }
    if (const int quality = settings::RowMatch(text, wanted); quality > best.quality)
        best = { root, quality };
    for (auto* child = gtk_widget_get_first_child(root); child && best.quality < 2; child = gtk_widget_get_next_sibling(child))
        FindRow(child, wanted, best);
}

void Highlight(GtkWidget* widget)
{
    static bool styled = false;
    if (!std::exchange(styled, true)) {
        auto* css = gtk_css_provider_new();
        gtk_css_provider_load_from_string(css,
            "@keyframes summit-found { from { background-color: alpha(@accent_bg_color, 0.45); } to { background-color: transparent; } }"
            ".summit-found { animation: summit-found 2.2s ease-in; border-radius: 9px; }");
        gtk_style_context_add_provider_for_display(gtk_widget_get_display(widget), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(css);
    }
    gtk_widget_remove_css_class(widget, "summit-found");
    gtk_widget_add_css_class(widget, "summit-found");
    g_timeout_add_full(G_PRIORITY_DEFAULT, 2200, [](gpointer widget) -> gboolean {
        gtk_widget_remove_css_class(GTK_WIDGET(widget), "summit-found");
        return G_SOURCE_REMOVE;
    }, g_object_ref(widget), g_object_unref);
}

void ScrollTo(GtkWidget* row)
{
    if (auto* viewport = gtk_widget_get_ancestor(row, GTK_TYPE_VIEWPORT))
        gtk_viewport_scroll_to(GTK_VIEWPORT(viewport), row, nullptr);
}

// A setting, or a command's row in Shortcuts.
struct Goal {
    AdwDialog* dialog;
    const settings::Setting* setting = nullptr;
    const summit::commands::Command* command = nullptr;
};

void GoTo(AdwDialog* dialog, const settings::Setting* setting, const summit::commands::Command* command = nullptr)
{
    ShowPreferencesPage(dialog, setting ? std::string(desktop::preferencesPage(settings::SectionOn(*setting, settings::kGNOME))) : "shortcuts");
    // Takes an older search on that page away: its rows need their places
    // before one can have the focus.
    if (auto* page = command ? ShownPreferencesPage(dialog) : nullptr)
        ShortcutRow(page, command->id);
    // Once the page has slid in (a narrow window's): focus in a page that is
    // not shown yet is lost.
    g_timeout_add_full(G_PRIORITY_DEFAULT, 300, [](gpointer data) -> gboolean {
        auto* goal = static_cast<Goal*>(data);
        auto* page = ShownPreferencesPage(goal->dialog);
        if (!page || !gtk_widget_get_mapped(GTK_WIDGET(goal->dialog)))
            return G_SOURCE_REMOVE;
        Match match;
        if (goal->command)
            match.widget = ShortcutRow(page, goal->command->id);
        else
            FindRow(page, settings::RowOn(*goal->setting, settings::kGNOME), match);
        if (!match.widget)
            return G_SOURCE_REMOVE;
        for (auto* parent = gtk_widget_get_parent(match.widget); parent; parent = gtk_widget_get_parent(parent))
            if (ADW_IS_EXPANDER_ROW(parent))
                adw_expander_row_set_expanded(ADW_EXPANDER_ROW(parent), TRUE);
        // A row passes the focus to its control, and focus scrolls it into view.
        auto* record = goal->command ? static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(match.widget), "summit-record")) : nullptr;
        if (!gtk_widget_grab_focus(record ? record : match.widget))
            gtk_widget_child_focus(match.widget, GTK_DIR_TAB_FORWARD);
        gtk_window_set_focus_visible(GTK_WINDOW(gtk_widget_get_root(match.widget)), TRUE);
        // All of it: a group's first control can be at its top.
        ScrollTo(match.widget);
        // A group that opens gives the row its place only at the end.
        if (auto* revealer = gtk_widget_get_ancestor(match.widget, GTK_TYPE_REVEALER); revealer && !gtk_revealer_get_child_revealed(GTK_REVEALER(revealer)))
            g_signal_connect_object(revealer, "notify::child-revealed", G_CALLBACK(+[](GtkWidget* row, GParamSpec*, GtkWidget* revealer) {
                g_signal_handlers_disconnect_by_data(revealer, row);
                // Once it is laid out.
                g_idle_add_full(G_PRIORITY_LOW, [](gpointer row) -> gboolean {
                    if (gtk_widget_get_mapped(GTK_WIDGET(row)))
                        ScrollTo(GTK_WIDGET(row));
                    return G_SOURCE_REMOVE;
                }, g_object_ref(row), g_object_unref);
            }), match.widget, G_CONNECT_SWAPPED);
        Highlight(match.widget);
        return G_SOURCE_REMOVE;
    }, new Goal { ADW_DIALOG(g_object_ref(dialog)), setting, command }, [](gpointer data) {
        auto* goal = static_cast<Goal*>(data);
        g_object_unref(goal->dialog);
        delete goal;
    });
}

// A name with a line below it, and what a screen reader says for both.
GtkWidget* AddResult(GtkListBox* list, const std::string& name, const std::string& below, const std::string& spoken)
{
    auto* lines = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    for (const std::string& text : { name, below }) {
        auto* label = gtk_label_new(text.c_str());
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_box_append(GTK_BOX(lines), label);
    }
    gtk_widget_add_css_class(gtk_widget_get_last_child(lines), "caption");
    gtk_widget_add_css_class(gtk_widget_get_last_child(lines), "dim-label");
    gtk_widget_set_margin_top(lines, 6);
    gtk_widget_set_margin_bottom(lines, 6);
    auto* row = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), lines);
    gtk_accessible_update_property(GTK_ACCESSIBLE(row), GTK_ACCESSIBLE_PROPERTY_LABEL, spoken.c_str(), -1);
    gtk_list_box_append(list, row);
    return row;
}

void ShowResults(GtkEditable* entry, GtkWidget* stack)
{
    auto* list = GTK_LIST_BOX(g_object_get_data(G_OBJECT(stack), kResults));
    gtk_list_box_remove_all(list);
    const std::string typed = gtk_editable_get_text(entry);
    const auto found = settings::Search(typed, settings::kGNOME, 20,
        [](const settings::Setting& setting) { return !desktop::Browser::shared().settingHidden(setting.id); });
    for (const auto& result : found) {
        const std::string page(settings::SectionName(desktop::preferencesPage(settings::SectionOn(*result.setting, settings::kGNOME))));
        const std::string name(result.setting->label);
        auto* row = AddResult(list, name, page, name + ", " + page);
        g_object_set_data(G_OBJECT(row), "summit-setting", const_cast<settings::Setting*>(result.setting));
    }
    const auto commands = settings::SearchCommands(typed, 10, [](std::string_view id) { return !CommandAction(id).empty(); });
    for (const auto& result : commands) {
        const std::string name(result.command->label);
        const auto keys = summit::shortcuts::ShortcutFor(desktop::Browser::shared().profile().shortcuts, result.command->id);
        const std::string shown = keys.empty() ? "No keys" : ShortcutLabel(keys);
        auto* row = AddResult(list, name, shown, name + ", command, " + shown);
        g_object_set_data(G_OBJECT(row), "summit-command", const_cast<summit::commands::Command*>(result.command));
    }
    // They were made as the rows came in, before it was known which are commands.
    gtk_list_box_invalidate_headers(list);
    const bool nothing = found.empty() && commands.empty();
    const bool blank = typed.find_first_not_of(' ') == std::string::npos;
    gtk_stack_set_visible_child_name(GTK_STACK(stack), blank ? "pages" : nothing ? "none" : "results");
    if (!blank)
        Announce(GTK_ACCESSIBLE(entry), settings::FoundText(found.size(), commands.size()).c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

void OpenSearch(AdwDialog* dialog, const std::string& typed)
{
    auto* entry = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), kSearch));
    ShowPreferencesSidebar(dialog);
    gtk_widget_grab_focus(entry);
    if (typed.empty())
        return;
    gtk_editable_set_text(GTK_EDITABLE(entry), typed.c_str());
    gtk_editable_set_position(GTK_EDITABLE(entry), -1);
}

} // namespace

void ShowSetting(AdwDialog* dialog, const std::string& id)
{
    const auto* setting = settings::Find(id);
    if (!setting)
        return;
    // A dialog that was just made has no layout to scroll in: once it is on
    // the screen with its page.
    g_timeout_add_full(G_PRIORITY_DEFAULT, 100, [](gpointer data) -> gboolean {
        auto* goal = static_cast<Goal*>(data);
        auto* page = ShownPreferencesPage(goal->dialog);
        if (!gtk_widget_get_parent(GTK_WIDGET(goal->dialog)))
            return G_SOURCE_REMOVE;
        if (!page || !gtk_widget_get_mapped(GTK_WIDGET(goal->dialog)) || gtk_widget_get_height(GTK_WIDGET(goal->dialog)) <= 0)
            return G_SOURCE_CONTINUE;
        GoTo(goal->dialog, goal->setting);
        return G_SOURCE_REMOVE;
    }, new Goal { ADW_DIALOG(g_object_ref(dialog)), setting }, [](gpointer data) {
        auto* goal = static_cast<Goal*>(data);
        g_object_unref(goal->dialog);
        delete goal;
    });
}

void AddPreferencesSearch(AdwDialog* dialog)
{
    auto* sidebar = ADW_TOOLBAR_VIEW(PreferencesSidebar(dialog));
    auto* entry = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(entry), "Search settings and commands");
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, "Search settings and commands", -1);
    gtk_widget_set_margin_start(entry, 12);
    gtk_widget_set_margin_end(entry, 12);
    gtk_widget_set_margin_bottom(entry, 6);
    adw_toolbar_view_add_top_bar(sidebar, entry);
    g_object_set_data(G_OBJECT(dialog), kSearch, entry);

    auto* list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "navigation-sidebar");
    gtk_list_box_set_header_func(GTK_LIST_BOX(list), [](GtkListBoxRow* row, GtkListBoxRow* before, gpointer) {
        const bool first = g_object_get_data(G_OBJECT(row), "summit-command") && (!before || !g_object_get_data(G_OBJECT(before), "summit-command"));
        GtkWidget* title = nullptr;
        if (first) {
            title = gtk_label_new("Commands");
            gtk_label_set_xalign(GTK_LABEL(title), 0);
            gtk_widget_add_css_class(title, "heading");
            gtk_widget_set_margin_start(title, 12);
            gtk_widget_set_margin_top(title, 12);
            gtk_widget_set_margin_bottom(title, 6);
        }
        gtk_list_box_row_set_header(row, title);
    }, nullptr, nullptr);
    gtk_accessible_update_property(GTK_ACCESSIBLE(list), GTK_ACCESSIBLE_PROPERTY_LABEL, "Settings and commands found", -1);
    g_signal_connect(list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, AdwDialog* dialog) {
        auto* setting = static_cast<const settings::Setting*>(g_object_get_data(G_OBJECT(row), "summit-setting"));
        auto* command = static_cast<const summit::commands::Command*>(g_object_get_data(G_OBJECT(row), "summit-command"));
        // Which takes the results, and the row with them, away.
        gtk_editable_set_text(GTK_EDITABLE(g_object_get_data(G_OBJECT(dialog), kSearch)), "");
        if (setting || command)
            GoTo(dialog, setting, command);
    }), dialog);
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), list);
    auto* none = adw_status_page_new();
    gtk_widget_add_css_class(none, "compact");
    adw_status_page_set_icon_name(ADW_STATUS_PAGE(none), "system-search-symbolic");
    adw_status_page_set_title(ADW_STATUS_PAGE(none), "Nothing Found");
    adw_status_page_set_description(ADW_STATUS_PAGE(none), "Try another word");
    auto* stack = gtk_stack_new();
    auto* pages = g_object_ref(adw_toolbar_view_get_content(sidebar));
    adw_toolbar_view_set_content(sidebar, stack);
    gtk_stack_add_named(GTK_STACK(stack), pages, "pages");
    g_object_unref(pages);
    gtk_stack_add_named(GTK_STACK(stack), scroller, "results");
    gtk_stack_add_named(GTK_STACK(stack), none, "none");
    g_object_set_data(G_OBJECT(stack), kResults, list);

    g_signal_connect(entry, "changed", G_CALLBACK(ShowResults), stack);
    g_signal_connect(entry, "activate", G_CALLBACK(+[](GtkSearchEntry*, GtkListBox* list) {
        if (auto* first = gtk_list_box_get_row_at_index(list, 0))
            g_signal_emit_by_name(list, "row-activated", first);
    }), list);
    // Escape empties the field first, then closes the dialog.
    g_signal_connect(entry, "stop-search", G_CALLBACK(+[](GtkSearchEntry* entry, AdwDialog* dialog) {
        if (*gtk_editable_get_text(GTK_EDITABLE(entry)))
            gtk_editable_set_text(GTK_EDITABLE(entry), "");
        else
            adw_dialog_close(dialog);
    }), dialog);
    auto* down = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(down, GTK_PHASE_CAPTURE);
    g_signal_connect(down, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, GtkListBox* list) -> gboolean {
        auto* first = gtk_list_box_get_row_at_index(list, 0);
        return (key == GDK_KEY_Down || key == GDK_KEY_KP_Down) && first && gtk_widget_get_mapped(GTK_WIDGET(first)) && gtk_widget_grab_focus(GTK_WIDGET(first));
    }), list);
    gtk_widget_add_controller(entry, down);

    // Simply typing, where no field takes it. Ctrl+F is the window's key and
    // comes through SearchInPreferences.
    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, AdwDialog* dialog) -> gboolean {
        const auto held = state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK);
        const auto letter = gdk_keyval_to_unicode(key);
        if (held || !letter || !g_unichar_isgraph(letter))
            return FALSE;
        char text[7] = {};
        g_unichar_to_utf8(letter, text);
        OpenSearch(dialog, text);
        return TRUE;
    }), dialog);
    gtk_widget_add_controller(GTK_WIDGET(dialog), keys);
}

bool SearchInPreferences(GtkWindow* window)
{
    auto* dialog = ADW_IS_APPLICATION_WINDOW(window) ? adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(window)) : nullptr;
    if (!dialog || !g_object_get_data(G_OBJECT(dialog), kSearch))
        return false;
    OpenSearch(ADW_DIALOG(dialog), {});
    return true;
}

} // namespace summit::gnome
