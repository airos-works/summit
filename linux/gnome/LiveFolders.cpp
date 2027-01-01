// Summit for GNOME: live folders under the vertical tabs (#737,
// docs/live-folders.md). The lists and when they are asked for are
// common/LiveFolders.cpp's.
#include "Announce.h"
#include "BrowserWindow.h"

#include "common/LiveFolders.h"

#include <memory>

using summit::desktop::Browser;
namespace live = summit::live;

namespace summit::gnome {
namespace {

desktop::LiveFolders& folders() { return Browser::shared().liveFolders(); }

const live::Folder* Find(const std::string& id)
{
    for (const auto& folder : folders().folders())
        if (folder.id == id)
            return &folder;
    return nullptr;
}

// (A feed's folder has one list; changed to a site's it begins with Mine.)
guint ListIndex(const live::Folder& folder) { return folder.service == live::Service::Feed ? 0 : static_cast<guint>(folder.list); }

GtkWidget* Label(const std::string& text, const char* style = nullptr)
{
    auto* label = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(label, TRUE);
    if (style)
        gtk_widget_add_css_class(label, style);
    return label;
}

struct FolderDialog : std::enable_shared_from_this<FolderDialog> {
    live::Folder folder;
    std::string here; // the window's space
    std::function<void(bool added)> saved;
    AdwDialog* dialog = nullptr;
    GtkWidget *name, *service, *host, *kind, *list, *query, *feed, *drafts, *space, *problem;
    std::vector<std::pair<std::string, std::string>> feeds;

    void read()
    {
        folder.name = gtk_editable_get_text(GTK_EDITABLE(name));
        folder.service = static_cast<live::Service>(adw_combo_row_get_selected(ADW_COMBO_ROW(service)));
        folder.host = gtk_editable_get_text(GTK_EDITABLE(host));
        folder.kind = adw_combo_row_get_selected(ADW_COMBO_ROW(kind)) ? live::Kind::Issues : live::Kind::Pulls;
        folder.list = static_cast<live::List>(adw_combo_row_get_selected(ADW_COMBO_ROW(list)));
        folder.query = gtk_editable_get_text(GTK_EDITABLE(query));
        folder.hideDrafts = adw_switch_row_get_active(ADW_SWITCH_ROW(drafts));
        if (folder.service == live::Service::Feed) {
            const guint chosen = adw_combo_row_get_selected(ADW_COMBO_ROW(feed));
            folder.query = chosen < feeds.size() ? feeds[chosen].first : std::string();
            folder.list = live::List::Query;
        }
        folder.space = adw_combo_row_get_selected(ADW_COMBO_ROW(space)) ? here : "";
    }
    void update()
    {
        read();
        const bool lab = folder.service == live::Service::GitLab;
        gtk_widget_set_visible(host, lab);
        const bool site = folder.service != live::Service::Feed;
        gtk_widget_set_visible(kind, site);
        gtk_widget_set_visible(list, site);
        gtk_widget_set_visible(drafts, site && folder.kind == live::Kind::Pulls);
        gtk_widget_set_visible(feed, !site);
        gtk_widget_set_visible(query, site && folder.list == live::List::Query);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(query), lab ? "Project, such as group/name" : "Search, such as repo:owner/name label:bug");
        gtk_widget_set_visible(problem, FALSE);
    }
    void save()
    {
        read();
        const bool added = folder.id.empty();
        const bool none = folder.service == live::Service::Feed && feeds.empty();
        if (const auto wrong = none ? std::string("Summit follows no feed yet. The button for a page's feed, in the address field, adds one.") : folders().save(folder);
            !wrong.empty()) {
            gtk_label_set_text(GTK_LABEL(problem), wrong.c_str());
            gtk_widget_set_visible(problem, TRUE);
            Announce(GTK_ACCESSIBLE(problem), wrong.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_HIGH);
            return;
        }
        const auto done = saved;
        adw_dialog_close(dialog);
        done(added);
    }
};

} // namespace

void BrowserWindow::editLiveFolder(const std::string& id)
{
    if (fModel->isPrivate() || !fModel->webApp().empty()) {
        toast("Live folders are in ordinary windows.");
        return;
    }
    auto state = std::make_shared<FolderDialog>();
    if (const auto* existing = Find(id))
        state->folder = *existing;
    else if (!id.empty())
        return;
    const auto folder = state->folder;
    // The space it has, also when another one shows now.
    state->here = folder.space.empty() ? fModel->activeSpace().id : folder.space;
    state->saved = [this](bool added) {
        const auto& profile = Browser::shared().profile();
        if (added && (!profile.verticalTabs || profile.verticalTabsCollapsed))
            actionNotice("Live folders show in the vertical tabs.", { { "Show Vertical Tabs", [] {
                Browser::shared().setVerticalTabs(true);
                Browser::shared().setVerticalTabsCollapsed(false);
            } } });
    };
    auto* self = state.get();
    auto* dialog = adw_dialog_new();
    self->dialog = dialog;
    adw_dialog_set_title(dialog, id.empty() ? "New Live Folder" : "Edit Live Folder");
    // Grows with the line that tells a problem; the clamp has its width.
    adw_dialog_set_follows_content_size(dialog, TRUE);
    auto* header = adw_header_bar_new();
    adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(header), FALSE);
    adw_header_bar_set_show_start_title_buttons(ADW_HEADER_BAR(header), FALSE);
    auto* cancel = gtk_button_new_with_mnemonic("_Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(adw_dialog_close), dialog);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), cancel);
    auto* save = gtk_button_new_with_mnemonic(id.empty() ? "_Add" : "_Save");
    gtk_widget_add_css_class(save, "suggested-action");
    g_signal_connect_swapped(save, "clicked", G_CALLBACK(+[](FolderDialog* self) { self->save(); }), self);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), save);

    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Lists pull requests or issues, asked from the site with the sign-in Summit has there and refreshed every five minutes while it shows, "
        "or the newest posts of a feed Summit follows.");
    auto choice = [&](const char* title, std::initializer_list<const char*> names, guint selected) {
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        auto* model = gtk_string_list_new(nullptr);
        for (const char* each : names)
            gtk_string_list_append(model, each);
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(model));
        g_object_unref(model);
        adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        return row;
    };
    auto field = [&](const char* title, const std::string& text) {
        auto* row = adw_entry_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        gtk_editable_set_text(GTK_EDITABLE(row), text.c_str());
        g_signal_connect_swapped(row, "entry-activated", G_CALLBACK(+[](FolderDialog* self) { self->save(); }), self);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        return row;
    };
    self->service = choice("Service", { "GitHub", "GitLab", "A feed" }, static_cast<guint>(folder.service));
    self->host = field("Server (empty for gitlab.com)", folder.host);
    self->kind = choice("List", { "Pull or merge requests", "Issues" }, folder.kind == live::Kind::Issues);
    self->list = choice("Which", { "Mine", "Reviews for me", "Assigned to me", "A search or project" }, ListIndex(folder));
    const bool ofFeed = folder.service == live::Service::Feed;
    self->query = field("Search", ofFeed ? std::string() : folder.query);
    self->feeds = folders().feeds();
    self->feed = choice("Feed", {}, 0);
    auto* titles = gtk_string_list_new(nullptr);
    guint followed = self->feeds.empty() || !ofFeed ? 0 : GTK_INVALID_LIST_POSITION;
    for (guint i = 0; i < self->feeds.size(); ++i) {
        gtk_string_list_append(titles, self->feeds[i].second.c_str());
        if (ofFeed && self->feeds[i].first == folder.query)
            followed = i;
    }
    adw_combo_row_set_model(ADW_COMBO_ROW(self->feed), G_LIST_MODEL(titles));
    g_object_unref(titles);
    adw_combo_row_set_selected(ADW_COMBO_ROW(self->feed), followed);
    self->drafts = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->drafts), "Hide drafts");
    adw_switch_row_set_active(ADW_SWITCH_ROW(self->drafts), folder.hideDrafts);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), self->drafts);
    self->name = field("Name (optional)", folder.name);
    self->space = choice("Show in", { "Every space", folder.space.empty() ? "This space" : "One space" }, !folder.space.empty());
    gtk_widget_set_visible(self->space, Browser::shared().spaces().size() > 1);
    self->problem = Label("", "error");
    gtk_label_set_wrap(GTK_LABEL(self->problem), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(self->problem), PANGO_ELLIPSIZE_NONE);
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    for (auto* set : { gtk_widget_set_margin_top, gtk_widget_set_margin_bottom, gtk_widget_set_margin_start, gtk_widget_set_margin_end })
        set(box, 18);
    gtk_box_append(GTK_BOX(box), group);
    gtk_box_append(GTK_BOX(box), self->problem);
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
    for (auto* row : { self->service, self->kind, self->list })
        g_signal_connect_swapped(row, "notify::selected", G_CALLBACK(+[](FolderDialog* self) { self->update(); }), self);
    self->update();
    g_object_set_data_full(G_OBJECT(dialog), "summit-folder", new std::shared_ptr<FolderDialog>(state),
        [](gpointer data) { delete static_cast<std::shared_ptr<FolderDialog>*>(data); });
    adw_dialog_present(dialog, GTK_WIDGET(fWindow));
}

GtkWidget* BrowserWindow::buildLiveFolders()
{
    fLiveFolders = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(fLiveFolders, "summit-live");
    gtk_widget_set_visible(fLiveFolders, FALSE);
    static bool styled = false;
    if (!std::exchange(styled, true)) {
        auto* css = gtk_css_provider_new();
        // GTK repaints what a text measures, which can be a pixel row less than it draws: marks stayed where rows had
        // been. With a background, too faint to see, it is the whole list. (Below 1/255 GTK leaves it out.)
        gtk_css_provider_load_from_string(css, ".summit-live { padding: 6px; background-color: alpha(@window_fg_color, 0.006); } .summit-live button { padding: 4px 8px; font-weight: normal; }"
                                               ".summit-live .folder { font-weight: bold; }"
                                               ".summit-live .merged { color: mix(@purple_3, @window_fg_color, 0.45); }");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(css);
    }
    auto add = [this](const char* name, void (*run)(BrowserWindow*, const std::string&)) {
        auto* action = g_simple_action_new(name, G_VARIANT_TYPE_STRING);
        g_object_set_data(G_OBJECT(action), "summit-run", reinterpret_cast<gpointer>(run));
        g_signal_connect(action, "activate", G_CALLBACK(+[](GSimpleAction* action, GVariant* id, BrowserWindow* self) {
            reinterpret_cast<void (*)(BrowserWindow*, const std::string&)>(g_object_get_data(G_OBJECT(action), "summit-run"))(self, g_variant_get_string(id, nullptr));
        }), this);
        g_action_map_add_action(G_ACTION_MAP(fWindow), G_ACTION(action));
        g_object_unref(action);
    };
    add("live-refresh", [](BrowserWindow*, const std::string& id) { folders().refresh(id); });
    add("live-edit", [](BrowserWindow* self, const std::string& id) { self->editLiveFolder(id); });
    add("live-remove", [](BrowserWindow*, const std::string& id) { folders().remove(id); });
    add("live-page", [](BrowserWindow* self, const std::string& id) {
        if (const auto* folder = Find(id))
            folders().open(*self->fModel, live::PageURL(*folder));
    });
    return fLiveFolders;
}

void BrowserWindow::liveFoldersChanged()
{
    if (!fModel || !fLiveFolders)
        return;
    const auto& profile = Browser::shared().profile();
    const auto shown = profile.verticalTabs && !sidebarCollapsed() ? folders().foldersFor(*fModel) : std::vector<live::Folder>();
    // The keyboard's place is kept: every widget knows its key.
    std::string focused;
    if (auto* focus = gtk_window_get_focus(GTK_WINDOW(fWindow)); focus && gtk_widget_is_ancestor(focus, fLiveFolders))
        if (auto* key = static_cast<const char*>(g_object_get_data(G_OBJECT(focus), "summit-key")))
            focused = key;
    while (auto* child = gtk_widget_get_first_child(fLiveFolders))
        gtk_box_remove(GTK_BOX(fLiveFolders), child);
    gtk_widget_set_visible(fLiveFolders, !shown.empty());
    auto keyed = [&](GtkWidget* widget, const std::string& key) {
        g_object_set_data_full(G_OBJECT(widget), "summit-key", g_strdup(key.c_str()), g_free);
        if (key == focused)
            gtk_widget_grab_focus(widget);
    };
    for (const auto& folder : shown) {
        const auto& state = folders().state(folder.id);
        const std::string name = folders().name(folder);
        auto* top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        auto* head = gtk_button_new();
        gtk_widget_add_css_class(head, "flat");
        gtk_widget_add_css_class(head, "folder");
        gtk_widget_set_hexpand(head, TRUE);
        auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_append(GTK_BOX(line), gtk_image_new_from_icon_name(folder.collapsed ? "pan-end-symbolic" : "pan-down-symbolic"));
        gtk_box_append(GTK_BOX(line), Label(name));
        const size_t count = state.rows.size() + state.more;
        if (count) {
            auto* number = gtk_label_new(std::to_string(count).c_str());
            gtk_widget_add_css_class(number, "dim-label");
            gtk_box_append(GTK_BOX(line), number);
        }
        gtk_button_set_child(GTK_BUTTON(head), line);
        gtk_accessible_update_property(GTK_ACCESSIBLE(head), GTK_ACCESSIBLE_PROPERTY_LABEL,
            (name + ", live folder" + (count ? ", " + std::to_string(count) : "")).c_str(), -1);
        gtk_accessible_update_state(GTK_ACCESSIBLE(head), GTK_ACCESSIBLE_STATE_EXPANDED, !folder.collapsed, -1);
        g_object_set_data_full(G_OBJECT(head), "summit-id", g_strdup(folder.id.c_str()), g_free);
        g_signal_connect(head, "clicked", G_CALLBACK(+[](GtkWidget* head, gpointer) {
            // Later: the list is made again, this button with it.
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<std::string> id(static_cast<std::string*>(data));
                if (const auto* folder = Find(*id))
                    folders().setCollapsed(*id, !folder->collapsed);
            }, new std::string(static_cast<const char*>(g_object_get_data(G_OBJECT(head), "summit-id"))));
        }), nullptr);
        auto* menu = g_menu_new();
        auto item = [&](const char* label, const char* action) {
            auto* each = g_menu_item_new(label, nullptr);
            g_menu_item_set_action_and_target(each, action, "s", folder.id.c_str());
            g_menu_append_item(menu, each);
            g_object_unref(each);
        };
        item("Refresh", "win.live-refresh");
        item(folder.service == live::Service::Feed ? "Open Feeds" : folder.service == live::Service::GitLab ? "Open the List on GitLab"
            : "Open the List on GitHub", "win.live-page");
        item("Edit…", "win.live-edit");
        item("Remove", "win.live-remove");
        auto* more = gtk_menu_button_new();
        gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(more), "view-more-symbolic");
        gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(more), G_MENU_MODEL(menu));
        gtk_widget_add_css_class(more, "flat");
        gtk_widget_set_tooltip_text(more, "Folder Menu");
        gtk_accessible_update_property(GTK_ACCESSIBLE(more), GTK_ACCESSIBLE_PROPERTY_LABEL, ("Menu of " + name).c_str(), -1);
        auto* press = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(press), GDK_BUTTON_SECONDARY);
        g_signal_connect_object(press, "pressed", G_CALLBACK(+[](GtkGestureClick*, int, double, double, GtkMenuButton* more) { gtk_menu_button_popup(more); }),
            more, G_CONNECT_DEFAULT);
        gtk_widget_add_controller(head, GTK_EVENT_CONTROLLER(press));
        g_object_unref(menu);
        gtk_box_append(GTK_BOX(top), head);
        gtk_box_append(GTK_BOX(top), more);
        gtk_box_append(GTK_BOX(fLiveFolders), top);
        keyed(head, folder.id);
        if (folder.collapsed)
            continue;
        auto row = [&](const std::string& title, const std::string& detail, const std::string& url, const char* style) {
            auto* button = gtk_button_new();
            gtk_widget_add_css_class(button, "flat");
            auto* lines = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            gtk_box_append(GTK_BOX(lines), Label(title));
            if (!detail.empty()) {
                auto* second = Label(detail, "caption");
                gtk_widget_add_css_class(second, style);
                gtk_box_append(GTK_BOX(lines), second);
            }
            gtk_widget_set_margin_start(lines, 16);
            gtk_button_set_child(GTK_BUTTON(button), lines);
            gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, (detail.empty() ? title : title + ", " + detail).c_str(), -1);
            g_object_set_data_full(G_OBJECT(button), "summit-url", g_strdup(url.c_str()), g_free);
            g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkWidget* button, BrowserWindow* self) {
                folders().open(*self->fModel, static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-url")));
            }), this);
            auto* middle = gtk_gesture_click_new();
            gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(middle), GDK_BUTTON_MIDDLE);
            g_signal_connect(middle, "pressed", G_CALLBACK(+[](GtkGestureClick* click, int, double, double, BrowserWindow* self) {
                auto* button = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(click));
                folders().open(*self->fModel, static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-url")), true);
            }), this);
            gtk_widget_add_controller(button, GTK_EVENT_CONTROLLER(middle));
            gtk_box_append(GTK_BOX(fLiveFolders), button);
            keyed(button, folder.id + " " + url);
            return button;
        };
        for (const auto& each : state.rows) {
            const std::string status = live::StateName(each.state);
            // A post has its author instead.
            const bool post = each.state == live::Row::State::Post;
            auto* button = row(each.title, post ? each.author : status + " · " + each.place, each.url, each.state == live::Row::State::Open ? "success"
                : each.state == live::Row::State::Closed ? "error" : each.state == live::Row::State::Merged ? "merged" : "dim-label");
            std::string tip = post ? each.title : each.title + "\n" + each.place + " · " + status;
            if (!each.author.empty())
                tip += "\nBy " + each.author;
            if (each.comments > 0)
                tip += " · " + std::to_string(each.comments) + (each.comments == 1 ? " comment" : " comments");
            gtk_widget_set_tooltip_text(button, tip.c_str());
        }
        if (state.more)
            row(std::to_string(state.more) + " more", {}, live::PageURL(folder), "dim-label");
        if (const auto text = folders().message(folder); !text.empty()) {
            auto* note = Label(text, "dim-label");
            gtk_label_set_wrap(GTK_LABEL(note), TRUE);
            gtk_label_set_ellipsize(GTK_LABEL(note), PANGO_ELLIPSIZE_NONE);
            gtk_widget_set_margin_start(note, 24);
            gtk_widget_set_margin_bottom(note, 6);
            gtk_box_append(GTK_BOX(fLiveFolders), note);
            if (state.status == live::State::Status::SignedOut)
                row("Open the Sign-in Page", {}, live::PageURL(folder), "dim-label");
        }
    }
}

} // namespace summit::gnome
