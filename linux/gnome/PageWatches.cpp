// Summit for GNOME: "Notify Me When This Page Changes…" (#1376) and the watched
// pages in Preferences. common/PageWatches.h does the work.
#include "BrowserWindow.h"
#include "Preferences.h"
#include "common/Browser.h"
#include "common/PageWatches.h"

#include <memory>
#include <string>
#include <vector>

namespace watches = summit::pagewatch;
using summit::desktop::Browser;
using summit::desktop::PageWatches;
using summit::desktop::Tab;

namespace summit::gnome {

namespace {

struct Ask {
    uint64_t window, tab;
    std::string key; // of the watch there is
    AdwAlertDialog* dialog;
    GtkWidget *hours, *kind, *words;

    // For a change there is nothing to type.
    void update()
    {
        const auto chosen = static_cast<watches::Kind>(adw_combo_row_get_selected(ADW_COMBO_ROW(kind)));
        const bool text = chosen == watches::Kind::Appears || chosen == watches::Kind::Disappears, price = chosen == watches::Kind::Below;
        gtk_widget_set_visible(words, text || price);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(words), price ? "Amount" : "Text");
        adw_alert_dialog_set_response_enabled(dialog, "watch", condition().has_value());
    }
    std::optional<watches::Condition> condition() const
    {
        watches::Condition condition { static_cast<watches::Kind>(adw_combo_row_get_selected(ADW_COMBO_ROW(kind))) };
        const std::string typed = gtk_editable_get_text(GTK_EDITABLE(words));
        if (condition.kind == watches::Kind::Below) {
            const auto amount = watches::ParseAmount(typed);
            if (!amount || *amount <= 0)
                return std::nullopt;
            condition.amount = *amount;
        } else if (condition.kind != watches::Kind::Change) {
            if (typed.find_first_not_of(" \t") == std::string::npos)
                return std::nullopt;
            condition.words = typed;
        }
        return condition;
    }
};

GtkWidget* Choice(const char* title, const std::vector<std::string>& names, guint selected)
{
    auto* row = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    auto* list = gtk_string_list_new(nullptr);
    for (const auto& name : names)
        gtk_string_list_append(list, name.c_str());
    adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(list));
    g_object_unref(list);
    adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
    return row;
}

} // namespace

void BrowserWindow::askPageWatch(Tab& tab)
{
    const auto watch = Browser::shared().pageWatches().watched(tab);
    auto* dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new("Notify Me When This Page Changes",
        "Summit loads the page out of sight while it runs, signed in as this tab is, and compares it. Only fingerprints of its text are kept, on this computer."));
    adw_alert_dialog_add_responses(dialog, "cancel", "_Cancel", nullptr);
    if (watch)
        adw_alert_dialog_add_responses(dialog, "stop", "_Stop", nullptr);
    adw_alert_dialog_add_responses(dialog, "watch", watch ? "_Change" : "_Notify Me", nullptr);
    adw_alert_dialog_set_response_appearance(dialog, "watch", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(dialog, "watch");
    adw_alert_dialog_set_close_response(dialog, "cancel");
    auto* ask = new Ask { fModel->id(), tab.id(), watch ? watch->key : std::string(), dialog, nullptr, nullptr, nullptr };
    std::vector<std::string> hours;
    guint often = 2;
    for (guint i = 0; i < std::size(watches::kHours); ++i) {
        hours.push_back(watches::HoursLabel(watches::kHours[i]));
        if (watch && watch->hours == watches::kHours[i])
            often = i;
    }
    ask->hours = Choice("Look", hours, often);
    ask->kind = Choice("Tell me of", { "Any change", "A text that appears", "A text that disappears", "A price below" },
        watch ? static_cast<guint>(watch->condition.kind) : 0);
    ask->words = adw_entry_row_new();
    adw_entry_row_set_activates_default(ADW_ENTRY_ROW(ask->words), TRUE);
    if (watch)
        gtk_editable_set_text(GTK_EDITABLE(ask->words), watch->condition.kind == watches::Kind::Below
            ? std::to_string(watch->condition.amount).substr(0, std::to_string(watch->condition.amount).find('.') + 3).c_str() : watch->condition.words.c_str());
    auto* group = adw_preferences_group_new();
    for (auto* row : { ask->hours, ask->kind, ask->words })
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
    adw_alert_dialog_set_extra_child(dialog, group);
    g_signal_connect_swapped(ask->kind, "notify::selected", G_CALLBACK(+[](Ask* ask) { ask->update(); }), ask);
    g_signal_connect_swapped(ask->words, "changed", G_CALLBACK(+[](Ask* ask) { ask->update(); }), ask);
    ask->update();
    g_object_set_data_full(G_OBJECT(dialog), "summit-ask", ask, [](gpointer data) { delete static_cast<Ask*>(data); });
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, Ask* ask) {
        auto& browser = Browser::shared();
        if (!g_strcmp0(response, "stop"))
            browser.pageWatches().stop(ask->key);
        if (g_strcmp0(response, "watch"))
            return;
        auto* window = BrowserWindow::fromWindowId(ask->window);
        Tab* tab = window ? window->window().find(ask->tab) : nullptr;
        const auto condition = ask->condition();
        const guint often = std::min<guint>(adw_combo_row_get_selected(ADW_COMBO_ROW(ask->hours)), std::size(watches::kHours) - 1);
        if (tab && condition)
            browser.pageWatches().start(*tab, watches::kHours[often], *condition);
    }), ask);
    adw_dialog_present(ADW_DIALOG(dialog), fWindow);
}

void FillWatchedPages(AdwPreferencesGroup* group)
{
    auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
    for (auto* row : std::exchange(*rows, {}))
        adw_preferences_group_remove(group, row);
    const auto add = [&](GtkWidget* row) {
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        adw_preferences_group_add(group, row);
        rows->push_back(row);
    };
    const auto list = Browser::shared().pageWatches().list();
    if (list.empty()) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "None");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "Right-click a page and choose Notify Me When This Page Changes.");
        add(row);
    }
    for (const auto& watch : list) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), PageWatches::title(watch).c_str());
        adw_action_row_set_title_lines(ADW_ACTION_ROW(row), 1);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), PageWatches::detail(watch).c_str());
        gtk_widget_set_tooltip_text(row, PageWatches::title(watch).c_str());
        auto* stop = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_set_valign(stop, GTK_ALIGN_CENTER);
        gtk_widget_add_css_class(stop, "flat");
        gtk_widget_set_tooltip_text(stop, "Stop");
        gtk_accessible_update_property(GTK_ACCESSIBLE(stop), GTK_ACCESSIBLE_PROPERTY_LABEL, ("Stop " + PageWatches::title(watch)).c_str(), -1);
        g_signal_connect_data(stop, "clicked", G_CALLBACK(+[](GtkButton*, std::string* key) {
            // Not inside the button's own signal: its row goes.
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<std::string> key(static_cast<std::string*>(data));
                Browser::shared().pageWatches().stop(*key);
            }, new std::string(*key));
        }), new std::string(watch.key), [](gpointer data, GClosure*) { delete static_cast<std::string*>(data); }, GConnectFlags(0));
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), stop);
        add(row);
    }
}

void AddWatchedPagesGroup(AdwPreferencesPage* page)
{
    auto* group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(group, "Pages you hear about when they change");
    adw_preferences_group_set_description(group, "Loaded out of sight while Summit runs, not on a metered connection or while Energy Saver saves.");
    g_object_set_data_full(G_OBJECT(group), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) { delete static_cast<std::vector<GtkWidget*>*>(data); });
    auto* alive = new std::shared_ptr<bool>(std::make_shared<bool>(true));
    g_object_set_data_full(G_OBJECT(group), "summit-alive", alive, [](gpointer data) { delete static_cast<std::shared_ptr<bool>*>(data); });
    Browser::shared().pageWatches().onChange(*alive, [group] { FillWatchedPages(group); });
    g_signal_connect(group, "map", G_CALLBACK(+[](AdwPreferencesGroup* group, gpointer) { FillWatchedPages(group); }), nullptr);
    FillWatchedPages(group);
    adw_preferences_page_add(page, group);
}

} // namespace summit::gnome
