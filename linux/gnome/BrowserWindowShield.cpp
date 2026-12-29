// Summit for GNOME: the shield of a browser window (#319, #483), a header
// bar button with what the protections did on the page, and a popover with
// the site's own choices, as air/OS's shield panel (src/ui/ShieldPanel.cpp)
// has them: the blocker's level, cross-site cookies, fingerprinting
// protection, cookie notices, tracking parameters, scripts, Only HTTPS,
// hardened mode, staying signed in when Summit clears data on quit, and
// Forget This Site.
#include "BrowserWindow.h"
#include "core/ExtensionPrivacy.h"
#include "core/PrivacyStats.h"

#include <algorithm>
#include <string>
#include <vector>

using summit::desktop::Browser;
using summit::desktop::Tab;

namespace summit::gnome {

namespace {

Browser& browser()
{
    return Browser::shared();
}

std::string Blocked(size_t count)
{
    return std::to_string(count) + (count == 1 ? " tracker or ad blocked on this page" : " trackers and ads blocked on this page");
}

// The panel's line under the site's name: what was blocked on the page shown.
std::string Summary(Tab& tab, const std::string& site)
{
    auto& profile = browser().profile();
    const auto choices = profile.ShieldChoices(site);
    const auto& protections = tab.protections();
    std::string summary;
    if (choices.shields.compatibility)
        summary = "Compatibility mode: nothing is blocked and no extension runs on this site.";
    else if (choices.shields.off)
        summary = "Shields are down: nothing is blocked on this site.";
    else if (summit::ContentBlockingInForce(profile, tab.isPrivate()) == "off")
        summary = "Blocking trackers and ads is off in Preferences.";
    else if (!browser().protections().blockerAvailable())
        summary = "The blocker is off (SUMMIT_CONTENT_BLOCKER=0).";
    else
        summary = protections.Stopped() ? Blocked(protections.Stopped()) + "." : std::string("Nothing was blocked on this page.");
    if (!choices.shields.off && !choices.shields.compatibility && protections.cookieNoticeHidden)
        summary += " A cookie notice was hidden.";
    if (!choices.shields.compatibility && !tab.isTor()) {
        if (const auto change = browser().extensions().blockingChangeText(tab.isPrivate()); !change.empty())
            summary += "\n" + change;
    }
    return summary;
}

// Rows of the panel that shields down (and Compatibility mode) turn off.
struct ShieldRows {
    BrowserWindow* window;
    uint64_t tab;
    std::vector<GtkWidget*> dependent;
    GtkWidget* shields = nullptr;
};

// What Compatibility mode changes (#628), as air/OS's shield panel says it.
constexpr const char* kCompatibilityChanges = "Blocking, cross-site cookie and fingerprinting protection, "
    "the site's own user agent and web font choices, and extensions are off for this site.";
constexpr const char* kCompatibilityNote = "Cookie and fingerprinting protection and the site's user agent and font choices are off too.";

void UpdateReaders(GtkWidget* panel, const Tab& tab)
{
    auto* heading = GTK_WIDGET(g_object_get_data(G_OBJECT(panel), "summit-readers-heading"));
    auto* details = GTK_LABEL(g_object_get_data(G_OBJECT(panel), "summit-readers"));
    const auto text = tab.protections().ReadersText();
    if (text != gtk_label_get_text(details))
        gtk_label_set_text(details, text.c_str());
    gtk_widget_set_visible(heading, !text.empty());
    gtk_widget_set_visible(GTK_WIDGET(details), !text.empty());
}

GtkWidget* SwitchRow(const char* title, const char* subtitle, bool active)
{
    auto* row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    if (subtitle)
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    adw_switch_row_set_active(ADW_SWITCH_ROW(row), active);
    return row;
}

} // namespace

GtkWidget* BrowserWindow::buildShieldButton()
{
    fShield = gtk_menu_button_new();
    auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    fShieldIcon = gtk_image_new_from_icon_name("security-high-symbolic");
    fShieldCount = gtk_label_new("");
    gtk_widget_add_css_class(fShieldCount, "caption");
    gtk_widget_add_css_class(fShieldCount, "numeric");
    gtk_box_append(GTK_BOX(box), fShieldIcon);
    gtk_box_append(GTK_BOX(box), fShieldCount);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(fShield), box);
    // The panel is made each time it opens, for the page shown then.
    gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(fShield), [](GtkMenuButton* button, gpointer data) {
        auto* self = static_cast<BrowserWindow*>(data);
        gtk_menu_button_set_popover(button, self->buildShieldPanel());
    }, this, nullptr);
    return fShield;
}

void BrowserWindow::updateShield()
{
    if (!fShield)
        return;
    Tab* tab = selectedTab();
    const std::string site = tab ? Browser::shieldSite(*tab) : std::string();
    // Compatibility mode (#628) has them down too.
    const auto shields = site.empty() ? summit::SiteShields() : browser().profile().ShieldChoices(site).shields;
    const bool down = !site.empty() && (shields.off || shields.compatibility);
    const size_t count = tab ? tab->protections().Stopped() : 0;
    gtk_image_set_from_icon_name(GTK_IMAGE(fShieldIcon), down ? "security-low-symbolic" : "security-high-symbolic");
    gtk_label_set_text(GTK_LABEL(fShieldCount), count ? std::to_string(count).c_str() : "");
    gtk_widget_set_visible(fShieldCount, count > 0);
    std::string tooltip = down ? "Shields are down for this site" : count ? "Shields — " + Blocked(count) : "Shields — nothing blocked on this page";
    gtk_widget_set_tooltip_text(fShield, tooltip.c_str());
    // The open panel follows the page (a reload after a change in it).
    if (GtkPopover* panel = gtk_menu_button_get_popover(GTK_MENU_BUTTON(fShield)); panel && tab && gtk_widget_get_visible(GTK_WIDGET(panel))) {
        auto* summary = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(panel), "summit-summary"));
        auto* panelSite = static_cast<const char*>(g_object_get_data(G_OBJECT(panel), "summit-site"));
        if (summary && panelSite && site == panelSite) {
            gtk_label_set_text(GTK_LABEL(summary), Summary(*tab, site).c_str());
            UpdateReaders(GTK_WIDGET(panel), *tab);
        }
    }
}

GtkWidget* BrowserWindow::buildShieldPanel()
{
    auto* popover = gtk_popover_new();
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_widget_set_size_request(box, 360, -1);
    // Keep the site's controls reachable even on a page with many readers.
    auto* scroll = GTK_SCROLLED_WINDOW(gtk_scrolled_window_new());
    gtk_scrolled_window_set_policy(scroll, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_max_content_height(scroll, 570);
    gtk_scrolled_window_set_propagate_natural_height(scroll, TRUE);
    gtk_scrolled_window_set_child(scroll, box);
    gtk_popover_set_child(GTK_POPOVER(popover), GTK_WIDGET(scroll));

    Tab* tab = selectedTab();
    const std::string site = tab ? Browser::shieldSite(*tab) : std::string();
    auto label = [box](const std::string& text, const char* style) {
        auto* widget = gtk_label_new(text.c_str());
        gtk_label_set_wrap(GTK_LABEL(widget), TRUE);
        gtk_label_set_xalign(GTK_LABEL(widget), 0);
        gtk_label_set_max_width_chars(GTK_LABEL(widget), 44);
        if (style)
            gtk_widget_add_css_class(widget, style);
        gtk_box_append(GTK_BOX(box), widget);
        return widget;
    };
    if (!tab || site.empty()) {
        label("Shields", "heading");
        label("Summit's protections apply to websites; this page is not one.", "dim-label");
        return popover;
    }
    auto& profile = browser().profile();
    const auto choices = profile.ShieldChoices(site);
    label(site, "title-4");
    g_object_set_data(G_OBJECT(popover), "summit-summary", label(Summary(*tab, site), nullptr));
    g_object_set_data(G_OBJECT(popover), "summit-readers-heading", label("Read by scripts", "heading"));
    auto* details = label("", nullptr);
    gtk_label_set_wrap_mode(GTK_LABEL(details), PANGO_WRAP_WORD_CHAR);
    g_object_set_data(G_OBJECT(popover), "summit-readers", details);
    UpdateReaders(popover, *tab);
    g_object_set_data_full(G_OBJECT(popover), "summit-site", g_strdup(site.c_str()), g_free);
    // The page's certificate, as air/OS's Connection security window.
    if (tab->url().rfind("https://", 0) == 0) {
        auto* certificate = gtk_button_new_with_label("View Certificate…");
        gtk_widget_add_css_class(certificate, "flat");
        gtk_widget_set_halign(certificate, GTK_ALIGN_START);
        g_object_set_data(G_OBJECT(certificate), "summit-popover", popover);
        g_object_set_data(G_OBJECT(certificate), "summit-tab", GSIZE_TO_POINTER(tab->id()));
        g_signal_connect(certificate, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
            const uint64_t id = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "summit-tab"));
            gtk_popover_popdown(GTK_POPOVER(g_object_get_data(G_OBJECT(button), "summit-popover")));
            if (Tab* tab = self->fModel->find(id))
                self->showCertificate(*tab);
        }), this);
        gtk_box_append(GTK_BOX(box), certificate);
    }
    if (!browser().shieldEditable(*tab)) {
        if (tab->isTor())
            label("Hardened mode is always on in Tor windows: no JIT, WebAssembly, WebGL or WebRTC.", nullptr);
        label("The site's choices are made in a normal window.", "dim-label");
        return popover;
    }

    auto* list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    gtk_box_append(GTK_BOX(box), list);
    auto* rows = new ShieldRows { this, tab->id(), { } };
    g_object_set_data_full(G_OBJECT(popover), "summit-shield", rows, [](gpointer data) { delete static_cast<ShieldRows*>(data); });

    // Each row changes one choice; the page loads again with it.
    auto change = [](GObject* row, const char* permission, int32_t state) {
        auto* rows = static_cast<ShieldRows*>(g_object_get_data(G_OBJECT(g_object_get_data(row, "summit-popover")), "summit-shield"));
        for (auto& window : browser().windows()) {
            if (Tab* tab = window->find(rows->tab)) {
                browser().changeShield(*tab, permission, state);
                break;
            }
        }
        rows->window->updateShield();
    };
    const bool compatibility = choices.shields.compatibility;
    auto add = [&](GtkWidget* row, bool dependent) {
        g_object_set_data(G_OBJECT(row), "summit-popover", popover);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
        if (dependent) {
            rows->dependent.push_back(row);
            gtk_widget_set_sensitive(row, !choices.shields.off && !compatibility);
        }
        return row;
    };

    // Compatibility mode (#628), first: the shields down and no extension
    // on the site, until Reset; the page loads again with it.
    auto* compatible = add(SwitchRow("Compatibility mode for this site", compatibility ? kCompatibilityNote : nullptr, compatibility), false);
    gtk_widget_set_tooltip_text(compatible, kCompatibilityChanges);
    auto* reset = gtk_button_new_with_label("Reset");
    gtk_widget_set_valign(reset, GTK_ALIGN_CENTER);
    gtk_widget_set_visible(reset, compatibility);
    adw_action_row_add_suffix(ADW_ACTION_ROW(compatible), reset);
    g_object_set_data(G_OBJECT(compatible), "summit-reset", reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(+[](GtkButton*, AdwSwitchRow* row) { adw_switch_row_set_active(row, FALSE); }), compatible);
    g_signal_connect(compatible, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer data) {
        const bool on = adw_switch_row_get_active(row);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row), on ? kCompatibilityNote : "");
        gtk_widget_set_visible(GTK_WIDGET(g_object_get_data(G_OBJECT(row), "summit-reset")), on);
        auto* rows = static_cast<ShieldRows*>(g_object_get_data(G_OBJECT(g_object_get_data(G_OBJECT(row), "summit-popover")), "summit-shield"));
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "compatibility", on ? 1 : -1);
        // The shields switch and the rows under it follow.
        bool down = false;
        for (auto& window : browser().windows())
            if (Tab* tab = window->find(rows->tab)) {
                down = browser().profile().ShieldChoices(Browser::shieldSite(*tab)).shields.off;
                break;
            }
        if (rows->shields) {
            gtk_widget_set_sensitive(rows->shields, !on);
            // Shown, not chosen: its handler does not run.
            const auto match = static_cast<GSignalMatchType>(G_SIGNAL_MATCH_ID | G_SIGNAL_MATCH_DETAIL);
            const guint notify = g_signal_lookup("notify", G_TYPE_OBJECT);
            const GQuark active = g_quark_from_static_string("active");
            g_signal_handlers_block_matched(rows->shields, match, notify, active, nullptr, nullptr, nullptr);
            adw_switch_row_set_active(ADW_SWITCH_ROW(rows->shields), !on && !down);
            g_signal_handlers_unblock_matched(rows->shields, match, notify, active, nullptr, nullptr, nullptr);
        }
        for (auto* dependent : rows->dependent)
            gtk_widget_set_sensitive(dependent, !on && !down);
    }), reinterpret_cast<gpointer>(+change));

    auto* shields = add(SwitchRow("Shields for this site", "Off: nothing is blocked or changed here.", !choices.shields.off && !compatibility), false);
    rows->shields = shields;
    gtk_widget_set_sensitive(shields, !compatibility);
    g_signal_connect(shields, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        const bool on = adw_switch_row_get_active(row);
        auto* rows = static_cast<ShieldRows*>(g_object_get_data(G_OBJECT(g_object_get_data(G_OBJECT(row), "summit-popover")), "summit-shield"));
        for (auto* dependent : rows->dependent)
            gtk_widget_set_sensitive(dependent, on);
        for (auto& window : browser().windows()) {
            if (Tab* tab = window->find(rows->tab)) {
                browser().changeShield(*tab, "shields", on ? -1 : 0);
                break;
            }
        }
        rows->window->updateShield();
    }), nullptr);

    auto* blocking = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(blocking), "Trackers and ads");
    const std::string level = profile.contentBlocking == "aggressive" ? "Aggressive" : profile.contentBlocking == "off" ? "Off" : "Standard";
    const std::string fallback = "Default (" + level + ")";
    const char* levels[] = { fallback.c_str(), "Standard", "Aggressive", "Off", nullptr };
    auto* model = gtk_string_list_new(levels);
    adw_combo_row_set_model(ADW_COMBO_ROW(blocking), G_LIST_MODEL(model));
    g_object_unref(model);
    adw_combo_row_set_selected(ADW_COMBO_ROW(blocking), choices.blockerOff ? 3 : choices.shields.blocking == "standard" ? 1
        : choices.shields.blocking == "aggressive" ? 2 : 0);
    add(blocking, true);
    g_signal_connect(blocking, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer data) {
        static const int32_t states[] = { -1, 1, 2, 0 };
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "content-blocker",
            states[std::min<guint>(adw_combo_row_get_selected(row), 3)]);
    })), reinterpret_cast<gpointer>(+change));

    // Cross-site cookies (#483): Allow lets what the site's pages embed keep
    // its cookies under "Prevent cross-site tracking" (shields down do too).
    auto* cookies = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(cookies), "Cross-site cookies");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(cookies), summit::PreventCrossSiteTrackingInForce(profile, tab->isPrivate())
        ? "Allow: what its pages embed keeps its cookies (some sign-ins need it)."
        : "Allowed everywhere: Prevent cross-site tracking is off.");
    const char* cookieChoices[] = { "Block", "Allow", nullptr };
    auto* cookieModel = gtk_string_list_new(cookieChoices);
    adw_combo_row_set_model(ADW_COMBO_ROW(cookies), G_LIST_MODEL(cookieModel));
    g_object_unref(cookieModel);
    adw_combo_row_set_selected(ADW_COMBO_ROW(cookies), choices.crossSiteCookies ? 1 : 0);
    add(cookies, true);
    g_signal_connect(cookies, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer data) {
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "cross-site-cookies",
            adw_combo_row_get_selected(row) == 1 ? 1 : -1);
    })), reinterpret_cast<gpointer>(+change));

    struct Toggle {
        const char* title;
        const char* subtitle;
        bool active;
        const char* permission;
        int32_t on, off;
    };
    const Toggle toggles[] = {
        { "Fingerprinting protection", "Canvas, WebGL and audio read with noise; fewer machine details.", !choices.fingerprintingOff,
            "fingerprinting", -1, 0 },
        { "Hide cookie notices", nullptr, !choices.shields.cookieNoticesShown, "cookie-notices", -1, 0 },
        { "Remove tracking parameters from links", nullptr, !choices.shields.linkTrackingKept, "link-tracking", -1, 0 },
    };
    for (const auto& toggle : toggles) {
        auto* row = add(SwitchRow(toggle.title, toggle.subtitle, toggle.active), true);
        g_object_set_data(G_OBJECT(row), "summit-permission", const_cast<char*>(toggle.permission));
        g_object_set_data(G_OBJECT(row), "summit-on", GINT_TO_POINTER(toggle.on));
        g_object_set_data(G_OBJECT(row), "summit-off", GINT_TO_POINTER(toggle.off));
        g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer data) {
            const char* key = adw_switch_row_get_active(row) ? "summit-on" : "summit-off";
            reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row),
                static_cast<const char*>(g_object_get_data(G_OBJECT(row), "summit-permission")), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), key)));
        }), reinterpret_cast<gpointer>(+change));
    }

    // Scripts and HTTPS keep the site's choice with shields down (as air/OS).
    auto* scripts = add(SwitchRow("Block scripts", "The site's pages run no JavaScript; some may not work.", choices.shields.scriptsOff), false);
    g_signal_connect(scripts, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer data) {
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "javascript", adw_switch_row_get_active(row) ? 0 : -1);
    }), reinterpret_cast<gpointer>(+change));
    // HTTPS-Only (#343): the site's choice, else Preferences'; under it what
    // this page's connection is.
    const bool continued = browser().siteHttpContinued(*tab);
    const char* httpsState = tab->secure() ? "This page came over a secure connection (HTTPS)."
        : continued ? tab->isTor() ? "Not secure: http allowed for this site until the Tor windows close." : tab->isPrivate() ? "Not secure: http allowed for this site until the private windows close." : "Not secure: http allowed for this site until Summit quits."
        : tab->url().rfind("https://", 0) == 0 ? "This page's certificate is not one Summit trusts." : "Not secure: this page came over http.";
    auto* https = add(SwitchRow("Only HTTPS", httpsState, !continued && browser().siteHttpsOnly(*tab)), false);
    g_object_set_data(G_OBJECT(https), "summit-everywhere", GINT_TO_POINTER(profile.httpsOnly));
    g_signal_connect(https, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer data) {
        // Back to the default where that is what was asked for.
        const bool everywhere = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "summit-everywhere"));
        const bool on = adw_switch_row_get_active(row);
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "https-only", on ? (everywhere ? -1 : 1) : (everywhere ? 0 : -1));
    }), reinterpret_cast<gpointer>(+change));

    // Hardened mode protects the computer, not privacy: shields down leave it.
    const auto policy = browser().hardeningFor(*tab);
    auto* hardened = add(SwitchRow("Hardened mode", policy.unfamiliar
        ? "This site is unfamiliar. Turn off hardened mode to trust it."
        : "No JIT, WebAssembly, WebGL or WebRTC on this site. Scripts run slower.", policy.enabled), false);
    gtk_widget_set_sensitive(GTK_WIDGET(hardened), !tab->unrecorded());
    g_signal_connect(hardened, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        auto* rows = static_cast<ShieldRows*>(g_object_get_data(G_OBJECT(g_object_get_data(G_OBJECT(row), "summit-popover")), "summit-shield"));
        for (auto& window : browser().windows()) {
            if (Tab* tab = window->find(rows->tab)) {
                browser().setSiteHardened(*tab, adw_switch_row_get_active(row));
                break;
            }
        }
        rows->window->updateToolbar();
    }), nullptr);

    // #639: the site's user agent and web fonts, and Reader view always.
    auto* agent = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(agent), "User agent");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(agent), "What this site is told the browser is, in its requests and to its scripts.");
    std::vector<const char*> agentLabels;
    guint agentChosen = 0;
    for (const auto& choice : summit::SiteUserAgentChoices()) {
        if (choices.shields.userAgent == choice.id)
            agentChosen = guint(agentLabels.size());
        agentLabels.push_back(choice.label);
    }
    agentLabels.push_back(nullptr);
    auto* agentModel = gtk_string_list_new(agentLabels.data());
    adw_combo_row_set_model(ADW_COMBO_ROW(agent), G_LIST_MODEL(agentModel));
    g_object_unref(agentModel);
    adw_combo_row_set_selected(ADW_COMBO_ROW(agent), agentChosen);
    add(agent, false);
    g_signal_connect(agent, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer data) {
        const guint index = adw_combo_row_get_selected(row);
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "user-agent", index ? int32_t(index) : -1);
    })), reinterpret_cast<gpointer>(+change));

    auto* fonts = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fonts), "Web fonts");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(fonts), "Icons drawn with a font may show as boxes when web fonts are blocked.");
    std::string fontsDefault = "Default";
    for (const auto& choice : summit::WebFontChoices()) {
        if (profile.webFonts == choice.id)
            fontsDefault = std::string("Default (") + choice.label + ")";
    }
    std::vector<const char*> fontLabels { fontsDefault.c_str() };
    guint fontsChosen = 0;
    for (const auto& choice : summit::WebFontChoices()) {
        if (choices.shields.webFonts == choice.id)
            fontsChosen = guint(fontLabels.size());
        fontLabels.push_back(choice.label);
    }
    fontLabels.push_back(nullptr);
    auto* fontModel = gtk_string_list_new(fontLabels.data());
    adw_combo_row_set_model(ADW_COMBO_ROW(fonts), G_LIST_MODEL(fontModel));
    g_object_unref(fontModel);
    adw_combo_row_set_selected(ADW_COMBO_ROW(fonts), fontsChosen);
    add(fonts, false);
    g_signal_connect(fonts, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer data) {
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "web-fonts", int32_t(adw_combo_row_get_selected(row)) - 1);
    })), reinterpret_cast<gpointer>(+change));

    // #730: the answer of this page's address, before Preferences' one.
    auto* autoplay = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(autoplay), "Media that play by themselves");
    const std::string autoplayDefault = std::string("Default (") + (profile.autoplay == "allow" ? "Allow" : profile.autoplay == "block" ? "Block" : "Only without sound") + ")";
    const char* autoplayLabels[] = { autoplayDefault.c_str(), "Allow", "Block", nullptr };
    auto* autoplayModel = gtk_string_list_new(autoplayLabels);
    adw_combo_row_set_model(ADW_COMBO_ROW(autoplay), G_LIST_MODEL(autoplayModel));
    g_object_unref(autoplayModel);
    const auto autoplayAnswer = browser().siteAutoplay(*tab);
    adw_combo_row_set_selected(ADW_COMBO_ROW(autoplay), !autoplayAnswer ? 0 : *autoplayAnswer ? 1 : 2);
    gtk_widget_set_sensitive(autoplay, !tab->unrecorded());
    add(autoplay, false);
    g_signal_connect(autoplay, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer) {
        auto* rows = static_cast<ShieldRows*>(g_object_get_data(G_OBJECT(g_object_get_data(G_OBJECT(row), "summit-popover")), "summit-shield"));
        const guint index = adw_combo_row_get_selected(row);
        for (auto& window : browser().windows()) {
            if (Tab* tab = window->find(rows->tab)) {
                browser().setSiteAutoplay(*tab, index ? std::optional(index == 1) : std::nullopt);
                break;
            }
        }
    })), nullptr);

    auto* reader = add(SwitchRow("Always use Reader on this site", "Its articles open in Reader view.", choices.shields.readerAlways), false);
    g_signal_connect(reader, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer data) {
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "reader", adw_switch_row_get_active(row) ? 1 : -1);
    }), reinterpret_cast<gpointer>(+change));

    // #328, #952: kept also when Summit clears data as it quits.
    auto* closing = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(closing), "When its tabs close");
    const char* closingLabels[] = { profile.forgetSitesOnClose ? "Default (forget it)" : "Default (keep it)", "Forget this site", "Keep it (stay signed in)", nullptr };
    auto* closingModel = gtk_string_list_new(closingLabels);
    adw_combo_row_set_model(ADW_COMBO_ROW(closing), G_LIST_MODEL(closingModel));
    g_object_unref(closingModel);
    adw_combo_row_set_selected(ADW_COMBO_ROW(closing), choices.shields.keepSignedIn ? 2 : choices.shields.forgetOnClose ? 1 : 0);
    add(closing, false);
    g_signal_connect(closing, "notify::selected", G_CALLBACK((+[](AdwComboRow* row, GParamSpec*, gpointer data) {
        const guint index = adw_combo_row_get_selected(row);
        reinterpret_cast<void (*)(GObject*, const char*, int32_t)>(data)(G_OBJECT(row), "forget-on-close", index == 1 ? 1 : index == 2 ? 0 : -1);
    })), reinterpret_cast<gpointer>(+change));

    auto* forget = gtk_button_new_with_label("Forget This Site…");
    gtk_widget_add_css_class(forget, "destructive-action");
    gtk_widget_set_halign(forget, GTK_ALIGN_START);
    g_object_set_data_full(G_OBJECT(forget), "summit-site", g_strdup(site.c_str()), g_free);
    g_object_set_data(G_OBJECT(forget), "summit-popover", popover);
    g_signal_connect(forget, "clicked", G_CALLBACK(+[](GtkButton* button, BrowserWindow* self) {
        const std::string site = summit::RegistrableDomain(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-site")));
        gtk_popover_popdown(GTK_POPOVER(g_object_get_data(G_OBJECT(button), "summit-popover")));
        self->confirm("Forget " + site + "?",
            browser().forgetSiteText(site), "Forget", [site](bool forget) {
                if (forget)
                    browser().forgetSite(site);
            });
    }), this);
    gtk_box_append(GTK_BOX(box), forget);
    label("Changes apply as the page loads again.", "dim-label");
    return popover;
}

void BrowserWindow::showCertificate(Tab& tab)
{
    auto summary = browser().certificateSummary(tab);
    if (summary.heading.empty()) {
        toast("This page has no certificate.");
        return;
    }
    // As air/OS's Connection security window: the verdict, then the details
    // in a text view (selectable, not selected on opening).
    auto* dialog = adw_dialog_new();
    adw_dialog_set_title(ADW_DIALOG(dialog), "Connection Security");
    adw_dialog_set_content_width(ADW_DIALOG(dialog), 560);
    adw_dialog_set_content_height(ADW_DIALOG(dialog), 400);
    auto* view = adw_toolbar_view_new();
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), adw_header_bar_new());
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    auto* heading = gtk_label_new(summary.heading.c_str());
    gtk_widget_add_css_class(heading, "title-4");
    gtk_label_set_xalign(GTK_LABEL(heading), 0);
    gtk_box_append(GTK_BOX(box), heading);
    auto* text = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(text), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(text), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(text), 12);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(text), 12);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(text), 12);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(text), 12);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text)), summary.text.c_str(), -1);
    auto* scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), text);
    gtk_widget_set_vexpand(scrolled, TRUE);
    gtk_widget_add_css_class(scrolled, "card");
    gtk_box_append(GTK_BOX(box), scrolled);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), box);
    adw_dialog_set_child(ADW_DIALOG(dialog), view);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(fWindow));
    adw_dialog_set_focus(ADW_DIALOG(dialog), text);
}

} // namespace summit::gnome
