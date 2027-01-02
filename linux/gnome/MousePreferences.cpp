// Summit for GNOME: Preferences › Browsing › Mouse: gestures drawn with the
// right button and what the extra buttons do (#717, core's MouseGestures.h).
#include "BrowserWindow.h"
#include "Preferences.h"

#include "common/Browser.h"
#include "core/Commands.h"
#include "core/MouseGestures.h"
#include "core/Shortcuts.h"

#include <functional>
#include <string>
#include <vector>

using summit::desktop::Browser;
namespace mouse = summit::mouse;

namespace summit::gnome {

namespace {

// Those that do something here.
std::vector<const summit::commands::Command*> Commands()
{
    auto commands = summit::shortcuts::Editable();
    std::erase_if(commands, [](const auto* command) { return CommandAction(command->id).empty(); });
    return commands;
}

// The commands there are, "Nothing" first; shared by the rows of a page.
GtkStringList* CommandNames(const std::vector<const summit::commands::Command*>& commands)
{
    auto* names = gtk_string_list_new(nullptr);
    gtk_string_list_append(names, "Nothing");
    for (const auto* command : commands)
        gtk_string_list_append(names, std::string(command->label).c_str());
    return names;
}

GtkWidget* CommandRow(const std::string& title, GtkStringList* names, const std::string& now, std::function<void(const std::string&)> set)
{
    static const auto commands = Commands();
    auto* row = adw_combo_row_new();
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title.c_str());
    adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
    // Typing finds the command in the list.
    adw_combo_row_set_expression(ADW_COMBO_ROW(row), gtk_property_expression_new(GTK_TYPE_STRING_OBJECT, nullptr, "string"));
    adw_combo_row_set_enable_search(ADW_COMBO_ROW(row), TRUE);
#if ADW_CHECK_VERSION(1, 6, 0)
    adw_combo_row_set_search_match_mode(ADW_COMBO_ROW(row), GTK_STRING_FILTER_MATCH_MODE_SUBSTRING);
#endif
    for (size_t i = 0; i < commands.size(); ++i)
        if (commands[i]->id == now)
            adw_combo_row_set_selected(ADW_COMBO_ROW(row), guint(i + 1));
    g_signal_connect_data(row, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer data) {
        const guint at = adw_combo_row_get_selected(row);
        if (at > commands.size())
            return;
        (*static_cast<std::function<void(const std::string&)>*>(data))(at ? std::string(commands[at - 1]->id) : std::string());
        Browser::shared().saveSoon();
    }), new std::function<void(const std::string&)>(std::move(set)), [](gpointer data, GClosure*) {
        delete static_cast<std::function<void(const std::string&)>*>(data);
    }, G_CONNECT_DEFAULT);
    return row;
}

AdwNavigationPage* MousePage()
{
    const auto& settings = Browser::shared().profile().mouse;
    auto* page = adw_preferences_page_new();
    auto* names = CommandNames(Commands());
    auto* gestures = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(gestures), "Gestures");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(gestures), "Hold the right mouse button over a page and draw.");
    for (const auto& strokes : mouse::AllStrokes())
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(gestures),
            CommandRow(mouse::StrokeArrows(strokes) + "  " + mouse::StrokeWords(strokes), names, mouse::CommandForStrokes(settings, strokes),
                [strokes](const std::string& id) { mouse::SetStrokes(Browser::shared().profile().mouse, strokes, id); }));
    auto* buttons = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(buttons), "Extra Buttons");
    for (int button = 4; button <= mouse::kLastButton; ++button)
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(buttons),
            CommandRow("Button " + std::to_string(button) + (button == 4 ? " (back)" : button == 5 ? " (forward)" : ""), names,
                mouse::CommandForButton(settings, button),
                [button](const std::string& id) { mouse::SetButton(Browser::shared().profile().mouse, button, id); }));
    g_object_unref(names);
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(gestures));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(buttons));
    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), page);
    return adw_navigation_page_new(view, "Gestures and Buttons");
}

} // namespace

void AddMouseGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Mouse");
    auto* gestures = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(gestures), "Mouse gestures");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(gestures), "Drawn with the right button held: left goes back, right forward, up and down scroll");
    adw_switch_row_set_active(ADW_SWITCH_ROW(gestures), Browser::shared().profile().mouse.gestures);
    g_signal_connect(gestures, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mouse.gestures = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), gestures);
    auto* swipe = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(swipe), "Swipe with two fingers to go back or forward");
    adw_switch_row_set_active(ADW_SWITCH_ROW(swipe), Browser::shared().profile().mouse.historySwipe);
    g_signal_connect(swipe, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mouse.historySwipe = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), swipe);
    auto* zoom = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(zoom), "Zoom with Ctrl and the wheel");
    adw_switch_row_set_active(ADW_SWITCH_ROW(zoom), Browser::shared().profile().mouse.wheelZoom);
    g_signal_connect(zoom, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mouse.wheelZoom = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), zoom);
    // The engine's own (#718); without it the switch could do nothing.
    auto* scroll = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(scroll), "Scroll by pressing the middle button on a page");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(scroll), "Follows the pointer until the next click. Links still open in a new tab, and in a text field the button pastes selected text");
    adw_switch_row_set_active(ADW_SWITCH_ROW(scroll), Browser::shared().autoscrolls());
    gtk_widget_set_sensitive(scroll, Browser::canAutoscroll());
    g_signal_connect(scroll, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mouse.autoscroll = adw_switch_row_get_active(row) ? "on" : "off";
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), scroll);
    auto* more = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(more), "Gestures and buttons");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(more), "What each gesture and extra mouse button does");
    adw_action_row_add_suffix(ADW_ACTION_ROW(more), gtk_image_new_from_icon_name("go-next-symbolic"));
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(more), TRUE);
    g_signal_connect(more, "activated", G_CALLBACK(+[](GtkWidget* row, gpointer) {
        PushPreferences(row, MousePage());
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), more);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

} // namespace summit::gnome
