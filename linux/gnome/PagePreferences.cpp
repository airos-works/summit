// Preferences › General › Browsing: the tools of common/PageTools.cpp (#719,
// #720, #732, #739), and the video codecs (common/VideoCodecs.h). docs/linux.md.
#include "Preferences.h"

#include "common/Browser.h"

using summit::desktop::Browser;

namespace summit::gnome {

namespace {

// What this computer plays, with the button that installs what is missing.
struct CodecRow {
    GtkWidget *row, *install;
    int watch;

    void show() const
    {
        const auto& codecs = Browser::shared().videoCodecs();
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), codecs.status().c_str());
        gtk_widget_set_visible(install, codecs.canInstall());
    }
};

void AddVideoCodecRow(AdwPreferencesGroup* group)
{
    auto* state = new CodecRow { adw_action_row_new(), gtk_button_new_with_label("Install…"), 0 };
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(state->row), "Video codecs");
    adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(state->row), 0);
    gtk_widget_add_css_class(state->install, "suggested-action");
    g_signal_connect(state->install, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) { Browser::shared().videoCodecs().install(); }), nullptr);
    auto* help = gtk_button_new_with_label("Help");
    gtk_widget_set_tooltip_text(help, "Video codecs on Linux, at summitbrowser.works");
    g_signal_connect(help, "clicked", G_CALLBACK(+[](GtkWidget* button, gpointer) {
        // The page opens in the window under Preferences.
        if (auto* dialog = gtk_widget_get_ancestor(button, ADW_TYPE_DIALOG))
            adw_dialog_close(ADW_DIALOG(dialog));
        Browser::shared().videoCodecs().openHelp();
    }), nullptr);
    for (auto* button : { state->install, help }) {
        gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
        adw_action_row_add_suffix(ADW_ACTION_ROW(state->row), button);
    }
    state->show();
    state->watch = Browser::shared().videoCodecs().watch([state] { state->show(); });
    g_object_weak_ref(G_OBJECT(state->row), [](gpointer data, GObject*) {
        auto* state = static_cast<CodecRow*>(data);
        Browser::shared().videoCodecs().unwatch(state->watch);
        delete state;
    }, state);
    adw_preferences_group_add(group, state->row);
    Browser::shared().videoCodecs().check();
}

} // namespace

void AddPageToolRows(AdwPreferencesGroup* group)
{
    using Profile = summit::Profile;
    struct Row {
        const char *title, *subtitle;
        bool& (*setting)(Profile&);
    };
    static const Row rows[] = {
        { "Move playing videos to Picture in Picture when leaving their tab", "Videos with sound and video calls. View › Automatic Picture in Picture on This Site has exceptions.",
            [](Profile& profile) -> bool& { return profile.autoPictureInPicture.enabled; } },
        { "Show a Search button at selected text", nullptr, [](Profile& profile) -> bool& { return profile.selectionSearchButton; } },
        { "Hide the toolbar while scrolling down", "It comes back when you scroll up or point at the window's top edge.",
            [](Profile& profile) -> bool& { return profile.hideToolbarWhileScrolling; } },
        { "Dark pages", "In the dark style, sites without a dark version of their own are shown dark. View › Dark Page on This Site has exceptions.",
            [](Profile& profile) -> bool& { return profile.darkPages.enabled; } },
        { "Show help on videos that cannot be played", "When this computer has no codec for them.",
            [](Profile& profile) -> bool& { return profile.videoHelp; } },
    };
    for (const auto& row : rows) {
        auto* widget = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(widget), row.title);
        if (row.subtitle)
            adw_action_row_set_subtitle(ADW_ACTION_ROW(widget), row.subtitle);
        adw_switch_row_set_active(ADW_SWITCH_ROW(widget), row.setting(Browser::shared().profile()));
        g_signal_connect(widget, "notify::active", G_CALLBACK(+[](AdwSwitchRow* widget, GParamSpec*, const Row* row) {
            row->setting(Browser::shared().profile()) = adw_switch_row_get_active(widget);
            Browser::shared().applySettings();
            Browser::shared().saveSoon();
        }), const_cast<Row*>(&row));
        adw_preferences_group_add(group, widget);
    }
    AddVideoCodecRow(group);
}

} // namespace summit::gnome
