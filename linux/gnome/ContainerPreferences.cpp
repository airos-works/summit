// Summit for GNOME: Preferences › Containers (#634, #635), as air/OS's
// (src/ui/ContainerPreferences.cpp): the container new tabs open in; the
// containers, temporary ones marked; each one's name, colour (Firefox's
// nine) and icon (Firefox's 13), the sites that always open in it, its
// website data (with Clear) and Delete. The changes go through the engine
// (Browser::createContainer and the rest, common/Containers.cpp).
#include "Preferences.h"

#include "Announce.h"
#include "ConfirmLoss.h"
#include "EntryProblem.h"
#include "common/Browser.h"
#include "core/EntryProblems.h"
#include "core/ContainerRules.h"
#include "core/LogText.h"
#include "core/Profile.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

using summit::desktop::Browser;

namespace summit::gnome {

namespace {

constexpr const char* kColors[] = { "blue", "turquoise", "green", "yellow", "orange", "red", "pink", "purple", "toolbar" };
constexpr const char* kColorLabels[] = { "Blue", "Turquoise", "Green", "Yellow", "Orange", "Red", "Pink", "Purple", "Gray", nullptr };
constexpr const char* kIcons[] = { "fingerprint", "briefcase", "dollar", "cart", "circle", "gift", "vacation", "food", "fruit",
    "pet", "tree", "chill", "fence" };
constexpr const char* kIconLabels[] = { "Fingerprint", "Briefcase", "Dollar", "Cart", "Circle", "Gift", "Vacation", "Food", "Fruit",
    "Pet", "Tree", "Chill", "Fence", nullptr };

template<size_t N> guint IndexOf(const char* const (&list)[N], const std::string& value, guint fallback)
{
    for (size_t i = 0; i < N; ++i)
        if (value == list[i])
            return static_cast<guint>(i);
    return fallback;
}

std::string SizeText(uint64_t bytes)
{
    char text[32];
    if (bytes < 1024 * 1024)
        std::snprintf(text, sizeof(text), "%llu KB", static_cast<unsigned long long>((bytes + 1023) / 1024));
    else
        std::snprintf(text, sizeof(text), "%.1f MB", bytes / (1024.0 * 1024.0));
    return text;
}

// A dot of each container colour (.summit-container-dot-COLOUR).
void InstallDotStyles()
{
    static bool installed = false;
    if (std::exchange(installed, true))
        return;
    std::string css;
    for (const char* color : kColors)
        css += std::string(".summit-container-dot-") + color + " { color: " + Browser::containerColorCode(color) + "; }\n";
    auto* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css.c_str());
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

struct Page {
    GtkWidget* widget = nullptr; // the AdwPreferencesPage
    AdwPreferencesGroup* list = nullptr;
    AdwComboRow* newTabs = nullptr;
    std::vector<int64_t> newTabChoices;
    std::vector<GtkWidget*> rows;
    std::set<uint32_t> expanded;
    std::map<uint32_t, GtkWidget*> dataRows;
    std::map<uint32_t, uint64_t> sizes;
    bool sizesKnown = false;
    bool filling = false;
};

Page* PageOf(GtkWidget* widget)
{
    for (; widget; widget = gtk_widget_get_parent(widget))
        if (auto* page = static_cast<Page*>(g_object_get_data(G_OBJECT(widget), "summit-containers")))
            return page;
    return nullptr;
}

uint32_t ContainerOf(gpointer object)
{
    return GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(object), "summit-container"));
}

void Fill(Page*);
void Measure(Page*);

// Not inside the handler of a row the list is about to replace.
void FillLater(Page* page, bool measure = false)
{
    struct Call {
        GtkWidget* widget;
        bool measure;
    };
    g_idle_add_once([](gpointer data) {
        auto* call = static_cast<Call*>(data);
        if (auto* page = static_cast<Page*>(g_object_get_data(G_OBJECT(call->widget), "summit-containers"))) {
            Fill(page);
            if (call->measure)
                Measure(page);
        }
        g_object_unref(call->widget);
        delete call;
    }, new Call { GTK_WIDGET(g_object_ref(page->widget)), measure });
}

void ShowSizes(Page* page)
{
    for (const auto& [id, row] : page->dataRows) {
        auto size = page->sizes.find(id);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), !page->sizesKnown ? "Measuring…"
            : size == page->sizes.end() || !size->second ? "None" : SizeText(size->second).c_str());
    }
}

void Measure(Page* page)
{
    page->sizesKnown = false;
    ShowSizes(page);
    GtkWidget* widget = GTK_WIDGET(g_object_ref(page->widget));
    Browser::shared().containerDataSizes([widget](std::map<uint32_t, uint64_t> sizes) {
        if (auto* page = static_cast<Page*>(g_object_get_data(G_OBJECT(widget), "summit-containers"))) {
            page->sizes = std::move(sizes);
            page->sizesKnown = true;
            ShowSizes(page);
        }
        g_object_unref(widget);
    });
}

// What could not be done, over Preferences.
void Tell(GtkWidget* widget, const char* what, const std::string& why)
{
    if (why.empty() || !gtk_widget_get_root(widget))
        return;
    auto* dialog = adw_alert_dialog_new("Containers", (std::string(what) + ": " + why).c_str());
    adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "close", "_Close");
    adw_dialog_present(ADW_DIALOG(dialog), widget);
}

void Change(GtkWidget* from, const std::string& name, const std::string& color, const std::string& icon)
{
    auto* page = PageOf(from);
    if (!page || page->filling)
        return;
    std::string error;
    if (!Browser::shared().updateContainer(ContainerOf(from), name, color, icon, &error))
        Tell(page->widget, "Summit could not change the container", error);
    FillLater(page);
}

void ConfirmDelete(GtkButton* button, gpointer)
{
    const uint32_t id = ContainerOf(button);
    const auto* container = Browser::shared().findContainer(id);
    if (!container)
        return;
    ConfirmLoss(GTK_WIDGET(button), "Delete the container “" + container->name + "”?",
        Browser::shared().deleteContainerText(id), "_Delete", [button, id] {
        std::string error;
        const bool removed = Browser::shared().removeContainer(id, &error);
        if (auto* page = PageOf(GTK_WIDGET(button))) {
            if (!removed)
                Tell(page->widget, "Summit could not delete the container", error);
            FillLater(page, true);
        }
    });
}

// As it is, in place: the keyboard stays at the switch.
void ShowOwnHistory(GtkWidget* row)
{
    auto& browser = Browser::shared();
    const uint32_t id = ContainerOf(row);
    adw_switch_row_set_active(ADW_SWITCH_ROW(row), browser.hasOwnHistory(id));
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), browser.ownHistoryText(id).c_str());
    if (auto* remove = g_object_get_data(G_OBJECT(row), "summit-delete-row"))
        adw_action_row_set_subtitle(ADW_ACTION_ROW(remove), browser.deleteContainerText(id).c_str());
}

void EndOwnHistory(GtkWidget* row, bool merge)
{
    const auto error = Browser::shared().endOwnHistory(ContainerOf(row), merge);
    if (auto* page = PageOf(row))
        Tell(page->widget, "Summit could not turn off the container's history", error);
    ShowOwnHistory(row);
}

// Own History (#1318). Switching it off asks what becomes of its pages.
void OwnHistoryChanged(AdwSwitchRow* row, GParamSpec*, gpointer)
{
    auto* page = PageOf(GTK_WIDGET(row));
    const uint32_t id = ContainerOf(row);
    auto& browser = Browser::shared();
    const auto* container = browser.findContainer(id);
    const bool on = adw_switch_row_get_active(row);
    if (!page || page->filling || !container || on == browser.hasOwnHistory(id))
        return;
    if (on) {
        Tell(page->widget, "Summit could not turn on the container's history", browser.giveOwnHistory(id));
        ShowOwnHistory(GTK_WIDGET(row));
        return;
    }
    const auto text = browser.endOwnHistoryText(id);
    if (text.empty()) {
        EndOwnHistory(GTK_WIDGET(row), false);
        return;
    }
    auto* dialog = adw_alert_dialog_new(("Turn off own history for “" + container->name + "”?").c_str(), text.c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "delete", "_Delete History", "merge", "_Add to Shared History", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "delete", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "cancel");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_signal_connect_object(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, GtkWidget* row) {
        if (g_strcmp0(response, "cancel"))
            EndOwnHistory(row, !g_strcmp0(response, "merge"));
        else
            ShowOwnHistory(row); // on again
    }), row, G_CONNECT_DEFAULT);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(row));
}

void ShowNewContainer(GtkButton* button, gpointer)
{
    auto* dialog = adw_alert_dialog_new("New Container", "Its tabs keep cookies and site data of their own.");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    auto* name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(name), "Name");
    NameField(name, "Name");
    gtk_entry_set_activates_default(GTK_ENTRY(name), TRUE);
    gtk_box_append(GTK_BOX(box), name);
    auto* color = gtk_drop_down_new_from_strings(kColorLabels);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(color), 0);
    gtk_widget_set_tooltip_text(color, "Color");
    gtk_box_append(GTK_BOX(box), color);
    auto* icon = gtk_drop_down_new_from_strings(kIconLabels);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(icon), IndexOf(kIcons, "circle", 0));
    gtk_widget_set_tooltip_text(icon, "Icon");
    gtk_box_append(GTK_BOX(box), icon);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "create", "C_reate", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "create", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "create");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-name", name);
    g_object_set_data(G_OBJECT(dialog), "summit-color", color);
    g_object_set_data(G_OBJECT(dialog), "summit-icon", icon);
    g_signal_connect_object(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, GtkWidget* button) {
        if (g_strcmp0(response, "create"))
            return;
        auto& browser = Browser::shared();
        std::string name = gtk_editable_get_text(GTK_EDITABLE(g_object_get_data(G_OBJECT(dialog), "summit-name")));
        if (name.empty())
            name = "Container " + std::to_string(browser.containers().size() + 1);
        const guint color = gtk_drop_down_get_selected(GTK_DROP_DOWN(g_object_get_data(G_OBJECT(dialog), "summit-color")));
        const guint icon = gtk_drop_down_get_selected(GTK_DROP_DOWN(g_object_get_data(G_OBJECT(dialog), "summit-icon")));
        std::string error;
        const bool made = browser.createContainer(name, kColors[std::min<guint>(color, std::size(kColors) - 1)], kIcons[std::min<guint>(icon, std::size(kIcons) - 1)], &error);
        if (!made)
            g_warning("Summit: containers: could not make \"%s\": %s", log::Private(name), log::Private(error));
        if (auto* page = PageOf(button)) {
            if (!made)
                Tell(page->widget, "Summit could not make the container", error);
            FillLater(page, true);
        }
    }), button, G_CONNECT_DEFAULT);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(button));
}

GtkWidget* ContainerRow(Page* page, const Browser::Container& container)
{
    auto& browser = Browser::shared();
    const bool temporary = browser.isTemporaryContainer(container.id);
    const auto hosts = summit::ContainerRuleHosts(browser.profile().containerRules, container.id);
    auto* expander = adw_expander_row_new();
    g_autofree char* title = g_markup_escape_text(container.name.c_str(), -1);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(expander), title);
    std::string subtitle = temporary ? "Temporary: deleted with its data once its last tab closes"
        : hosts.empty() ? std::string()
        : hosts.size() == 1 ? hosts.front() + " always opens here"
        : std::to_string(hosts.size()) + " sites always open here";
    adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(expander), subtitle.c_str());
    auto* dot = gtk_label_new(temporary ? "◯" : "●");
    gtk_widget_add_css_class(dot, ("summit-container-dot-" + container.color).c_str());
    adw_expander_row_add_prefix(ADW_EXPANDER_ROW(expander), dot);
    g_object_set_data(G_OBJECT(expander), "summit-container", GUINT_TO_POINTER(container.id));
    if (page->expanded.contains(container.id))
        adw_expander_row_set_expanded(ADW_EXPANDER_ROW(expander), TRUE);
    auto tag = [&](GtkWidget* widget) {
        g_object_set_data(G_OBJECT(widget), "summit-container", GUINT_TO_POINTER(container.id));
        return widget;
    };

    auto* name = tag(adw_entry_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(name), "Name");
    gtk_editable_set_text(GTK_EDITABLE(name), container.name.c_str());
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(name), TRUE);
    g_signal_connect(name, "apply", G_CALLBACK(+[](AdwEntryRow* row, gpointer) {
        const std::string text = gtk_editable_get_text(GTK_EDITABLE(row));
        if (!text.empty())
            Change(GTK_WIDGET(row), text, { }, { });
    }), nullptr);
    adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), name);

    auto* color = tag(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(color), "Color");
    auto* colors = gtk_string_list_new(kColorLabels);
    adw_combo_row_set_model(ADW_COMBO_ROW(color), G_LIST_MODEL(colors));
    g_object_unref(colors);
    adw_combo_row_set_selected(ADW_COMBO_ROW(color), IndexOf(kColors, container.color, 0));
    g_signal_connect(color, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        Change(GTK_WIDGET(row), { }, kColors[std::min<guint>(adw_combo_row_get_selected(row), std::size(kColors) - 1)], { });
    }), nullptr);
    adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), color);

    auto* icon = tag(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(icon), "Icon");
    auto* icons = gtk_string_list_new(kIconLabels);
    adw_combo_row_set_model(ADW_COMBO_ROW(icon), G_LIST_MODEL(icons));
    g_object_unref(icons);
    adw_combo_row_set_selected(ADW_COMBO_ROW(icon), IndexOf(kIcons, container.icon, IndexOf(kIcons, "circle", 0)));
    g_signal_connect(icon, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        Change(GTK_WIDGET(row), { }, { }, kIcons[std::min<guint>(adw_combo_row_get_selected(row), std::size(kIcons) - 1)]);
    }), nullptr);
    adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), icon);

    // The sites that always open here (not in a temporary container: the
    // rule would not last).
    if (!temporary) {
        for (const auto& host : hosts) {
            auto* site = tag(adw_action_row_new());
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(site), host.c_str());
            adw_action_row_set_subtitle(ADW_ACTION_ROW(site), "Always opens here, with its subdomains");
            auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
            gtk_widget_add_css_class(remove, "flat");
            gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
            gtk_widget_set_tooltip_text(remove, "Remove");
            g_object_set_data_full(G_OBJECT(remove), "summit-host", g_strdup(host.c_str()), g_free);
            g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
                Browser::shared().setContainerRule(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-host")), 0);
                if (auto* page = PageOf(GTK_WIDGET(button)))
                    FillLater(page);
            }), nullptr);
            adw_action_row_add_suffix(ADW_ACTION_ROW(site), remove);
            adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), site);
        }
        auto* add = tag(adw_entry_row_new());
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(add), "Add a site that always opens here");
        adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(add), TRUE);
        gtk_widget_set_tooltip_text(add, "A site listed here (with its subdomains) always opens in this container, also from links in other containers.");
        g_signal_connect(add, "apply", G_CALLBACK(+[](AdwEntryRow* row, gpointer) {
            const std::string text = gtk_editable_get_text(GTK_EDITABLE(row));
            if (Refuse(row, summit::desktop::ContainerSiteProblem(text)))
                return;
            Browser::shared().setContainerRule(text, ContainerOf(row));
            if (auto* page = PageOf(GTK_WIDGET(row)))
                FillLater(page);
        }), nullptr);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), add);
    }

    GtkWidget* history = nullptr;
    if (!temporary) {
        history = tag(adw_switch_row_new());
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(history), "Own history");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(history), browser.ownHistoryText(container.id).c_str());
        adw_switch_row_set_active(ADW_SWITCH_ROW(history), browser.hasOwnHistory(container.id));
        g_signal_connect(history, "notify::active", G_CALLBACK(OwnHistoryChanged), nullptr);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), history);
    }

    auto* data = tag(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(data), "Website data");
    auto* clear = tag(gtk_button_new_with_mnemonic("C_lear"));
    gtk_widget_set_valign(clear, GTK_ALIGN_CENTER);
    g_signal_connect(clear, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
        const auto* container = Browser::shared().findContainer(ContainerOf(button));
        if (!container)
            return;
        ConfirmLoss(GTK_WIDGET(button), "Clear the website data of “" + container->name + "”?",
            "Its cookies and website data are deleted. It signs you out of its sites.", "C_lear", [button] {
            auto* page = PageOf(GTK_WIDGET(button));
            if (!page)
                return;
            page->sizesKnown = false;
            ShowSizes(page);
            GtkWidget* held = GTK_WIDGET(g_object_ref(page->widget));
            Browser::shared().clearContainerData(ContainerOf(button), [held] {
                if (auto* page = static_cast<Page*>(g_object_get_data(G_OBJECT(held), "summit-containers")))
                    Measure(page);
                g_object_unref(held);
            });
        });
    }), nullptr);
    adw_action_row_add_suffix(ADW_ACTION_ROW(data), clear);
    adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), data);
    page->dataRows[container.id] = data;

    auto* remove = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(remove), "Delete this container");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(remove), browser.deleteContainerText(container.id).c_str());
    if (history)
        g_object_set_data(G_OBJECT(history), "summit-delete-row", remove);
    auto* deleteButton = tag(gtk_button_new_with_mnemonic("_Delete…"));
    gtk_widget_add_css_class(deleteButton, "destructive-action");
    gtk_widget_set_valign(deleteButton, GTK_ALIGN_CENTER);
    g_signal_connect(deleteButton, "clicked", G_CALLBACK(ConfirmDelete), nullptr);
    adw_action_row_add_suffix(ADW_ACTION_ROW(remove), deleteButton);
    adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), remove);
    return expander;
}

void Fill(Page* page)
{
    auto& browser = Browser::shared();
    page->filling = true;
    // The open ones stay open.
    for (auto* row : page->rows) {
        if (ADW_IS_EXPANDER_ROW(row)) {
            if (adw_expander_row_get_expanded(ADW_EXPANDER_ROW(row)))
                page->expanded.insert(ContainerOf(row));
            else
                page->expanded.erase(ContainerOf(row));
        }
        adw_preferences_group_remove(page->list, row);
    }
    page->rows.clear();
    page->dataRows.clear();

    // New tabs open in: none, a new temporary container, a lasting one.
    std::vector<std::string> labels { "No container", "A new temporary container" };
    page->newTabChoices = { summit::kNewTabsNoContainer, summit::kNewTabsTemporary };
    for (const auto& container : browser.containers()) {
        if (browser.isTemporaryContainer(container.id))
            continue;
        labels.push_back(container.name);
        page->newTabChoices.push_back(container.id);
    }
    std::vector<const char*> strings;
    for (const auto& label : labels)
        strings.push_back(label.c_str());
    strings.push_back(nullptr);
    auto* model = gtk_string_list_new(strings.data());
    adw_combo_row_set_model(page->newTabs, G_LIST_MODEL(model));
    g_object_unref(model);
    guint selected = 0;
    for (size_t i = 0; i < page->newTabChoices.size(); ++i)
        if (page->newTabChoices[i] == browser.profile().newTabContainer)
            selected = static_cast<guint>(i);
    adw_combo_row_set_selected(page->newTabs, selected);

    for (const auto& container : browser.containers()) {
        auto* row = ContainerRow(page, container);
        adw_preferences_group_add(page->list, row);
        page->rows.push_back(row);
    }
    // Rules from another device for a container this one does not have (#683).
    for (const auto& [name, hosts] : summit::WaitingContainerRules(browser.profile().containerRules)) {
        for (const auto& host : hosts) {
            auto* row = adw_action_row_new();
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), host.c_str());
            g_autofree char* why = g_markup_printf_escaped("Synced rule: waits for a container named “%s”", name.c_str());
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), why);
            auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
            gtk_widget_add_css_class(remove, "flat");
            gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
            gtk_widget_set_tooltip_text(remove, "Remove");
            g_object_set_data_full(G_OBJECT(remove), "summit-host", g_strdup(host.c_str()), g_free);
            g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
                Browser::shared().setContainerRule(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-host")), 0);
                if (auto* page = PageOf(GTK_WIDGET(button)))
                    FillLater(page);
            }), nullptr);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
            adw_preferences_group_add(page->list, row);
            page->rows.push_back(row);
        }
    }
    if (page->rows.empty()) {
        auto* none = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(none), "No containers");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(none), "New Container… makes one.");
        adw_preferences_group_add(page->list, none);
        // Removed with the others next time.
        page->rows.push_back(none);
    }
    ShowSizes(page);
    page->filling = false;
}

} // namespace

void AddContainersPage(AdwDialog* dialog)
{
    InstallDotStyles();
    auto* widget = adw_preferences_page_new();
    adw_preferences_page_set_title(ADW_PREFERENCES_PAGE(widget), "Containers");
    adw_preferences_page_set_name(ADW_PREFERENCES_PAGE(widget), "containers");
    adw_preferences_page_set_icon_name(ADW_PREFERENCES_PAGE(widget), "view-grid-symbolic");
    auto* page = new Page;
    page->widget = widget;
    g_object_set_data_full(G_OBJECT(widget), "summit-containers", page, [](gpointer data) { delete static_cast<Page*>(data); });

    auto* tabs = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(tabs), "New Tabs");
    page->newTabs = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(page->newTabs), "New tabs open in");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(page->newTabs), "New Tab, Ctrl+T and the New Tab button; not links, nor private windows.");
    g_signal_connect(page->newTabs, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        auto* page = PageOf(GTK_WIDGET(row));
        if (!page || page->filling)
            return;
        const guint selected = adw_combo_row_get_selected(row);
        if (selected < page->newTabChoices.size())
            Browser::shared().setNewTabContainer(page->newTabChoices[selected]);
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(tabs), GTK_WIDGET(page->newTabs));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(widget), ADW_PREFERENCES_GROUP(tabs));

    page->list = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(page->list, "Containers");
    adw_preferences_group_set_description(page->list,
        "Each container keeps its own cookies and site data. Temporary ones are deleted when their last tab closes.");
    auto* create = gtk_button_new_with_mnemonic("_New Container…");
    gtk_widget_set_valign(create, GTK_ALIGN_CENTER);
    g_signal_connect(create, "clicked", G_CALLBACK(ShowNewContainer), nullptr);
    adw_preferences_group_set_header_suffix(page->list, create);
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(widget), page->list);

    Fill(page);
    Measure(page);
    AddPreferencesPage(dialog, ADW_PREFERENCES_PAGE(widget));
}

} // namespace summit::gnome
