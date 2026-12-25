// Summit for GNOME: Preferences' rows for starting (#728), the questions
// before closing (#729), the defaults for every site (#730) and Memory
// Saver (#735).
#include "Preferences.h"
#include "EntryProblem.h"

#include "common/Browser.h"
#include "common/DefaultBrowser.h"
#include "core/EntryProblems.h"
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
        if (!Refuse(row, browser.setStartPages(gtk_editable_get_text(GTK_EDITABLE(row))) ? "" : summit::desktop::kStartPagesProblem))
            gtk_editable_set_text(GTK_EDITABLE(row), browser.startPagesText().c_str());
    }), nullptr);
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

namespace {

void ShowDownloadFolder(GtkWidget* row, const std::string& problem = { })
{
    auto& browser = Browser::shared();
    const auto& chosen = browser.profile().downloadFolder;
    std::string text = problem;
    if (text.empty()) {
        text = chosen.empty() ? browser.usualDownloadDirectory() : chosen;
        if (!chosen.empty()) {
            if (const auto now = summit::downloads::FolderProblem(chosen); !now.empty())
                text += " (" + now + "; files go to " + browser.usualDownloadDirectory() + ")";
        }
    }
    g_autofree char* shown = g_markup_escape_text(text.c_str(), -1);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), shown);
    gtk_widget_set_visible(GTK_WIDGET(g_object_get_data(G_OBJECT(row), "summit-usual")), !chosen.empty());
}

} // namespace

void AddDownloadsGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Downloads");
    auto* row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Folder for downloads");
    adw_action_row_set_subtitle_selectable(ADW_ACTION_ROW(row), TRUE);
    auto* usual = gtk_button_new_with_label("Use Downloads");
    auto* choose = gtk_button_new_with_label("Choose…");
    for (auto* button : { usual, choose }) {
        gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), button);
    }
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), choose);
    gtk_accessible_update_property(GTK_ACCESSIBLE(choose), GTK_ACCESSIBLE_PROPERTY_LABEL, "Choose a folder for downloads", -1);
    gtk_accessible_update_property(GTK_ACCESSIBLE(usual), GTK_ACCESSIBLE_PROPERTY_LABEL, "Use the Downloads folder again", -1);
    g_object_set_data(G_OBJECT(row), "summit-usual", usual);
    g_signal_connect(usual, "clicked", G_CALLBACK(+[](GtkButton*, GtkWidget* row) {
        Browser::shared().setDownloadFolder({ });
        ShowDownloadFolder(row);
    }), row);
    g_signal_connect(choose, "clicked", G_CALLBACK(+[](GtkButton* button, GtkWidget* row) {
        g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
        gtk_file_dialog_set_title(dialog, "Folder for Downloads");
        gtk_file_dialog_set_accept_label(dialog, "Choose");
        g_autoptr(GFile) now = g_file_new_for_path(Browser::shared().downloadDirectory().c_str());
        gtk_file_dialog_set_initial_folder(dialog, now);
        auto* root = gtk_widget_get_root(GTK_WIDGET(button));
        // The row is kept until the answer: Preferences may close before.
        gtk_file_dialog_select_folder(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr, nullptr, +[](GObject* source, GAsyncResult* result, gpointer data) {
            auto* row = GTK_WIDGET(data);
            g_autoptr(GFile) file = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source), result, nullptr);
            g_autofree char* path = file ? g_file_get_path(file) : nullptr;
            if (path)
                ShowDownloadFolder(row, Browser::shared().setDownloadFolder(path));
            else if (file)
                ShowDownloadFolder(row, "Files can only be saved in a folder of this computer.");
            g_object_unref(row);
        }, g_object_ref(row));
    }), row);
    ShowDownloadFolder(row);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), Toggle("Ask where to save each file", nullptr,
        Browser::shared().profile().askDownloadPlace, [](bool on) { Browser::shared().profile().askDownloadPlace = on; }));
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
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
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "All Sites");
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
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(muted), "Muted Sites");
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
