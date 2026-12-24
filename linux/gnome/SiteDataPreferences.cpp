// Summit for GNOME: Preferences › Privacy › History and Data (#952): forgetting
// sites when their last tab closes, the sites that are kept, and the sites
// with data on this computer (common/SiteForgetting).
#include "Announce.h"
#include "ConfirmLoss.h"
#include "EntryProblem.h"
#include "Preferences.h"

#include "common/Browser.h"
#include "common/SiteForgetting.h"
#include "core/EntryProblems.h"

#include <memory>
#include <string>
#include <vector>

using summit::desktop::Browser;

namespace summit::gnome {
namespace {

desktop::SiteForgetting& Forgetting() { return Browser::shared().siteForgetting(); }

// A page of rows, one for each site, with a Remove button. The page can go
// while its sites are fetched or removed: found again by a weak reference.
struct SitesPage {
    GtkWidget* page = adw_preferences_page_new();
    GtkWidget* group = adw_preferences_group_new();
    GtkWidget* entry = nullptr;
    std::vector<GtkWidget*> rows;

    static AdwNavigationPage* wrap(SitesPage* sites, const char* title)
    {
        adw_preferences_page_add(ADW_PREFERENCES_PAGE(sites->page), ADW_PREFERENCES_GROUP(sites->group));
        g_object_set_data_full(G_OBJECT(sites->page), "summit-sites", sites, [](gpointer data) { delete static_cast<SitesPage*>(data); });
        auto* view = adw_toolbar_view_new();
        adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
        adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), sites->page);
        return adw_navigation_page_new(view, title);
    }
    void clear()
    {
        for (auto* row : rows)
            adw_preferences_group_remove(ADW_PREFERENCES_GROUP(group), row);
        rows.clear();
    }
    GtkWidget* add(const std::string& site, const std::string& about, GCallback removed)
    {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), site.c_str());
        if (!about.empty())
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), about.c_str());
        auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_add_css_class(remove, "flat");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(remove, "Remove");
        gtk_accessible_update_property(GTK_ACCESSIBLE(remove), GTK_ACCESSIBLE_PROPERTY_LABEL, ("Remove " + site).c_str(), -1);
        g_object_set_data_full(G_OBJECT(remove), "summit-site", g_strdup(site.c_str()), g_free);
        g_signal_connect(remove, "clicked", removed, this);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        rows.push_back(row);
        return row;
    }
};

std::string SiteOf(GtkButton* button) { return static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-site")); }

// run: with the page, unless it is gone by then.
template<typename Run>
auto WhileShown(SitesPage* sites, Run run)
{
    auto weak = std::shared_ptr<GWeakRef>(new GWeakRef, [](GWeakRef* weak) {
        g_weak_ref_clear(weak);
        delete weak;
    });
    g_weak_ref_init(weak.get(), sites->page);
    return [weak, run = std::move(run)](auto... arguments) {
        if (auto* page = static_cast<GObject*>(g_weak_ref_get(weak.get()))) {
            if (auto* sites = static_cast<SitesPage*>(g_object_get_data(page, "summit-sites")))
                run(*sites, std::move(arguments)...);
            g_object_unref(page);
        }
    };
}

void ShowKept(SitesPage& sites)
{
    sites.clear();
    for (const auto& site : Forgetting().kept())
        sites.add(site, { }, G_CALLBACK(+[](GtkButton* button, SitesPage* sites) {
            Forgetting().keep(SiteOf(button), false);
            ShowKept(*sites);
            gtk_widget_grab_focus(sites->entry);
        }));
}

AdwNavigationPage* KeptPage()
{
    auto* sites = new SitesPage;
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(sites->group), desktop::kKeptText);
    sites->entry = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(sites->entry), "Site to keep");
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(sites->entry), TRUE);
    adw_entry_row_set_input_purpose(ADW_ENTRY_ROW(sites->entry), GTK_INPUT_PURPOSE_URL);
    g_signal_connect(sites->entry, "apply", G_CALLBACK(+[](AdwEntryRow* entry, SitesPage* sites) {
        const std::string site = summit::CrossSiteCookieSite(gtk_editable_get_text(GTK_EDITABLE(entry)));
        if (Refuse(entry, site.empty() ? summit::desktop::kNotASite : ""))
            return;
        Forgetting().keep(site, true);
        gtk_editable_set_text(GTK_EDITABLE(entry), "");
        ShowKept(*sites);
    }), sites);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(sites->group), sites->entry);
    ShowKept(*sites);
    return SitesPage::wrap(sites, "Sites to Keep");
}

void ShowData(SitesPage& sites, const std::vector<desktop::SiteData>& found)
{
    sites.clear();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(sites.group), desktop::Describe(found).c_str());
    for (const auto& data : found)
        sites.add(data.site, desktop::Describe(data), G_CALLBACK(+[](GtkButton* button, SitesPage* sites) {
            const auto site = SiteOf(button);
            ConfirmLoss(sites->page, "Remove the data of " + site + "?", "You are signed out of the site.", "_Remove", [sites, site] {
                Forgetting().remove({ site }, WhileShown(sites, [site](SitesPage& sites) {
                    Announce(GTK_ACCESSIBLE(sites.page), ("The data of " + site + " is removed").c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
                    Forgetting().fetch(WhileShown(&sites, [](SitesPage& sites, std::vector<desktop::SiteData> found) { ShowData(sites, found); }));
                }));
            });
        }));
}

AdwNavigationPage* DataPage()
{
    auto* sites = new SitesPage;
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(sites->group), "Looking…");
    auto* wrapped = SitesPage::wrap(sites, "Site Data");
    Forgetting().fetch(WhileShown(sites, [](SitesPage& sites, std::vector<desktop::SiteData> found) { ShowData(sites, found); }));
    return wrapped;
}

GtkWidget* PageRow(AdwPreferencesGroup* group, const char* title, AdwNavigationPage* (*page)())
{
    auto* row = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), gtk_image_new_from_icon_name("go-next-symbolic"));
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
    g_signal_connect(row, "activated", G_CALLBACK(+[](GtkWidget* row, gpointer page) {
        if (auto* dialog = gtk_widget_get_ancestor(row, ADW_TYPE_PREFERENCES_DIALOG))
            adw_preferences_dialog_push_subpage(ADW_PREFERENCES_DIALOG(dialog), reinterpret_cast<AdwNavigationPage* (*)()>(page)());
    }), reinterpret_cast<gpointer>(page));
    adw_preferences_group_add(group, row);
    return row;
}

} // namespace

void AddSiteDataRows(AdwPreferencesGroup* group)
{
    auto* row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Forget sites when their last tab closes");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), desktop::kForgetText);
    adw_switch_row_set_active(ADW_SWITCH_ROW(row), Browser::shared().profile().forgetSitesOnClose);
    g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().forgetSitesOnClose = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
        Forgetting().look();
    }), nullptr);
    adw_preferences_group_add(group, row);
    PageRow(group, "Sites to keep", KeptPage);
    PageRow(group, "Site data", DataPage);
}

} // namespace summit::gnome
