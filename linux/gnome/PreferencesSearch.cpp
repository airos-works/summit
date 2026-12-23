// Summit for GNOME: search in Preferences (#727). core/SettingsIndex knows
// every setting and other words for it; a page of the dialog lists what
// matches, and choosing a row goes to the setting and highlights it.
#include "Announce.h"
#include "Preferences.h"

#include "common/Browser.h"
#include "core/SettingsIndex.h"

#include <string>
#include <vector>

namespace settings = summit::settings;

namespace summit::gnome {
namespace {

constexpr auto kResults = "summit-results";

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

template<typename Type> GtkWidget* FindType(GtkWidget* root, Type type)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE(root, type))
        return root;
    for (auto* child = gtk_widget_get_first_child(root); child; child = gtk_widget_get_next_sibling(child))
        if (auto* found = FindType(child, type))
            return found;
    return nullptr;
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

struct Goal {
    AdwPreferencesDialog* dialog;
    const settings::Setting* setting;
};

void GoTo(AdwPreferencesDialog* dialog, const settings::Setting& setting)
{
    adw_preferences_dialog_pop_subpage(dialog);
    const auto section = std::string(settings::SectionOn(setting, settings::kGNOME));
    adw_preferences_dialog_set_visible_page_name(dialog, std::string(desktop::preferencesPage(section)).c_str());
    // Once the results have slid away: focus in a page that is not shown yet
    // is lost.
    g_timeout_add_full(G_PRIORITY_DEFAULT, 300, [](gpointer data) -> gboolean {
        auto* goal = static_cast<Goal*>(data);
        auto* page = adw_preferences_dialog_get_visible_page(goal->dialog);
        if (!page || !gtk_widget_get_mapped(GTK_WIDGET(goal->dialog)))
            return G_SOURCE_REMOVE;
        Match match;
        FindRow(GTK_WIDGET(page), settings::RowOn(*goal->setting, settings::kGNOME), match);
        if (!match.widget)
            return G_SOURCE_REMOVE;
        for (auto* parent = gtk_widget_get_parent(match.widget); parent; parent = gtk_widget_get_parent(parent))
            if (ADW_IS_EXPANDER_ROW(parent))
                adw_expander_row_set_expanded(ADW_EXPANDER_ROW(parent), TRUE);
        // A row passes the focus to its control, and focus scrolls it into view.
        if (!gtk_widget_grab_focus(match.widget))
            gtk_widget_child_focus(match.widget, GTK_DIR_TAB_FORWARD);
        gtk_window_set_focus_visible(GTK_WINDOW(gtk_widget_get_root(match.widget)), TRUE);
        // All of it: a group's first control can be at its top.
        if (auto* viewport = gtk_widget_get_ancestor(match.widget, GTK_TYPE_VIEWPORT))
            gtk_viewport_scroll_to(GTK_VIEWPORT(viewport), match.widget, nullptr);
        Highlight(match.widget);
        return G_SOURCE_REMOVE;
    }, new Goal { ADW_PREFERENCES_DIALOG(g_object_ref(dialog)), &setting }, [](gpointer data) {
        auto* goal = static_cast<Goal*>(data);
        g_object_unref(goal->dialog);
        delete goal;
    });
}

void ShowResults(GtkSearchEntry* entry, GtkWidget* stack)
{
    auto* list = GTK_LIST_BOX(g_object_get_data(G_OBJECT(stack), kResults));
    gtk_list_box_remove_all(list);
    const std::string typed = gtk_editable_get_text(GTK_EDITABLE(entry));
    const auto found = settings::Search(typed, settings::kGNOME, 20,
        [](const settings::Setting& setting) { return !desktop::Browser::shared().settingHidden(setting.id); });
    for (const auto& result : found) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), std::string(result.setting->label).c_str());
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row),
            std::string(settings::SectionName(settings::SectionOn(*result.setting, settings::kGNOME))).c_str());
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), gtk_image_new_from_icon_name("go-next-symbolic"));
        g_object_set_data(G_OBJECT(row), "summit-setting", const_cast<settings::Setting*>(result.setting));
        gtk_list_box_append(list, row);
    }
    const bool blank = typed.find_first_not_of(' ') == std::string::npos;
    gtk_stack_set_visible_child_name(GTK_STACK(stack), blank ? "blank" : found.empty() ? "none" : "results");
    if (!blank)
        Announce(GTK_ACCESSIBLE(entry), found.empty() ? "No settings found"
            : (std::to_string(found.size()) + (found.size() == 1 ? " setting found" : " settings found")).c_str(),
            GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

void OpenSearch(AdwPreferencesDialog* dialog, const std::string& typed)
{
    if (auto* open = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), "summit-search"))) {
        gtk_widget_grab_focus(open);
        return;
    }
    auto* entry = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(entry), "Search settings");
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry), GTK_ACCESSIBLE_PROPERTY_LABEL, "Search settings", -1);
    gtk_widget_set_hexpand(entry, TRUE);
    auto* clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 400);
    adw_clamp_set_child(ADW_CLAMP(clamp), entry);
    auto* header = adw_header_bar_new();
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), clamp);

    auto* list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    gtk_widget_set_valign(list, GTK_ALIGN_START);
    gtk_accessible_update_property(GTK_ACCESSIBLE(list), GTK_ACCESSIBLE_PROPERTY_LABEL, "Settings found", -1);
    g_signal_connect(list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, AdwPreferencesDialog* dialog) {
        if (auto* setting = static_cast<const settings::Setting*>(g_object_get_data(G_OBJECT(row), "summit-setting")))
            GoTo(dialog, *setting);
    }), dialog);
    auto* listClamp = adw_clamp_new();
    adw_clamp_set_child(ADW_CLAMP(listClamp), list);
    for (auto* set : { gtk_widget_set_margin_top, gtk_widget_set_margin_bottom, gtk_widget_set_margin_start, gtk_widget_set_margin_end })
        set(listClamp, 12);
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), listClamp);
    auto* none = adw_status_page_new();
    adw_status_page_set_icon_name(ADW_STATUS_PAGE(none), "system-search-symbolic");
    adw_status_page_set_title(ADW_STATUS_PAGE(none), "No settings found");
    adw_status_page_set_description(ADW_STATUS_PAGE(none), "Try another word.");
    auto* stack = gtk_stack_new();
    gtk_widget_set_vexpand(stack, TRUE);
    gtk_stack_add_named(GTK_STACK(stack), gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), "blank");
    gtk_stack_add_named(GTK_STACK(stack), scroller, "results");
    gtk_stack_add_named(GTK_STACK(stack), none, "none");
    g_object_set_data(G_OBJECT(stack), kResults, list);

    g_signal_connect(entry, "changed", G_CALLBACK(ShowResults), stack);
    g_signal_connect(entry, "activate", G_CALLBACK(+[](GtkSearchEntry*, GtkListBox* list) {
        if (auto* first = gtk_list_box_get_row_at_index(list, 0))
            g_signal_emit_by_name(list, "row-activated", first);
    }), list);
    g_signal_connect(entry, "stop-search", G_CALLBACK(+[](GtkSearchEntry*, AdwPreferencesDialog* dialog) {
        adw_preferences_dialog_pop_subpage(dialog);
    }), dialog);
    auto* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, GtkListBox* list) -> gboolean {
        auto* first = gtk_list_box_get_row_at_index(list, 0);
        return (key == GDK_KEY_Down || key == GDK_KEY_KP_Down) && first && gtk_widget_get_mapped(GTK_WIDGET(first)) && gtk_widget_grab_focus(GTK_WIDGET(first));
    }), list);
    gtk_widget_add_controller(entry, keys);

    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), stack);
    auto* page = adw_navigation_page_new(view, "Search");
    g_object_set_data(G_OBJECT(dialog), "summit-search", entry);
    g_signal_connect(page, "hiding", G_CALLBACK(+[](AdwNavigationPage*, gpointer dialog) {
        g_object_set_data(G_OBJECT(dialog), "summit-search", nullptr);
    }), dialog);
    g_signal_connect(page, "showing", G_CALLBACK(+[](AdwNavigationPage*, gpointer entry) {
        gtk_widget_grab_focus(GTK_WIDGET(entry));
        gtk_editable_set_position(GTK_EDITABLE(entry), -1);
    }), entry);
    adw_preferences_dialog_push_subpage(dialog, page);
    gtk_editable_set_text(GTK_EDITABLE(entry), typed.c_str());
    gtk_widget_grab_focus(entry);
    gtk_editable_set_position(GTK_EDITABLE(entry), -1);
}

} // namespace

void ShowSetting(AdwPreferencesDialog* dialog, const std::string& id)
{
    const auto* setting = settings::Find(id);
    if (!setting)
        return;
    // A dialog that was just made has no layout to scroll in: once it is on
    // the screen with its page.
    g_timeout_add_full(G_PRIORITY_DEFAULT, 100, [](gpointer data) -> gboolean {
        auto* goal = static_cast<Goal*>(data);
        auto* page = adw_preferences_dialog_get_visible_page(goal->dialog);
        if (!gtk_widget_get_parent(GTK_WIDGET(goal->dialog)))
            return G_SOURCE_REMOVE;
        if (!page || !gtk_widget_get_mapped(GTK_WIDGET(page)) || gtk_widget_get_height(GTK_WIDGET(page)) <= 0)
            return G_SOURCE_CONTINUE;
        GoTo(goal->dialog, *goal->setting);
        return G_SOURCE_REMOVE;
    }, new Goal { ADW_PREFERENCES_DIALOG(g_object_ref(dialog)), setting }, [](gpointer data) {
        auto* goal = static_cast<Goal*>(data);
        g_object_unref(goal->dialog);
        delete goal;
    });
}

void AddPreferencesSearch(AdwPreferencesDialog* dialog)
{
    // The dialog's own search only knows titles: this one takes its place,
    // with the same button and keys.
    // The dialog takes its child in only when it shows, so not from the dialog.
    if (auto* header = FindType(adw_dialog_get_child(ADW_DIALOG(dialog)), ADW_TYPE_HEADER_BAR)) {
        auto* button = gtk_button_new_from_icon_name("system-search-symbolic");
        gtk_widget_set_tooltip_text(button, "Search settings (Ctrl+F)");
        gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, "Search settings", -1);
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton*, AdwPreferencesDialog* dialog) { OpenSearch(dialog, {}); }), dialog);
        adw_header_bar_pack_start(ADW_HEADER_BAR(header), button);
    }
    // Simply typing, where no field takes it. Ctrl+F is the window's key and
    // comes through SearchInPreferences.
    auto* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, AdwPreferencesDialog* dialog) -> gboolean {
        const auto held = state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK);
        const auto letter = gdk_keyval_to_unicode(key);
        if (held || !letter || !g_unichar_isgraph(letter) || g_object_get_data(G_OBJECT(dialog), "summit-search"))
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
    if (!dialog || !ADW_IS_PREFERENCES_DIALOG(dialog))
        return false;
    OpenSearch(ADW_PREFERENCES_DIALOG(dialog), {});
    return true;
}

} // namespace summit::gnome
