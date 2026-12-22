// Summit for GNOME: Preferences' rows for starting (#728), the questions
// before closing (#729), the defaults for every site (#730) and Memory
// Saver (#735).
#include "Preferences.h"

#include "common/Browser.h"
#include "common/DefaultBrowser.h"
#include "core/MemorySaver.h"

#include <vector>

using summit::desktop::Browser;
using summit::desktop::StartChoice;

namespace summit::gnome {

namespace {

GtkWidget* Choice(const char* title, const char* subtitle, const std::vector<const char*>& labels, guint selected, void (*set)(guint))
{
    auto* names = gtk_string_list_new(nullptr);
    for (const char* label : labels)
        gtk_string_list_append(names, label);
    auto* row = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    if (subtitle)
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
    g_object_unref(names);
    adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
    g_signal_connect(row, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer set) {
        reinterpret_cast<void (*)(guint)>(set)(adw_combo_row_get_selected(row));
    }), reinterpret_cast<gpointer>(set));
    return row;
}

GtkWidget* Toggle(const char* title, const char* subtitle, bool on, void (*set)(bool))
{
    auto* row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    if (subtitle)
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    adw_switch_row_set_active(ADW_SWITCH_ROW(row), on);
    g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer set) {
        reinterpret_cast<void (*)(bool)>(set)(adw_switch_row_get_active(row));
        Browser::shared().saveSoon();
    }), reinterpret_cast<gpointer>(set));
    return row;
}

void FillMutedSites(AdwPreferencesGroup* group)
{
    auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
    for (auto* row : *rows)
        adw_preferences_group_remove(group, row);
    rows->clear();
    const auto& sites = Browser::shared().profile().mutedSites;
    if (sites.empty()) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "No site is muted");
        adw_preferences_group_add(group, row);
        rows->push_back(row);
    }
    for (const auto& site : sites) {
        auto* row = adw_action_row_new();
        // Titles are markup.
        g_autofree char* title = g_markup_escape_text(site.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(remove, "Unmute");
        gtk_accessible_update_property(GTK_ACCESSIBLE(remove), GTK_ACCESSIBLE_PROPERTY_LABEL, ("Unmute " + site).c_str(), -1);
        gtk_widget_add_css_class(remove, "flat");
        g_object_set_data_full(G_OBJECT(remove), "summit-site", g_strdup(site.c_str()), g_free);
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
            Browser::shared().setSiteMuted(std::string("https://") + static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-site")), false);
            // Later: the button is inside the row that goes.
            g_idle_add_once([](gpointer group) {
                FillMutedSites(ADW_PREFERENCES_GROUP(group));
                g_object_unref(group);
            }, g_object_ref(group));
        }), group);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        adw_preferences_group_add(group, row);
        rows->push_back(row);
    }
}

} // namespace

void AddStartRows(AdwPreferencesGroup* group)
{
    auto& browser = Browser::shared();
    adw_preferences_group_add(group, Choice("When Summit starts", nullptr,
        { "Reopen windows and tabs from last time", "Reopen them, but load no tab until it is selected", "Open one new window" },
        static_cast<guint>(browser.startChoice()), [](guint index) {
            if (index <= static_cast<guint>(StartChoice::Fresh))
                Browser::shared().setStartChoice(static_cast<StartChoice>(index));
        }));

    auto* pages = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(pages), "Pages to open at every start (between spaces)");
    gtk_editable_set_text(GTK_EDITABLE(pages), browser.startPagesText().c_str());
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(pages), TRUE);
    g_signal_connect(pages, "apply", G_CALLBACK(+[](AdwEntryRow* row, gpointer) {
        auto& browser = Browser::shared();
        if (browser.setStartPages(gtk_editable_get_text(GTK_EDITABLE(row)))) {
            gtk_widget_remove_css_class(GTK_WIDGET(row), "error");
            gtk_editable_set_text(GTK_EDITABLE(row), browser.startPagesText().c_str());
        } else
            gtk_widget_add_css_class(GTK_WIDGET(row), "error");
    }), nullptr);
    g_signal_connect(pages, "changed", G_CALLBACK(+[](GtkWidget* row, gpointer) { gtk_widget_remove_css_class(row, "error"); }), nullptr);
    adw_preferences_group_add(group, pages);

    auto* login = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(login), "Open Summit at login");
    adw_switch_row_set_active(ADW_SWITCH_ROW(login), summit::desktop::OpensAtLogin());
    g_signal_connect(login, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        const bool on = adw_switch_row_get_active(row);
        if (on == summit::desktop::OpensAtLogin())
            return;
        const auto error = summit::desktop::SetOpenAtLogin(on);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), error.c_str());
        if (!error.empty())
            adw_switch_row_set_active(row, summit::desktop::OpensAtLogin());
    }), nullptr);
    adw_preferences_group_add(group, login);
}

void AddClosingGroup(AdwPreferencesPage* page)
{
    const auto& ask = Browser::shared().profile().closeWarnings;
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Ask Before");
    for (auto* row : { Toggle("Closing a window with several tabs", nullptr, ask.window, [](bool on) { Browser::shared().profile().closeWarnings.window = on; }),
             Toggle("Closing a tab group", nullptr, ask.group, [](bool on) { Browser::shared().profile().closeWarnings.group = on; }),
             Toggle("Quitting while files download", nullptr, ask.downloads, [](bool on) { Browser::shared().profile().closeWarnings.downloads = on; }) })
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

void AddSiteDefaultsGroups(AdwPreferencesPage* page)
{
    const auto& profile = Browser::shared().profile();
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "All sites");
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), Toggle("Block requests to send notifications",
        "Sites you allowed keep sending them", profile.blockNotificationRequests,
        [](bool on) { Browser::shared().profile().blockNotificationRequests = on; }));
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), Choice("Media that play by themselves", nullptr,
        { "Allow", "Only without sound", "Block" }, profile.autoplay == "allow" ? 0 : profile.autoplay == "block" ? 2 : 1, [](guint index) {
            static const char* values[] = { "allow", "block-audio", "block" };
            Browser::shared().profile().autoplay = values[std::min<guint>(index, 2)];
            Browser::shared().saveSoon();
        }));
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));

    auto* muted = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(muted), "Muted sites");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(muted), "Mute Site in a tab's menu turns a site's sound off in every tab.");
    g_object_set_data_full(G_OBJECT(muted), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    FillMutedSites(ADW_PREFERENCES_GROUP(muted));
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(muted));
}

void AddMemorySaverRow(AdwPreferencesGroup* group)
{
    using summit::memory::Mode;
    static constexpr Mode modes[] = { Mode::Off, Mode::Moderate, Mode::Balanced, Mode::Maximum };
    std::vector<const char*> labels;
    guint selected = 0;
    for (guint i = 0; i < std::size(modes); ++i) {
        labels.push_back(summit::memory::ModeLabel(modes[i]));
        if (modes[i] == summit::memory::ParseMode(Browser::shared().profile().memorySaver))
            selected = i;
    }
    adw_preferences_group_add(group, Choice("Memory Saver",
        "Keeps as many tabs loaded as the computer's memory allows, and unloads the heaviest unused ones first.", labels, selected, [](guint index) {
            if (index >= std::size(modes))
                return;
            Browser::shared().profile().memorySaver = summit::memory::ModeName(modes[index]);
            Browser::shared().memorySettingsChanged();
        }));
}

} // namespace summit::gnome
