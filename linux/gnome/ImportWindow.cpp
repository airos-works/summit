// Summit for GNOME: Import from Another Browser (#726). What it finds and
// reads is core/BrowserImport's, where it goes common/ImportJob's; nothing is
// read before Import is pressed.
#include "Announce.h"
#include "BrowserWindow.h"

#include "common/ImportJob.h"
#include "common/SidebarFile.h"

#include <algorithm>
#include <memory>

using summit::desktop::Browser;
using summit::desktop::ImportJob;
using summit::desktop::SidebarFile;
namespace importing = summit::importing;

namespace summit::gnome {
namespace {

constexpr importing::Kind kKinds[] = { importing::BookmarksAndHistory, importing::OpenTabs, importing::Passwords, importing::Cookies };

// A line of its own; ICON may be null.
GtkWidget* LineRow(const std::string& line, const char* icon)
{
    auto* row = adw_action_row_new();
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), line.c_str());
    adw_action_row_set_title_lines(ADW_ACTION_ROW(row), 0);
    if (icon) {
        auto* image = gtk_image_new_from_icon_name(icon);
        gtk_accessible_update_state(GTK_ACCESSIBLE(image), GTK_ACCESSIBLE_STATE_HIDDEN, TRUE, -1);
        adw_action_row_add_prefix(ADW_ACTION_ROW(row), image);
    }
    return row;
}

struct ImportWindow : std::enable_shared_from_this<ImportWindow> {
    std::vector<importing::Source> sources;
    std::shared_ptr<ImportJob> job;
    uint64_t window = 0;
    bool closed = false;
    AdwDialog* dialog = nullptr;
    GtkWidget *stack = nullptr, *source = nullptr, *start = nullptr, *cancel = nullptr, *results = nullptr;
    std::vector<std::pair<importing::Kind, GtkWidget*>> kinds;
    GtkWidget *kindGroup = nullptr, *fileGroup = nullptr, *working = nullptr;
    std::vector<GtkWidget*> resultGroups;
    // A sidebar's file (#1039): null without the profile's pins.
    std::shared_ptr<SidebarFile> sidebar;
    GtkWidget *sidebarGroup = nullptr, *sidebarFile = nullptr, *partGroup = nullptr, *contentGroup = nullptr, *undoRow = nullptr;
    std::vector<GtkWidget*> profiles, parts, options, contents;
    bool reading = false, updating = false;

    const importing::Source* chosen() const
    {
        const guint index = adw_combo_row_get_selected(ADW_COMBO_ROW(source));
        return index < sources.size() ? &sources[index] : nullptr;
    }
    uint32_t wanted() const
    {
        uint32_t all = 0;
        for (const auto& [kind, row] : kinds)
            if (gtk_widget_get_visible(row) && adw_switch_row_get_active(ADW_SWITCH_ROW(row)))
                all |= kind;
        return all;
    }
    void update()
    {
        const auto* from = chosen();
        for (const auto& [kind, row] : kinds)
            gtk_widget_set_visible(row, from && (from->kinds & kind));
        gtk_widget_set_visible(kindGroup, from != nullptr);
        gtk_widget_set_visible(fileGroup, !fromSidebar());
        gtk_widget_set_sensitive(start, from && wanted());
        if (sidebarGroup)
            updateSidebar();
    }

    // ------------------------------------------------ a sidebar's file

    bool fromSidebar() const { return sidebarGroup && !chosen(); }
    void addSidebar(AdwPreferencesPage* page)
    {
        sidebarGroup = adw_preferences_group_new();
        sidebarFile = adw_action_row_new();
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(sidebarFile), TRUE);
        adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(sidebarFile), 0);
        adw_action_row_add_suffix(ADW_ACTION_ROW(sidebarFile), gtk_image_new_from_icon_name("document-open-symbolic"));
        g_signal_connect(sidebarFile, "activated", G_CALLBACK(+[](GtkWidget*, ImportWindow* self) { self->chooseSidebar(); }), this);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(sidebarGroup), sidebarFile);
        adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(sidebarGroup));
        // Arc's profiles, when there are more, then what to take.
        partGroup = adw_preferences_group_new();
        adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(partGroup), "What to Import");
        const auto add = [this](std::vector<GtkWidget*>& all) {
            auto* row = adw_switch_row_new();
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            adw_action_row_set_title_lines(ADW_ACTION_ROW(row), 0);
            adw_switch_row_set_active(ADW_SWITCH_ROW(row), TRUE);
            g_signal_connect_swapped(row, "notify::active", G_CALLBACK(+[](ImportWindow* self) { self->update(); }), this);
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(partGroup), row);
            all.push_back(row);
        };
        for (size_t i = 0; i < SidebarFile::kMostProfiles; ++i)
            add(profiles);
        for (size_t i = 0; i < std::size(SidebarFile::kParts); ++i)
            add(parts);
        for (size_t i = 0; i < std::size(SidebarFile::kOptions); ++i) {
            add(options);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(options[i]), SidebarFile::kOptions[i]);
            adw_switch_row_set_active(ADW_SWITCH_ROW(options[i]), FALSE);
        }
        adw_action_row_set_subtitle(ADW_ACTION_ROW(options[1]), SidebarFile::kContainersNote);
        adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(partGroup));
        contentGroup = adw_preferences_group_new();
        adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(contentGroup), "What the File Brings");
        adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(contentGroup));
    }
    SidebarFile::Choice choice() const
    {
        SidebarFile::Choice choice;
        for (size_t i = 0; sidebar && i < sidebar->profiles().size(); ++i)
            choice.profiles.push_back(adw_switch_row_get_active(ADW_SWITCH_ROW(profiles[i])));
        for (size_t i = 0; i < parts.size(); ++i)
            choice.parts[i] = adw_switch_row_get_active(ADW_SWITCH_ROW(parts[i]));
        for (size_t i = 0; i < options.size(); ++i)
            choice.options[i] = gtk_widget_get_visible(options[i]) && adw_switch_row_get_active(ADW_SWITCH_ROW(options[i]));
        return choice;
    }
    void updateSidebar()
    {
        if (updating)
            return;
        const bool on = fromSidebar();
        gtk_widget_set_visible(sidebarGroup, on);
        gtk_widget_set_visible(partGroup, on && sidebar);
        gtk_widget_set_visible(contentGroup, on && sidebar);
        gtk_widget_set_sensitive(sidebarFile, !reading);
        gtk_widget_set_sensitive(source, !reading);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(sidebarFile), reading ? "Reading the File…" : sidebar ? "Choose Another File…" : "Choose File…");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(sidebarFile), sidebar ? "" : SidebarFile::places().c_str());
        if (!on || !sidebar)
            return;
        for (size_t i = 0; i < options.size(); ++i)
            gtk_widget_set_visible(options[i], sidebar->hasOption(i, choice()));
        const auto what = choice();
        const auto names = sidebar->profiles();
        for (size_t i = 0; i < profiles.size(); ++i) {
            gtk_widget_set_visible(profiles[i], i < names.size());
            if (i < names.size())
                adw_preferences_row_set_title(ADW_PREFERENCES_ROW(profiles[i]), names[i].c_str());
        }
        bool any = false;
        for (size_t i = 0; i < parts.size(); ++i) {
            const size_t count = sidebar->count(i, what);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(parts[i]), sidebar->partLabel(i, what).c_str());
            gtk_widget_set_sensitive(parts[i], count > 0);
            any |= count && what.parts[i];
        }
        gtk_widget_set_sensitive(start, any);
        for (auto* row : std::exchange(contents, {}))
            adw_preferences_group_remove(ADW_PREFERENCES_GROUP(contentGroup), row);
        g_auto(GStrv) lines = g_strsplit(sidebar->text(what).c_str(), "\n", -1);
        for (char** line = lines; *line; ++line)
            if (**line) {
                contents.push_back(LineRow(*line, nullptr));
                adw_preferences_group_add(ADW_PREFERENCES_GROUP(contentGroup), contents.back());
            }
    }
    void chooseSidebar()
    {
        auto* chooser = gtk_file_dialog_new();
        gtk_file_dialog_set_title(chooser, "Choose Arc’s File");
        auto* filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
        for (const char* suffix : { "json", "" }) {
            auto* filter = gtk_file_filter_new();
            gtk_file_filter_set_name(filter, *suffix ? "Arc’s sidebar" : "All files");
            if (*suffix)
                for (const char* each : { suffix, "md" })
                    gtk_file_filter_add_suffix(filter, each);
            else
                gtk_file_filter_add_pattern(filter, "*");
            g_list_store_append(filters, filter);
            g_object_unref(filter);
        }
        gtk_file_dialog_set_filters(chooser, G_LIST_MODEL(filters));
        g_object_unref(filters);
        gtk_file_dialog_open(chooser, GTK_WINDOW(gtk_widget_get_root(GTK_WIDGET(dialog))), nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::shared_ptr<ImportWindow>> self(static_cast<std::shared_ptr<ImportWindow>*>(data));
            g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, nullptr);
            if (file && !(*self)->closed)
                (*self)->readSidebar(file);
        }, new std::shared_ptr<ImportWindow>(shared_from_this()));
        g_object_unref(chooser);
    }
    // Once, to read; neither its path nor what is in it is logged.
    void readSidebar(GFile* file)
    {
        g_autofree char* path = g_file_get_path(file);
        if (!path || reading)
            return;
        sidebar.reset();
        reading = true;
        adw_combo_row_set_selected(ADW_COMBO_ROW(source), guint(sources.size()));
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(sidebarGroup), SidebarFile::about().c_str());
        show("choose");
        update();
        auto read = std::make_shared<std::shared_ptr<SidebarFile>>();
        *read = SidebarFile::open(path, [self = shared_from_this(), read] {
            self->reading = false;
            if (!self->closed)
                self->sidebarRead(std::move(*read));
        });
    }
    void sidebarRead(std::shared_ptr<SidebarFile> file)
    {
        std::string said = file->problem();
        if (file->good()) {
            sidebar = std::move(file);
            said = "The file was read. " + sidebar->summary() + ".";
            updating = true; // once for all of them
            for (auto* rows : { &profiles, &parts })
                for (auto* row : *rows)
                    adw_switch_row_set_active(ADW_SWITCH_ROW(row), TRUE);
            for (auto* row : options)
                adw_switch_row_set_active(ADW_SWITCH_ROW(row), FALSE);
            updating = false;
        } else
            adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(sidebarGroup), said.c_str());
        update();
        Announce(GTK_ACCESSIBLE(dialog), said.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
        gtk_widget_grab_focus(sidebar ? start : sidebarFile);
    }
    // DO in a moment: what says that it runs is on the screen before hundreds
    // of tabs keep the windows busy.
    void soon(void (ImportWindow::*act)())
    {
        struct Soon {
            std::shared_ptr<ImportWindow> self;
            void (ImportWindow::*act)();
        };
        g_timeout_add_once(100, [](gpointer data) {
            std::unique_ptr<Soon> soon(static_cast<Soon*>(data));
            ((*soon->self).*(soon->act))();
        }, new Soon { shared_from_this(), act });
    }
    void storeSidebar()
    {
        sidebar->store(choice(), window);
        clearResults();
        addResults("Imported", { sidebar->said() }, "object-select-symbolic");
        addResults("Notes", sidebar->notes(), "dialog-information-symbolic");
        if (sidebar->canUndo()) {
            auto* group = adw_preferences_group_new();
            undoRow = LineRow("Undo Import", "edit-undo-symbolic");
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(undoRow), TRUE);
            g_signal_connect(undoRow, "activated", G_CALLBACK(+[](GtkWidget* row, ImportWindow* self) {
                adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Undoing…");
                gtk_widget_set_sensitive(row, FALSE);
                self->soon(&ImportWindow::undoSidebar);
            }), this);
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), undoRow);
            addResultGroup(group);
        }
        if (!closed)
            showResults(sidebar->opened(), sidebar->said());
    }
    void undoSidebar()
    {
        const auto said = sidebar->undo();
        if (closed)
            return;
        clearResults();
        addResults("Undone", { said }, "edit-undo-symbolic");
        if (cancel)
            gtk_widget_grab_focus(cancel);
        Announce(GTK_ACCESSIBLE(results), said.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
    }

    // ------------------------------------------------ what came of it

    void addResultGroup(GtkWidget* group)
    {
        adw_preferences_page_add(ADW_PREFERENCES_PAGE(results), ADW_PREFERENCES_GROUP(group));
        resultGroups.push_back(group);
    }
    void addResults(const char* title, const std::vector<std::string>& lines, const char* icon)
    {
        if (lines.empty())
            return;
        auto* box = adw_preferences_group_new();
        adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(box), title);
        for (const auto& line : lines)
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(box), LineRow(line, icon));
        addResultGroup(box);
    }
    void clearResults()
    {
        for (auto* group : std::exchange(resultGroups, {}))
            adw_preferences_page_remove(ADW_PREFERENCES_PAGE(results), ADW_PREFERENCES_GROUP(group));
    }
    void show(const char* page)
    {
        gtk_stack_set_visible_child_name(GTK_STACK(stack), page);
        const bool choosing = !strcmp(page, "choose"), done = !strcmp(page, "done");
        gtk_widget_set_visible(start, choosing && (sidebarGroup || !sources.empty()));
        gtk_widget_set_sensitive(cancel, strcmp(page, "working") || !fromSidebar());
        gtk_button_set_label(GTK_BUTTON(cancel), done ? "Close" : "Cancel");
    }
    void run()
    {
        if (fromSidebar() && sidebar) {
            adw_status_page_set_description(ADW_STATUS_PAGE(working), nullptr);
            show("working");
            soon(&ImportWindow::storeSidebar);
            return;
        }
        const auto* from = chosen();
        const auto what = wanted();
        if (!from || !what || job)
            return;
        show("working");
        gtk_widget_grab_focus(cancel);
        auto self = shared_from_this();
        job = ImportJob::start(*from, what, [self](bool again) { self->askPassword(again); }, [self](const ImportJob::Report& report) {
            self->job.reset();
            if (!self->closed)
                self->finished(report);
        });
    }
    void askPassword(bool again)
    {
        if (closed || !job)
            return;
        auto* ask = adw_alert_dialog_new("Primary Password",
            again ? "That password was not right. Try again, or skip the passwords." : "This profile’s passwords are protected with a primary password.");
        adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(ask), "skip", "_Skip Passwords", "ok", "_Continue", nullptr);
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(ask), "ok", ADW_RESPONSE_SUGGESTED);
        adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(ask), "ok");
        adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(ask), "skip");
        auto* list = gtk_list_box_new();
        gtk_widget_add_css_class(list, "boxed-list");
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
        auto* entry = adw_password_entry_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(entry), "Primary password");
        gtk_list_box_append(GTK_LIST_BOX(list), entry);
        adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(ask), list);
        g_object_set_data(G_OBJECT(ask), "summit-entry", entry);
        g_signal_connect(entry, "entry-activated", G_CALLBACK(+[](GtkWidget*, AdwDialog* ask) {
            g_signal_emit_by_name(ask, "response::ok", "ok");
            adw_dialog_force_close(ask);
        }), ask);
        g_signal_connect_data(ask, "response", G_CALLBACK(+[](AdwAlertDialog* ask, const char* response, gpointer data) {
            auto& self = *static_cast<std::shared_ptr<ImportWindow>*>(data);
            // Once: Return answers, and closing would again.
            if (!self->job || g_object_get_data(G_OBJECT(ask), "summit-answered"))
                return;
            g_object_set_data(G_OBJECT(ask), "summit-answered", GINT_TO_POINTER(1));
            auto* entry = GTK_EDITABLE(g_object_get_data(G_OBJECT(ask), "summit-entry"));
            self->job->answerPassword(!strcmp(response, "ok") ? std::optional<std::string>(gtk_editable_get_text(entry)) : std::nullopt);
            gtk_editable_set_text(entry, "");
        }), new std::shared_ptr<ImportWindow>(shared_from_this()), [](gpointer data, GClosure*) { delete static_cast<std::shared_ptr<ImportWindow>*>(data); },
            GConnectFlags(0));
        adw_dialog_set_focus(ADW_DIALOG(ask), entry);
        adw_dialog_present(ADW_DIALOG(ask), GTK_WIDGET(dialog));
    }
    void finished(const ImportJob::Report& report)
    {
        if (report.cancelled) {
            show("choose");
            return;
        }
        addResults("Imported", report.done, "object-select-symbolic");
        addResults("Left Out", report.notes, "dialog-information-symbolic");
        if (report.engine) {
            auto* box = adw_preferences_group_new();
            adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(box), "Search Engine");
            auto* row = adw_action_row_new();
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), report.engineText.c_str());
            adw_action_row_set_title_lines(ADW_ACTION_ROW(row), 0);
            auto* use = gtk_button_new_with_label(("Use " + report.engine->name).c_str());
            // Whole up to 20 characters: an ellipsized label gives way to the
            // row's title otherwise.
            auto* label = GTK_LABEL(gtk_button_get_child(GTK_BUTTON(use)));
            gtk_label_set_ellipsize(label, PANGO_ELLIPSIZE_END);
            gtk_label_set_width_chars(label, std::min<int>(20, g_utf8_strlen(gtk_label_get_text(label), -1)));
            gtk_label_set_max_width_chars(label, 20);
            gtk_widget_set_valign(use, GTK_ALIGN_CENTER);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), use);
            g_object_set_data(G_OBJECT(use), "summit-row", row);
            using Engine = importing::FoundEngine;
            g_signal_connect_data(use, "clicked", G_CALLBACK(+[](GtkWidget* use, gpointer engine) {
                const auto said = ImportJob::useEngine(*static_cast<Engine*>(engine));
                auto* row = GTK_WIDGET(g_object_get_data(G_OBJECT(use), "summit-row"));
                adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), said.c_str());
                Announce(GTK_ACCESSIBLE(row), said.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
                gtk_widget_set_visible(use, FALSE);
            }), new Engine(*report.engine), [](gpointer engine, GClosure*) { delete static_cast<Engine*>(engine); }, GConnectFlags(0));
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(box), row);
            addResultGroup(box);
        }
        showResults(report.window, report.notes.empty() ? "Import finished." : "Import finished. Some things were left out.");
    }
    // opened: a new window for the tabs, 0 for none.
    void showResults(uint64_t opened, const std::string& said)
    {
        // It is in front now: the report goes there.
        if (auto* front = opened ? BrowserWindow::fromWindowId(opened) : nullptr) {
            auto* page = GTK_WIDGET(g_object_ref(results));
            gtk_stack_remove(GTK_STACK(stack), page);
            auto* over = adw_dialog_new();
            adw_dialog_set_title(over, "Import from Another Browser");
            adw_dialog_set_content_width(over, 500);
            adw_dialog_set_content_height(over, undoRow ? 480 : 360);
            auto* view = adw_toolbar_view_new();
            adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
            adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), page);
            g_object_unref(page);
            adw_dialog_set_child(over, view);
            // (Undo Import is on it.)
            const auto self = shared_from_this();
            keepFor(over);
            adw_dialog_force_close(dialog);
            closed = false;
            cancel = nullptr;
            dialog = over;
            adw_dialog_present(over, GTK_WIDGET(front->gtkWindow()));
            Announce(GTK_ACCESSIBLE(over), said.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
            return;
        }
        show("done");
        gtk_widget_grab_focus(cancel);
        Announce(GTK_ACCESSIBLE(dialog), said.c_str(), GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
    }
    // This lives as long as the dialog.
    void keepFor(AdwDialog* shown)
    {
        g_object_set_data_full(G_OBJECT(shown), "summit-import", new std::shared_ptr<ImportWindow>(shared_from_this()),
            [](gpointer data) { delete static_cast<std::shared_ptr<ImportWindow>*>(data); });
        g_signal_connect(shown, "closed", G_CALLBACK(+[](AdwDialog*, ImportWindow* self) {
            self->closed = true;
            if (self->job)
                self->job->cancel();
        }), this);
    }
};

} // namespace

void BrowserWindow::showImport()
{
    auto state = std::make_shared<ImportWindow>();
    state->sources = importing::FindSources();
    state->window = fModel->id();
    auto* self = state.get();
    auto* dialog = adw_dialog_new();
    self->dialog = dialog;
    adw_dialog_set_title(dialog, "Import from Another Browser");
    adw_dialog_set_content_width(dialog, 500);
    adw_dialog_set_content_height(dialog, 540);

    auto* header = adw_header_bar_new();
    adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(header), FALSE);
    adw_header_bar_set_show_start_title_buttons(ADW_HEADER_BAR(header), FALSE);
    self->cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(self->cancel, "clicked", G_CALLBACK(adw_dialog_close), dialog);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), self->cancel);
    self->start = gtk_button_new_with_mnemonic("_Import");
    gtk_widget_add_css_class(self->start, "suggested-action");
    g_signal_connect(self->start, "clicked", G_CALLBACK(+[](GtkButton*, ImportWindow* self) { self->run(); }), self);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), self->start);

    self->stack = gtk_stack_new();
    auto fileRow = [this, dialog] {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Import from a File…");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "Bookmarks and history, such as a bookmarks file another browser exported");
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
        g_object_set_data(G_OBJECT(row), "summit-dialog", dialog);
        g_signal_connect(row, "activated", G_CALLBACK(+[](GtkWidget* row, gpointer id) {
            adw_dialog_close(ADW_DIALOG(g_object_get_data(G_OBJECT(row), "summit-dialog")));
            for (const auto& window : Browser::shared().windows())
                if (window->id() == static_cast<uint64_t>(GPOINTER_TO_SIZE(id))) {
                    Browser::shared().importBookmarksIn(*window);
                    break;
                }
        }), GSIZE_TO_POINTER(fModel->id()));
        return row;
    };
    auto* choose = adw_preferences_page_new();
    auto* from = adw_preferences_group_new();
    const bool sidebar = SidebarFile::wanted();
    if (self->sources.empty() && !sidebar)
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(from), "No other browser of yours was found on this computer.");
    self->source = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(self->source), "Browser");
    auto* names = gtk_string_list_new(nullptr);
    guint preferred = 0;
    for (size_t i = self->sources.size(); i-- > 0;)
        if (self->sources[i].lastUsed)
            preferred = i;
    for (const auto& each : self->sources)
        gtk_string_list_append(names, each.Label().c_str());
    if (sidebar)
        gtk_string_list_append(names, SidebarFile::label().c_str());
    adw_combo_row_set_model(ADW_COMBO_ROW(self->source), G_LIST_MODEL(names));
    g_object_unref(names);
    if (!self->sources.empty())
        adw_combo_row_set_selected(ADW_COMBO_ROW(self->source), preferred);
    gtk_widget_set_visible(self->source, sidebar || !self->sources.empty());
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(from), self->source);
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(choose), ADW_PREFERENCES_GROUP(from));
    auto* what = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(what), "What to Import");
    for (const auto kind : kKinds) {
        auto* row = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), importing::KindName(kind));
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), kind == importing::Passwords ? "Into the desktop’s keyring. Accounts Summit has already stay as they are."
            : kind == importing::Cookies ? "Sites see you as signed in, as in that browser." : kind == importing::OpenTabs ? "In new windows. Each loads when you go to it."
                                                                                              : "Into a folder in Other Bookmarks");
        adw_switch_row_set_active(ADW_SWITCH_ROW(row), kind == importing::BookmarksAndHistory);
        g_signal_connect_swapped(row, "notify::active", G_CALLBACK(+[](ImportWindow* self) { self->update(); }), self);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(what), row);
        self->kinds.emplace_back(kind, row);
    }
    self->kindGroup = what;
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(choose), ADW_PREFERENCES_GROUP(what));
    if (sidebar)
        self->addSidebar(ADW_PREFERENCES_PAGE(choose));
    auto* file = self->fileGroup = adw_preferences_group_new();
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(file), fileRow());
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(choose), ADW_PREFERENCES_GROUP(file));
    gtk_stack_add_named(GTK_STACK(self->stack), choose, "choose");

    auto* working = self->working = adw_status_page_new();
    adw_status_page_set_title(ADW_STATUS_PAGE(working), "Importing…");
    adw_status_page_set_description(ADW_STATUS_PAGE(working), "The desktop may ask to unlock the other browser’s keyring.");
    auto* spinner = gtk_spinner_new();
    gtk_widget_set_size_request(spinner, 32, 32);
    gtk_widget_set_halign(spinner, GTK_ALIGN_CENTER);
    gtk_spinner_start(GTK_SPINNER(spinner));
    adw_status_page_set_child(ADW_STATUS_PAGE(working), spinner);
    gtk_stack_add_named(GTK_STACK(self->stack), working, "working");
    self->results = adw_preferences_page_new();
    gtk_stack_add_named(GTK_STACK(self->stack), self->results, "done");

    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), self->stack);
    adw_dialog_set_child(dialog, view);
    g_signal_connect_swapped(self->source, "notify::selected", G_CALLBACK(+[](ImportWindow* self) { self->update(); }), self);
    self->show("choose");
    self->update();
    self->keepFor(dialog);
    if (sidebar) {
        adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(self->sidebarGroup), SidebarFile::about().c_str());
        auto* drop = gtk_drop_target_new(GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
        g_signal_connect(drop, "drop", G_CALLBACK(+[](GtkDropTarget*, const GValue* value, double, double, ImportWindow* self) -> gboolean {
            auto* files = static_cast<GSList*>(g_value_get_boxed(value));
            if (!files || files->next || !strcmp(gtk_stack_get_visible_child_name(GTK_STACK(self->stack)), "working"))
                return FALSE;
            self->readSidebar(G_FILE(files->data));
            return TRUE;
        }), self);
        gtk_widget_add_controller(view, GTK_EVENT_CONTROLLER(drop));
        // Room for its long name, and for what the file brings.
        adw_dialog_set_content_height(dialog, 720);
        auto* name = gtk_property_expression_new(GTK_TYPE_STRING_OBJECT, nullptr, "string");
        adw_combo_row_set_expression(ADW_COMBO_ROW(self->source), name);
        gtk_expression_unref(name);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(self->source), FALSE);
        adw_combo_row_set_use_subtitle(ADW_COMBO_ROW(self->source), TRUE);
        // (It follows the choice from the next one on.)
        const auto* from = self->chosen();
        adw_action_row_set_subtitle(ADW_ACTION_ROW(self->source), (from ? from->Label() : SidebarFile::label()).c_str());
        if (!self->chosen())
            adw_dialog_set_focus(dialog, self->sidebarFile);
    }
    adw_dialog_present(dialog, GTK_WIDGET(fWindow));
    if (self->sources.empty() && !sidebar)
        Announce(GTK_ACCESSIBLE(dialog), "No other browser of yours was found on this computer.", GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
}

} // namespace summit::gnome
