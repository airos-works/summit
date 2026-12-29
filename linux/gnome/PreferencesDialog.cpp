// Summit for GNOME: the Preferences dialog. Its pages are listed in a sidebar,
// as GNOME Settings' are: there are more than a view switcher has room for.
// In a narrow window the sidebar and the page take turns.
#include "Preferences.h"

#include <vector>

namespace summit::gnome {
namespace {

constexpr auto kDialog = "summit-preferences";

struct Pages {
    AdwNavigationSplitView* split;
    AdwNavigationPage* content; // the split view's, named after the page shown
    AdwNavigationView* views; // the page shown, and those opened from it
    AdwNavigationPage* first;
    GtkStack* stack;
    GtkListBox* list;
};

Pages* PagesOf(AdwDialog* dialog)
{
    return dialog ? static_cast<Pages*>(g_object_get_data(G_OBJECT(dialog), kDialog)) : nullptr;
}

void Show(Pages& pages, GtkListBoxRow* row)
{
    auto* page = row ? static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(row), kDialog)) : nullptr;
    if (!page)
        return;
    adw_navigation_view_pop_to_page(pages.views, pages.first);
    gtk_stack_set_visible_child(pages.stack, page);
    const char* title = adw_preferences_page_get_title(ADW_PREFERENCES_PAGE(page));
    adw_navigation_page_set_title(pages.first, title);
    adw_navigation_page_set_title(pages.content, title);
}

} // namespace

void ClosePreferencesDialog(GtkWindow* window)
{
    auto* dialog = ADW_IS_APPLICATION_WINDOW(window) ? adw_application_window_get_visible_dialog(ADW_APPLICATION_WINDOW(window)) : nullptr;
    if (PagesOf(dialog))
        adw_dialog_force_close(dialog);
}

AdwDialog* NewPreferencesDialog()
{
    auto* dialog = adw_dialog_new();
    adw_dialog_set_title(dialog, "Preferences");
    adw_dialog_set_content_width(dialog, 860);
    adw_dialog_set_content_height(dialog, 640);
    // What a breakpoint needs to be told.
    gtk_widget_set_size_request(GTK_WIDGET(dialog), 320, 240);

    auto* list = gtk_list_box_new();
    gtk_widget_add_css_class(list, "navigation-sidebar");
    gtk_accessible_update_property(GTK_ACCESSIBLE(list), GTK_ACCESSIBLE_PROPERTY_LABEL, "Pages", -1);
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), list);
    auto* side = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(side), adw_header_bar_new());
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(side), scroller);

    auto* stack = gtk_stack_new();
    gtk_stack_set_hhomogeneous(GTK_STACK(stack), FALSE);
    gtk_stack_set_vhomogeneous(GTK_STACK(stack), FALSE);
    auto* shown = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(shown), adw_header_bar_new());
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(shown), stack);
    auto* first = adw_navigation_page_new(shown, "Preferences");
    auto* views = adw_navigation_view_new();
    adw_navigation_view_add(ADW_NAVIGATION_VIEW(views), first);

    auto* split = adw_navigation_split_view_new();
    auto* content = adw_navigation_page_new(views, "Preferences");
    adw_navigation_split_view_set_sidebar(ADW_NAVIGATION_SPLIT_VIEW(split), adw_navigation_page_new(side, "Preferences"));
    adw_navigation_split_view_set_content(ADW_NAVIGATION_SPLIT_VIEW(split), content);
    adw_dialog_set_child(dialog, split);
    auto* narrow = adw_breakpoint_new(adw_breakpoint_condition_parse("max-width: 640sp"));
    adw_breakpoint_add_setters(narrow, G_OBJECT(split), "collapsed", TRUE, nullptr);
    adw_dialog_add_breakpoint(dialog, narrow);

    auto* pages = new Pages { ADW_NAVIGATION_SPLIT_VIEW(split), content, ADW_NAVIGATION_VIEW(views), first, GTK_STACK(stack), GTK_LIST_BOX(list) };
    g_object_set_data_full(G_OBJECT(dialog), kDialog, pages, [](gpointer data) { delete static_cast<Pages*>(data); });
    // Not once the dialog is being taken apart.
    g_signal_connect_object(list, "row-selected", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, AdwDialog* dialog) {
        if (auto* pages = PagesOf(dialog))
            Show(*pages, row);
    }), dialog, G_CONNECT_DEFAULT);
    g_signal_connect_object(list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow*, AdwDialog* dialog) {
        if (auto* pages = PagesOf(dialog))
            adw_navigation_split_view_set_show_content(pages->split, TRUE);
    }), dialog, G_CONNECT_DEFAULT);
    return dialog;
}

GtkWidget* PreferencesSidebar(AdwDialog* dialog)
{
    return adw_navigation_page_get_child(adw_navigation_split_view_get_sidebar(PagesOf(dialog)->split));
}

void AddPreferencesPage(AdwDialog* dialog, AdwPreferencesPage* page)
{
    auto& pages = *PagesOf(dialog);
    const char* title = adw_preferences_page_get_title(page);
    auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_append(GTK_BOX(line), gtk_image_new_from_icon_name(adw_preferences_page_get_icon_name(page)));
    auto* label = gtk_label_new(title);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(line), label);
    auto* row = gtk_list_box_row_new();
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), line);
    gtk_accessible_update_property(GTK_ACCESSIBLE(row), GTK_ACCESSIBLE_PROPERTY_LABEL, title, -1);
    g_object_set_data(G_OBJECT(row), kDialog, page);
    gtk_stack_add_child(pages.stack, GTK_WIDGET(page));
    // The first one shows until another is chosen.
    gtk_list_box_append(pages.list, row);
    if (!gtk_list_box_get_selected_row(pages.list))
        gtk_list_box_select_row(pages.list, GTK_LIST_BOX_ROW(row));
}

bool ShowPreferencesPage(AdwDialog* dialog, const std::string& name)
{
    auto& pages = *PagesOf(dialog);
    for (int i = 0; auto* row = gtk_list_box_get_row_at_index(pages.list, i); ++i) {
        const char* id = adw_preferences_page_get_name(ADW_PREFERENCES_PAGE(g_object_get_data(G_OBJECT(row), kDialog)));
        if (name != (id ? id : ""))
            continue;
        gtk_list_box_select_row(pages.list, row);
        Show(pages, row);
        adw_navigation_split_view_set_show_content(pages.split, TRUE);
        return true;
    }
    return false;
}

GtkWidget* ShownPreferencesPage(AdwDialog* dialog)
{
    auto* pages = PagesOf(dialog);
    return pages ? gtk_stack_get_visible_child(pages->stack) : nullptr;
}

void ShowPreferencesSidebar(AdwDialog* dialog)
{
    adw_navigation_split_view_set_show_content(PagesOf(dialog)->split, FALSE);
}

void PushPreferences(GtkWidget* from, AdwNavigationPage* page)
{
    if (auto* views = gtk_widget_get_ancestor(from, ADW_TYPE_NAVIGATION_VIEW))
        adw_navigation_view_push(ADW_NAVIGATION_VIEW(views), page);
}

} // namespace summit::gnome
