// Preferences › General › Browsing: the tools of common/PageTools.cpp (#719,
// #720, #732, #739). docs/linux.md.
#include "Preferences.h"

#include "common/Browser.h"

using summit::desktop::Browser;

namespace summit::gnome {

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
}

} // namespace summit::gnome
