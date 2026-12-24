// Summit for GNOME: Preferences › Privacy › Filter Lists (#939): the switches
// for notices and widgets, and the lists the blocker works with, each with its
// rules and date, its switch, Update and, for an added one, Remove. What they
// say is core/FilterListText's.
#include "Announce.h"
#include "ConfirmLoss.h"
#include "EntryProblem.h"
#include "Preferences.h"

#include "common/Browser.h"
#include "core/Address.h"
#include "core/ContentBlockerService.h"
#include "core/FilterListText.h"

#include <ctime>
#include <map>
#include <string>
#include <vector>

using summit::desktop::Browser;

namespace summit::gnome {
namespace {

using filterlists::ListState;

ContentBlockerService& Service() { return ContentBlockerService::Shared(); }

// The lists of the page. Click to load is one of them too, with a switch of
// its own in Preferences.
std::vector<ListState> ShownLists()
{
    auto lists = filterlists::ByGroup(Service().Lists());
    std::erase_if(lists, [](const auto& state) { return state.list.name == contentblocker::kEmbedsList; });
    return lists;
}

void SetSubtitle(GtkWidget* row, const std::string& text)
{
    const std::string shown = DisplayText(text, 600);
    if (ADW_IS_EXPANDER_ROW(row)) {
        if (shown != adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(row)))
            adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(row), shown.c_str());
    } else if (const char* old = adw_action_row_get_subtitle(ADW_ACTION_ROW(row)); !old || shown != old)
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), shown.c_str());
}

void SetTitle(GtkWidget* row, const std::string& text)
{
    const std::string shown = DisplayText(text, 200);
    if (shown != adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)))
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), shown.c_str());
}

// A list and what is shown of it.
struct Row {
    GtkWidget* row = nullptr;
    GtkWidget* on = nullptr;
    GtkWidget* about = nullptr;
    GtkWidget* update = nullptr;
};

class ListsPage {
public:
    static AdwNavigationPage* make()
    {
        auto* lists = new ListsPage;
        auto* view = adw_toolbar_view_new();
        adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
        adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), lists->fPage);
        // The service answers from its own thread, whenever a list arrived or
        // was compiled: the page looks at it.
        lists->fTimer = g_timeout_add(1000, [](gpointer data) -> gboolean {
            static_cast<ListsPage*>(data)->look();
            return G_SOURCE_CONTINUE;
        }, lists);
        g_object_set_data_full(G_OBJECT(lists->fPage), "summit-lists", lists, [](gpointer data) { delete static_cast<ListsPage*>(data); });
        return adw_navigation_page_new(view, "Filter Lists");
    }

private:
    ListsPage()
        : fPage(adw_preferences_page_new())
    {
        auto* state = adw_preferences_group_new();
        fStatus = adw_action_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(fStatus), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fStatus), "Rules");
        auto* all = gtk_button_new_with_label("Update All Now");
        gtk_widget_set_valign(all, GTK_ALIGN_CENTER);
        g_signal_connect(all, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) { static_cast<ListsPage*>(data)->update({}); }), this);
        adw_action_row_add_suffix(ADW_ACTION_ROW(fStatus), all);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(state), fStatus);
        adw_preferences_page_add(ADW_PREFERENCES_PAGE(fPage), ADW_PREFERENCES_GROUP(state));

        fOwn = adw_preferences_group_new();
        adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(fOwn), filterlists::GroupTitle(contentblocker::Category::Custom));
        fAddress = adw_entry_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fAddress), "Address of another list");
        adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(fAddress), TRUE);
        adw_entry_row_set_input_purpose(ADW_ENTRY_ROW(fAddress), GTK_INPUT_PURPOSE_URL);
        g_signal_connect(fAddress, "apply", G_CALLBACK(+[](AdwEntryRow*, gpointer data) { static_cast<ListsPage*>(data)->addAddress(); }), this);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(fOwn), fAddress);
        auto* file = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(file), "Add from a File…");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(file), "A filter list or hosts file");
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(file), TRUE);
        g_signal_connect(file, "activated", G_CALLBACK(+[](GtkWidget*, gpointer data) { static_cast<ListsPage*>(data)->chooseFile(); }), this);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(fOwn), file);
        fFile = file;
        adw_preferences_page_add(ADW_PREFERENCES_PAGE(fPage), ADW_PREFERENCES_GROUP(fOwn));
        look();
    }
    ~ListsPage() { g_source_remove(fTimer); }

    // What the service has now, into the rows. Only added lists come and go.
    void look()
    {
        const auto lists = ShownLists();
        std::map<std::string, Row> gone = fRows;
        GtkWidget* group = nullptr;
        for (const auto& state : lists) {
            const bool own = filterlists::CanRemove(state);
            auto& row = fRows[state.list.name];
            if (!row.row) {
                row = makeRow(state);
                const char* title = filterlists::GroupTitle(state.list.category);
                if (!own && (!group || g_strcmp0(adw_preferences_group_get_title(ADW_PREFERENCES_GROUP(group)), title))) {
                    group = adw_preferences_group_new();
                    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), title);
                    adw_preferences_page_add(ADW_PREFERENCES_PAGE(fPage), ADW_PREFERENCES_GROUP(group));
                }
                adw_preferences_group_add(ADW_PREFERENCES_GROUP(own ? fOwn : group), row.row);
            }
            gone.erase(state.list.name);
            fill(row, state);
        }
        for (const auto& [name, row] : gone) {
            adw_preferences_group_remove(ADW_PREFERENCES_GROUP(fOwn), row.row);
            fRows.erase(name);
        }
        const auto status = Service().CurrentStatus();
        const auto text = filterlists::StatusText(status);
        SetSubtitle(fStatus, text);
        // What came of a press of Update is said once it is known.
        if (fAsked && !status.activity.empty())
            fBusy = true;
        else if (fAsked && (fBusy || status.lastCheck >= fAsked)) {
            fAsked = 0;
            fBusy = false;
            Announce(GTK_ACCESSIBLE(fStatus), text.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
        }
    }

    Row makeRow(const ListState& state)
    {
        Row made;
        made.row = adw_expander_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(made.row), FALSE);
        made.on = gtk_switch_new();
        gtk_widget_set_valign(made.on, GTK_ALIGN_CENTER);
        adw_expander_row_add_suffix(ADW_EXPANDER_ROW(made.row), made.on);
        made.about = adw_action_row_new();
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(made.about), FALSE);
        adw_action_row_set_subtitle_selectable(ADW_ACTION_ROW(made.about), TRUE);
        made.update = gtk_button_new_with_label("Update");
        gtk_widget_set_valign(made.update, GTK_ALIGN_CENTER);
        adw_action_row_add_suffix(ADW_ACTION_ROW(made.about), made.update);
        auto connect = [&](GtkWidget* from, const char* signal, GCallback call) {
            g_object_set_data_full(G_OBJECT(from), "summit-list", g_strdup(state.list.name.c_str()), g_free);
            g_signal_connect(from, signal, call, this);
        };
        connect(made.on, "notify::active", G_CALLBACK(+[](GtkSwitch* on, GParamSpec*, gpointer data) {
            auto* page = static_cast<ListsPage*>(data);
            if (page->fFilling)
                return;
            Service().SetListEnabled(Name(on), gtk_switch_get_active(on));
            page->look();
        }));
        connect(made.update, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) { static_cast<ListsPage*>(data)->update(Name(button)); }));
        if (filterlists::CanRemove(state)) {
            auto* remove = gtk_button_new_with_label("Remove…");
            gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
            adw_action_row_add_suffix(ADW_ACTION_ROW(made.about), remove);
            connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) { static_cast<ListsPage*>(data)->remove(Name(button)); }));
        }
        adw_expander_row_add_row(ADW_EXPANDER_ROW(made.row), made.about);
        return made;
    }

    template<typename Widget> static std::string Name(Widget* widget)
    {
        return static_cast<const char*>(g_object_get_data(G_OBJECT(widget), "summit-list"));
    }

    void fill(const Row& row, const ListState& state)
    {
        fFilling = true;
        const auto title = DisplayText(filterlists::Title(state), 200);
        if (title != adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row.row))) {
            SetTitle(row.row, title);
            gtk_accessible_update_property(GTK_ACCESSIBLE(row.on), GTK_ACCESSIBLE_PROPERTY_LABEL, title.c_str(), -1);
        }
        auto text = filterlists::UpdatedText(state);
        if (state.enabled && state.rules)
            text = filterlists::Count(state.rules) + (state.rules == 1 ? " rule" : " rules") + (text.empty() ? "" : " · " + text);
        SetSubtitle(row.row, text);
        if (bool(gtk_switch_get_active(GTK_SWITCH(row.on))) != state.enabled)
            gtk_switch_set_active(GTK_SWITCH(row.on), state.enabled);
        SetTitle(row.about, filterlists::Details(state));
        SetSubtitle(row.about, filterlists::Origin(state));
        gtk_widget_set_sensitive(row.update, filterlists::CanUpdate(state));
        fFilling = false;
    }

    // One list, or all of them.
    void update(const std::string& name)
    {
        fAsked = std::time(nullptr);
        Service().UpdateNow(name);
        look();
    }

    void added(const std::string& name)
    {
        fAsked = std::time(nullptr);
        look();
        if (auto found = fRows.find(name); found != fRows.end())
            gtk_widget_grab_focus(found->second.row);
    }

    void addAddress()
    {
        const auto address = Trim(gtk_editable_get_text(GTK_EDITABLE(fAddress)));
        if (address.empty())
            return;
        std::string error;
        const auto name = Service().AddList(address, error);
        if (Refuse(ADW_ENTRY_ROW(fAddress), name.empty() && error.empty() ? "Summit cannot fetch a list from that address." : error))
            return;
        gtk_editable_set_text(GTK_EDITABLE(fAddress), "");
        added(name);
    }

    void chooseFile()
    {
        auto* chooser = gtk_file_dialog_new();
        gtk_file_dialog_set_title(chooser, "Add a Filter List or Hosts File");
        // The page can go while the dialog is open.
        gtk_file_dialog_open(chooser, GTK_WINDOW(gtk_widget_get_root(fPage)), nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* widget = GTK_WIDGET(data);
            g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, nullptr);
            g_autofree char* path = file ? g_file_get_path(file) : nullptr;
            auto* page = static_cast<ListsPage*>(g_object_get_data(G_OBJECT(widget), "summit-lists"));
            if (path && page && gtk_widget_get_root(widget))
                page->addFile(path);
            g_object_unref(widget);
        }, g_object_ref(fPage));
        g_object_unref(chooser);
    }

    void addFile(const char* path)
    {
        std::string error;
        const auto name = Service().AddListFile(path, error);
        if (!name.empty()) {
            SetSubtitle(fFile, "A filter list or hosts file");
            return added(name);
        }
        const auto why = error.empty() ? std::string("The file is not a filter list or hosts file.") : error;
        SetSubtitle(fFile, why);
        Announce(GTK_ACCESSIBLE(fFile), why.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_HIGH);
    }

    void remove(const std::string& name)
    {
        const auto found = fRows.find(name);
        if (found == fRows.end())
            return;
        ConfirmLoss(found->second.row, std::string("Remove “") + DisplayText(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(found->second.row)), 80) + "”?",
            "Its rules no longer apply.", "_Remove", [this, name] {
                Service().RemoveList(name);
                look();
                gtk_widget_grab_focus(fAddress);
            });
    }

    GtkWidget* const fPage;
    GtkWidget* fStatus = nullptr;
    GtkWidget* fOwn = nullptr;
    GtkWidget* fAddress = nullptr;
    GtkWidget* fFile = nullptr;
    std::map<std::string, Row> fRows;
    guint fTimer = 0;
    // When the person asked for an update, until its end was said.
    int64_t fAsked = 0;
    bool fFilling = false, fBusy = false;
};

// The rows in Preferences, which the lists' page changes too.
struct Shown {
    std::vector<GtkWidget*> switches;
    GtkWidget* lists;
    guint timer;
    bool filling = false;
};

void Look(Shown& shown)
{
    shown.filling = true;
    for (size_t i = 0; i < shown.switches.size(); ++i) {
        const gboolean on = Service().SwitchOn(filterlists::HidingSwitches()[i].name);
        if (adw_switch_row_get_active(ADW_SWITCH_ROW(shown.switches[i])) != on)
            adw_switch_row_set_active(ADW_SWITCH_ROW(shown.switches[i]), on);
    }
    shown.filling = false;
    SetSubtitle(shown.lists, filterlists::Summary(ShownLists()));
}

} // namespace

void AddFilterListRows(AdwPreferencesGroup* group)
{
    // Without the blocker the service has no folder to keep a choice in.
    const bool available = Browser::shared().protections().blockerAvailable();
    auto* shown = new Shown;
    for (const auto& entry : filterlists::HidingSwitches()) {
        auto* row = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), entry.label);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), entry.text);
        gtk_widget_set_sensitive(row, available);
        g_object_set_data(G_OBJECT(row), "summit-switch", const_cast<char*>(entry.name));
        g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer data) {
            if (static_cast<Shown*>(data)->filling)
                return;
            Service().SetSwitch(static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-switch")), adw_switch_row_get_active(row));
            Look(*static_cast<Shown*>(data));
        }), shown);
        adw_preferences_group_add(group, row);
        shown->switches.push_back(row);
    }
    auto* lists = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(lists), "Filter lists");
    adw_action_row_add_suffix(ADW_ACTION_ROW(lists), gtk_image_new_from_icon_name("go-next-symbolic"));
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(lists), TRUE);
    gtk_widget_set_sensitive(lists, available);
    g_signal_connect(lists, "activated", G_CALLBACK(+[](GtkWidget* row, gpointer) {
        if (auto* dialog = gtk_widget_get_ancestor(row, ADW_TYPE_PREFERENCES_DIALOG))
            adw_preferences_dialog_push_subpage(ADW_PREFERENCES_DIALOG(dialog), ListsPage::make());
    }), nullptr);
    adw_preferences_group_add(group, lists);
    shown->lists = lists;
    Look(*shown);
    shown->timer = g_timeout_add_seconds(2, [](gpointer data) -> gboolean {
        auto* shown = static_cast<Shown*>(data);
        if (gtk_widget_get_mapped(shown->lists))
            Look(*shown);
        return G_SOURCE_CONTINUE;
    }, shown);
    g_signal_connect(lists, "map", G_CALLBACK(+[](GtkWidget*, gpointer data) { Look(*static_cast<Shown*>(data)); }), shown);
    // With the group, which outlives its rows.
    g_object_set_data_full(G_OBJECT(group), "summit-filter-lists", shown, [](gpointer data) {
        auto* shown = static_cast<Shown*>(data);
        g_source_remove(shown->timer);
        delete shown;
    });
}

} // namespace summit::gnome
