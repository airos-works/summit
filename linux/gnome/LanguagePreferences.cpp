// Summit for GNOME: Preferences › General › Translation (#952): the rules of
// what is translated without asking or never offered, and the languages'
// files, downloaded ahead of time or removed (common/Translation,
// core/TranslationModels).
#include "Announce.h"
#include "EntryProblem.h"
#include "Preferences.h"

#include "common/Browser.h"
#include "common/Translation.h"
#include "core/EntryProblems.h"

#include <map>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Translation;
using Kind = summit::TranslationRule::Kind;

namespace summit::gnome {
namespace {

Translation& Translator() { return Browser::shared().translation(); }

AdwNavigationPage* Wrap(GtkWidget* page, const char* title)
{
    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), page);
    return adw_navigation_page_new(view, title);
}

GtkWidget* IconButton(const char* icon, const char* tip, const std::string& label)
{
    auto* button = gtk_button_new_from_icon_name(icon);
    gtk_widget_add_css_class(button, "flat");
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(button, tip);
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(), -1);
    return button;
}

// --------------------------------------------------------------------- the rules

struct RulesPage {
    GtkWidget* page = adw_preferences_page_new();
    GtkWidget* add = adw_preferences_group_new();
    GtkWidget* list = adw_preferences_group_new();
    GtkWidget* site = nullptr;
    std::vector<std::string> codes = Translation::languages();
    std::vector<GtkWidget*> rows;
    std::vector<TranslationRule> rules;

    void change(const TranslationRule& rule, bool on)
    {
        auto& preferences = Browser::shared().profile().translation;
        if (on ? AddTranslationRule(preferences, rule) : RemoveTranslationRule(preferences, rule))
            Browser::shared().saveSoon();
        show();
    }
    void show()
    {
        for (auto* row : rows)
            adw_preferences_group_remove(ADW_PREFERENCES_GROUP(list), row);
        rows.clear();
        rules = TranslationRules(Browser::shared().profile().translation);
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(list),
            rules.empty() ? "None yet. The translate button's menu adds them too." : nullptr);
        for (size_t i = 0; i < rules.size(); ++i) {
            const auto text = TranslationRuleText(rules[i]);
            auto* row = adw_action_row_new();
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), text.c_str());
            auto* remove = IconButton("user-trash-symbolic", "Remove", "Remove: " + text);
            g_object_set_data(G_OBJECT(remove), "summit-rule", GSIZE_TO_POINTER(i));
            g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, RulesPage* self) {
                const auto rule = self->rules[GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-rule"))];
                self->change(rule, false);
                gtk_widget_grab_focus(self->site);
            }), this);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(list), row);
            rows.push_back(row);
        }
    }
    // A language chosen in the row becomes a rule; the row goes back.
    template<Kind kind>
    void languageRow(const char* title)
    {
        auto* names = gtk_string_list_new(nullptr);
        gtk_string_list_append(names, "Add a language");
        for (const auto& code : codes)
            gtk_string_list_append(names, Translation::languageName(code).c_str());
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
        g_object_unref(names);
        g_signal_connect(row, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, RulesPage* self) {
            const guint index = adw_combo_row_get_selected(row);
            if (!index || index > self->codes.size())
                return;
            TranslationRule rule;
            rule.kind = kind;
            rule.value = self->codes[index - 1];
            adw_combo_row_set_selected(row, 0);
            self->change(rule, true);
            Announce(GTK_ACCESSIBLE(row), TranslationRuleText(rule).c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
        }), this);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(add), row);
    }
};

AdwNavigationPage* Rules()
{
    auto* self = new RulesPage;
    g_object_set_data_full(G_OBJECT(self->page), "summit-rules", self, [](gpointer data) { delete static_cast<RulesPage*>(data); });
    self->languageRow<Kind::Always>("Always translate");
    self->languageRow<Kind::Never>("Never translate");
    self->site = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->site), "Never translate pages of a site");
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(self->site), TRUE);
    adw_entry_row_set_input_purpose(ADW_ENTRY_ROW(self->site), GTK_INPUT_PURPOSE_URL);
    g_signal_connect(self->site, "apply", G_CALLBACK(+[](AdwEntryRow* entry, RulesPage* self) {
        const std::string site = summit::CrossSiteCookieSite(gtk_editable_get_text(GTK_EDITABLE(entry)));
        if (Refuse(entry, site.empty() ? summit::desktop::kNotASite : ""))
            return;
        gtk_editable_set_text(GTK_EDITABLE(entry), "");
        self->change({ Kind::NeverSite, site }, true);
    }), self);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(self->add), self->site);
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(self->list), "Rules");
    self->show();
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(self->page), ADW_PREFERENCES_GROUP(self->add));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(self->page), ADW_PREFERENCES_GROUP(self->list));
    return Wrap(self->page, "Translation Rules");
}

// ------------------------------------------------------------- the language packs

struct PacksPage {
    struct Row {
        GtkWidget *row, *get, *stop, *remove;
    };
    GtkWidget* page = adw_preferences_page_new();
    GtkWidget* group = adw_preferences_group_new();
    std::map<std::string, Row> rows;
    std::string note;
    std::string downloading;
    guint timer = 0;

    ~PacksPage()
    {
        if (timer)
            g_source_remove(timer);
    }
    void show()
    {
        const auto packs = Translator().packs();
        const auto& download = Translator().packDownload();
        if (downloading != download.code) {
            const std::string ended = std::exchange(downloading, download.code);
            for (const auto& pack : packs)
                if (pack.code == ended && pack.downloaded)
                    Announce(GTK_ACCESSIBLE(page), (Translation::languageName(ended) + " is downloaded").c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
        }
        const auto text = !download.error.empty() ? download.error : !note.empty() ? note : LanguagePacksText(packs);
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group), text.c_str());
        for (const auto& pack : packs) {
            const auto& row = rows.at(pack.code);
            const bool busy = pack.code == download.code;
            const auto about = busy ? "Downloading: " + std::to_string(download.bytes / 1000000) + " of "
                    + std::to_string((download.total + 999999) / 1000000) + " MB" : LanguagePackText(pack);
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row.row), about.c_str());
            gtk_widget_set_visible(row.get, !busy && !pack.downloaded);
            gtk_widget_set_sensitive(row.get, download.code.empty());
            gtk_widget_set_visible(row.stop, busy);
            gtk_widget_set_visible(row.remove, !busy && pack.downloaded);
            gtk_widget_set_sensitive(row.remove, download.code.empty());
        }
        if (!download.code.empty() && !timer)
            timer = g_timeout_add(400, [](gpointer data) -> gboolean {
                auto* self = static_cast<PacksPage*>(data);
                const bool on = !Translator().packDownload().code.empty();
                if (!on)
                    self->timer = 0;
                self->show();
                return on ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
            }, this);
    }
};

std::string CodeOf(GtkButton* button) { return static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-code")); }

AdwNavigationPage* Packs()
{
    auto* self = new PacksPage;
    g_object_set_data_full(G_OBJECT(self->page), "summit-packs", self, [](gpointer data) { delete static_cast<PacksPage*>(data); });
    for (const auto& pack : Translator().packs()) {
        const auto name = Translation::languageName(pack.code);
        PacksPage::Row row { adw_action_row_new(), IconButton("folder-download-symbolic", "Download", "Download " + name),
            IconButton("process-stop-symbolic", "Stop", "Stop downloading " + name), IconButton("user-trash-symbolic", "Remove", "Remove " + name) };
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row.row), name.c_str());
        for (auto* button : { row.get, row.stop, row.remove }) {
            g_object_set_data_full(G_OBJECT(button), "summit-code", g_strdup(pack.code.c_str()), g_free);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row.row), button);
        }
        g_signal_connect(row.get, "clicked", G_CALLBACK(+[](GtkButton* button, PacksPage* self) {
            self->note.clear();
            Translator().downloadPack(CodeOf(button));
            self->show();
            gtk_widget_grab_focus(self->rows.at(CodeOf(button)).stop);
        }), self);
        g_signal_connect(row.stop, "clicked", G_CALLBACK(+[](GtkButton* button, PacksPage* self) {
            Translator().cancelPack();
            self->show();
            gtk_widget_grab_focus(self->rows.at(CodeOf(button)).get);
        }), self);
        g_signal_connect(row.remove, "clicked", G_CALLBACK(+[](GtkButton* button, PacksPage* self) {
            self->note = Translator().removePack(CodeOf(button));
            self->show();
            Announce(GTK_ACCESSIBLE(self->page), self->note.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
            gtk_widget_grab_focus(self->rows.at(CodeOf(button)).get);
        }), self);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(self->group), row.row);
        self->rows.emplace(pack.code, row);
    }
    self->show();
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(self->page), ADW_PREFERENCES_GROUP(self->group));
    return Wrap(self->page, "Language Packs");
}

void PageRow(AdwPreferencesGroup* group, const char* title, const char* text, AdwNavigationPage* (*page)())
{
    auto* row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), text);
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), gtk_image_new_from_icon_name("go-next-symbolic"));
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
    g_signal_connect(row, "activated", G_CALLBACK(+[](GtkWidget* row, gpointer page) {
        if (auto* dialog = gtk_widget_get_ancestor(row, ADW_TYPE_PREFERENCES_DIALOG))
            adw_preferences_dialog_push_subpage(ADW_PREFERENCES_DIALOG(dialog), reinterpret_cast<AdwNavigationPage* (*)()>(page)());
    }), reinterpret_cast<gpointer>(page));
    adw_preferences_group_add(group, row);
}

} // namespace

void AddTranslationRows(AdwPreferencesGroup* group)
{
    PageRow(group, "Translation rules", "Languages always or never translated, sites never offered", Rules);
    PageRow(group, "Language packs", "Download a language's files before they are needed, or remove them", Packs);
}

} // namespace summit::gnome
