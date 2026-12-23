// Summit for GNOME: first-run setup (#647, core/FirstRun.h,
// docs/first-run.md), as air/OS's FirstRunWindow: a dialog over the first
// window of a new profile (and Run Setup Again), an AdwNavigationView
// of pages: welcome (Use Recommended Settings, or Customise), Summit's own
// connections, the search engine, the protection level, and importing,
// passwords and the default browser. Browser::finishFirstRun applies it.
#include "BrowserWindow.h"
#include "common/DefaultBrowser.h"
#include "common/OwnConnections.h"
#include "core/FirstRun.h"

#include <adwaita.h>

#include <string>
#include <utility>
#include <vector>

using summit::desktop::Browser;
namespace firstrun = summit::firstrun;

namespace summit::gnome {

namespace {

struct Setup {
    summit::desktop::Window* window = nullptr;
    uint64_t windowId = 0;
    bool first = false;
    firstrun::Choices choices;
    AdwDialog* dialog = nullptr;
    AdwNavigationView* navigation = nullptr;
    GtkWidget* master = nullptr;
    std::vector<std::pair<std::string, GtkWidget*>> connections, engines, levels, passwords;
    GtkWidget* makeDefault = nullptr;
    std::vector<AdwNavigationPage*> pages;
};

summit::desktop::Window* WindowOf(const Setup& setup)
{
    for (const auto& window : Browser::shared().windows())
        if (window->id() == setup.windowId)
            return window.get();
    return nullptr;
}

GtkWidget* Text(const std::string& text, bool dim = false)
{
    auto* label = gtk_label_new(text.c_str());
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_label_set_max_width_chars(GTK_LABEL(label), 60);
    if (dim)
        gtk_widget_add_css_class(label, "dim-label");
    return label;
}

void Finish(Setup* setup, bool recommended)
{
    if (!recommended) {
        auto& choices = setup->choices;
        choices.ownConnections = gtk_check_button_get_active(GTK_CHECK_BUTTON(setup->master));
        choices.ownConnectionsOff.clear();
        for (const auto& [id, box] : setup->connections)
            if (!gtk_check_button_get_active(GTK_CHECK_BUTTON(box)))
                choices.ownConnectionsOff.insert(id);
        for (const auto& [id, radio] : setup->engines)
            if (gtk_check_button_get_active(GTK_CHECK_BUTTON(radio)))
                choices.searchEngine = id;
        for (const auto& [id, radio] : setup->levels)
            if (gtk_check_button_get_active(GTK_CHECK_BUTTON(radio)))
                choices.contentBlocking = id;
        // Fingerprinting protection goes with the level: off with "Off".
        choices.fingerprintingProtection = choices.contentBlocking != "off";
        for (const auto& [id, radio] : setup->passwords)
            if (gtk_check_button_get_active(GTK_CHECK_BUTTON(radio)))
                choices.passwords = id;
        choices.makeDefaultBrowser = gtk_widget_get_sensitive(setup->makeDefault)
            && gtk_check_button_get_active(GTK_CHECK_BUTTON(setup->makeDefault));
    }
    Browser::shared().finishFirstRun(setup->choices, recommended, WindowOf(*setup));
    adw_dialog_force_close(setup->dialog);
}

// A page with a header bar (its Back) and Next, or Done on the last.
AdwNavigationPage* AddPage(Setup* setup, const char* title, GtkWidget* content, bool last)
{
    auto* toolbar = adw_toolbar_view_new();
    auto* header = adw_header_bar_new();
    adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(header), !setup->first);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);
    auto* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroller), TRUE);
    gtk_widget_set_margin_start(content, 24);
    gtk_widget_set_margin_end(content, 24);
    gtk_widget_set_margin_top(content, 12);
    gtk_widget_set_margin_bottom(content, 12);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), content);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), scroller);
    auto* bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_start(bottom, 12);
    gtk_widget_set_margin_end(bottom, 12);
    gtk_widget_set_margin_top(bottom, 6);
    gtk_widget_set_margin_bottom(bottom, 12);
    const int index = static_cast<int>(setup->pages.size());
    auto* step = gtk_label_new(("Step " + std::to_string(index + 1) + " of 4").c_str());
    gtk_widget_add_css_class(step, "dim-label");
    gtk_widget_set_hexpand(step, TRUE);
    gtk_label_set_xalign(GTK_LABEL(step), 0);
    gtk_box_append(GTK_BOX(bottom), step);
    auto* next = gtk_button_new_with_label(last ? "Done" : "Next");
    gtk_widget_add_css_class(next, "suggested-action");
    g_object_set_data(G_OBJECT(next), "summit-index", GINT_TO_POINTER(index));
    g_signal_connect(next, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
        auto* setup = static_cast<Setup*>(data);
        const int index = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "summit-index"));
        if (index + 1 < static_cast<int>(setup->pages.size()))
            adw_navigation_view_push(setup->navigation, setup->pages[index + 1]);
        else
            Finish(setup, false);
    }), setup);
    gtk_box_append(GTK_BOX(bottom), next);
    adw_toolbar_view_add_bottom_bar(ADW_TOOLBAR_VIEW(toolbar), bottom);
    auto* page = adw_navigation_page_new(toolbar, title);
    setup->pages.push_back(ADW_NAVIGATION_PAGE(g_object_ref_sink(page)));
    return ADW_NAVIGATION_PAGE(page);
}

GtkWidget* Radio(std::vector<std::pair<std::string, GtkWidget*>>& list, GtkWidget* box, const std::string& id, const std::string& label,
    const std::string& blurb, bool active)
{
    auto* radio = gtk_check_button_new_with_label(label.c_str());
    if (!list.empty())
        gtk_check_button_set_group(GTK_CHECK_BUTTON(radio), GTK_CHECK_BUTTON(list.front().second));
    gtk_check_button_set_active(GTK_CHECK_BUTTON(radio), active);
    gtk_box_append(GTK_BOX(box), radio);
    if (!blurb.empty()) {
        auto* text = Text(blurb, true);
        gtk_widget_set_margin_start(text, 28);
        gtk_box_append(GTK_BOX(box), text);
    }
    list.emplace_back(id, radio);
    return radio;
}

} // namespace

void ShowFirstRun(GtkWindow* parent, summit::desktop::Window* window, bool first)
{
    auto& browser = Browser::shared();
    auto* setup = new Setup;
    setup->window = window;
    setup->windowId = window ? window->id() : 0;
    setup->first = first;
    setup->choices = firstrun::Recommended(browser.profile());
    auto* dialog = adw_dialog_new();
    setup->dialog = ADW_DIALOG(dialog);
    adw_dialog_set_title(ADW_DIALOG(dialog), "Set Up Summit");
    adw_dialog_set_content_width(ADW_DIALOG(dialog), 560);
    adw_dialog_set_content_height(ADW_DIALOG(dialog), 520);
    // The first time it must be answered: Summit's own connections wait.
    adw_dialog_set_can_close(ADW_DIALOG(dialog), !first);
    g_object_set_data_full(G_OBJECT(dialog), "summit-setup", setup, [](gpointer data) {
        auto* setup = static_cast<Setup*>(data);
        for (auto* page : setup->pages)
            g_object_unref(page);
        if (setup->first && Browser::shared().firstRunPending())
            Browser::shared().firstRunClosed();
        delete setup;
    });
    auto* navigation = adw_navigation_view_new();
    setup->navigation = ADW_NAVIGATION_VIEW(navigation);

    // Welcome.
    auto* welcome = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_start(welcome, 24);
    gtk_widget_set_margin_end(welcome, 24);
    gtk_widget_set_margin_top(welcome, 12);
    gtk_widget_set_margin_bottom(welcome, 24);
    auto* title = gtk_label_new(first ? "Welcome to Summit" : "Set Up Summit");
    gtk_widget_add_css_class(title, "title-1");
    gtk_label_set_xalign(GTK_LABEL(title), 0);
    gtk_box_append(GTK_BOX(welcome), title);
    gtk_box_append(GTK_BOX(welcome), Text("Summit is set up to protect your privacy: it blocks trackers and ads from other sites, adds "
        "noise to fingerprinting and searches with DuckDuckGo. It makes a few connections of its own (updates, filter lists, safety "
        "lists); none is made before you choose here."));
    gtk_box_append(GTK_BOX(welcome), Text(first ? "Use Recommended Settings keeps exactly these defaults. Customise lets you choose "
        "the connections, the search engine, the protection level, importing, passwords and the default browser. You can change "
        "everything later in Preferences, or with Run Setup Again in the menu under More Tools."
        : "Keep Current Settings leaves everything as it is. Customise shows your current choices for the connections, the "
        "search engine, the protection level, passwords and the default browser, to change them.", true));
    auto* spacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(welcome), spacer);
    auto* buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    auto* customise = gtk_button_new_with_label("Customise…");
    // Again: the profile's current choices on every page, kept as they are.
    auto* recommended = gtk_button_new_with_label(first ? "Use Recommended Settings" : "Keep Current Settings");
    gtk_widget_add_css_class(recommended, "suggested-action");
    g_signal_connect(customise, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
        auto* setup = static_cast<Setup*>(data);
        adw_navigation_view_push(setup->navigation, setup->pages.front());
    }), setup);
    g_signal_connect(recommended, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) { Finish(static_cast<Setup*>(data), true); }), setup);
    gtk_box_append(GTK_BOX(buttons), customise);
    gtk_box_append(GTK_BOX(buttons), recommended);
    gtk_box_append(GTK_BOX(welcome), buttons);
    auto* welcomeToolbar = adw_toolbar_view_new();
    auto* welcomeHeader = adw_header_bar_new();
    adw_header_bar_set_show_title(ADW_HEADER_BAR(welcomeHeader), FALSE);
    // The first time it must be answered: no close button.
    adw_header_bar_set_show_end_title_buttons(ADW_HEADER_BAR(welcomeHeader), !first);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(welcomeToolbar), welcomeHeader);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(welcomeToolbar), welcome);
    adw_navigation_view_add(ADW_NAVIGATION_VIEW(navigation), ADW_NAVIGATION_PAGE(adw_navigation_page_new(welcomeToolbar, "Set Up Summit")));

    // Summit's own connections (#625).
    auto* connections = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append(GTK_BOX(connections), Text("Requests Summit makes by itself, not for a page you open. Each says where it goes.", true));
    setup->master = gtk_check_button_new_with_label("Summit may make its own connections");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(setup->master), setup->choices.ownConnections);
    gtk_box_append(GTK_BOX(connections), setup->master);
    for (const auto& connection : summit::desktop::OwnConnections()) {
        if (!connection.switchable)
            continue;
        auto* box = gtk_check_button_new_with_label(connection.name);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(box), !setup->choices.ownConnectionsOff.contains(connection.id));
        gtk_widget_set_tooltip_text(box, (std::string(connection.destination) + "; " + connection.when + ".\nOff: " + connection.whenOff
            + ".").c_str());
        gtk_widget_set_margin_start(box, 24);
        g_object_bind_property(setup->master, "active", box, "sensitive", G_BINDING_SYNC_CREATE);
        gtk_box_append(GTK_BOX(connections), box);
        setup->connections.emplace_back(connection.id, box);
    }
    AddPage(setup, "Summit's Own Connections", connections, false);

    // The search engine.
    auto* search = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(search), Text("For what you type in the address field that is not an address.", true));
    for (const auto& [id, name] : browser.firstRunEngines())
        Radio(setup->engines, search, id, name, std::string(firstrun::EngineBlurb(id)), id == setup->choices.searchEngine);
    AddPage(setup, "Search Engine", search, false);

    // The protection level.
    auto* protection = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(protection), Text("Against trackers, ads and fingerprinting, for every site. A site can have its own level "
        "from the shield in the toolbar.", true));
    for (const auto& level : firstrun::Levels())
        Radio(setup->levels, protection, std::string(level.id), std::string(level.label), std::string(level.blurb),
            level.id == setup->choices.contentBlocking);
    AddPage(setup, "Protection", protection, false);

    // Importing, passwords and the default browser.
    auto* rest = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    auto* import = gtk_button_new_with_label("Import from Another Browser…");
    gtk_widget_set_halign(import, GTK_ALIGN_START);
    g_signal_connect(import, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
        if (auto* window = BrowserWindow::fromWindowId(static_cast<Setup*>(data)->windowId))
            window->showImport();
    }), setup);
    gtk_box_append(GTK_BOX(rest), import);
    gtk_box_append(GTK_BOX(rest), Text("Bookmarks, history, open tabs, passwords and cookies, from a browser on this computer; or a bookmarks file.", true));
    auto* passwords = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_top(passwords, 12);
    Radio(setup->passwords, passwords, "summit", "Summit saves passwords (encrypted, on this computer)", {},
        setup->choices.passwords == "summit");
    for (const auto& manager : firstrun::PasswordManagers())
        Radio(setup->passwords, passwords, std::string(manager.id),
            "Use " + std::string(manager.name) + " (opens its page to install the extension)", {}, manager.id == setup->choices.passwords);
    Radio(setup->passwords, passwords, "none", "Do not save passwords", {}, setup->choices.passwords == "none");
    gtk_box_append(GTK_BOX(rest), passwords);
    setup->makeDefault = gtk_check_button_new_with_label("Make Summit the default browser");
    gtk_widget_set_margin_top(setup->makeDefault, 12);
    if (summit::desktop::QueryDefaultBrowser().isDefault) {
        gtk_check_button_set_label(GTK_CHECK_BUTTON(setup->makeDefault), "Summit is the default browser");
        gtk_check_button_set_active(GTK_CHECK_BUTTON(setup->makeDefault), TRUE);
        gtk_widget_set_sensitive(setup->makeDefault, FALSE);
    }
    gtk_box_append(GTK_BOX(rest), setup->makeDefault);
    AddPage(setup, "Bookmarks, Passwords and Links", rest, true);

    adw_dialog_set_child(ADW_DIALOG(dialog), navigation);
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(parent));
}

} // namespace summit::gnome
