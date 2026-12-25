// Summit for GNOME: search engines of the user's own in Preferences, a
// page's own engine (OpenSearch), and searching one site from the address
// field (#721, core/SiteSearch.h). The rules are the core's; the address
// field's shared part is common/AddressField.cpp.
#include "Announce.h"
#include "BrowserWindow.h"
#include "Preferences.h"

#include "core/Address.h"
#include "core/SearchSuggest.h"
#include "core/SiteSearch.h"

#include <algorithm>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::gnome {
namespace {

Browser& browser() { return Browser::shared(); }

// ---------------------------------------------------------------- Add and Edit

struct EngineDialog {
    summit::CustomEngine engine;
    AdwDialog* dialog = nullptr;
    GtkWidget *name = nullptr, *keyword = nullptr, *address = nullptr, *problem = nullptr;
    std::function<void()> saved;

    void save()
    {
        engine.name = gtk_editable_get_text(GTK_EDITABLE(name));
        engine.keyword = gtk_editable_get_text(GTK_EDITABLE(keyword));
        engine.address = gtk_editable_get_text(GTK_EDITABLE(address));
        const auto wrong = browser().profile().SaveCustomEngine(engine);
        if (!wrong.empty()) {
            gtk_label_set_text(GTK_LABEL(problem), wrong.c_str());
            gtk_widget_set_visible(problem, TRUE);
            Announce(GTK_ACCESSIBLE(problem), wrong.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_HIGH);
            return;
        }
        browser().saveSoon();
        const auto done = saved;
        adw_dialog_close(dialog);
        if (done)
            done();
    }
};

void ShowEngineDialog(GtkWidget* parent, const summit::CustomEngine& engine, std::function<void()> saved)
{
    auto* state = new EngineDialog { engine };
    state->saved = std::move(saved);
    auto* dialog = adw_dialog_new();
    state->dialog = dialog;
    adw_dialog_set_title(dialog, engine.id.empty() ? "Add Search Engine" : "Edit Search Engine");
    // Grows with the line that tells a problem; the clamp has its width.
    adw_dialog_set_follows_content_size(dialog, TRUE);
    g_object_set_data_full(G_OBJECT(dialog), "summit-engine", state, [](gpointer data) { delete static_cast<EngineDialog*>(data); });

    auto* header = adw_header_bar_new();
    adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(header), FALSE);
    adw_header_bar_set_show_start_title_buttons(ADW_HEADER_BAR(header), FALSE);
    auto* cancel = gtk_button_new_with_mnemonic("_Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(adw_dialog_close), dialog);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), cancel);
    auto* save = gtk_button_new_with_mnemonic("_Save");
    gtk_widget_add_css_class(save, "suggested-action");
    g_signal_connect_swapped(save, "clicked", G_CALLBACK(+[](EngineDialog* state) { state->save(); }), state);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), save);

    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "To search it, type its keyword in the address field and press Tab. In its address, %s stands for what you search for.");
    auto field = [&](const char* title, const std::string& text) {
        auto* row = adw_entry_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        gtk_editable_set_text(GTK_EDITABLE(row), text.c_str());
        g_signal_connect_swapped(row, "entry-activated", G_CALLBACK(+[](EngineDialog* state) { state->save(); }), state);
        g_signal_connect_swapped(row, "changed", G_CALLBACK(+[](GtkWidget* problem) { gtk_widget_set_visible(problem, FALSE); }), state->problem);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        return row;
    };
    state->problem = gtk_label_new(nullptr);
    state->name = field("Name", engine.name);
    state->keyword = field("Keyword (optional)", engine.keyword);
    state->address = field("Address, such as https://example.com/search?q=%s", engine.address);
    adw_entry_row_set_input_purpose(ADW_ENTRY_ROW(state->address), GTK_INPUT_PURPOSE_URL);
    gtk_label_set_wrap(GTK_LABEL(state->problem), TRUE);
    gtk_label_set_xalign(GTK_LABEL(state->problem), 0);
    gtk_widget_add_css_class(state->problem, "error");
    gtk_widget_set_visible(state->problem, FALSE);

    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    for (auto* set : { gtk_widget_set_margin_top, gtk_widget_set_margin_bottom, gtk_widget_set_margin_start, gtk_widget_set_margin_end })
        set(box, 18);
    gtk_box_append(GTK_BOX(box), group);
    gtk_box_append(GTK_BOX(box), state->problem);
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
    auto* clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 460);
    adw_clamp_set_child(ADW_CLAMP(clamp), box);
    gtk_widget_set_size_request(clamp, 320, -1);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), clamp);
    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), scroller);
    adw_dialog_set_child(dialog, view);
    adw_dialog_present(dialog, parent);
    adw_dialog_set_focus(dialog, state->name);
}

// ---------------------------------------------------------------- Preferences

// Preferences' two engine menus and the list of own engines, one filled from
// what the others change. Lives with the list's group.
struct EngineRows {
    AdwSwitchRow* suggest = nullptr; // names the engine
    AdwComboRow *search = nullptr, *privateSearch = nullptr;
    AdwPreferencesGroup* group = nullptr;
    std::vector<GtkWidget*> rows;
    std::vector<std::string> ids, privateIDs;
    bool filling = false;

    void fill()
    {
        filling = true;
        const auto& profile = browser().profile();
        auto choose = [](AdwComboRow* row, const std::vector<std::string>& names, guint selected) {
            auto* model = gtk_string_list_new(nullptr);
            for (const auto& name : names)
                gtk_string_list_append(model, name.c_str());
            adw_combo_row_set_model(row, G_LIST_MODEL(model));
            adw_combo_row_set_selected(row, selected);
            g_object_unref(model);
        };
        std::vector<std::string> names, privateNames { "Same as above" };
        ids.clear();
        privateIDs = { "" };
        guint selected = 0, selectedPrivate = 0;
        const auto current = summit::CurrentSearchEngine().id;
        for (const auto& engine : summit::SearchEngines()) {
            if (engine.id == current)
                selected = ids.size();
            ids.push_back(engine.id);
            names.push_back(engine.name);
            // Extensions' engines are not used in private windows (#624).
            if (engine.id.starts_with("extension:"))
                continue;
            if (engine.id == profile.privateSearchEngine)
                selectedPrivate = privateIDs.size();
            privateIDs.push_back(engine.id);
            privateNames.push_back(engine.name);
        }
        choose(search, names, selected);
        choose(privateSearch, privateNames, selectedPrivate);

        for (auto* row : rows)
            adw_preferences_group_remove(group, row);
        rows.clear();
        for (const auto& engine : summit::SearchEngines()) {
            const auto own = profile.customEngines.find(engine.id);
            if (own != profile.customEngines.end())
                addRow(own->second);
        }
        if (rows.empty()) {
            auto* row = adw_action_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "None yet");
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "Add one here, or right-click the address field on a page that has a search of its own.");
            adw_preferences_group_add(group, row);
            rows.push_back(row);
        }
        filling = false;
        nameEngine();
    }

    void nameEngine()
    {
        if (suggest)
            adw_action_row_set_subtitle(ADW_ACTION_ROW(suggest), summit::SearchSuggestionsNote(summit::CurrentSearchEngine()).c_str());
    }

    void addRow(const summit::CustomEngine& engine)
    {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), engine.name.c_str());
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), ((engine.keyword.empty() ? "" : engine.keyword + " · ") + engine.address).c_str());
        adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(row), 1);
        auto button = [&](const char* icon, const std::string& label, GCallback clicked) {
            auto* made = gtk_button_new_from_icon_name(icon);
            gtk_widget_set_valign(made, GTK_ALIGN_CENTER);
            gtk_widget_add_css_class(made, "flat");
            gtk_widget_set_tooltip_text(made, label.c_str());
            gtk_accessible_update_property(GTK_ACCESSIBLE(made), GTK_ACCESSIBLE_PROPERTY_LABEL, (label + " " + engine.name).c_str(), -1);
            g_object_set_data_full(G_OBJECT(made), "summit-id", g_strdup(engine.id.c_str()), g_free);
            g_signal_connect(made, "clicked", clicked, this);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), made);
        };
        button("document-edit-symbolic", "Edit", G_CALLBACK(+[](GtkWidget* button, EngineRows* self) {
            const auto& engines = browser().profile().customEngines;
            const auto found = engines.find(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-id")));
            if (found != engines.end())
                self->ask(button, found->second);
        }));
        button("user-trash-symbolic", "Remove", G_CALLBACK(+[](GtkWidget* button, EngineRows* self) {
            if (browser().profile().RemoveCustomEngine(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-id"))))
                browser().saveSoon();
            self->fillLater();
        }));
        adw_preferences_group_add(group, row);
        rows.push_back(row);
    }

    // Later: the button that asked for it is in a row that goes.
    void fillLater()
    {
        g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer group) -> gboolean {
            static_cast<EngineRows*>(g_object_get_data(G_OBJECT(group), "summit-engines"))->fill();
            return G_SOURCE_REMOVE;
        }, g_object_ref(group), g_object_unref);
    }

    void ask(GtkWidget* parent, const summit::CustomEngine& engine)
    {
        auto* weak = g_new0(GWeakRef, 1);
        g_weak_ref_init(weak, group);
        std::shared_ptr<GWeakRef> alive(weak, [](GWeakRef* weak) {
            g_weak_ref_clear(weak);
            g_free(weak);
        });
        ShowEngineDialog(parent, engine, [alive] {
            if (auto* group = static_cast<GObject*>(g_weak_ref_get(alive.get()))) {
                static_cast<EngineRows*>(g_object_get_data(group, "summit-engines"))->fillLater();
                g_object_unref(group);
            }
        });
    }
};

} // namespace

GtkWidget* AddSearchEngineRows(AdwPreferencesGroup* browsing)
{
    auto* state = new EngineRows;
    auto* group = adw_preferences_group_new();
    state->group = ADW_PREFERENCES_GROUP(group);
    g_object_set_data_full(G_OBJECT(group), "summit-engines", state, [](gpointer data) { delete static_cast<EngineRows*>(data); });
    auto combo = [&](const char* title, GCallback changed) {
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        g_signal_connect_object(row, "notify::selected", changed, group, G_CONNECT_DEFAULT);
        adw_preferences_group_add(browsing, row);
        return ADW_COMBO_ROW(row);
    };
    state->search = combo("Search engine", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, GtkWidget* group) {
        auto* self = static_cast<EngineRows*>(g_object_get_data(G_OBJECT(group), "summit-engines"));
        const auto selected = adw_combo_row_get_selected(row);
        if (self->filling || selected >= self->ids.size())
            return;
        browser().profile().ChooseSearchEngine(self->ids[selected]);
        browser().saveSoon();
        self->nameEngine();
    }));
    // #624: private windows' own engine.
    state->privateSearch = combo("Search engine in private windows", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, GtkWidget* group) {
        auto* self = static_cast<EngineRows*>(g_object_get_data(G_OBJECT(group), "summit-engines"));
        const auto selected = adw_combo_row_get_selected(row);
        if (self->filling || selected >= self->privateIDs.size())
            return;
        auto& profile = browser().profile();
        profile.privateSearchEngine = self->privateIDs[selected];
        profile.ApplySearchSettings();
        browser().saveSoon();
    }));
    // #722: what Return does with an address that is open.
    auto* open = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(open), "Return goes to an open tab first");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(open), "When the typed address is open in this window, Summit switches to its tab.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(open), browser().profile().openTabFirst);
    g_signal_connect(open, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        browser().profile().openTabFirst = adw_switch_row_get_active(row);
        browser().saveSoon();
    }), nullptr);
    adw_preferences_group_add(browsing, open);
    // #825: off unless the person turns it on, as what is typed goes to the engine.
    auto* suggest = adw_switch_row_new();
    state->suggest = ADW_SWITCH_ROW(suggest);
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(suggest), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(suggest), "Show suggestions from the search engine");
    adw_switch_row_set_active(ADW_SWITCH_ROW(suggest), browser().profile().searchSuggestions);
    g_signal_connect(suggest, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        browser().profile().searchSuggestions = adw_switch_row_get_active(row);
        browser().saveSoon();
    }), nullptr);
    adw_preferences_group_add(browsing, suggest);

    adw_preferences_group_set_title(state->group, "Your Search Engines");
    adw_preferences_group_set_description(state->group, "Type a site's address or an engine's keyword in the address field and press Tab to search only there.");
    auto* add = gtk_button_new_with_mnemonic("_Add…");
    gtk_widget_set_valign(add, GTK_ALIGN_CENTER);
    gtk_accessible_update_property(GTK_ACCESSIBLE(add), GTK_ACCESSIBLE_PROPERTY_LABEL, "Add search engine", -1);
    g_signal_connect(add, "clicked", G_CALLBACK(+[](GtkWidget* button, EngineRows* self) { self->ask(button, {}); }), state);
    adw_preferences_group_set_header_suffix(state->group, add);
    state->fill();
    return group;
}

// ---------------------------------------------------------------- a page's engine

void BrowserWindow::addSearchEngine()
{
    auto* tab = selectedTab();
    if (!browser().canAddSearchEngine(tab)) {
        toast(fModel->isPrivate() ? "Not in private windows." : "Open a web page first.");
        return;
    }
    const uint64_t windowID = fModel->id(), tabID = tab->id();
    auto read = [windowID, tabID](const summit::OpenSearchLink& link) {
        auto* self = BrowserWindow::fromWindowId(windowID);
        auto* tab = self && self->fModel ? self->fModel->find(tabID) : nullptr;
        if (!tab)
            return;
        browser().readSearchEngine(*tab, link, [windowID](std::optional<summit::CustomEngine> engine, std::string error) {
            auto* self = BrowserWindow::fromWindowId(windowID);
            if (!self)
                return;
            if (!engine) {
                self->toast(error);
                return;
            }
            ShowEngineDialog(self->fWindow, *engine, [windowID, name = engine->name] {
                if (auto* self = BrowserWindow::fromWindowId(windowID))
                    self->toast("Search engine added.");
            });
        });
    };
    browser().findSearchEngines(*tab, [windowID, read](std::vector<summit::OpenSearchLink> links) {
        auto* self = BrowserWindow::fromWindowId(windowID);
        if (!self)
            return;
        if (links.empty()) {
            self->toast("This page offers no search engine. Add one by its address in Preferences.");
            return;
        }
        if (links.size() == 1) {
            read(links.front());
            return;
        }
        auto* dialog = adw_alert_dialog_new("Add Search Engine", "This page offers several.");
        adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel");
        for (size_t i = 0; i < links.size(); ++i) {
            // A response's label is a mnemonic: a "_" of the title's is two.
            std::string label;
            for (const char c : links[i].title.empty() ? links[i].url : links[i].title)
                label += c == '_' ? "__" : std::string(1, c);
            adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), std::to_string(i).c_str(), label.c_str());
        }
        adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
        struct Choice {
            std::vector<summit::OpenSearchLink> links;
            std::function<void(const summit::OpenSearchLink&)> read;
        };
        g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, Choice* choice) {
            if (g_ascii_isdigit(response[0]))
                choice->read(choice->links[std::stoul(response)]);
        }), new Choice { std::move(links), read }, [](gpointer data, GClosure*) { delete static_cast<Choice*>(data); }, G_CONNECT_DEFAULT);
        adw_dialog_present(ADW_DIALOG(dialog), self->fWindow);
    });
}

// ---------------------------------------------------------------- one site

// The chip before the address, for the site being searched.
GtkWidget* BrowserWindow::buildSiteChip()
{
    static bool styled = false;
    if (!std::exchange(styled, true)) {
        auto* css = gtk_css_provider_new();
        gtk_css_provider_load_from_string(css,
            ".summit-site-chip { background-color: @accent_bg_color; color: @accent_fg_color; border-radius: 6px; padding: 2px 8px; font-weight: bold; }");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(css);
    }
    fSiteChip = gtk_label_new(nullptr);
    gtk_widget_add_css_class(fSiteChip, "summit-site-chip");
    gtk_widget_set_valign(fSiteChip, GTK_ALIGN_CENTER);
    // In a narrow window the end of the name stays.
    gtk_label_set_ellipsize(GTK_LABEL(fSiteChip), PANGO_ELLIPSIZE_START);
    gtk_label_set_max_width_chars(GTK_LABEL(fSiteChip), 24);
    gtk_widget_set_tooltip_text(fSiteChip, "Backspace in the empty field, or Escape, searches everywhere again.");
    gtk_widget_set_visible(fSiteChip, FALSE);
    return fSiteChip;
}

void BrowserWindow::showSiteSearch()
{
    const auto label = fModel ? fModel->siteSearch().Label() : std::string();
    gtk_label_set_text(GTK_LABEL(fSiteChip), label.c_str());
    gtk_label_set_width_chars(GTK_LABEL(fSiteChip), std::min<int>(g_utf8_strlen(label.c_str(), -1), 9));
    gtk_widget_set_visible(fSiteChip, !label.empty());
    gtk_entry_set_placeholder_text(GTK_ENTRY(fAddress), label.empty() ? "Search or enter an address" : "What to search for");
    NameField(fAddress, label.empty() ? "Address and search" : label.c_str());
    if (!label.empty())
        Announce(GTK_ACCESSIBLE(fAddress), label.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

void BrowserWindow::setAddressText(const std::string& text)
{
    fSettingAddress = true;
    gtk_editable_set_text(GTK_EDITABLE(fAddress), text.c_str());
    gtk_editable_set_position(GTK_EDITABLE(fAddress), -1);
    fSettingAddress = false;
    fTypedAddress = text;
}

bool BrowserWindow::enterSiteSearch(const std::string& text)
{
    if (!fModel->enterSiteSearch(text))
        return false;
    fEditingAddress = true;
    setAddressText({});
    hideSuggestions();
    showSiteSearch();
    // A click on the list's row took the focus.
    if (!addressHasFocus())
        gtk_widget_grab_focus(fAddress);
    return true;
}

void BrowserWindow::leaveSiteSearch()
{
    if (!fModel || !fModel->siteSearch().Active())
        return;
    fModel->siteSearch().Leave();
    showSiteSearch();
}

bool BrowserWindow::siteSearchKey(guint key, GdkModifierType state)
{
    if (!fModel || (state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)))
        return false;
    const std::string text = gtk_editable_get_text(GTK_EDITABLE(fAddress));
    if (key == GDK_KEY_Tab)
        return enterSiteSearch(text);
    if (key != GDK_KEY_BackSpace || !fModel->siteSearch().Backspace(text.empty()))
        return false;
    const auto typed = fModel->siteSearch().Typed();
    showSiteSearch();
    setAddressText(typed);
    // The list is as wide as the field, which is wider in the next frame.
    gtk_widget_add_tick_callback(fAddress, [](GtkWidget*, GdkFrameClock*, gpointer data) -> gboolean {
        auto& [self, waited] = *static_cast<std::pair<BrowserWindow*, bool>*>(data);
        if (!std::exchange(waited, true))
            return G_SOURCE_CONTINUE;
        if (self->fEditingAddress && self->addressHasFocus())
            self->updateSuggestions(false);
        return G_SOURCE_REMOVE;
    }, new std::pair<BrowserWindow*, bool>(this, false), [](gpointer data) { delete static_cast<std::pair<BrowserWindow*, bool>*>(data); });
    return true;
}

} // namespace summit::gnome
