// Summit for GNOME: the parts of Preferences for Summit's privacy
// protections (#483), saved site permissions (#485), the proxy (#484),
// update checks (#481) and Clear History and Website Data.
#include "Preferences.h"
#include "Announce.h"
#include "ConfirmLoss.h"
#include "EntryProblem.h"

#include "core/SpaceLock.h"
#include "core/AutoFill.h"

#include "common/Browser.h"
#include "core/EntryProblems.h"
#include "common/Fingerprint.h"
#include "common/LiveFolders.h"
#include "common/OwnConnections.h"
#include "common/Passkeys.h"
#include "common/Passwords.h"
#include "common/Secrets.h"
#include "core/Address.h"
#include "core/ContentBlockerService.h"
#include "core/LogText.h"
#include "core/NetworkSettings.h"
#include "core/Profile.h"
#include "core/SinceLastVisit.h"

#include <algorithm>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using summit::desktop::Browser;

namespace summit::gnome {

namespace {

// A switch row bound to a flag of the profile; applies the settings.
GtkWidget* AddSwitch(AdwPreferencesGroup* group, const char* title, const char* subtitle, bool Profile::*field)
{
    auto* row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    if (subtitle)
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    adw_switch_row_set_active(ADW_SWITCH_ROW(row), Browser::shared().profile().*field);
    auto* member = new (bool Profile::*)(field);
    g_object_set_data_full(G_OBJECT(row), "summit-field", member, [](gpointer data) { delete static_cast<bool Profile::**>(data); });
    g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        auto field = *static_cast<bool Profile::**>(g_object_get_data(G_OBJECT(row), "summit-field"));
        Browser::shared().profile().*field = adw_switch_row_get_active(row);
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(group, row);
    return row;
}

std::string ExpiryText(int64_t until)
{
    if (!until)
        return { };
    char text[64];
    time_t time = static_cast<time_t>(until);
    struct tm local;
    localtime_r(&time, &local);
    strftime(text, sizeof(text), " until %e %b %H:%M", &local);
    return text;
}

void FillSitePermissions(AdwPreferencesGroup* group);

void RemoveRows(AdwPreferencesGroup* group)
{
    auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
    if (!rows)
        return;
    for (auto* row : *rows)
        adw_preferences_group_remove(group, row);
    rows->clear();
}

void FillSitePermissions(AdwPreferencesGroup* group)
{
    RemoveRows(group);
    auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
    auto list = Browser::shared().savedPermissions();
    if (list.empty()) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "No site has a saved answer");
        adw_preferences_group_add(group, row);
        rows->push_back(row);
        return;
    }
    for (const auto& saved : list) {
        auto* row = adw_action_row_new();
        // Titles are markup.
        g_autofree char* title = g_markup_escape_text(saved.site.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        std::string subtitle = summit::desktop::PermissionLabel(saved.permission) + ": " + (saved.allowed ? "Allowed" : "Blocked")
            + ExpiryText(saved.until);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle.c_str());
        auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(remove, "Remove");
        gtk_widget_add_css_class(remove, "flat");
        g_object_set_data_full(G_OBJECT(remove), "summit-permission", g_strdup(saved.permission.c_str()), g_free);
        g_object_set_data_full(G_OBJECT(remove), "summit-origin", g_strdup(saved.origin.c_str()), g_free);
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
            Browser::shared().removeSavedPermission(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-permission")),
                static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-origin")));
            // Later: the button is inside the row that goes.
            g_object_ref(group);
            g_idle_add_once([](gpointer data) {
                FillSitePermissions(ADW_PREFERENCES_GROUP(data));
                g_object_unref(data);
            }, group);
        }), group);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        adw_preferences_group_add(group, row);
        rows->push_back(row);
    }
}

std::string DateText(int64_t when)
{
    char text[64];
    time_t time = static_cast<time_t>(when);
    struct tm local;
    localtime_r(&time, &local);
    strftime(text, sizeof(text), "%e %b %Y, %H:%M", &local);
    return text[0] == ' ' ? text + 1 : text;
}

// Certificate exceptions (#409, #483): what the warning's Continue accepted.
void FillCertificates(AdwPreferencesGroup* group)
{
    RemoveRows(group);
    auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
    auto list = Browser::shared().trustedCertificates();
    if (list.empty()) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "No certificate accepted");
        adw_preferences_group_add(group, row);
        rows->push_back(row);
        return;
    }
    for (const auto& certificate : list) {
        auto* row = adw_action_row_new();
        g_autofree char* title = g_markup_escape_text(certificate.host.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        std::string subtitle = "Accepted " + DateText(certificate.added);
        if (!certificate.subject.empty())
            subtitle += " · " + certificate.subject;
        subtitle += " · SHA-256 " + certificate.sha256.substr(0, 16) + "…";
        g_autofree char* escaped = g_markup_escape_text(subtitle.c_str(), -1);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), escaped);
        auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(remove, "Remove");
        gtk_widget_add_css_class(remove, "flat");
        g_object_set_data_full(G_OBJECT(remove), "summit-host", g_strdup(certificate.host.c_str()), g_free);
        g_object_set_data_full(G_OBJECT(remove), "summit-sha256", g_strdup(certificate.sha256.c_str()), g_free);
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
            Browser::shared().removeTrustedCertificate(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-host")),
                static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-sha256")));
            // Later: the button is inside the row that goes.
            g_object_ref(group);
            g_idle_add_once([](gpointer data) {
                FillCertificates(ADW_PREFERENCES_GROUP(data));
                g_object_unref(data);
            }, group);
        }), group);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        adw_preferences_group_add(group, row);
        rows->push_back(row);
    }
}

// "Pages with https go directly" (#875), under the proxy fields: the group's
// row, shown while the core has a proxy to offer.
void UpdateHttpsOffer(GtkWidget* inGroup, bool say = true)
{
    auto* group = gtk_widget_get_ancestor(inGroup, ADW_TYPE_PREFERENCES_GROUP);
    auto* row = group ? GTK_WIDGET(g_object_get_data(G_OBJECT(group), "summit-https-offer")) : nullptr;
    if (!row)
        return;
    const bool offer = !summit::network::ProxyToOfferForHttps(Browser::shared().profile().network.proxy).empty();
    if (offer && say && !gtk_widget_get_visible(row))
        Announce(GTK_ACCESSIBLE(group), summit::network::kHttpsGoesDirectly, GTK_ACCESSIBLE_ANNOUNCEMENT_PRIORITY_MEDIUM);
    gtk_widget_set_visible(row, offer);
}

// The proxy of all windows, or the private windows' own (#952).
summit::network::ProxySettings& ProxyOf(bool privateWindows)
{
    auto& profile = Browser::shared().profile();
    return privateWindows ? profile.privateProxy : profile.network.proxy;
}

GtkWidget* AddProxyRow(AdwPreferencesGroup* group, const char* title, std::string summit::network::ProxySettings::*field, bool privateWindows = false)
{
    auto* row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    gtk_editable_set_text(GTK_EDITABLE(row), (ProxyOf(privateWindows).*field).c_str());
    g_object_set_data(G_OBJECT(row), "summit-private", GINT_TO_POINTER(privateWindows));
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(row), TRUE);
    auto* member = new (std::string summit::network::ProxySettings::*)(field);
    g_object_set_data_full(G_OBJECT(row), "summit-field", member,
        [](gpointer data) { delete static_cast<std::string summit::network::ProxySettings::**>(data); });
    g_signal_connect(row, "apply", G_CALLBACK(+[](AdwEntryRow* row, gpointer) {
        auto field = *static_cast<std::string summit::network::ProxySettings::**>(g_object_get_data(G_OBJECT(row), "summit-field"));
        std::string text = summit::Trim(gtk_editable_get_text(GTK_EDITABLE(row)));
        if (Refuse(row, summit::desktop::ProxyProblem(field, text)))
            return;
        ProxyOf(g_object_get_data(G_OBJECT(row), "summit-private")).*field = text;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
        UpdateHttpsOffer(GTK_WIDGET(row));
    }), nullptr);
    adw_preferences_group_add(group, row);
    return row;
}

} // namespace

// My filters' editor: one rule per line; the lines Summit cannot apply are
// named before saving.
void ShowMyFilters(GtkWidget* parent)
{
    auto* dialog = adw_alert_dialog_new("My Filters",
        "One rule per line, as in the block lists: example.com##.banner hides, ||ads.example^ blocks, @@ allows, ! is a comment.");
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "save", "_Save", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "save", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto* text = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(text), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text), GTK_WRAP_CHAR);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(text), 6);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(text), 6);
    const std::string current = summit::ContentBlockerService::Shared().MyFilters();
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), current.c_str(), -1);
    auto* scroller = gtk_scrolled_window_new();
    gtk_widget_set_size_request(scroller, 420, 220);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), text);
    gtk_widget_add_css_class(scroller, "card");
    gtk_box_append(GTK_BOX(box), scroller);
    auto* note = gtk_label_new(nullptr);
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0);
    gtk_widget_add_css_class(note, "dim-label");
    gtk_box_append(GTK_BOX(box), note);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    auto check = +[](GtkTextBuffer* buffer, GtkWidget* note) {
        GtkTextIter start, end;
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        g_autofree char* all = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
        const auto problems = summit::ContentBlockerService::Problems(all ? all : "");
        std::string text;
        for (size_t i = 0; i < problems.size() && i < 3; ++i)
            text += (text.empty() ? "" : "\n") + std::string("Line ") + std::to_string(problems[i].first) + ": " + problems[i].second;
        if (problems.size() > 3)
            text += "\n…and " + std::to_string(problems.size() - 3) + " more.";
        gtk_label_set_text(GTK_LABEL(note), text.empty() ? "Saved rules apply from the next page load on." : text.c_str());
    };
    check(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), note);
    g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), "changed", G_CALLBACK(check), note);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, GtkTextView* text) {
        if (g_strcmp0(response, "save"))
            return;
        GtkTextIter start;
        GtkTextIter end;
        auto* buffer = gtk_text_view_get_buffer(text);
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        g_autofree char* all = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
        summit::ContentBlockerService::Shared().SetMyFilters(all ? all : "");
    }), text);
    adw_dialog_present(ADW_DIALOG(dialog), parent);
}

void AddProtectionPreferences(AdwPreferencesPage* privacy)
{
    auto& browser = Browser::shared();
    auto& profile = browser.profile();
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Protections");

    auto* blocking = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(blocking), "Block trackers and ads");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(blocking), browser.protections().blockerAvailable()
        ? "Summit's lists (EasyList, EasyPrivacy, uBlock filters) stop trackers and ads, and hide cookie notices."
        : "Off: started with SUMMIT_CONTENT_BLOCKER=0.");
    const char* levels[] = { "Off", "Standard", "Aggressive", nullptr };
    auto* model = gtk_string_list_new(levels);
    adw_combo_row_set_model(ADW_COMBO_ROW(blocking), G_LIST_MODEL(model));
    g_object_unref(model);
    adw_combo_row_set_selected(ADW_COMBO_ROW(blocking), profile.contentBlocking == "off" ? 0 : profile.contentBlocking == "aggressive" ? 2 : 1);
    g_signal_connect(blocking, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer) {
        static const char* values[] = { "off", "standard", "aggressive" };
        Browser::shared().profile().contentBlocking = values[std::min<guint>(adw_combo_row_get_selected(row), 2)];
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    })), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), blocking);

    // Web fonts (#639): every site's default; the shield panel chooses for one.
    auto* fonts = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fonts), "Web fonts");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(fonts), "Blocked fonts save data on font-heavy sites; icons drawn with a font may show as boxes. "
        "The shield button chooses for one site.");
    std::vector<const char*> fontLabels;
    for (const auto& choice : summit::WebFontChoices())
        fontLabels.push_back(choice.label);
    fontLabels.push_back(nullptr);
    auto* fontModel = gtk_string_list_new(fontLabels.data());
    adw_combo_row_set_model(ADW_COMBO_ROW(fonts), G_LIST_MODEL(fontModel));
    g_object_unref(fontModel);
    for (guint i = 0; i < summit::WebFontChoices().size(); ++i) {
        if (profile.webFonts == summit::WebFontChoices()[i].id)
            adw_combo_row_set_selected(ADW_COMBO_ROW(fonts), i);
    }
    g_signal_connect(fonts, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer) {
        const auto& choices = summit::WebFontChoices();
        Browser::shared().profile().webFonts = choices[std::min<size_t>(adw_combo_row_get_selected(row), choices.size() - 1)].id;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    })), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), fonts);

    AddFilterListRows(ADW_PREFERENCES_GROUP(group));
    // Click to load (#469): the blocker stops embedded players and posts
    // and the page shows a placeholder.
    auto* embeds = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(embeds), "Click to load embedded videos and posts");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(embeds), "YouTube, Vimeo, X, Facebook, Instagram and TikTok players and posts "
        "load when you click their placeholder, so those sites do not learn which pages you read.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(embeds), summit::ContentBlockerService::Shared().SwitchOn("embeds"));
    g_signal_connect(embeds, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        summit::ContentBlockerService::Shared().SetSwitch("embeds", adw_switch_row_get_active(row));
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), embeds);
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Protect against fingerprinting",
        "Pages read canvas, WebGL and audio with a little noise, and see fewer details of this computer.", &Profile::fingerprintingProtection);
    // Blend in (#472, as air/OS's).
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Blend in: tell protected sites this is Safari on a Mac",
        "Sites see US English and may expect Mac shortcuts, which Ctrl gives. Web calendars and clocks use the VPN or proxy "
        "exit time zone when known. Tor windows always use Blend in and UTC.", &Profile::fingerprintingBlendIn);
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Remove tracking parameters from links",
        "On the way to another site, as in private windows.", &Profile::removeTrackingParameters);
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Skip tracking redirects", "Links through known redirectors go straight to where they lead.",
        &Profile::skipTrackingRedirects);
    // Bounce tracking (#326, #483).
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Forget sites that pages only bounce through",
        "Cookies and storage of a site you passed through without using it are removed an hour later.", &Profile::forgetBounceTrackers);
    auto* gpc = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(gpc), "Tell websites not to sell or share my data");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(gpc), "Global Privacy Control, for the pages loaded from now on.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(gpc), profile.network.gpc);
    g_signal_connect(gpc, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().network.gpc = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), gpc);
    // My filters (#320): the rules Block Element… made, and the person's own.
    auto* filters = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(filters), "My filters");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(filters), "Your own rules, in the lists' syntax: Block Element… (the page's menu) adds them here.");
    auto* editFilters = gtk_button_new_with_label("Edit…");
    gtk_widget_set_valign(editFilters, GTK_ALIGN_CENTER);
    g_signal_connect(editFilters, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) { ShowMyFilters(GTK_WIDGET(button)); }), nullptr);
    adw_action_row_add_suffix(ADW_ACTION_ROW(filters), editFilters);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), filters);
    adw_preferences_page_add(privacy, ADW_PREFERENCES_GROUP(group));

    // Safe Browsing (#150, #483): the switch, the lists' state, Update Now.
    auto* security = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(security), "Security");
    auto* safe = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(safe), "Warn about fraudulent and malicious websites");
    adw_switch_row_set_active(ADW_SWITCH_ROW(safe), browser.safeBrowsing().enabled());
    g_signal_connect(safe, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().safeBrowsing().setEnabled(adw_switch_row_get_active(row));
    }), nullptr);
    auto* update = gtk_button_new_with_label("Update Now");
    gtk_widget_set_valign(update, GTK_ALIGN_CENTER);
    g_signal_connect(update, "clicked", G_CALLBACK(+[](GtkButton*, gpointer) { Browser::shared().safeBrowsing().updateNow(); }), nullptr);
    adw_action_row_add_suffix(ADW_ACTION_ROW(safe), update);
    // The lists' state, while Preferences are open.
    auto refresh = +[](gpointer data) -> gboolean {
        auto* row = static_cast<GtkWidget*>(data);
        // Preferences closed (the first call is before it opens).
        if (!gtk_widget_get_root(row) && g_object_get_data(G_OBJECT(row), "summit-refreshed"))
            return G_SOURCE_REMOVE;
        g_object_set_data(G_OBJECT(row), "summit-refreshed", GINT_TO_POINTER(1));
        const auto status = Browser::shared().safeBrowsing().status();
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), (summit::desktop::SafeBrowsing::describe(status)
            + " Checked against block lists kept on this computer: the pages you visit are not sent anywhere.").c_str());
        gtk_widget_set_sensitive(GTK_WIDGET(g_object_get_data(G_OBJECT(row), "summit-update")), !status.updating);
        return G_SOURCE_CONTINUE;
    };
    g_object_set_data(G_OBJECT(safe), "summit-update", update);
    refresh(safe);
    g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, 2, refresh, g_object_ref(safe), g_object_unref);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(security), safe);
    // HTTPS-Only (#343), for the pages loaded from now on; a site's own
    // choice is the shield's Only HTTPS. (HTTPS-First is always on: the
    // engine's, SUMMIT_HTTPS_FIRST=0 turns it off.)
    AddSwitch(ADW_PREFERENCES_GROUP(security), "Always use HTTPS",
        "Warn before loading a page over http. Turn it on or off for one site with the shield's Only HTTPS.", &Profile::httpsOnly);
    // As air/OS's Preferences › Privacy (#416, #339).
    AddSwitch(ADW_PREFERENCES_GROUP(security), "Preload pages and connect to sites ahead of time",
        "Faster pages; sites may see a connection for a page you never open. Always off in private windows and with Strict blocking.",
        &Profile::preloadPages);
    // As Android's switch (#1058, #480).
    const auto found = browser.localAuthorityCount();
    AddSwitch(ADW_PREFERENCES_GROUP(security), "Trust certificate authorities added to this computer",
        ("For networks that inspect encrypted traffic, such as a company's, and for your own servers. "
            + (found ? std::to_string(found) + " found." : std::string("None found.")) + " Applies when Summit starts again.").c_str(),
        &Profile::trustLocalAuthorities);
    {
        static const std::pair<const char*, const char*> kPolicies[] = { { "default", "Every network connection" },
            { "default_public_and_private_interfaces", "The main connection (recommended)" },
            { "default_public_interface_only", "Only the public address" }, { "disable_non_proxied_udp", "Only through relay servers" } };
        auto* names = gtk_string_list_new(nullptr);
        guint selected = 1;
        for (guint i = 0; i < G_N_ELEMENTS(kPolicies); ++i) {
            gtk_string_list_append(names, kPolicies[i].second);
            if (profile.webrtcIPPolicy == kPolicies[i].first)
                selected = i;
        }
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "WebRTC may use");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row),
            "Calls and other WebRTC connections: which of this computer’s addresses sites and the other side may learn. With a proxy, relay servers only.");
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
        g_object_unref(names);
        adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
        g_signal_connect(row, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
            Browser::shared().profile().webrtcIPPolicy = kPolicies[std::min<guint>(adw_combo_row_get_selected(row), G_N_ELEMENTS(kPolicies) - 1)].first;
            Browser::shared().applySettings();
            Browser::shared().saveSoon();
        }), nullptr);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(security), row);
    }
    adw_preferences_page_add(privacy, ADW_PREFERENCES_GROUP(security));

    auto* data = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(data), "History and Data");
    auto* clear = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(clear), "Clear History and Website Data…");
    adw_action_row_add_suffix(ADW_ACTION_ROW(clear), gtk_image_new_from_icon_name("go-next-symbolic"));
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(clear), TRUE);
    g_signal_connect(clear, "activated", G_CALLBACK(+[](AdwActionRow* row, gpointer) {
        ShowClearDataDialog(GTK_WIDGET(row));
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(data), clear);

    // When Summit quits, clear (#328): the sites to keep (AddSiteDataRows)
    // do not lose their cookies and data.
    auto* quit = adw_expander_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(quit), "When Summit quits, clear");
    adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(quit), "The sites to keep do not lose their cookies.");
    static const std::pair<const char*, const char*> kinds[] = { { "history", "Browsing history" },
        { "cookies", "Cookies and website data" }, { "cache", "Cached pages and images" }, { "downloads", "The downloads list" } };
    for (const auto& [kind, title] : kinds) {
        auto* row = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        adw_switch_row_set_active(ADW_SWITCH_ROW(row), profile.clearOnQuit.contains(kind));
        g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer kind) {
            auto& choices = Browser::shared().profile().clearOnQuit;
            if (adw_switch_row_get_active(row))
                choices.insert(static_cast<const char*>(kind));
            else
                choices.erase(static_cast<const char*>(kind));
            Browser::shared().saveSoon();
        }), const_cast<char*>(kind));
        adw_expander_row_add_row(ADW_EXPANDER_ROW(quit), row);
        if (strcmp(kind, "history"))
            continue;
        // Their own choice, off at first (#1321).
        auto* forms = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(forms), "Form values");
        if (const char* synced = Browser::shared().formsSyncedText())
            adw_action_row_set_subtitle(ADW_ACTION_ROW(forms), synced);
        adw_switch_row_set_active(ADW_SWITCH_ROW(forms), profile.clearFormsOnQuit);
        g_signal_connect(forms, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
            Browser::shared().profile().clearFormsOnQuit = adw_switch_row_get_active(row);
            Browser::shared().saveSoon();
        }), nullptr);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(quit), forms);
    }
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(data), quit);
    AddSiteDataRows(ADW_PREFERENCES_GROUP(data));

    // Private and Tor windows (#430), as air/OS's: locked or closed after
    // minutes without input.
    struct Minutes {
        const char* title;
        std::vector<int> choices;
        int Profile::*field;
    };
    static const Minutes kTimes[] = {
        { "Lock private and Tor windows", { 0, 1, 5, 15, 30, 60 }, &Profile::lockPrivateWindowsMinutes },
        { "Close private and Tor windows", { 0, 60, 2 * 60, 4 * 60, 8 * 60, 24 * 60 }, &Profile::closePrivateWindowsMinutes },
    };
    // Locked spaces (#1377): the time is one for all of them.
    static const Minutes kSpaces { "Lock spaces", { summit::spacelock::kMinutes, std::end(summit::spacelock::kMinutes) }, nullptr };
    for (const auto* each : { &kTimes[0], &kTimes[1], &kSpaces }) {
        const auto& time = *each;
        const auto value = [&time]() -> int& { return time.field ? Browser::shared().profile().*time.field : Browser::shared().profile().spaceLocks.minutes; };
        auto* names = gtk_string_list_new(nullptr);
        guint selected = 0;
        for (guint i = 0; i < time.choices.size(); ++i) {
            const int minutes = time.choices[i];
            const std::string label = !minutes ? "Never"
                : minutes < 60 ? "After " + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes") + " without input"
                : "After " + std::to_string(minutes / 60) + (minutes == 60 ? " hour" : " hours") + " without input";
            gtk_string_list_append(names, label.c_str());
            if (minutes == value())
                selected = i;
        }
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), time.title);
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
        g_object_unref(names);
        adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
        g_signal_connect(row, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer data) {
            const auto& time = *static_cast<const Minutes*>(data);
            auto& now = time.field ? Browser::shared().profile().*time.field : Browser::shared().profile().spaceLocks.minutes;
            now = time.choices[std::min<size_t>(adw_combo_row_get_selected(row), time.choices.size() - 1)];
            Browser::shared().scheduleSpaceLock();
            Browser::shared().saveSoon();
        }), const_cast<Minutes*>(&time));
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(data), row);
    }
    AddSwitch(ADW_PREFERENCES_GROUP(data), "Also lock them when the screen saver starts",
        "Locked windows are hidden and their media paused until unlocked; the menu’s Lock Private Windows locks them at once.",
        &Profile::lockPrivateWindowsOnScreenSaver);
    auto* spaces = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(spaces), "Lock those spaces with the screen");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(spaces), "A space’s menu gives it a lock. They are locked at each start, and show after your password or fingerprint.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(spaces), profile.spaceLocks.withScreen);
    g_signal_connect(spaces, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().spaceLocks.withScreen = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(data), spaces);
    // Shift+Delete's neighbour in the address field's list (#1365).
    auto* never = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(never), "Sites never suggested (between commas)");
    gtk_editable_set_text(GTK_EDITABLE(never), summit::desktop::SiteListText({ profile.neverSuggest.begin(), profile.neverSuggest.end() }).c_str());
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(never), TRUE);
    gtk_widget_set_tooltip_text(never, "The address field doesn't offer or complete their pages. Their history and bookmarks stay. A site covers its subdomains.");
    g_signal_connect(never, "apply", G_CALLBACK(+[](AdwEntryRow* row, gpointer) {
        std::string wrong;
        const auto list = summit::desktop::ParseSiteList(gtk_editable_get_text(GTK_EDITABLE(row)), &wrong);
        if (Refuse(row, summit::desktop::SiteListProblem(wrong)))
            return;
        gtk_editable_set_text(GTK_EDITABLE(row), summit::desktop::SiteListText(list).c_str());
        auto& sites = Browser::shared().profile().neverSuggest;
        sites.clear();
        for (const auto& site : list)
            Browser::shared().profile().NeverSuggest(site);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(data), never);
    adw_preferences_page_add(privacy, ADW_PREFERENCES_GROUP(data));
}

void FillWebApps(AdwPreferencesGroup* group)
{
    RemoveRows(group);
    auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
    const auto& apps = Browser::shared().webApps().apps();
    if (apps.empty()) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "No website is installed as an app");
        adw_preferences_group_add(group, row);
        rows->push_back(row);
        return;
    }
    for (const auto& app : apps) {
        auto* row = adw_action_row_new();
        g_autofree char* title = g_markup_escape_text(app.name.c_str(), -1);
        g_autofree char* subtitle = g_markup_escape_text(app.startURL.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
        auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(remove, "Remove");
        gtk_widget_add_css_class(remove, "flat");
        g_object_set_data_full(G_OBJECT(remove), "summit-app", g_strdup(app.id.c_str()), g_free);
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
            Browser::shared().webApps().remove(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-app")));
            g_object_ref(group);
            g_idle_add_once([](gpointer data) {
                FillWebApps(ADW_PREFERENCES_GROUP(data));
                g_object_unref(data);
            }, group);
        }), group);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        adw_preferences_group_add(group, row);
        rows->push_back(row);
    }
}

void AddTranslationGroup(AdwPreferencesPage* page)
{
    using summit::desktop::Translation;
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Translation");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Pages in other languages are translated on this computer; no text is sent anywhere. A language's files (20 to 40 MB) "
        "download the first time it is used.");
    auto* codes = new std::vector<std::string>(Translation::languages());
    GtkStringList* names = gtk_string_list_new(nullptr);
    gtk_string_list_append(names, "The System's Language");
    guint selected = 0;
    const auto& target = Browser::shared().profile().translation.target;
    for (size_t i = 0; i < codes->size(); ++i) {
        gtk_string_list_append(names, Translation::languageName((*codes)[i]).c_str());
        if ((*codes)[i] == target)
            selected = i + 1;
    }
    auto* row = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Translate pages to");
    adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
    g_object_unref(names);
    adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
    g_object_set_data_full(G_OBJECT(row), "summit-codes", codes, [](gpointer data) { delete static_cast<std::vector<std::string>*>(data); });
    g_signal_connect(row, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        const auto& codes = *static_cast<std::vector<std::string>*>(g_object_get_data(G_OBJECT(row), "summit-codes"));
        const guint index = adw_combo_row_get_selected(row);
        Browser::shared().profile().translation.target = index > 0 && index <= codes.size() ? codes[index - 1] : std::string();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
    auto* offer = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(offer), "Offer to translate pages");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(offer), "Pages in another language show a line offering to translate them. The translate button shows either way.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(offer), Browser::shared().profile().translation.offer);
    g_signal_connect(offer, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().translation.offer = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), offer);
    auto* automatic = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(automatic), "Translate automatically when Blend in is on");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(automatic),
        "Uses downloaded languages only. Use the Translate button to show the original or exclude a site.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(automatic), Browser::shared().profile().translation.autoBlendIn);
    g_signal_connect(automatic, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().translation.autoBlendIn = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), automatic);
    AddTranslationRows(ADW_PREFERENCES_GROUP(group));
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

// The saved addresses (#149), each removable; the switches and the form
// history's Clear stay above them.
void FillAddresses(AdwPreferencesGroup* group)
{
    RemoveRows(group);
    auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
    const auto& addresses = Browser::shared().profile().autoFillAddresses;
    if (addresses.empty()) {
        auto* row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "No address is saved");
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "Sending a form with a new address offers to save it.");
        adw_preferences_group_add(group, row);
        rows->push_back(row);
        return;
    }
    for (const auto& address : addresses) {
        auto* row = adw_action_row_new();
        std::string name = summit::autofill::AddressName(address), summary = summit::autofill::AddressSummary(address);
        if (name.empty())
            std::swap(name, summary);
        g_autofree char* title = g_markup_escape_text(name.c_str(), -1);
        g_autofree char* subtitle = g_markup_escape_text(summary.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
        auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
        gtk_widget_set_tooltip_text(remove, "Remove");
        gtk_widget_add_css_class(remove, "flat");
        g_object_set_data_full(G_OBJECT(remove), "summit-address", g_strdup(address.id.c_str()), g_free);
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
            const std::string id = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-address"));
            std::erase_if(Browser::shared().profile().autoFillAddresses, [&](const AutoFillAddress& item) { return item.id == id; });
            Browser::shared().saveSoon();
            g_object_ref(group);
            g_idle_add_once([](gpointer data) {
                FillAddresses(ADW_PREFERENCES_GROUP(data));
                g_object_unref(data);
            }, group);
        }), group);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        adw_preferences_group_add(group, row);
        rows->push_back(row);
    }
}

namespace {

// Preferences › Privacy › Passwords, as air/OS's (Preferences › Browsing ›
// Passwords): the switch, the saved accounts (Show, Remove), Import, Export,
// Check Passwords, and the sites saving was refused for.

// A message in a dialog over the widget's window, if it is still shown.
void Tell(GtkWidget* widget, const char* heading, const std::string& body)
{
    if (!gtk_widget_get_root(widget))
        return;
    auto* dialog = adw_alert_dialog_new(heading, body.c_str());
    adw_alert_dialog_add_response(ADW_ALERT_DIALOG(dialog), "close", "_Close");
    adw_dialog_present(ADW_DIALOG(dialog), widget);
}

// Calls done(widget, text) later on the main loop, if the widget is still alive.
std::function<void(std::string)> LaterFor(GtkWidget* widget, void (*done)(GtkWidget*, const std::string&))
{
    auto* weak = g_new0(GWeakRef, 1);
    g_weak_ref_init(weak, widget);
    auto ref = std::shared_ptr<GWeakRef>(weak, [](GWeakRef* weak) {
        g_weak_ref_clear(weak);
        g_free(weak);
    });
    return [ref, done](std::string text) {
        if (auto* widget = static_cast<GtkWidget*>(g_weak_ref_get(ref.get()))) {
            done(widget, text);
            g_object_unref(widget);
        }
    };
}

void FillPasswords(AdwPreferencesGroup* group);

// air/OS's vault::RunWhenAllowed (#421): where the fingerprint reader knows a
// finger, a dialog waits for one ("Touch the fingerprint reader to WHAT.")
// before done(true); without one, or within five minutes of the last, at
// once. Cancel, or a reader that did not confirm: done(false).
void ConfirmUser(GtkWidget* anchor, const std::string& what, std::function<void(bool allowed)> then)
{
    auto& reader = summit::desktop::Fingerprint::shared();
    if (!reader.confirmationNeeded()) {
        then(true);
        return;
    }
    struct Waiting {
        std::function<void(bool)> then;
        std::function<void(const std::string&)> later;
        AdwDialog* dialog = nullptr;
        bool finished = false;
        ~Waiting() { g_clear_object(&dialog); }
    };
    auto waiting = std::make_shared<Waiting>();
    waiting->then = std::move(then);
    waiting->later = LaterFor(anchor, [](GtkWidget* anchor, const std::string& text) { Tell(anchor, "Fingerprint", text); });
    const std::string body = "Touch the fingerprint reader to " + what + ".";
    auto* dialog = adw_alert_dialog_new("Confirm with Your Finger", body.c_str());
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    auto* glyph = gtk_image_new_from_icon_name("auth-fingerprint-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(glyph), 48);
    gtk_accessible_update_property(GTK_ACCESSIBLE(glyph), GTK_ACCESSIBLE_PROPERTY_LABEL, "Fingerprint reader", -1);
    gtk_box_append(GTK_BOX(box), glyph);
    auto* status = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(status), TRUE);
    gtk_widget_add_css_class(status, "dim-label");
    gtk_box_append(GTK_BOX(box), status);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", nullptr);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    waiting->dialog = ADW_DIALOG(g_object_ref(dialog));
    g_signal_connect_data(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char*, gpointer data) {
        auto& waiting = *static_cast<std::shared_ptr<Waiting>*>(data);
        if (waiting->finished)
            return;
        waiting->finished = true;
        summit::desktop::Fingerprint::shared().stop();
        waiting->then(false);
    }), new std::shared_ptr<Waiting>(waiting), [](gpointer data, GClosure*) { delete static_cast<std::shared_ptr<Waiting>*>(data); },
        GConnectFlags(0));
    std::shared_ptr<GWeakRef> label(new GWeakRef, [](GWeakRef* ref) {
        g_weak_ref_clear(ref);
        delete ref;
    });
    g_weak_ref_init(label.get(), status);
    adw_dialog_present(ADW_DIALOG(dialog), anchor);
    reader.confirmUser([label](const std::string& text) {
        if (auto* widget = static_cast<GtkWidget*>(g_weak_ref_get(label.get()))) {
            gtk_label_set_text(GTK_LABEL(widget), text.c_str());
            g_object_unref(widget);
        }
    }, [waiting](bool confirmed) {
        if (waiting->finished)
            return;
        waiting->finished = true;
        adw_dialog_force_close(waiting->dialog);
        if (!confirmed)
            waiting->later("The fingerprint reader did not confirm it.");
        waiting->then(confirmed);
    });
}

void ShowPasswordOf(GtkWidget* button)
{
    const std::string origin = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-origin"));
    const std::string user = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-user"));
    auto later = LaterFor(button, [](GtkWidget* button, const std::string& text) { Tell(button, "Saved Password", text); });
    ConfirmUser(button, "show the password", [origin, user, later](bool allowed) {
    if (!allowed)
        return;
    summit::desktop::LookUpFormLogins(origin, [origin, user, later](std::vector<summit::desktop::FormLogin> logins, bool) {
        for (auto& login : logins) {
            if (login.user == user) {
                std::string text = "Site: " + origin + "\nAccount: " + (user.empty() ? "(none)" : user) + "\nPassword: " + login.password;
                later(text);
                std::fill(text.begin(), text.end(), '\0');
            }
            std::fill(login.password.begin(), login.password.end(), '\0');
        }
    });
    });
}

void RemovePasswordOf(GtkWidget* button, AdwPreferencesGroup* group)
{
    const std::string origin = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-origin"));
    const std::string user = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-user"));
    // The button is its owner: its row can be gone by then.
    ConfirmLoss(button, "Remove Password?", (user.empty() ? "The saved password" : "The saved password of " + user) + " for " + origin + " is deleted.", "_Remove",
        [button, group, origin, user] {
            gtk_widget_set_sensitive(button, FALSE);
            auto later = LaterFor(GTK_WIDGET(group), [](GtkWidget* group, const std::string&) { FillPasswords(ADW_PREFERENCES_GROUP(group)); });
            summit::desktop::RemoveFormLogin(origin, user, [later] { later({ }); });
        });
}

GtkWidget* PasswordRowButton(GtkWidget* row, const char* icon, const char* tip)
{
    auto* button = gtk_button_new_from_icon_name(icon);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(button, tip);
    gtk_widget_add_css_class(button, "flat");
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), button);
    return button;
}

void FillPasswords(AdwPreferencesGroup* group)
{
    auto* weak = g_new0(GWeakRef, 1);
    g_weak_ref_init(weak, group);
    auto ref = std::shared_ptr<GWeakRef>(weak, [](GWeakRef* weak) {
        g_weak_ref_clear(weak);
        g_free(weak);
    });
    summit::desktop::ListFormLogins([ref](std::vector<summit::desktop::SavedFormLogin> logins, bool available) {
        auto* object = g_weak_ref_get(ref.get());
        if (!object)
            return;
        auto* group = ADW_PREFERENCES_GROUP(object);
        RemoveRows(group);
        auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
        auto add = [&](GtkWidget* row) {
            adw_preferences_group_add(group, row);
            rows->push_back(row);
        };
        if (!available || logins.empty()) {
            auto* row = adw_action_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), available ? "No password is saved" : "No keyring");
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), available
                    ? "Signing in to a site offers to save its password."
                    : "Summit keeps passwords in the desktop's Secret Service (GNOME Keyring or KWallet), which it could not reach.");
            add(row);
        }
        for (auto& login : logins) {
            auto* row = adw_action_row_new();
            g_autofree char* title = g_markup_escape_text(login.origin.c_str(), -1);
            g_autofree char* subtitle = g_markup_escape_text(login.user.empty() ? "(no user name)" : login.user.c_str(), -1);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
            std::fill(login.password.begin(), login.password.end(), '\0');
            for (bool show : { true, false }) {
                auto* button = (PasswordRowButton(row, show ? "view-reveal-symbolic" : "user-trash-symbolic",
                    show ? "Show Password" : "Remove"));
                gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL,
                    show ? "Show Password" : "Remove", -1);
                g_object_set_data_full(G_OBJECT(button), "summit-origin", g_strdup(login.origin.c_str()), g_free);
                g_object_set_data_full(G_OBJECT(button), "summit-user", g_strdup(login.user.c_str()), g_free);
                if (show)
                    g_signal_connect(button, "clicked", G_CALLBACK(ShowPasswordOf), nullptr);
                else
                    g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
                        RemovePasswordOf(GTK_WIDGET(button), group);
                    }), group);
            }
            add(row);
        }
        // Sites saving was refused for ("Never for This Site").
        for (const auto& origin : Browser::shared().profile().passwordNever) {
            auto* row = adw_action_row_new();
            g_autofree char* title = g_markup_escape_text(origin.c_str(), -1);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "Never saved");
            auto* button = (PasswordRowButton(row, "user-trash-symbolic", "Offer to save again"));
            gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, "Offer to save again", -1);
            g_object_set_data_full(G_OBJECT(button), "summit-origin", g_strdup(origin.c_str()), g_free);
            g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
                Browser::shared().profile().passwordNever.erase(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-origin")));
                Browser::shared().saveSoon();
                g_object_ref(group);
                g_idle_add_once([](gpointer data) {
                    FillPasswords(ADW_PREFERENCES_GROUP(data));
                    g_object_unref(data);
                }, group);
            }), group);
            add(row);
        }
        // The passkeys Summit made (#111): Remove only (a passkey has
        // nothing to show). The fill they belong to: a later one replaces
        // its rows.
        const auto fill = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(group), "summit-fill")) + 1;
        g_object_set_data(G_OBJECT(group), "summit-fill", GUINT_TO_POINTER(fill));
        GtkWidget* empty = available && logins.empty() && !rows->empty() ? rows->front() : nullptr;
        summit::desktop::Passkeys::list([ref, fill, empty](std::vector<summit::desktop::Passkeys::Saved> passkeys, bool) {
            auto* object = g_weak_ref_get(ref.get());
            if (!object)
                return;
            auto* group = ADW_PREFERENCES_GROUP(object);
            auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
            if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(group), "summit-fill")) == fill && rows && !passkeys.empty()) {
                if (empty && std::find(rows->begin(), rows->end(), empty) != rows->end()) {
                    adw_preferences_group_remove(group, empty);
                    std::erase(*rows, empty);
                }
                for (const auto& passkey : passkeys) {
                    auto* row = adw_action_row_new();
                    const std::string user = passkey.user.empty() ? passkey.displayName : passkey.user;
                    g_autofree char* title = g_markup_escape_text(passkey.site.c_str(), -1);
                    g_autofree char* subtitle = g_markup_escape_text(("Passkey: " + (user.empty() ? std::string("(no user name)") : user)).c_str(), -1);
                    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
                    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
                    auto* button = PasswordRowButton(row, "user-trash-symbolic", "Remove Passkey");
                    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, "Remove Passkey", -1);
                    g_object_set_data_full(G_OBJECT(button), "summit-site", g_strdup(passkey.site.c_str()), g_free);
                    g_object_set_data_full(G_OBJECT(button), "summit-credential", g_strdup(passkey.credential.c_str()), g_free);
                    g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
                        const std::string site = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-site"));
                        const std::string credential = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-credential"));
                        ConfirmLoss(GTK_WIDGET(group), "Remove Passkey?", "You can no longer sign in to " + site + " with it.", "_Remove", [group, site, credential] {
                            auto later = LaterFor(GTK_WIDGET(group), [](GtkWidget* group, const std::string&) { FillPasswords(ADW_PREFERENCES_GROUP(group)); });
                            summit::desktop::Passkeys::remove(site, credential, [later](bool) { later({ }); });
                        });
                    }), group);
                    adw_preferences_group_add(group, row);
                    rows->push_back(row);
                }
            }
            g_object_unref(object);
        });
        g_object_unref(object);
    });
}

void ChoosePasswordsFile(GtkWidget* button, bool save)
{
    auto* chooser = gtk_file_dialog_new();
    gtk_file_dialog_set_title(chooser, save ? "Export Passwords" : "Import Passwords (CSV)");
    if (save)
        gtk_file_dialog_set_initial_name(chooser, "Summit passwords.csv");
    auto* filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "CSV files");
    gtk_file_filter_add_suffix(filter, "csv");
    gtk_file_filter_add_mime_type(filter, "text/csv");
    auto* filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(chooser, G_LIST_MODEL(filters));
    gtk_file_dialog_set_default_filter(chooser, filter);
    g_object_unref(filters);
    g_object_unref(filter);
    g_object_set_data(G_OBJECT(chooser), "summit-save", GINT_TO_POINTER(save));
    auto* window = GTK_WINDOW(gtk_widget_get_root(button));
    g_object_ref(button);
    auto done = [](GObject* source, GAsyncResult* result, gpointer data) {
        auto* button = GTK_WIDGET(data);
        auto* chooser = GTK_FILE_DIALOG(source);
        const bool save = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(chooser), "summit-save"));
        g_autoptr(GFile) file = save ? gtk_file_dialog_save_finish(chooser, result, nullptr) : gtk_file_dialog_open_finish(chooser, result, nullptr);
        g_autofree char* path = file ? g_file_get_path(file) : nullptr;
        if (path) {
            auto later = LaterFor(button, [](GtkWidget* button, const std::string& text) {
                Tell(button, "Passwords", text);
                if (auto* group = g_object_get_data(G_OBJECT(button), "summit-list"))
                    FillPasswords(ADW_PREFERENCES_GROUP(group));
            });
            if (save)
                summit::desktop::ExportPasswords(path, later);
            else
                summit::desktop::ImportPasswords(path, later);
        }
        g_object_unref(button);
    };
    if (save)
        gtk_file_dialog_save(chooser, window, nullptr, done, button);
    else
        gtk_file_dialog_open(chooser, window, nullptr, done, button);
    g_object_unref(chooser);
}

void ExportClicked(GtkButton* button, gpointer)
{
    // Warned before anything is written (#421).
    auto* dialog = adw_alert_dialog_new("Export Passwords?", "The file will hold your saved passwords unencrypted: anyone and "
        "any program that can read it gets them. Keep it safe, and delete it when you no longer need it.");
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "export", "_Export…", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "export", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, GtkWidget* button) {
        if (g_strcmp0(response, "export"))
            return;
        std::shared_ptr<GtkWidget> held(GTK_WIDGET(g_object_ref(button)), [](GtkWidget* widget) { g_object_unref(widget); });
        ConfirmUser(button, "export the passwords", [held](bool allowed) {
            if (allowed)
                ChoosePasswordsFile(held.get(), true);
        });
    }), button);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(button));
}

void CheckClicked(GtkButton* button, gpointer)
{
    auto* dialog = adw_alert_dialog_new("Check Passwords", "Summit looks for weak and reused passwords on this computer.\n\n"
        "It can also check them against passwords known from data breaches with Have I Been Pwned (haveibeenpwned.com): only "
        "the first 5 characters of each password's SHA-1 hash are sent, never the password or the site.");
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "here", "Check _Here Only", "breaches",
        "Also Check _Breaches", nullptr);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, GtkWidget* button) {
        if (!g_strcmp0(response, "cancel"))
            return;
        summit::desktop::CheckPasswords(!g_strcmp0(response, "breaches"),
            LaterFor(button, [](GtkWidget* button, const std::string& text) { Tell(button, "Check Passwords", text); }));
    }), button);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(button));
}

} // namespace

void AddPasswordsGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Passwords");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Saved in the desktop's keyring (GNOME Keyring, KWallet), encrypted and unlocked with your login. Private windows "
        "fill in but never save.");
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Offer to save passwords", "After you sign in to a site.", &Profile::savePasswords);
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Suggest strong passwords", "At the key in the address field, when you make an account or change a password; saved when you send the form.", &Profile::suggestPasswords);
    auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(buttons, 8);
    auto* importButton = gtk_button_new_with_mnemonic("_Import…");
    auto* exportButton = gtk_button_new_with_mnemonic("E_xport…");
    auto* check = gtk_button_new_with_mnemonic("_Check Passwords…");
    g_signal_connect(importButton, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) { ChoosePasswordsFile(GTK_WIDGET(button), false); }), nullptr);
    g_signal_connect(exportButton, "clicked", G_CALLBACK(ExportClicked), nullptr);
    g_signal_connect(check, "clicked", G_CALLBACK(CheckClicked), nullptr);
    for (auto* button : { importButton, exportButton, check })
        gtk_box_append(GTK_BOX(buttons), button);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), buttons);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));

    auto* list = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(list), "Saved Passwords");
    g_object_set_data_full(G_OBJECT(list), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    g_object_set_data(G_OBJECT(importButton), "summit-list", list);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(list));
    FillPasswords(ADW_PREFERENCES_GROUP(list));
}

// Payment cards (#149, as air/OS's): in the keyring, listed by brand and last
// four digits with the name and expiry; Remove; Add Card… asks for the name,
// number and expiry (never the security code).
void FillCards(AdwPreferencesGroup* group)
{
    std::shared_ptr<GWeakRef> ref(new GWeakRef, [](GWeakRef* weak) {
        g_weak_ref_clear(weak);
        delete weak;
    });
    g_weak_ref_init(ref.get(), group);
    summit::desktop::ListCardsLater([ref](std::vector<summit::AutoFillCard> cards, bool available) {
        auto* object = g_weak_ref_get(ref.get());
        if (!object)
            return;
        auto* group = ADW_PREFERENCES_GROUP(object);
        RemoveRows(group);
        auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
        if (cards.empty()) {
            auto* row = adw_action_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), available ? "No card is saved" : "No keyring");
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), available
                    ? "Sending a form with a new card on a secure page offers to save it."
                    : "Summit keeps cards in the desktop's Secret Service (GNOME Keyring or KWallet), which it could not reach.");
            adw_preferences_group_add(group, row);
            rows->push_back(row);
        }
        for (const auto& card : cards) {
            auto* row = adw_action_row_new();
            g_autofree char* title = g_markup_escape_text(summit::MaskedCard(card).c_str(), -1);
            std::string detail = card.name;
            if (const auto expiry = summit::CardExpiry(card); !expiry.empty())
                detail += (detail.empty() ? "Expires " : ", expires ") + expiry;
            g_autofree char* subtitle = g_markup_escape_text(detail.c_str(), -1);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
            auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
            gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
            gtk_widget_set_tooltip_text(remove, "Remove");
            gtk_accessible_update_property(GTK_ACCESSIBLE(remove), GTK_ACCESSIBLE_PROPERTY_LABEL, "Remove", -1);
            gtk_widget_add_css_class(remove, "flat");
            g_object_set_data_full(G_OBJECT(remove), "summit-card", g_strdup(card.id.c_str()), g_free);
            g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
                gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);
                g_object_ref(group);
                summit::desktop::RemoveCardLater(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-card")), [group] {
                    FillCards(group);
                    g_object_unref(group);
                });
            }), group);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
            adw_preferences_group_add(group, row);
            rows->push_back(row);
        }
        g_object_unref(object);
    });
}

void AddCardClicked(GtkButton* button, AdwPreferencesGroup* group)
{
    auto* dialog = adw_alert_dialog_new("Add a Card", "Summit keeps it in your keyring, without the security code.");
    auto* list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    auto entry = [&](const char* title) {
        auto* row = adw_entry_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
        return row;
    };
    auto* name = entry("Name on card");
    auto* number = entry("Card number");
    auto* month = adw_spin_row_new_with_range(0, 12, 1);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(month), "Expiry month (0: none)");
    gtk_list_box_append(GTK_LIST_BOX(list), month);
    GDateTime* now = g_date_time_new_now_local();
    const int year = g_date_time_get_year(now);
    g_date_time_unref(now);
    auto* years = adw_spin_row_new_with_range(0, year + 20, 1);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(years), "Expiry year (0: none)");
    adw_spin_row_set_value(ADW_SPIN_ROW(years), year + 2);
    gtk_list_box_append(GTK_LIST_BOX(list), years);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), list);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "add", "_Add", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "add", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_object_set_data(G_OBJECT(dialog), "summit-name", name);
    g_object_set_data(G_OBJECT(dialog), "summit-number", number);
    g_object_set_data(G_OBJECT(dialog), "summit-month", month);
    g_object_set_data(G_OBJECT(dialog), "summit-year", years);
    g_object_set_data(G_OBJECT(dialog), "summit-button", button);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, AdwPreferencesGroup* group) {
        if (g_strcmp0(response, "add"))
            return;
        auto get = [&](const char* key) { return static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(dialog), key)); };
        summit::AutoFillCard card;
        card.name = gtk_editable_get_text(GTK_EDITABLE(get("summit-name")));
        card.number = summit::CardNumberDigits(gtk_editable_get_text(GTK_EDITABLE(get("summit-number"))));
        card.month = static_cast<int>(adw_spin_row_get_value(ADW_SPIN_ROW(get("summit-month"))));
        card.year = static_cast<int>(adw_spin_row_get_value(ADW_SPIN_ROW(get("summit-year"))));
        gtk_editable_set_text(GTK_EDITABLE(get("summit-number")), "");
        auto* button = get("summit-button");
        if (card.number.empty()) {
            Tell(button, "Add a Card", "That is not a card number: 12 to 19 digits that pass the card number check.");
            return;
        }
        g_object_ref(group);
        summit::desktop::SaveCardLater(std::move(card), [group](bool saved) {
            if (!saved)
                Tell(GTK_WIDGET(group), "Add a Card", "The keyring did not take the card.");
            FillCards(group);
            g_object_unref(group);
        });
    }), group);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(button));
}

void AddAutoFillGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "AutoFill");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Fields of a form list what fits them, in Summit's own list, which the page cannot read; only what you choose goes "
        "to the page. Private windows fill in but never save.");
    auto& profile = Browser::shared().profile();
    auto* addresses = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(addresses), "Fill in addresses");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(addresses), "Names, addresses, e-mail addresses and telephone numbers you saved.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(addresses), profile.autoFill);
    g_signal_connect(addresses, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().autoFill = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), addresses);
    auto* history = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(history), "Remember what you type into forms");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(history), "Offered again under fields of the same name. Never passwords or card numbers.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(history), profile.formHistory);
    g_signal_connect(history, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().formHistory = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), history);
    // As air/OS's Preferences › Browsing › Context Menu (#638).
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Shift+right-click shows Summit's menu",
        "Even where a page replaces it; the page does not see that click. Force Paste in a field's menu pastes where a page blocks pasting.",
        &Profile::shiftContextMenu);
    auto* clear = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(clear), "Form history");
    const auto count = Browser::shared().formHistoryCount();
    adw_action_row_set_subtitle(ADW_ACTION_ROW(clear), (std::to_string(count) + (count == 1 ? " value" : " values")).c_str());
    auto* clearButton = gtk_button_new_with_label("Clear");
    gtk_widget_set_valign(clearButton, GTK_ALIGN_CENTER);
    gtk_widget_set_sensitive(clearButton, count > 0);
    g_signal_connect(clearButton, "clicked", G_CALLBACK(+[](GtkButton* button, AdwActionRow* row) {
        ConfirmLoss(GTK_WIDGET(button), "Clear form history?", "Summit forgets everything you typed into forms.", "_Clear", [button, row] {
            Browser::shared().clearFormHistory();
            adw_action_row_set_subtitle(row, "0 values");
            gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);
        });
    }), clear);
    adw_action_row_add_suffix(ADW_ACTION_ROW(clear), clearButton);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), clear);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));

    auto* saved = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(saved), "Saved Addresses");
    g_object_set_data_full(G_OBJECT(saved), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    FillAddresses(ADW_PREFERENCES_GROUP(saved));
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(saved));

    auto* cards = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(cards), "Saved Cards");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(cards),
        "Filled in on secure pages after you confirm (with your finger where the fingerprint reader knows one).");
    g_object_set_data_full(G_OBJECT(cards), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    auto* add = gtk_button_new_with_label("Add Card…");
    gtk_widget_set_valign(add, GTK_ALIGN_CENTER);
    g_signal_connect(add, "clicked", G_CALLBACK(AddCardClicked), cards);
    adw_preferences_group_set_header_suffix(ADW_PREFERENCES_GROUP(cards), add);
    FillCards(ADW_PREFERENCES_GROUP(cards));
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(cards));
}

// Browser profiles (#157): each opens, and each but this window's and the
// default can be deleted (its folders go to the Trash).
void FillProfiles(AdwPreferencesGroup* group)
{
    RemoveRows(group);
    auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
    for (const auto& entry : Browser::shared().profiles().entries) {
        auto* row = adw_action_row_new();
        g_autofree char* title = g_markup_escape_text(entry.name.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        const bool mine = entry.id == summit::desktop::CurrentProfileID();
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), mine ? "This window's" : entry.id == summit::BrowserProfiles::kDefaultID ? "Default" : "");
        const auto& color = summit::FindProfileColor(entry.color);
        auto* swatch = gtk_label_new(nullptr);
        g_autofree char* markup = g_strdup_printf("<span background=\"#%02x%02x%02x\">    </span>", color.red, color.green, color.blue);
        gtk_label_set_markup(GTK_LABEL(swatch), markup);
        adw_action_row_add_prefix(ADW_ACTION_ROW(row), swatch);
        auto* open = gtk_button_new_with_label("Open");
        gtk_widget_set_valign(open, GTK_ALIGN_CENTER);
        g_object_set_data_full(G_OBJECT(open), "summit-profile", g_strdup(entry.id.c_str()), g_free);
        g_signal_connect(open, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
            Browser::shared().openProfile(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-profile")));
        }), nullptr);
        adw_action_row_add_suffix(ADW_ACTION_ROW(row), open);
        if (!mine && entry.id != summit::BrowserProfiles::kDefaultID) {
            auto* remove = gtk_button_new_from_icon_name("user-trash-symbolic");
            gtk_widget_set_valign(remove, GTK_ALIGN_CENTER);
            gtk_widget_set_tooltip_text(remove, "Delete…");
            gtk_widget_add_css_class(remove, "flat");
            g_object_set_data_full(G_OBJECT(remove), "summit-profile", g_strdup(entry.id.c_str()), g_free);
            g_object_set_data_full(G_OBJECT(remove), "summit-name", g_strdup(entry.name.c_str()), g_free);
            g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
                const std::string name = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-name"));
                const std::string id = static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-profile"));
                ConfirmLoss(GTK_WIDGET(group), "Delete the profile “" + name + "”?",
                    "Its history, bookmarks, cookies, website data, extensions and settings go to the Trash.", "_Delete", [group, id] {
                    auto error = Browser::shared().deleteProfile(id);
                    if (!error.empty()) {
                        auto* failed = adw_alert_dialog_new("Profile Not Deleted", error.c_str());
                        adw_alert_dialog_add_response(ADW_ALERT_DIALOG(failed), "close", "_Close");
                        adw_dialog_present(ADW_DIALOG(failed), GTK_WIDGET(group));
                    }
                    FillProfiles(group);
                });
            }), group);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), remove);
        }
        adw_preferences_group_add(group, row);
        rows->push_back(row);
    }
}

void AddTorGroup(AdwPreferencesPage* page)
{
    auto& browser = Browser::shared();
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Tor");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Private windows with Tor (main menu › New Private Window with Tor) send every page through Summit's own tor. Where "
        "Tor is blocked, a bridge reaches it. Changing the bridges restarts tor if Tor windows are open.");
    // The bridges: none, the built-in kinds, or your own lines.
    auto* bridges = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(bridges), "Bridges");
    auto* labels = gtk_string_list_new(nullptr);
    guint selected = 0;
    const auto& choices = summit::tor::BridgeChoices();
    for (guint i = 0; i < choices.size(); ++i) {
        gtk_string_list_append(labels, choices[i].label);
        if (browser.torSettings().bridges == choices[i].id)
            selected = i;
    }
    adw_combo_row_set_model(ADW_COMBO_ROW(bridges), G_LIST_MODEL(labels));
    g_object_unref(labels);
    adw_combo_row_set_selected(ADW_COMBO_ROW(bridges), selected);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), bridges);

    // Your bridge lines (bridges.torproject.org), one a line, checked as typed.
    auto* custom = adw_expander_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(custom), "Your bridges");
    adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(custom), "Bridge lines from bridges.torproject.org, one a line");
    auto* text = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(text), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text), GTK_WRAP_CHAR);
    gtk_widget_set_size_request(text, -1, 96);
    gtk_widget_set_margin_start(text, 12);
    gtk_widget_set_margin_end(text, 12);
    gtk_widget_set_margin_top(text, 8);
    gtk_widget_set_margin_bottom(text, 8);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), browser.torSettings().customBridges.c_str(), -1);
    auto* check = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(check), 0);
    gtk_label_set_wrap(GTK_LABEL(check), TRUE);
    gtk_widget_add_css_class(check, "dim-label");
    gtk_widget_set_margin_start(check, 12);
    gtk_widget_set_margin_end(check, 12);
    gtk_widget_set_margin_bottom(check, 8);
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(box), text);
    gtk_box_append(GTK_BOX(box), check);
    adw_expander_row_add_row(ADW_EXPANDER_ROW(custom), box);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), custom);
    auto checkLines = [](GtkLabel* label, const std::string& lines) {
        std::vector<std::string> errors;
        auto parsed = summit::tor::ParseBridgeLines(lines, &errors);
        std::string message = errors.empty() ? (parsed.empty() ? std::string("No bridges entered.")
            : std::to_string(parsed.size()) + (parsed.size() == 1 ? " bridge." : " bridges.")) : errors.front();
        gtk_label_set_text(label, message.c_str());
    };
    checkLines(GTK_LABEL(check), browser.torSettings().customBridges);
    g_object_set_data(G_OBJECT(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text))), "summit-check", check);
    g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), "changed", G_CALLBACK(+[](GtkTextBuffer* buffer, gpointer) {
        GtkTextIter start;
        GtkTextIter end;
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        g_autofree char* lines = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
        auto settings = Browser::shared().torSettings();
        settings.customBridges = lines ? lines : "";
        std::vector<std::string> errors;
        auto parsed = summit::tor::ParseBridgeLines(settings.customBridges, &errors);
        auto* label = GTK_LABEL(g_object_get_data(G_OBJECT(buffer), "summit-check"));
        std::string message = errors.empty() ? (parsed.empty() ? std::string("No bridges entered.")
            : std::to_string(parsed.size()) + (parsed.size() == 1 ? " bridge." : " bridges.")) : errors.front();
        gtk_label_set_text(label, message.c_str());
        Browser::shared().setTorSettings(settings);
    }), nullptr);
    (void)checkLines;
    gtk_widget_set_visible(custom, browser.torSettings().bridges == "custom");
    g_object_set_data(G_OBJECT(bridges), "summit-custom", custom);
    g_signal_connect(bridges, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        const auto& choices = summit::tor::BridgeChoices();
        guint index = adw_combo_row_get_selected(row);
        if (index >= choices.size())
            return;
        auto settings = Browser::shared().torSettings();
        settings.bridges = choices[index].id;
        gtk_widget_set_visible(GTK_WIDGET(g_object_get_data(G_OBJECT(row), "summit-custom")), settings.bridges == "custom");
        Browser::shared().setTorSettings(settings);
    }), nullptr);

    auto* onion = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(onion), "Open sites' .onion addresses automatically in Tor windows");
    adw_switch_row_set_active(ADW_SWITCH_ROW(onion), browser.torSettings().openOnionAutomatically);
    g_signal_connect(onion, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        auto settings = Browser::shared().torSettings();
        settings.openOnionAutomatically = adw_switch_row_get_active(row);
        Browser::shared().setTorSettings(settings);
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), onion);

    // Whether this system has tor.
    auto* program = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(program), "tor");
    const std::string tor = summit::desktop::TorService::torProgram();
    const std::string transport = summit::desktop::TorService::transportProgram();
    std::string where = tor.empty() ? "Not installed: install your distribution's tor package (sudo apt install tor, sudo dnf install tor)."
        : tor + (transport.empty() ? " (no lyrebird or obfs4proxy: bridges with a transport need one)" : ", transports: " + transport);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(program), where.c_str());
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), program);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

// Summit's own connections (#417) with the master switch and a switch for
// each (#625); a connection a new version added waits for Allow or Keep Off.
void AddOwnConnectionsGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Summit's Own Connections");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group), "Requests Summit makes by itself, not for a page "
        "you opened. None carries an install id or usage data; all use a generic user agent and your proxy.");
    const auto& choices = Browser::shared().profile().services;
    auto* master = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(master), "Let Summit make its own connections");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(master), "Off: Summit contacts nothing by itself, only the sites you open "
        "and the connections you set up (secure DNS, Sync, Tor).");
    adw_switch_row_set_active(ADW_SWITCH_ROW(master), choices.enabled);
    g_signal_connect(master, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        const bool on = adw_switch_row_get_active(row);
        auto& browser = Browser::shared();
        browser.profile().services.enabled = on;
        summit::SetOwnConnectionChoices(browser.profile().services);
        browser.saveSoon();
        browser.liveFolders().changed(); // They say when they are off.
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), master);
    if (const auto pending = summit::PendingOwnConnections(choices); !pending.empty()) {
        auto* row = adw_action_row_new();
        gchar* title = g_markup_escape_text(summit::OwnConnectionsNotice(pending).c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        g_free(title);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
        for (const bool allow : { false, true }) {
            auto* button = gtk_button_new_with_label(allow ? "Allow" : "Keep Off");
            gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
            if (allow)
                gtk_widget_add_css_class(button, "suggested-action");
            g_object_set_data(G_OBJECT(button), "summit-allow", GINT_TO_POINTER(allow));
            g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer row) {
                const bool allow = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "summit-allow"));
                auto& browser = Browser::shared();
                summit::AnswerPendingOwnConnections(browser.profile().services, allow);
                summit::SetOwnConnectionChoices(browser.profile().services);
                browser.saveSoon();
                browser.liveFolders().changed(); // They say when they are off.
                gtk_widget_set_visible(GTK_WIDGET(row), FALSE);
            }), row);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), button);
        }
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
    }
    auto* expander = adw_expander_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(expander), "What Summit connects to");
    for (const auto& connection : summit::desktop::OwnConnections()) {
        std::string text = std::string("To: ") + connection.destination + "\nWhen: " + connection.when;
        GtkWidget* row;
        if (connection.switchable) {
            row = adw_switch_row_new();
            text += std::string("\nOff: ") + connection.whenOff;
            if (*connection.control)
                text += std::string("\nAlso turned off by: ") + connection.control;
            adw_switch_row_set_active(ADW_SWITCH_ROW(row), summit::OwnConnectionAllowed(choices, connection.id));
            g_object_set_data(G_OBJECT(row), "summit-id", const_cast<char*>(connection.id));
            g_object_bind_property(master, "active", row, "sensitive", G_BINDING_SYNC_CREATE);
            g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
                auto& browser = Browser::shared();
                const char* id = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-id"));
                auto& services = browser.profile().services;
                if (const auto* connection = summit::FindOwnConnection(id); connection && summit::OwnConnectionPending(services, *connection))
                    return; // Answered with Allow or Keep Off.
                summit::SetOwnConnectionOn(services, id, adw_switch_row_get_active(row));
                summit::SetOwnConnectionChoices(services);
                browser.saveSoon();
                browser.liveFolders().changed(); // They say when they are off.
            }), nullptr);
        } else {
            row = adw_action_row_new();
            text += std::string("\nTurned off by: ") + connection.control;
        }
        gchar* title = g_markup_escape_text(connection.name, -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        g_free(title);
        gchar* subtitle = g_markup_escape_text(text.c_str(), -1);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
        g_free(subtitle);
        adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(row), 0);
        adw_expander_row_add_row(ADW_EXPANDER_ROW(expander), row);
    }
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), expander);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

void AddProfilesGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Profiles");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Each profile has its own history, bookmarks, settings, extensions, cookies and website data, in windows of its own "
        "(main menu › Profiles › New Profile… makes one).");
    g_object_set_data_full(G_OBJECT(group), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    FillProfiles(ADW_PREFERENCES_GROUP(group));
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

void AddWebAppsGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Web Apps");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Websites installed with Install as App…: each opens in a window of its own from your applications. Removing one "
        "removes its launcher; the site's data stays.");
    g_object_set_data_full(G_OBJECT(group), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    FillWebApps(ADW_PREFERENCES_GROUP(group));
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

void AddDeveloperPreferences(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Developer");
    // #443: packages no store signed (a folder, a ZIP file, a package sent
    // by someone) install only with this on.
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Extension developer mode",
        "Install extensions that neither the Chrome Web Store nor Mozilla has signed. Only for extensions you trust.",
        &Profile::extensionDeveloperMode);
    // As air/OS's (docs/linux.md "WebDriver").
    AddSwitch(ADW_PREFERENCES_GROUP(group), "Allow remote automation (WebDriver) of this profile",
        "Without it, only a Summit started with --profile and another profile can be automated.", &Profile::automationAllowed);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));

    // The built-in MCP server (docs/mcp.md, Mcp.h).
    auto& service = Browser::shared().mcp();
    auto* mcp = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(mcp), "Debugging Tools (MCP Server)");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(mcp), service.fromEnvironment()
            ? "Set by SUMMIT_MCP in the environment."
            : "Lets a debugging client such as Claude Code look inside Summit: its tabs and pages, processes and log. Every window "
              "says so while it is on. Clients need the access token.");
    auto* enabled = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(enabled), "Let debugging tools connect to Summit");
    adw_switch_row_set_active(ADW_SWITCH_ROW(enabled), service.enabled());
    g_signal_connect(enabled, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mcpEnabled = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(mcp), enabled);
    auto* port = adw_spin_row_new_with_range(1024, 65535, 1);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(port), "Port");
    adw_spin_row_set_value(ADW_SPIN_ROW(port), service.port());
    g_signal_connect(port, "notify::value", G_CALLBACK(+[](AdwSpinRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mcpPort = static_cast<int>(adw_spin_row_get_value(row));
        Browser::shared().saveSoon();
        // Once the number settles, not at each step of the arrows or digit typed.
        static guint pending = 0;
        if (pending)
            g_source_remove(pending);
        pending = g_timeout_add(1000, [](gpointer) -> gboolean {
            pending = 0;
            Browser::shared().mcp().apply();
            return G_SOURCE_REMOVE;
        }, nullptr);
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(mcp), port);
    auto* local = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(local), "Only from this computer");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(local), "Off: every network interface, protected by the token.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(local), service.localOnly());
    g_signal_connect(local, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mcpLocalOnly = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(mcp), local);
    auto* privateWindows = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(privateWindows), "Also in private windows");
    adw_switch_row_set_active(ADW_SWITCH_ROW(privateWindows), service.privateWindows());
    g_signal_connect(privateWindows, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mcpPrivateWindows = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(mcp), privateWindows);
    // Client approval (#648): a new client is asked about before it acts
    // (clients from other computers always are, unless allowed always).
    auto* ask = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ask), "Ask before new MCP clients act");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(ask), "Allow Once, for 30 Minutes or Always. Clients from other computers are "
        "always asked about.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(ask), Browser::shared().profile().mcpAskClients);
    g_signal_connect(ask, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().mcpAskClients = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
        Browser::shared().mcp().apply();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(mcp), ask);
    auto* forget = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(forget), "Clients allowed always");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(forget), Browser::shared().profile().mcpApprovedClients.empty() ? "None"
        : (std::to_string(Browser::shared().profile().mcpApprovedClients.size()) + " (name and address)").c_str());
    auto* forgetButton = gtk_button_new_with_label("Forget");
    gtk_widget_set_valign(forgetButton, GTK_ALIGN_CENTER);
    gtk_widget_set_sensitive(forgetButton, !Browser::shared().profile().mcpApprovedClients.empty());
    g_signal_connect(forgetButton, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer row) {
        Browser::shared().profile().mcpApprovedClients.clear();
        summit::mcp::Clients::Shared().SetAlwaysApproved({});
        Browser::shared().saveSoon();
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "None");
        gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);
    }), forget);
    adw_action_row_add_suffix(ADW_ACTION_ROW(forget), forgetButton);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(mcp), forget);
    for (auto* row : { enabled, port, local, privateWindows, ask })
        gtk_widget_set_sensitive(row, !service.fromEnvironment());
    auto* status = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(status), "Status");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(status), service.status().c_str());
    adw_action_row_set_subtitle_selectable(ADW_ACTION_ROW(status), TRUE);
    // While Preferences are open.
    auto* statusRef = g_new0(GWeakRef, 1);
    g_weak_ref_init(statusRef, status);
    g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, 1, [](gpointer data) -> gboolean {
        auto* weak = static_cast<GWeakRef*>(data);
        g_autoptr(GObject) row = static_cast<GObject*>(g_weak_ref_get(weak));
        if (!row)
            return G_SOURCE_REMOVE;
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), Browser::shared().mcp().status().c_str());
        return G_SOURCE_CONTINUE;
    }, statusRef, [](gpointer data) {
        g_weak_ref_clear(static_cast<GWeakRef*>(data));
        g_free(data);
    });
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(mcp), status);
    auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(buttons, 8);
    auto* copy = gtk_button_new_with_label("Copy Client Configuration");
    g_signal_connect(copy, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
        const auto text = Browser::shared().mcp().clientConfiguration();
        gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(button)), text.c_str());
    }), nullptr);
    auto* token = gtk_button_new_with_label("New Access Token");
    gtk_widget_set_tooltip_text(token, "Clients with the old token can no longer connect.");
    g_signal_connect(token, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer) {
        ConfirmLoss(GTK_WIDGET(button), "Make a new access token?", "Clients with the old one can no longer connect.", "_New Token",
            [] { Browser::shared().mcp().newToken(); });
    }), nullptr);
    gtk_widget_set_sensitive(token, !service.fromEnvironment());
    gtk_box_append(GTK_BOX(buttons), copy);
    gtk_box_append(GTK_BOX(buttons), token);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(mcp), buttons);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(mcp));
}

void AddSitePermissionsPage(AdwDialog* dialog)
{
    auto* page = adw_preferences_page_new();
    adw_preferences_page_set_title(ADW_PREFERENCES_PAGE(page), "Site Permissions");
    adw_preferences_page_set_name(ADW_PREFERENCES_PAGE(page), "sites");
    adw_preferences_page_set_icon_name(ADW_PREFERENCES_PAGE(page), "camera-web-symbolic");
    AddSiteDefaultsGroups(ADW_PREFERENCES_PAGE(page));
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Saved Answers");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "What sites may use without asking again, or may not ask for. Screen sharing and clipboard reading are never remembered.");
    g_object_set_data_full(G_OBJECT(group), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    auto* removeAll = gtk_button_new_with_label("Remove All");
    gtk_widget_add_css_class(removeAll, "destructive-action");
    gtk_widget_set_valign(removeAll, GTK_ALIGN_CENTER);
    g_signal_connect(removeAll, "clicked", G_CALLBACK(+[](GtkButton*, AdwPreferencesGroup* group) {
        Browser::shared().removeAllSavedPermissions();
        FillSitePermissions(group);
    }), group);
    adw_preferences_group_set_header_suffix(ADW_PREFERENCES_GROUP(group), removeAll);
    FillSitePermissions(ADW_PREFERENCES_GROUP(group));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(group));

    // Certificate exceptions (#409, #483).
    auto* certificates = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(certificates), "Accepted Certificates");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(certificates),
        "Certificates you chose to trust although Summit could not verify them, such as a router's own. Each lapses a week after "
        "you accepted it. A removed certificate is refused again once Summit restarts.");
    g_object_set_data_full(G_OBJECT(certificates), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    auto* removeCertificates = gtk_button_new_with_label("Remove All");
    gtk_widget_add_css_class(removeCertificates, "destructive-action");
    gtk_widget_set_valign(removeCertificates, GTK_ALIGN_CENTER);
    g_signal_connect(removeCertificates, "clicked", G_CALLBACK(+[](GtkButton*, AdwPreferencesGroup* group) {
        Browser::shared().removeAllTrustedCertificates();
        FillCertificates(group);
    }), certificates);
    adw_preferences_group_set_header_suffix(ADW_PREFERENCES_GROUP(certificates), removeCertificates);
    FillCertificates(ADW_PREFERENCES_GROUP(certificates));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(certificates));
    AddPreferencesPage(dialog, ADW_PREFERENCES_PAGE(page));
}

// Secure DNS (#484), as air/OS's Preferences › Network: Off, Automatic, a
// provider, or a custom DoH address. Rows: the choice, NextDNS's
// configuration ID, the custom address, and what is in use.
struct SecureDNSRows {
    AdwComboRow* mode;
    GtkWidget* nextDNS;
    GtkWidget* custom;
    GtkWidget* inUse;
};

std::vector<std::pair<std::string, std::string>> SecureDNSChoices()
{
    // (mode, provider) in the combo row's order.
    std::vector<std::pair<std::string, std::string>> choices { { "off", "" }, { "automatic", "" } };
    for (const auto& provider : summit::network::SecureDNSProviders())
        choices.push_back({ "provider", provider.id });
    choices.push_back({ "custom", "" });
    return choices;
}

void UpdateSecureDNSRows(SecureDNSRows* rows)
{
    const auto& dns = Browser::shared().profile().network.dns;
    gtk_widget_set_visible(rows->nextDNS, dns.mode == "provider" && dns.provider == "nextdns");
    gtk_widget_set_visible(rows->custom, dns.mode == "custom");
    auto resolved = summit::network::ResolveSecureDNS(dns, Browser::systemNameServers());
    std::string inUse = resolved.description;
    if (Browser::shared().profile().network.proxy.Manual())
        inUse += " (names a proxy reaches are looked up by the proxy)";
    adw_action_row_set_subtitle(ADW_ACTION_ROW(rows->inUse), inUse.c_str());
}

void ApplySecureDNS(SecureDNSRows* rows)
{
    Browser::shared().applySettings();
    Browser::shared().saveSoon();
    UpdateSecureDNSRows(rows);
}

void AddSecureDNSGroup(AdwPreferencesPage* page)
{
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Secure DNS");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Looks names up over HTTPS (DNS over HTTPS). Automatic uses it when the system's name server offers it, and the "
        "system's resolver when it fails; a provider is always used, and a page it cannot look up does not load.");
    auto* rows = new SecureDNSRows;
    g_object_set_data_full(G_OBJECT(group), "summit-dns-rows", rows, [](gpointer data) { delete static_cast<SecureDNSRows*>(data); });

    rows->mode = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(rows->mode), "Secure DNS");
    std::vector<std::string> labels { "Off", "Automatic" };
    for (const auto& provider : summit::network::SecureDNSProviders())
        labels.push_back(provider.name);
    labels.push_back("Custom");
    std::vector<const char*> names;
    for (const auto& label : labels)
        names.push_back(label.c_str());
    names.push_back(nullptr);
    auto* model = gtk_string_list_new(names.data());
    adw_combo_row_set_model(rows->mode, G_LIST_MODEL(model));
    g_object_unref(model);
    const auto& dns = Browser::shared().profile().network.dns;
    auto choices = SecureDNSChoices();
    for (size_t index = 0; index < choices.size(); ++index) {
        if (choices[index].first == dns.mode && (dns.mode != "provider" || choices[index].second == dns.provider))
            adw_combo_row_set_selected(rows->mode, index);
    }
    g_signal_connect(rows->mode, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, SecureDNSRows* rows) {
        auto choices = SecureDNSChoices();
        auto index = std::min<size_t>(adw_combo_row_get_selected(row), choices.size() - 1);
        auto& dns = Browser::shared().profile().network.dns;
        dns.mode = choices[index].first;
        if (!choices[index].second.empty())
            dns.provider = choices[index].second;
        ApplySecureDNS(rows);
    })), rows);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), GTK_WIDGET(rows->mode));

    auto addEntry = [&](const char* title, std::string summit::network::SecureDNSSettings::*field) {
        auto* row = adw_entry_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        gtk_editable_set_text(GTK_EDITABLE(row), (Browser::shared().profile().network.dns.*field).c_str());
        adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(row), TRUE);
        g_object_set_data(G_OBJECT(row), "summit-custom", GINT_TO_POINTER(field == &summit::network::SecureDNSSettings::customURL));
        g_signal_connect(row, "apply", G_CALLBACK(+[](AdwEntryRow* row, SecureDNSRows* rows) {
            std::string text = summit::Trim(gtk_editable_get_text(GTK_EDITABLE(row)));
            bool custom = g_object_get_data(G_OBJECT(row), "summit-custom");
            if (Refuse(row, custom ? summit::desktop::SecureDNSProblem(text) : summit::desktop::NextDNSProblem(text)))
                return;
            auto& dns = Browser::shared().profile().network.dns;
            (custom ? dns.customURL : dns.nextDNSId) = text;
            ApplySecureDNS(rows);
        }), rows);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        return row;
    };
    rows->nextDNS = addEntry("NextDNS configuration ID", &summit::network::SecureDNSSettings::nextDNSId);
    rows->custom = addEntry("DNS over HTTPS address (https://…)", &summit::network::SecureDNSSettings::customURL);
    rows->inUse = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(rows->inUse), "In use");
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), rows->inUse);
    UpdateSecureDNSRows(rows);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

// Another proxy for private windows (#952).
void AddPrivateProxyGroup(AdwPreferencesPage* page)
{
    auto* group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(group, "Proxy of Private Windows");
    adw_preferences_group_set_description(group, summit::desktop::kPrivateProxyNote);
    auto* mode = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(mode), "Private windows connect");
    const char* modes[] = { "As the other windows do", "Only through this proxy", nullptr };
    auto* model = gtk_string_list_new(modes);
    adw_combo_row_set_model(ADW_COMBO_ROW(mode), G_LIST_MODEL(model));
    g_object_unref(model);
    adw_combo_row_set_selected(ADW_COMBO_ROW(mode), Browser::shared().profile().OwnPrivateProxy());
    g_signal_connect(mode, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer) {
        ProxyOf(true).mode = adw_combo_row_get_selected(row) == 1 ? "manual" : "system";
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    })), nullptr);
    adw_preferences_group_add(group, mode);
    AddProxyRow(group, "HTTP proxy for all pages (host:port)", &summit::network::ProxySettings::http, true);
    AddProxyRow(group, "SOCKS 5 proxy (host:port)", &summit::network::ProxySettings::socks, true);
    AddProxyRow(group, "No proxy for", &summit::network::ProxySettings::bypass, true);
    AddProxyRow(group, "Exit country or zone for Blend in (NL or America/Chicago)", &summit::network::ProxySettings::exitLocation, true);
    adw_preferences_page_add(page, group);
}

void AddNetworkPage(AdwDialog* dialog)
{
    auto* page = adw_preferences_page_new();
    adw_preferences_page_set_title(ADW_PREFERENCES_PAGE(page), "Network");
    adw_preferences_page_set_name(ADW_PREFERENCES_PAGE(page), "network");
    adw_preferences_page_set_icon_name(ADW_PREFERENCES_PAGE(page), "preferences-system-network-symbolic");
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Proxy");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "An extension that sets a proxy (proxy.settings) takes precedence while it is installed.");
    auto* mode = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(mode), "Connect");
    const char* modes[] = { "With the system's proxy settings", "Directly, without a proxy", "Through the proxy below", "With a proxy script", nullptr };
    auto* model = gtk_string_list_new(modes);
    adw_combo_row_set_model(ADW_COMBO_ROW(mode), G_LIST_MODEL(model));
    g_object_unref(model);
    const auto& proxy = Browser::shared().profile().network.proxy;
    adw_combo_row_set_selected(ADW_COMBO_ROW(mode), proxy.mode == "none" ? 1 : proxy.mode == "manual" ? 2 : proxy.mode == "pac" ? 3 : 0);
    g_signal_connect(mode, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer) {
        static const char* values[] = { "system", "none", "manual", "pac" };
        Browser::shared().profile().network.proxy.mode = values[std::min<guint>(adw_combo_row_get_selected(row), 3)];
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
        UpdateHttpsOffer(GTK_WIDGET(row));
    })), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), mode);
    AddProxyRow(ADW_PREFERENCES_GROUP(group), "HTTP proxy (host:port)", &summit::network::ProxySettings::http);
    auto* https = AddProxyRow(ADW_PREFERENCES_GROUP(group), "HTTPS proxy (host:port)", &summit::network::ProxySettings::https);
    auto* offer = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(offer), summit::network::kHttpsGoesDirectly);
    adw_action_row_set_title_lines(ADW_ACTION_ROW(offer), 0);
    auto* take = gtk_button_new_with_label(summit::network::kUseProxyForHttps);
    gtk_widget_set_valign(take, GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(ADW_ACTION_ROW(offer), take);
    g_signal_connect_object(take, "clicked", G_CALLBACK((+[](GtkWidget*, GtkWidget* https) {
        auto& proxy = Browser::shared().profile().network.proxy;
        const auto offered = summit::network::ProxyToOfferForHttps(proxy);
        if (offered.empty())
            return;
        // The field's own way in: checked, saved and applied as if typed.
        gtk_editable_set_text(GTK_EDITABLE(https), offered.c_str());
        gtk_widget_grab_focus(https);
        g_signal_emit_by_name(https, "apply");
    })), https, GConnectFlags(0));
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), offer);
    g_object_set_data(G_OBJECT(group), "summit-https-offer", offer);
    UpdateHttpsOffer(offer, false);
    AddProxyRow(ADW_PREFERENCES_GROUP(group), "SOCKS 5 proxy (host:port)", &summit::network::ProxySettings::socks);
    AddProxyRow(ADW_PREFERENCES_GROUP(group), "No proxy for", &summit::network::ProxySettings::bypass);
    auto* location = AddProxyRow(ADW_PREFERENCES_GROUP(group), "Exit country or zone for Blend in (NL or America/Chicago)",
        &summit::network::ProxySettings::exitLocation);
    auto* check = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(check), "Check the exit time zone");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(check), "Ask Proton through the applied HTTPS or SOCKS proxy.");
    auto* button = gtk_button_new_with_label("Check with Proton");
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(ADW_ACTION_ROW(check), button);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(check), button);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), check);
    g_signal_connect_object(button, "clicked", G_CALLBACK((+[](GtkWidget* button, GtkWidget* location) {
        auto* row = ADW_ACTION_ROW(gtk_widget_get_ancestor(button, ADW_TYPE_ACTION_ROW));
        gtk_widget_set_sensitive(button, FALSE);
        adw_action_row_set_subtitle(row, "Checking…");
        std::string before = gtk_editable_get_text(GTK_EDITABLE(location));
        g_object_ref(location);
        g_object_ref(row);
        Browser::shared().vpn().checkProxyTimeZone([location, row, before](const std::string& zone) {
            if (gtk_widget_get_root(location)) {
                gtk_widget_set_sensitive(adw_action_row_get_activatable_widget(row), TRUE);
                if (zone.empty())
                    adw_action_row_set_subtitle(row, "Could not check. Apply an HTTPS or SOCKS proxy, or enter the location above.");
                else if (before == gtk_editable_get_text(GTK_EDITABLE(location))) {
                    gtk_editable_set_text(GTK_EDITABLE(location), zone.c_str());
                    g_signal_emit_by_name(location, "apply");
                    adw_action_row_set_subtitle(row, "Saved the time zone reported through the proxy.");
                } else
                    adw_action_row_set_subtitle(row, "The location was edited. Check again to replace it.");
            }
            g_object_unref(location);
            g_object_unref(row);
        });
    })), location, G_CONNECT_DEFAULT);
    AddProxyRow(ADW_PREFERENCES_GROUP(group), "Address of a proxy script (PAC)", &summit::network::ProxySettings::pacURL);
    auto* script = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(script), summit::desktop::kProxyScriptNote);
    adw_action_row_set_title_lines(ADW_ACTION_ROW(script), 0);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), script);
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(group));
    AddPrivateProxyGroup(ADW_PREFERENCES_PAGE(page));
    AddSecureDNSGroup(ADW_PREFERENCES_PAGE(page));
    // Proton VPN (#333, #419), as air/OS's.
    auto* vpn = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(vpn), "VPN");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(vpn),
        "Summit follows the VPN connections of NetworkManager, Proton VPN's among them.");
    AddSwitch(ADW_PREFERENCES_GROUP(vpn), "Show the VPN button in the toolbar (Proton VPN)", "When Proton VPN is installed.", &Profile::showVpnButton);
    AddSwitch(ADW_PREFERENCES_GROUP(vpn), "Stop loading pages when Proton VPN disconnects",
        "Until it is connected again, or you load pages without it. Tor windows go on.", &Profile::vpnNetworkLock);
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), ADW_PREFERENCES_GROUP(vpn));
    AddPreferencesPage(dialog, ADW_PREFERENCES_PAGE(page));
}

void AddUpdateCheckRow(AdwPreferencesGroup* group)
{
    AddSwitch(group, "Check for updates", "Once a day, Summit asks GitHub whether a newer Summit for Linux is out.",
        &Profile::checkForUpdates);
    AddSwitch(group, "Ask to send a report after a crash", "Summit shows the report and asks, for a page at once, for itself at the next start. Nothing is sent without you.",
        &Profile::askAfterCrash);
}

using ClearHistoryChoices = decltype(Browser::shared().clearHistoryChoices());

void ShowClearDataDialog(GtkWidget* parent)
{
    auto* dialog = adw_alert_dialog_new("Clear History and Website Data",
        summit::desktop::kClearRangeText);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "cancel", "_Cancel", "clear", "C_lear", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "clear", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "cancel");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    std::vector<const char*> labels;
    for (const auto& range : summit::desktop::ClearRanges())
        labels.push_back(range.label);
    labels.push_back(nullptr);
    auto* range = gtk_drop_down_new_from_strings(labels.data());
    gtk_drop_down_set_selected(GTK_DROP_DOWN(range), 0);
    gtk_box_append(GTK_BOX(box), range);
    auto check = [box](const char* label, bool active) {
        auto* button = gtk_check_button_new_with_label(label);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(button), active);
        gtk_box_append(GTK_BOX(box), button);
        return button;
    };
    auto* history = check("History and form values", true);
    if (const char* text = Browser::shared().formsSyncedText()) {
        auto* synced = gtk_label_new(text);
        gtk_label_set_wrap(GTK_LABEL(synced), TRUE);
        gtk_label_set_xalign(GTK_LABEL(synced), 0);
        gtk_widget_set_margin_start(synced, 24);
        gtk_widget_add_css_class(synced, "caption");
        gtk_box_append(GTK_BOX(box), synced);
        gtk_accessible_update_relation(GTK_ACCESSIBLE(history), GTK_ACCESSIBLE_RELATION_DESCRIBED_BY, synced, nullptr, -1);
    }
    // With containers that have their own (#1318).
    if (const auto which = Browser::shared().clearHistoryChoices(); !which.empty()) {
        std::vector<const char*> names;
        for (const auto& [container, name] : which)
            names.push_back(name.c_str());
        names.push_back(nullptr);
        auto* of = gtk_drop_down_new_from_strings(names.data());
        gtk_widget_set_margin_start(of, 24);
        NameField(of, "Which history");
        gtk_box_append(GTK_BOX(box), of);
        g_object_bind_property(history, "active", of, "sensitive", G_BINDING_SYNC_CREATE);
        g_object_set_data(G_OBJECT(dialog), "summit-history-of", of);
        // As they are listed: one can be gone by the time of the answer.
        g_object_set_data_full(G_OBJECT(of), "summit-containers", new auto(which),
            [](gpointer which) { delete static_cast<ClearHistoryChoices*>(which); });
    }
    auto* cookies = check("Cookies and website data (signs you out)", true);
    auto* usedBefore = check(summit::desktop::kClearUsedBeforeLabel, false);
    gtk_widget_set_margin_start(usedBefore, 24);
    auto* cache = check("Cached pages and images", true);
    auto* downloads = check("The downloads list", false);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    g_object_set_data(G_OBJECT(dialog), "summit-range", range);
    g_object_set_data(G_OBJECT(dialog), "summit-history", history);
    g_object_set_data(G_OBJECT(dialog), "summit-cookies", cookies);
    g_object_set_data(G_OBJECT(dialog), "summit-cache", cache);
    g_object_set_data(G_OBJECT(dialog), "summit-used-before", usedBefore);
    // Only a time range spares them.
    auto offer = +[](GObject*, GParamSpec*, gpointer dialog) {
        auto of = [dialog](const char* name) { return g_object_get_data(G_OBJECT(dialog), name); };
        const auto& ranges = summit::desktop::ClearRanges();
        const guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(of("summit-range")));
        gtk_widget_set_sensitive(GTK_WIDGET(of("summit-used-before")), gtk_check_button_get_active(GTK_CHECK_BUTTON(of("summit-cookies")))
            && ranges[std::min<size_t>(selected, ranges.size() - 1)].seconds);
    };
    g_signal_connect(range, "notify::selected", G_CALLBACK(offer), dialog);
    g_signal_connect(cookies, "notify::active", G_CALLBACK(offer), dialog);
    g_object_set_data(G_OBJECT(dialog), "summit-downloads", downloads);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog* dialog, const char* response, gpointer) {
        if (g_strcmp0(response, "clear"))
            return;
        auto active = [dialog](const char* name) {
            return gtk_check_button_get_active(GTK_CHECK_BUTTON(g_object_get_data(G_OBJECT(dialog), name)));
        };
        Browser::ClearChoices choices;
        choices.history = active("summit-history");
        if (auto* of = static_cast<GtkDropDown*>(g_object_get_data(G_OBJECT(dialog), "summit-history-of"))) {
            const auto& which = *static_cast<ClearHistoryChoices*>(g_object_get_data(G_OBJECT(of), "summit-containers"));
            if (const guint selected = gtk_drop_down_get_selected(of); selected < which.size())
                choices.historyOf = which[selected].first;
        }
        choices.cookies = active("summit-cookies");
        choices.cache = active("summit-cache");
        choices.usedBefore = active("summit-used-before");
        choices.downloads = active("summit-downloads");
        const auto& ranges = summit::desktop::ClearRanges();
        guint selected = gtk_drop_down_get_selected(GTK_DROP_DOWN(g_object_get_data(G_OBJECT(dialog), "summit-range")));
        int64_t seconds = ranges[std::min<size_t>(selected, ranges.size() - 1)].seconds;
        int64_t since = seconds ? static_cast<int64_t>(time(nullptr)) - seconds : 0;
        Browser::shared().clearBrowsingData(since, choices, [](const std::string& error) {
            if (!error.empty())
                g_warning("Summit: clearing website data: %s", log::Plain(error));
        });
    }), nullptr);
    adw_dialog_present(ADW_DIALOG(dialog), parent);
}

void RunWhenAllowed(GtkWidget* anchor, const std::string& what, std::function<void(bool allowed)> done)
{
    ConfirmUser(anchor, what, std::move(done));
}

// Since Last Visit (docs/since-last-visit.md), as air/OS's Preferences ›
// Since Last Visit: the switch (the page menu's Track Changes), the style,
// when pages not visited stop being tracked, and the tracked pages.
namespace {
// Refills the group once the store's worker has read the pages (the group
// may be gone by then).
void RefillTrackedPages(AdwPreferencesGroup* group)
{
    auto* weak = g_new0(GWeakRef, 1);
    g_weak_ref_init(weak, group);
    auto ref = std::shared_ptr<GWeakRef>(weak, [](GWeakRef* weak) {
        g_weak_ref_clear(weak);
        g_free(weak);
    });
    Browser::shared().sinceLastVisit().pages([ref](std::vector<summit::sincelastvisit::Store::Page> pages) {
        auto* group = static_cast<AdwPreferencesGroup*>(g_weak_ref_get(ref.get()));
        if (!group)
            return;
        RemoveRows(group);
        auto* rows = static_cast<std::vector<GtkWidget*>*>(g_object_get_data(G_OBJECT(group), "summit-rows"));
        auto* stopAll = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(group), "summit-stop-all"));
        if (stopAll)
            gtk_widget_set_sensitive(stopAll, !pages.empty());
        if (pages.empty()) {
            auto* row = adw_action_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "None");
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), "Right-click a page and choose Track Changes.");
            adw_preferences_group_add(group, row);
            rows->push_back(row);
        }
        for (const auto& page : pages) {
            auto* row = adw_action_row_new();
            g_autofree char* title = g_markup_escape_text(summit::desktop::SinceLastVisit::label(page.key).c_str(), -1);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            gtk_widget_set_tooltip_text(row, summit::desktop::SinceLastVisit::label(page.key).c_str());
            auto* stop = gtk_button_new_from_icon_name("user-trash-symbolic");
            gtk_widget_set_valign(stop, GTK_ALIGN_CENTER);
            gtk_widget_set_tooltip_text(stop, "Stop Tracking");
            gtk_widget_add_css_class(stop, "flat");
            g_object_set_data_full(G_OBJECT(stop), "summit-key", g_strdup(page.key.c_str()), g_free);
            g_signal_connect(stop, "clicked", G_CALLBACK(+[](GtkButton* button, AdwPreferencesGroup* group) {
                gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);
                auto* weak = g_new0(GWeakRef, 1);
                g_weak_ref_init(weak, group);
                Browser::shared().sinceLastVisit().untrackKey(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-key")), [weak] {
                    if (auto* group = static_cast<AdwPreferencesGroup*>(g_weak_ref_get(weak))) {
                        RefillTrackedPages(group);
                        g_object_unref(group);
                    }
                    g_weak_ref_clear(weak);
                    g_free(weak);
                });
            }), group);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), stop);
            adw_preferences_group_add(group, row);
            rows->push_back(row);
        }
        g_object_unref(group);
    });
}
} // namespace

void AddSinceLastVisitGroup(AdwPreferencesPage* page)
{
    namespace slv = summit::sincelastvisit;
    using Choices = summit::SinceLastVisitPreferences;
    auto& preferences = Browser::shared().profile().sinceLastVisit;
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Since Last Visit");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "Right-click a page and choose Track Changes. When you come back to it, what is new or changed is marked, and you keep "
        "tracking it from there or stop. Not in private or Tor windows.");
    auto* enabled = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(enabled), "Offer Track Changes in the page menu");
    adw_switch_row_set_active(ADW_SWITCH_ROW(enabled), preferences.enabled);
    g_signal_connect(enabled, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().sinceLastVisit.enabled = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), enabled);

    auto combo = [&](const char* title, const char* subtitle, const std::vector<std::string>& labels, guint selected) {
        GtkStringList* names = gtk_string_list_new(nullptr);
        for (const auto& label : labels)
            gtk_string_list_append(names, label.c_str());
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        if (subtitle)
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
        g_object_unref(names);
        adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        return row;
    };
    std::vector<std::string> labels;
    guint selected = 0;
    for (size_t i = 0; i < std::size(slv::kStyles); ++i) {
        labels.push_back(slv::kStyles[i].label);
        if (preferences.style == slv::kStyles[i].id)
            selected = i;
    }
    auto* style = combo("Show changes", nullptr, labels, selected);
    g_object_bind_property(enabled, "active", style, "sensitive", G_BINDING_SYNC_CREATE);
    g_signal_connect(style, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().sinceLastVisit.style = slv::kStyles[std::min<guint>(adw_combo_row_get_selected(row), std::size(slv::kStyles) - 1)].id;
        Browser::shared().saveSoon();
    }), nullptr);
    labels.clear();
    selected = 0;
    for (size_t i = 0; i < std::size(Choices::kKeepChoices); ++i) {
        labels.push_back(slv::KeepLabel(Choices::kKeepChoices[i]));
        if (preferences.keepDays == Choices::kKeepChoices[i])
            selected = i;
    }
    auto* keep = combo("Stop tracking pages not visited for", "Clearing history or a site’s cookies and data also stops tracking its pages.",
        labels, selected);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));

    auto* pages = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(pages), "Tracked Pages");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(pages),
        "Only fingerprints of each page’s paragraphs are kept, on this computer; never the text.");
    g_object_set_data_full(G_OBJECT(pages), "summit-rows", new std::vector<GtkWidget*>, [](gpointer data) {
        delete static_cast<std::vector<GtkWidget*>*>(data);
    });
    auto* stopAll = gtk_button_new_with_mnemonic("_Stop Tracking All…");
    gtk_widget_set_valign(stopAll, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(stopAll, "flat");
    g_object_set_data(G_OBJECT(pages), "summit-stop-all", stopAll);
    g_signal_connect(stopAll, "clicked", G_CALLBACK(+[](GtkButton*, AdwPreferencesGroup* pages) {
        ConfirmLoss(GTK_WIDGET(pages), "Stop tracking every page?", "What Summit kept of them is forgotten.", "_Stop Tracking All", [pages] {
            Browser::shared().sinceLastVisit().forgetAll();
            RefillTrackedPages(pages);
        });
    }), pages);
    adw_preferences_group_set_header_suffix(ADW_PREFERENCES_GROUP(pages), stopAll);
    g_signal_connect(keep, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, AdwPreferencesGroup* pages) {
        const int days = Choices::kKeepChoices[std::min<guint>(adw_combo_row_get_selected(row), std::size(Choices::kKeepChoices) - 1)];
        Browser::shared().profile().sinceLastVisit.keepDays = days;
        Browser::shared().saveSoon();
        // Pages not visited for longer than the new setting go now (on the
        // store's worker, before the list is read again).
        if (days > 0) {
            g_object_ref(pages);
            Browser::shared().sinceLastVisit().prune(days, [pages] {
                RefillTrackedPages(pages);
                g_object_unref(pages);
            });
        }
    }), pages);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(pages));
    RefillTrackedPages(ADW_PREFERENCES_GROUP(pages));
    // Pages tracked from a browser window meanwhile.
    g_signal_connect(pages, "map", G_CALLBACK(+[](GtkWidget* pages, gpointer) { RefillTrackedPages(ADW_PREFERENCES_GROUP(pages)); }), nullptr);
    AddWatchedPagesGroup(page);
}

void AddEnergyGroup(AdwPreferencesPage* page)
{
    namespace energy = summit::energy;
    const auto& profile = Browser::shared().profile();
    auto* group = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group), "Energy");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(group),
        "While Energy Saver saves, pages' animations run at 30 frames a second, background work waits longer, "
        "and tabs you don't use are unloaded (they load again when you select them).");

    auto combo = [&](const char* title, const char* subtitle, const std::vector<std::string>& labels, guint selected) {
        GtkStringList* names = gtk_string_list_new(nullptr);
        for (const auto& label : labels)
            gtk_string_list_append(names, label.c_str());
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        if (subtitle)
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
        g_object_unref(names);
        adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
        return row;
    };
    std::vector<std::string> labels;
    guint selected = 1;
    const std::string mode = energy::ModeName(energy::ParseMode(profile.energySaver));
    for (size_t i = 0; i < std::size(summit::desktop::kEnergyModes); ++i) {
        labels.push_back(summit::desktop::kEnergyModes[i].label);
        if (mode == summit::desktop::kEnergyModes[i].id)
            selected = i;
    }
    auto* saver = combo("Energy Saver", "On battery: also when the system's power saver is on.", labels, selected);
    g_signal_connect(saver, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        const auto& modes = summit::desktop::kEnergyModes;
        Browser::shared().profile().energySaver = modes[std::min<guint>(adw_combo_row_get_selected(row), std::size(modes) - 1)].id;
        Browser::shared().energySettingsChanged();
        Browser::shared().saveSoon();
    }), nullptr);

    labels.clear();
    selected = 0;
    const auto& choices = energy::UnloadChoices();
    bool found = false;
    for (size_t i = 0; i < choices.size(); ++i) {
        labels.push_back(energy::UnloadLabel(choices[i]));
        if (choices[i] == profile.unloadUnusedMinutes) {
            selected = i;
            found = true;
        }
    }
    // A value from elsewhere (sync, an edited profile) shows as itself.
    if (!found) {
        labels.push_back(energy::UnloadLabel(profile.unloadUnusedMinutes));
        selected = labels.size() - 1;
    }
    auto* unload = combo("While saving, unload tabs not used for",
        "Not tabs on screen, playing sound, using the camera, microphone or screen, downloading, with a changed form or a form's answer.",
        labels, selected);
    g_signal_connect(unload, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        const auto& choices = summit::energy::UnloadChoices();
        const guint index = adw_combo_row_get_selected(row);
        if (index < choices.size()) {
            Browser::shared().profile().unloadUnusedMinutes = choices[index];
            Browser::shared().saveSoon();
        }
    }), nullptr);

    AddMemorySaverRow(ADW_PREFERENCES_GROUP(group));

    auto* sites = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(sites), "Keep these sites awake (between commas)");
    gtk_editable_set_text(GTK_EDITABLE(sites), summit::desktop::SiteListText(profile.keepAwakeSites).c_str());
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(sites), TRUE);
    gtk_widget_set_tooltip_text(sites, "Never unloaded by Energy Saver or Memory Saver nor warned about. A site covers its subdomains.");
    g_signal_connect(sites, "apply", G_CALLBACK(+[](AdwEntryRow* row, gpointer) {
        std::string wrong;
        auto list = summit::desktop::ParseSiteList(gtk_editable_get_text(GTK_EDITABLE(row)), &wrong);
        if (Refuse(row, summit::desktop::SiteListProblem(wrong)))
            return;
        gtk_editable_set_text(GTK_EDITABLE(row), summit::desktop::SiteListText(list).c_str());
        Browser::shared().profile().keepAwakeSites = std::move(list);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), sites);

    auto* warnings = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(warnings), "Warn about background tabs that use a lot of power");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(warnings), "A hidden tab using most of a processor core for two minutes.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(warnings), profile.busyTabWarnings);
    g_signal_connect(warnings, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().busyTabWarnings = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), warnings);
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

} // namespace summit::gnome
