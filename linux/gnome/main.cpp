// Summit for GNOME: the application (libadwaita). One process, a window per
// browser window; launching Summit again opens a window in the running one
// (GApplication's D-Bus uniqueness).
#include "../common/Profiler.h"
#include "../common/SandboxCheck.h"
#include "../common/StartGuard.h"
#include "../common/SessionEnd.h"
#include "../common/DefaultBrowser.h"
#include "../common/Extensions.h"
#include "../common/RecentFiles.h"
#include "BrowserWindow.h"
#include "GraphicsLoss.h"
#include "KeepAbove.h"
#include "PictureInPictureWindow.h"
#include "Preferences.h"
#include "WebViewWidget.h"

#include "core/Address.h"
#include "core/LogText.h"
#include "core/TabOrganizer.h"
#include "core/UserAgent.h"

#include <cstring>
#include <glib-unix.h>
#include <signal.h>
#include <sys/stat.h>
#include <string>

using summit::desktop::Browser;
using summit::desktop::FollowSessionEnd;
using summit::gnome::BrowserWindow;

namespace {

// The Web Inspector's window (Browser::inspectorWindow): the engine's view
// for it in a window of its own, titled by the inspector ("Web Inspector —
// the page's address"). Closing the window closes the inspector.
void InspectorWindow(WPEView* view, unsigned event)
{
    auto* window = static_cast<GtkWindow*>(g_object_get_data(G_OBJECT(view), "summit-inspector-window"));
    g_debug("Summit: Web Inspector window event %u (window %p)", event, static_cast<void*>(window));
    if (event == 1) {
        if (window) {
            g_object_set_data(G_OBJECT(view), "summit-inspector-window", nullptr);
            gtk_window_destroy(window);
        }
        return;
    }
    if (!window) {
        window = GTK_WINDOW(gtk_window_new());
        gtk_window_set_title(window, "Web Inspector");
        gtk_window_set_default_size(window, 1100, 720);
        auto* widget = summit_web_view_widget_new_for_view(view);
        gtk_window_set_child(window, widget);
        gtk_window_set_focus(window, widget);
        g_object_set_data(G_OBJECT(view), "summit-inspector-window", window);
        g_signal_connect(window, "close-request", G_CALLBACK(+[](GtkWindow*, WPEView* view) -> gboolean {
            // The engine closes the inspector (its event 1 then finds no window).
            g_object_set_data(G_OBJECT(view), "summit-inspector-window", nullptr);
            wpe_view_closed(view);
            return FALSE;
        }), view);
    }
    gtk_window_present(window);
}

BrowserWindow* ActiveWindow(GtkApplication* application)
{
    GtkWindow* window = gtk_application_get_active_window(application);
    return window ? static_cast<BrowserWindow*>(g_object_get_data(G_OBJECT(window), "summit-browser-window")) : nullptr;
}

// downloads.getFileIcon: the icon theme's icon for the file's type, as PNG.
std::string FileIcon(const std::string& path, int size)
{
    gboolean uncertain = FALSE;
    char* type = g_content_type_guess(path.c_str(), nullptr, 0, &uncertain);
    GIcon* icon = type ? g_content_type_get_icon(type) : nullptr;
    g_free(type);
    if (!icon)
        return { };
    GtkIconTheme* theme = gtk_icon_theme_get_for_display(gdk_display_get_default());
    GtkIconPaintable* paintable = gtk_icon_theme_lookup_by_gicon(theme, icon, size, 1, GTK_TEXT_DIR_LTR, GtkIconLookupFlags(0));
    g_object_unref(icon);
    GFile* file = paintable ? gtk_icon_paintable_get_file(paintable) : nullptr;
    g_clear_object(&paintable);
    if (!file)
        return { };
    GdkTexture* texture = gdk_texture_new_from_file(file, nullptr);
    g_object_unref(file);
    if (!texture)
        return { };
    GBytes* png = gdk_texture_save_to_png_bytes(texture);
    g_object_unref(texture);
    gsize length = 0;
    const void* data = g_bytes_get_data(png, &length);
    char* encoded = g_base64_encode(static_cast<const guchar*>(data), length);
    g_bytes_unref(png);
    std::string url = std::string("data:image/png;base64,") + encoded;
    g_free(encoded);
    return url;
}

BrowserWindow* NewWindow(GApplication* application, bool isPrivate, const char* url = nullptr, bool tor = false)
{
    auto* window = BrowserWindow::create(ADW_APPLICATION(application), isPrivate, tor);
    Browser::shared().takeLastFrame(window->window());
    window->window().newTab(url ? url : "");
    window->present();
    return window;
}

void ShowPreferences(GtkApplication* application, const std::string& page = {});
void Quit(GApplication* application);

void OpenSessionWindow(GApplication* application, const summit::WindowSession& saved);

// A web app's window (#75): brought forward when open, else made.
void OpenWebApp(GApplication* application, const std::string& id)
{
    if (auto* open = Browser::shared().webAppWindow(id)) {
        if (open->delegate())
            open->delegate()->presentWindow();
        return;
    }
    if (!Browser::shared().profile().FindWebApp(id))
        Browser::shared().openWaitingSession(); // (the notice below is in a normal window)
    auto* window = BrowserWindow::create(ADW_APPLICATION(application), false);
    if (!Browser::shared().makeWebApp(window->window(), id)) {
        window->window().newTab("");
        window->present();
        window->notice("This web app is no longer installed. Install the site again with Install as App….");
        return;
    }
    window->becomeWebApp();
    window->present();
}

// --app=ID on the command line of the first Summit.
std::string gFirstWebApp;
// --private-url=ADDRESS: a link rule of another profile (#715); and the
// addresses beside --private-window.
std::vector<std::string> gFirstPrivateURLs;

// The sandbox cannot be made (#988): what is wrong, before anything of the engine starts. Whether to try again.
bool ShowSandboxProblem(const summit::desktop::SandboxProblem& problem)
{
    struct Answer {
        GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
        std::string details;
        bool again = false;
    } answer;
    answer.details = problem.details();
    auto* dialog = adw_alert_dialog_new(summit::desktop::kSandboxProblemTitle, (std::string(summit::desktop::kSandboxProblemText) + "\n\n" + problem.advice).c_str());
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "quit", "_Quit", "again", "_Try Again", nullptr);
    adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "again", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "again");
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "quit");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    auto* reason = gtk_label_new(problem.reason.c_str());
    gtk_label_set_wrap(GTK_LABEL(reason), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(reason), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(reason), TRUE);
    gtk_label_set_justify(GTK_LABEL(reason), GTK_JUSTIFY_CENTER);
    gtk_widget_add_css_class(reason, "monospace");
    gtk_widget_add_css_class(reason, "dim-label");
    gtk_box_append(GTK_BOX(box), reason);
    auto* copy = gtk_button_new_with_mnemonic("_Copy Details");
    gtk_widget_set_halign(copy, GTK_ALIGN_CENTER);
    g_signal_connect(copy, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
        gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(button)), static_cast<Answer*>(data)->details.c_str());
        gtk_button_set_label(button, "Copied");
    }), &answer);
    gtk_box_append(GTK_BOX(box), copy);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer data) {
        auto& answer = *static_cast<Answer*>(data);
        answer.again = !g_strcmp0(response, "again");
        g_main_loop_quit(answer.loop);
    }), &answer);
    // The reason is the first thing that takes the focus: not selected by that.
    gboolean selects = TRUE;
    g_object_get(gtk_settings_get_default(), "gtk-label-select-on-focus", &selects, nullptr);
    g_object_set(gtk_settings_get_default(), "gtk-label-select-on-focus", FALSE, nullptr);
    adw_dialog_present(ADW_DIALOG(dialog), nullptr); // in a window of its own: there is none yet
    g_main_loop_run(answer.loop);
    g_object_set(gtk_settings_get_default(), "gtk-label-select-on-focus", selects, nullptr);
    g_main_loop_unref(answer.loop);
    return answer.again;
}

void Startup(GApplication* application, gpointer)
{
    if (!summit::desktop::WaitForSandbox([](const auto& problem) { return !summit::desktop::AutomationRequested() && ShowSandboxProblem(problem); }))
        exit(1);
    std::string error = Browser::start(summit_wpe_display_gtk_get());
    if (!error.empty()) {
        // As KDE's: nothing is open, so nothing after this can work.
        g_printerr("Summit could not start: %s\n", summit::log::Plain(error));
        exit(1);
    }
    // Pages follow the desktop's light or dark style, as the windows do.
    {
        auto* style = adw_style_manager_get_default();
        auto follow = +[](AdwStyleManager* style, GParamSpec*, gpointer) { Browser::shared().setDesktopDark(adw_style_manager_get_dark(style)); };
        follow(style, nullptr, nullptr);
        g_signal_connect(style, "notify::dark", G_CALLBACK(follow), nullptr);
    }
    Browser::shared().fontFamilies = summit::gnome::FontFamilies;
    Browser::shared().preferencesOpener = [application](const std::string& page) { ShowPreferences(GTK_APPLICATION(application), page); };
    // Safe Mode's Restore Last Session (#628).
    Browser::shared().sessionWindowOpener = [application](const summit::WindowSession& saved) { OpenSessionWindow(application, saved); };
    Browser::shared().inspectorWindow = InspectorWindow;
    // Extensions' windows.create.
    Browser::shared().canKeepAbove = summit::gnome::CanKeepAbove();
    Browser::shared().windowFactory = [application](bool isPrivate) -> summit::desktop::Window* {
        auto* window = BrowserWindow::create(ADW_APPLICATION(application), isPrivate);
        if (Browser::shared().openingOrdinary())
            Browser::shared().takeLastFrame(window->window());
        if (auto* over = Browser::shared().openingOver())
            gtk_window_set_transient_for(window->gtkWindow(), static_cast<BrowserWindow*>(over->delegate())->gtkWindow());
        window->present();
        return &window->window();
    };
    // Private windows with Tor (#556): the onion page's "Open in a Tor Window", the MCP server.
    Browser::shared().torWindowFactory = [application]() -> summit::desktop::Window* {
        auto* window = BrowserWindow::create(ADW_APPLICATION(application), true, true);
        window->present();
        return &window->window();
    };
    Browser::shared().fileIcon = FileIcon;
    // Picture in Picture's window.
    Browser::shared().pictureInPicture().viewFactory = summit::gnome::CreatePictureInPictureWindow;
    // Lock Private Windows (#430): while they are hidden, this asks to show
    // them again or close them (a window of its own: no other may be open).
    Browser::shared().privateLockShown = [](bool shown) {
        static AdwDialog* sDialog = nullptr;
        if (!shown) {
            if (auto* dialog = std::exchange(sDialog, nullptr))
                adw_dialog_force_close(dialog);
            return;
        }
        if (sDialog)
            return;
        // Where the fingerprint reader knows a finger, only a finger unlocks
        // (air/OS's): the dialog waits for one, and Try Again asks again.
        const bool finger = Browser::shared().privateUnlockNeedsFinger();
        auto* dialog = adw_alert_dialog_new("Private and Tor windows are locked",
            finger ? "Touch the fingerprint reader to show them again; closing them ends their sessions."
                   : "Unlock shows them again; closing them ends their sessions.");
        adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog), "close", "_Close Them", "unlock", finger ? "_Try Again" : "_Unlock", nullptr);
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "close", ADW_RESPONSE_DESTRUCTIVE);
        adw_alert_dialog_set_response_appearance(ADW_ALERT_DIALOG(dialog), "unlock", ADW_RESPONSE_SUGGESTED);
        adw_alert_dialog_set_default_response(ADW_ALERT_DIALOG(dialog), "unlock");
        adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "unlock");
        GtkWidget* status = nullptr;
        if (finger) {
            adw_dialog_set_can_close(ADW_DIALOG(dialog), FALSE);
            auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
            auto* glyph = gtk_image_new_from_icon_name("auth-fingerprint-symbolic");
            gtk_image_set_pixel_size(GTK_IMAGE(glyph), 48);
            gtk_box_append(GTK_BOX(box), glyph);
            status = gtk_label_new("");
            gtk_label_set_wrap(GTK_LABEL(status), TRUE);
            gtk_widget_add_css_class(status, "dim-label");
            gtk_box_append(GTK_BOX(box), status);
            adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
        }
        sDialog = ADW_DIALOG(dialog);
        g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog*, const char* response, gpointer) {
            sDialog = nullptr;
            auto& browser = Browser::shared();
            // Taken away because they were unlocked or closed elsewhere.
            if (!browser.privateWindowsLocked())
                return;
            const bool close = !g_strcmp0(response, "close");
            if (!close && browser.privateUnlockNeedsFinger()) {
                // Try Again: the dialog and the reader once more.
                g_idle_add_once([](gpointer) {
                    if (Browser::shared().privateWindowsLocked() && Browser::shared().privateLockShown)
                        Browser::shared().privateLockShown(true);
                }, nullptr);
                return;
            }
            browser.unlockPrivateWindows(close);
        }), nullptr);
        if (status) {
            std::shared_ptr<GWeakRef> weak(new GWeakRef, [](GWeakRef* ref) {
                g_weak_ref_clear(ref);
                delete ref;
            });
            g_weak_ref_init(weak.get(), status);
            Browser::shared().verifyPrivateUnlock([weak](const std::string& text) {
                if (auto* label = static_cast<GtkWidget*>(g_weak_ref_get(weak.get()))) {
                    gtk_label_set_text(GTK_LABEL(label), text.c_str());
                    g_object_unref(label);
                }
            });
        }
        // Over a window that stays shown, else on its own.
        GtkWidget* parent = nullptr;
        for (GList* windows = gtk_application_get_windows(GTK_APPLICATION(g_application_get_default())); windows; windows = windows->next)
            if (gtk_widget_get_visible(GTK_WIDGET(windows->data))) {
                parent = GTK_WIDGET(windows->data);
                break;
            }
        adw_dialog_present(ADW_DIALOG(dialog), parent);
    };
    Browser::shared().quitTakesTime = [application] {
        for (GList* windows = gtk_application_get_windows(GTK_APPLICATION(application)); windows; windows = windows->next)
            gtk_widget_set_visible(GTK_WIDGET(windows->data), FALSE);
    };
    Browser::shared().openWebAppWindow = [application](const std::string& id) { OpenWebApp(application, id); };
    {
        // --app=ID of a later launch, in this Summit.
        GSimpleAction* openApp = g_simple_action_new("open-app", G_VARIANT_TYPE_STRING);
        g_signal_connect(openApp, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant* parameter, gpointer) {
            const std::string id = g_variant_get_string(parameter, nullptr);
            if (!Browser::leaveToNextStart({ "--app=" + id }))
                OpenWebApp(g_application_get_default(), id);
        }), nullptr);
        g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(openApp));
        g_object_unref(openApp);
        GSimpleAction* openPrivate = g_simple_action_new("open-private", G_VARIANT_TYPE_STRING_ARRAY);
        g_signal_connect(openPrivate, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant* parameter, gpointer) {
            const auto urls = summit::desktop::Strings(parameter);
            std::vector<std::string> arguments;
            for (const auto& url : urls)
                arguments.push_back("--private-url=" + url);
            if (!Browser::leaveToNextStart(arguments))
                Browser::shared().openInPrivateWindow(urls);
        }), nullptr);
        g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(openPrivate));
        g_object_unref(openPrivate);
    }

    struct AppAction {
        const char* name;
        void (*run)(GApplication*);
    };
    static const AppAction actions[] = {
        { "new-window", [](GApplication* app) {
            if (Browser::leaveToNextStart({ "--new-window" }))
                return;
            Browser::shared().openWaitingSession(); // (only an app's or private window is open, #978)
            NewWindow(app, false);
        } },
        { "new-private-window", [](GApplication* app) {
            if (!Browser::leaveToNextStart({ "--private-window" }))
                NewWindow(app, true);
        } },
        { "new-tor-window", [](GApplication* app) { NewWindow(app, true, nullptr, true); } },
        { "quit", [](GApplication* app) {
            if (!Browser::shared().askBeforeQuitting([app] {
                    // Once the question itself is gone.
                    g_idle_add_once([](gpointer app) { Quit(G_APPLICATION(app)); }, app);
                }))
                Quit(app);
        } },
        { "preferences", [](GApplication* app) { ShowPreferences(GTK_APPLICATION(app)); } },
        { "clear-data", [](GApplication* app) {
            summit::gnome::ShowClearDataDialog(GTK_WIDGET(gtk_application_get_active_window(GTK_APPLICATION(app))));
        } },
        { "about", [](GApplication* app) {
            auto* about = adw_about_dialog_new();
            adw_about_dialog_set_application_name(ADW_ABOUT_DIALOG(about), "Summit");
            adw_about_dialog_set_application_icon(ADW_ABOUT_DIALOG(about), "works.airos.Summit");
            adw_about_dialog_set_version(ADW_ABOUT_DIALOG(about), SUMMIT_VERSION);
            adw_about_dialog_set_comments(ADW_ABOUT_DIALOG(about), "A fast, private web browser.");
            adw_about_dialog_set_website(ADW_ABOUT_DIALOG(about), "https://summitbrowser.works");
            adw_about_dialog_set_issue_url(ADW_ABOUT_DIALOG(about), "https://github.com/airos-works/summit/issues");
            adw_about_dialog_set_license_type(ADW_ABOUT_DIALOG(about), GTK_LICENSE_MIT_X11);
            adw_about_dialog_add_legal_section(ADW_ABOUT_DIALOG(about), "WebKit", nullptr, GTK_LICENSE_CUSTOM,
                "Summit is built on WebKit (LGPL 2.1 and BSD licenses).");
            std::string engine = "WebKit " + std::to_string(webkit_get_major_version()) + "." + std::to_string(webkit_get_minor_version())
                + "." + std::to_string(webkit_get_micro_version());
            adw_about_dialog_set_debug_info(ADW_ABOUT_DIALOG(about), engine.c_str());
            adw_dialog_present(ADW_DIALOG(about), GTK_WIDGET(gtk_application_get_active_window(GTK_APPLICATION(app))));
        } },
    };
    for (const auto& action : actions) {
        GSimpleAction* simple = g_simple_action_new(action.name, nullptr);
        g_signal_connect(simple, "activate", G_CALLBACK(+[](GSimpleAction*, GVariant*, gpointer run) {
            reinterpret_cast<void (*)(GApplication*)>(run)(g_application_get_default());
        }), reinterpret_cast<gpointer>(action.run));
        g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(simple));
        g_object_unref(simple);
    }

    struct Accel {
        const char* action;
        const char* keys[4];
    };
    static const Accel accels[] = {
        { "app.new-window", { "<Control>n" } },
        { "win.new-small-window", { "<Control><Alt>n" } },
        { "app.new-private-window", { "<Control><Shift>n", "<Control><Shift>p" } },
        { "app.new-tor-window", { "<Shift><Alt>n" } },
        { "win.new-tor-connection", { "<Control><Shift>u" } },
        { "app.quit", { "<Control>q" } },
        { "app.preferences", { "<Control>comma" } },
        { "app.clear-data", { "<Control><Shift>Delete" } },
        // Responsive Design Mode (#155): Firefox's and Chrome's keys, and
        // air/OS's Shift+Alt+M (Ctrl+Alt+R, Safari's, is Reader View here).
        { "win.responsive-design", { "<Control><Shift>m", "<Shift><Alt>m" } },
        { "win.new-tab", { "<Control>t" } },
        { "win.next-tile", { "<Control><Alt>bracketright" } },
        { "win.previous-tile", { "<Control><Alt>bracketleft" } },
        { "win.close-tab", { "<Control>w", "<Control>F4" } },
        { "win.back", { "<Alt>Left", "Back" } },
        { "win.forward", { "<Alt>Right", "Forward" } },
        { "win.reload", { "<Control>r", "F5", "Reload" } },
        { "win.reload-bypass-cache", { "<Control><Shift>r", "<Shift>F5", "<Control>F5" } },
        { "win.focus-address", { "<Control>l", "<Alt>d", "F6" } },
        { "win.find", { "<Control>f" } },
        { "win.find-next", { "<Control>g", "F3" } },
        { "win.find-previous", { "<Control><Shift>g", "<Shift>F3" } },
        { "win.zoom-in", { "<Control>plus", "<Control>equal", "<Control>KP_Add" } },
        { "win.zoom-out", { "<Control>minus", "<Control>KP_Subtract" } },
        { "win.zoom-reset", { "<Control>0", "<Control>KP_0" } },
        { "win.bookmark", { "<Control>d" } },
        { "win.history", { "<Control>h" } },
        { "win.show-bookmarks", { "<Control><Shift>o" } },
        { "win.add-reading-list", { "<Control><Alt>d" } },
        { "win.reopen-tab", { "<Control><Shift>t" } },
        { "win.reader", { "<Control><Alt>r" } },
        { "win.downloads", { "<Control><Shift>y" } },
        { "win.extensions", { "<Control><Shift>a" } },
        { "win.next-tab", { "<Control>Tab", "<Control>Page_Down" } },
        { "win.previous-tab", { "<Control><Shift>Tab", "<Control>Page_Up" } },
        { "win.print", { "<Control>p" } },
        { "win.save-page", { "<Control>s" } },
        { "win.save-pdf", { "<Control><Shift>s" } },
        { "win.inspector", { "<Control><Shift>i", "F12" } },
        { "win.view-source", { "<Control>u" } },
        { "win.fullscreen", { "F11" } },
        // As air/OS's and Firefox's.
        { "win.aid-caret-browsing", { "F7" } },
        // Not Ctrl+Shift+L: Bitwarden fills a login with it (#1045).
        { "win.copy-clean-link", { "<Control><Shift><Alt>l" } },
        // Zen's keys (#644); nothing else here has Ctrl+Shift+C.
        { "win.copy-address", { "<Control><Shift>c" } },
        { "win.copy-markdown", { "<Control><Shift><Alt>c" } },
        { "win.open-file", { "<Control>o" } },
        { "win.home", { "<Alt>Home" } },
        { "win.bookmarks-bar", { "<Control><Shift>b" } },
        { "win.vertical-tabs", { "<Control><Alt>v" } },
        { "win.collapse-tabs", { "<Control><Alt>b" } },
        { "win.compact-mode", { "<Control><Alt>s" } },
        { "win.focus-mode", { "<Control><Shift>f" } },
        // Ctrl+Alt and Ctrl+Super with the arrows are the desktops' (#685).
        { "win.next-space", { "<Control><Alt>Page_Down" } },
        { "win.previous-space", { "<Control><Alt>Page_Up" } },
        { "win.close-window", { "<Control><Shift>w" } },
        // As Chrome's and air/OS's (#640).
        { "win.task-manager", { "<Shift>Escape" } },
    };
    for (const auto& accel : accels)
        gtk_application_set_accels_for_action(GTK_APPLICATION(application), accel.action, accel.keys);
    for (int i = 1; i <= 9; ++i) {
        std::string action = "win.select-tab(" + std::to_string(i) + ")";
        std::string key = "<Alt>" + std::to_string(i);
        std::string control = "<Control>" + std::to_string(i);
        const char* keys[] = { key.c_str(), control.c_str(), nullptr };
        gtk_application_set_accels_for_action(GTK_APPLICATION(application), action.c_str(), keys);
    }
    // The keys the user gave commands (#642, Shortcuts.cpp).
    summit::gnome::ApplyShortcuts(GTK_APPLICATION(application));
}

void Quit(GApplication* app)
{
    if (!Browser::started())
        exit(1); // (the sandbox's message is open)
    Browser::shared().quit();
    // Close every window: each closes its tabs.
    GList* windows = g_list_copy(gtk_application_get_windows(GTK_APPLICATION(app)));
    for (GList* item = windows; item; item = item->next)
        gtk_window_close(GTK_WINDOW(item->data));
    g_list_free(windows);
    g_application_quit(app);
}

// The first window asked for on the command line (--new-window, --private-window):
// 0 none, 1 a new window, 2 a private window.
int gFirstWindowAsked;

// A window of a saved session (Browser::openSessionWindows).
void OpenSessionWindow(GApplication* application, const summit::WindowSession& saved)
{
    auto* window = BrowserWindow::create(ADW_APPLICATION(application), false);
    auto& model = window->window();
    model.beginRestoring();
    for (size_t i = 0; i < saved.tabs.size(); ++i) {
        // In its container again (#528), unless that is gone.
        auto& tab = model.newTab(saved.tabs[i].url, false, nullptr, 0,
            i < saved.containers.size() ? saved.containers[i] : 0, saved.tabs[i].title, saved.tabs[i].sessionState);
        // Pinned, with its page and name; its last use (#632, #633).
        Browser::shared().restoreTab(tab, saved, i);
    }
    model.restoreSpaces(saved);
    model.restoreChrome(saved);
    model.restoreFrame(saved);
    model.restoreTilings(saved.tilings);
    model.restoreGroups(saved.groups, saved.tabGroups);
    model.restorePinFolders(saved);
    Browser::shared().extensions().restoreSidebar(model, saved.sidebar);
    Browser::shared().selectRestored(model, saved.selected);
    window->present();
}

// Safe Mode (#628): the first normal window says so, with what can be
// turned back on.
void SafeModeNotice(BrowserWindow* window)
{
    if (window && !window->window().isPrivate() && Browser::shared().takeSafeModeStart())
        Browser::shared().showSafeModeNotice(window->window());
}

void OpenFirstWindows(GApplication* application)
{
    // Safe Mode (#628): one new window; the last session waits for Restore
    // Last Session.
    if (Browser::shared().takeSafeModeStart()) {
        Browser::shared().takeStartPages(); // none in Safe Mode
        auto* window = NewWindow(application, false);
        Browser::shared().showSafeModeNotice(window->window());
        return;
    }
    // The first window: the last session's windows, or the home page.
    auto session = Browser::shared().savedSession();
    if (!session.empty())
        Browser::shared().savedSessionOpened();
    if (!Browser::shared().openSessionWindows(std::move(session), true)) {
        const auto pages = Browser::shared().takeStartPages();
        auto* window = NewWindow(application, false, pages.empty() ? nullptr : pages.front().c_str());
        Browser::shared().openStartPages(window->window(), pages, 1, false);
    }
}

void Activate(GApplication* application, gpointer)
{
    if (!Browser::started())
        return; // (the sandbox's message is open)
    if (Browser::leaveToNextStart({ }))
        return;
    if (Browser::shared().automation()) {
        // WebDriver's sessions open the windows (as air/OS's); Summit runs
        // on without any until the driver ends it.
        static bool held = false;
        if (!std::exchange(held, true))
            g_application_hold(application);
        return;
    }
    if (!gFirstWebApp.empty()) {
        // Started for a web app: only its window.
        OpenWebApp(application, std::exchange(gFirstWebApp, {}));
        return;
    }
    if (!gFirstPrivateURLs.empty()) {
        Browser::shared().openInPrivateWindow(std::exchange(gFirstPrivateURLs, {}));
        return;
    }
    if (gFirstWindowAsked) {
        if (gFirstWindowAsked == 1)
            Browser::shared().openLastSessionFirst();
        SafeModeNotice(NewWindow(application, gFirstWindowAsked == 2));
        gFirstWindowAsked = 0;
        return;
    }
    if (auto* window = ActiveWindow(GTK_APPLICATION(application))) {
        // Launched again: a new window, as other browsers do.
        // While only an app's or private windows are open, the last session's
        // as an ordinary start opens them (#978).
        (void)window;
        if (!Browser::shared().openWaitingSession())
            NewWindow(application, false);
        return;
    }
    static bool awaitingFirstWindow = false;
    if (awaitingFirstWindow) return;
    awaitingFirstWindow = true;
    g_application_hold(application);
    Browser::shared().extensions().openAtStartup([application](const std::string& url) {
        awaitingFirstWindow = false;
        if (url.empty()) OpenFirstWindows(application);
        else if (!Browser::shared().openLastSessionWith(url)) NewWindow(application, false, url.c_str());
        g_application_release(application);
    });
}

void Open(GApplication* application, GFile** files, int count, const char*, gpointer)
{
    if (!Browser::started())
        return;
    std::vector<std::string> urls;
    for (int i = 0; i < count; ++i) {
        g_autofree char* uri = g_file_get_uri(files[i]);
        urls.push_back(uri);
    }
    if (Browser::leaveToNextStart(urls))
        return;
    if (auto* window = Browser::shared().openFromOutside(urls))
        SafeModeNotice(BrowserWindow::fromWindowId(window->id()));
}

// Preferences (the profile's settings, as air/OS's Preferences window has them).
void ShowPreferences(GtkApplication* application, const std::string& page)
{
    auto& browser = Browser::shared();
    auto& profile = browser.profile();
    auto* dialog = summit::gnome::NewPreferencesDialog();
    auto addPage = [dialog](const char* name, const char* title, const char* icon) {
        auto* page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
        adw_preferences_page_set_name(page, name);
        adw_preferences_page_set_title(page, title);
        adw_preferences_page_set_icon_name(page, icon);
        summit::gnome::AddPreferencesPage(dialog, page);
        return page;
    };
    auto* general = addPage("general", "General", "preferences-system-symbolic");
    auto* look = addPage("appearance", "Appearance", "preferences-desktop-appearance-symbolic");
    auto* tabsPage = addPage("tabs", "Tabs", "preferences-desktop-multitasking-symbolic");
    auto* browsing = addPage("browsing", "Browsing", "web-browser-symbolic");
    auto* privacy = addPage("privacy", "Privacy", "preferences-system-privacy-symbolic");
    auto* autofill = addPage("autofill", "Passwords and AutoFill", "dialog-password-symbolic");
    auto* startup = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(startup), "Starting");

    summit::gnome::AddStartRows(ADW_PREFERENCES_GROUP(startup));

    // Push messages (#148) arrive only while Summit runs.
    auto* background = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(background), "Keep running after the last window closes");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(background), "For notifications from sites you allowed");
    adw_switch_row_set_active(ADW_SWITCH_ROW(background), profile.backgroundNotifications);
    g_signal_connect(background, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().backgroundNotifications = adw_switch_row_get_active(row);
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(startup), background);

    // As air/OS's Preferences: the desktop's browser for web links.
    auto* defaultBrowser = adw_action_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(defaultBrowser), "Default browser");
    auto* makeDefault = gtk_button_new_with_label("Make Summit the Default Browser");
    gtk_widget_set_valign(makeDefault, GTK_ALIGN_CENTER);
    auto showDefault = +[](AdwActionRow* row, GtkWidget* button) {
        const auto state = summit::desktop::QueryDefaultBrowser();
        adw_action_row_set_subtitle(row, state.isDefault ? "Summit opens web links." : state.current.empty()
            ? "No browser opens web links." : ("Web links open in " + state.current + ".").c_str());
        gtk_widget_set_sensitive(button, !state.isDefault);
    };
    showDefault(ADW_ACTION_ROW(defaultBrowser), makeDefault);
    g_object_set_data(G_OBJECT(makeDefault), "summit-row", defaultBrowser);
    g_signal_connect(makeDefault, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer show) {
        auto* row = ADW_ACTION_ROW(g_object_get_data(G_OBJECT(button), "summit-row"));
        const auto error = summit::desktop::MakeDefaultBrowser();
        reinterpret_cast<void (*)(AdwActionRow*, GtkWidget*)>(show)(row, GTK_WIDGET(button));
        if (!error.empty())
            adw_action_row_set_subtitle(row, error.c_str());
    }), reinterpret_cast<gpointer>(showDefault));
    adw_action_row_add_suffix(ADW_ACTION_ROW(defaultBrowser), makeDefault);
    adw_action_row_set_activatable_widget(ADW_ACTION_ROW(defaultBrowser), makeDefault);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(startup), defaultBrowser);

    auto* home = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(home), "Home page (empty for a blank page)");
    gtk_editable_set_text(GTK_EDITABLE(home), profile.homeURL.c_str());
    adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(home), TRUE);
    g_signal_connect(home, "apply", G_CALLBACK(+[](AdwEntryRow* row, gpointer) {
        std::string text = summit::Trim(gtk_editable_get_text(GTK_EDITABLE(row)));
        Browser::shared().profile().homeURL = text.empty() ? std::string() : summit::ResolveAddress(text).url;
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(startup), home);
    summit::gnome::AddUpdateCheckRow(ADW_PREFERENCES_GROUP(startup));
    adw_preferences_page_add(general, ADW_PREFERENCES_GROUP(startup));

    // Tabs (#632, #633, #645): profile.tabPreferences, as air/OS's.
    {
        auto* tabs = adw_preferences_group_new();
        adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(tabs), "Tabs");
        const auto& preferences = profile.tabPreferences;
        auto toggle = [&](const char* title, bool on, void (*set)(bool)) {
            auto* row = adw_switch_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            adw_switch_row_set_active(ADW_SWITCH_ROW(row), on);
            g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer set) {
                reinterpret_cast<void (*)(bool)>(set)(adw_switch_row_get_active(row));
                Browser::shared().tabPreferencesChanged();
            }), reinterpret_cast<gpointer>(set));
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(tabs), row);
        };
        // A choice of labels; set takes the chosen one's index.
        auto choice = [&](const char* title, std::initializer_list<const char*> labels, guint selected, void (*set)(guint)) {
            auto* list = gtk_string_list_new(nullptr);
            for (const char* label : labels)
                gtk_string_list_append(list, label);
            auto* row = adw_combo_row_new();
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(list));
            g_object_unref(list);
            adw_combo_row_set_selected(ADW_COMBO_ROW(row), selected);
            g_signal_connect(row, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer set) {
                reinterpret_cast<void (*)(guint)>(set)(adw_combo_row_get_selected(row));
                Browser::shared().tabPreferencesChanged();
            }), reinterpret_cast<gpointer>(set));
            adw_preferences_group_add(ADW_PREFERENCES_GROUP(tabs), row);
        };
        toggle("Cycle through recently used tabs with Ctrl+Tab", profile.recentTabOrder,
            [](bool on) { Browser::shared().profile().recentTabOrder = on; });
        toggle("Show the same tabs in every window", preferences.shareAcrossWindows, [](bool on) {
            Browser::shared().profile().tabPreferences.shareAcrossWindows = on;
            Browser::shared().sharingChanged();
        });
        using Place = summit::Profile::TabPreferences::Place;
        choice("Where new tabs open", { "At the end", "Next to the current tab", "At the top, below the pins" }, static_cast<guint>(preferences.NewTabPlace()),
            [](guint index) {
                static constexpr Place places[] = { Place::End, Place::Next, Place::Top };
                if (index < std::size(places))
                    Browser::shared().profile().tabPreferences.SetNewTabPlace(places[index]);
            });
        toggle("Open new tabs in the group of the current tab", preferences.newTabsInGroup,
            [](bool on) { Browser::shared().profile().tabPreferences.newTabsInGroup = on; });
        toggle("Return to the opener when closing a tab", preferences.returnToOpener,
            [](bool on) { Browser::shared().profile().tabPreferences.returnToOpener = on; });
        toggle("Open pop-up windows as tabs", Browser::shared().profile().PopUpsAsTabs(true),
            [](bool on) { Browser::shared().profile().popUps = on ? "tabs" : "windows"; });
        if (Browser::shared().canKeepAbove)
            toggle("Keep small windows above other windows", Browser::shared().profile().smallWindowsAbove,
                [](bool on) { Browser::shared().profile().smallWindowsAbove = on; });
        guint hours = 0;
        for (guint i = 0; i < std::size(summit::kCloseUnusedChoices); ++i)
            if (summit::kCloseUnusedChoices[i] == summit::CloseUnusedHours(preferences.closeUnusedHours))
                hours = i;
        choice("Close tabs not used for", { "Never", "8 hours", "12 hours", "1 day", "7 days", "30 days" }, hours, [](guint index) {
            if (index < std::size(summit::kCloseUnusedChoices))
                Browser::shared().profile().tabPreferences.closeUnusedHours = summit::kCloseUnusedChoices[index];
        });
        guint small = 0;
        for (guint i = 0; i < std::size(summit::kSmallWindowChoices); ++i)
            if (summit::kSmallWindowChoices[i] == summit::SmallWindowHours(Browser::shared().profile().smallWindowHours))
                small = i;
        choice("Close small windows not used for", { "Never", "6 hours", "12 hours", "1 day" }, small, [](guint index) {
            if (index < std::size(summit::kSmallWindowChoices))
                Browser::shared().profile().smallWindowHours = summit::kSmallWindowChoices[index];
            Browser::shared().scheduleSmallWindows();
        });
        choice("When closing a pinned tab", { "Unload and go back to its page", "Unload only", "Close" },
            static_cast<guint>(summit::ParsePinnedClose(preferences.pinnedClose)), [](guint index) {
                static constexpr summit::PinnedClose choices[] = { summit::PinnedClose::Reset, summit::PinnedClose::Unload, summit::PinnedClose::Close };
                if (index < std::size(choices))
                    Browser::shared().profile().tabPreferences.pinnedClose = summit::PinnedCloseName(choices[index]);
            });
        choice("Go to the tab that already shows a link", { "Off", "In this window", "In all windows" },
            static_cast<guint>(summit::ParseSwitchToOpen(preferences.switchToOpen)), [](guint index) {
                static constexpr summit::SwitchToOpen choices[] = { summit::SwitchToOpen::Off, summit::SwitchToOpen::Window, summit::SwitchToOpen::Everywhere };
                if (index < std::size(choices))
                    Browser::shared().profile().tabPreferences.switchToOpen = summit::SwitchToOpenName(choices[index]);
            });
        toggle("Show a card with the page when pointing at a tab", preferences.hoverCards,
            [](bool on) { Browser::shared().profile().tabPreferences.hoverCards = on; });
        toggle("Show cards of the tabs while Ctrl+Tab is held", preferences.switcherCards,
            [](bool on) { Browser::shared().profile().tabPreferences.switcherCards = on; });
        toggle("Show unread counts on pinned tabs", preferences.unreadBadges,
            [](bool on) { Browser::shared().profile().tabPreferences.unreadBadges = on; });
        choice("Preview links with", { "Shift+click", "Alt+click", "Off" },
            static_cast<guint>(summit::ParsePreviewClick(preferences.linkPreviewClick)), [](guint index) {
                static constexpr summit::PreviewClick choices[] = { summit::PreviewClick::Shift, summit::PreviewClick::Alt, summit::PreviewClick::Off };
                if (index < std::size(choices))
                    Browser::shared().profile().tabPreferences.linkPreviewClick = summit::PreviewClickName(choices[index]);
            });
        adw_preferences_page_add(tabsPage, ADW_PREFERENCES_GROUP(tabs));
    }
    summit::gnome::AddLinksGroup(tabsPage);
    summit::gnome::AddClosingGroup(general);
    summit::gnome::AddDownloadsGroup(general);
    summit::gnome::AddProfilesGroup(general);

    auto* searching = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(searching), "Search");
    auto* ownEngines = summit::gnome::AddSearchEngineRows(ADW_PREFERENCES_GROUP(searching));

    auto* bangs = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(bangs), "Go straight to sites with !bangs");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(bangs), "Such as !w or !gh. Kagi's list comes with Summit: no search engine sees them.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(bangs), profile.bangs);
    auto* bangsAI = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(bangsAI), "Include AI answer services, such as !chatgpt");
    adw_switch_row_set_active(ADW_SWITCH_ROW(bangsAI), profile.bangsAI);
    gtk_widget_set_sensitive(bangsAI, profile.bangs);
    g_signal_connect(bangs, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer ai) {
        auto& profile = Browser::shared().profile();
        profile.bangs = adw_switch_row_get_active(row);
        gtk_widget_set_sensitive(GTK_WIDGET(ai), profile.bangs);
        profile.ApplySearchSettings();
        Browser::shared().saveSoon();
    }), bangsAI);
    g_signal_connect(bangsAI, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        auto& profile = Browser::shared().profile();
        profile.bangsAI = adw_switch_row_get_active(row);
        profile.ApplySearchSettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(searching), bangs);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(searching), bangsAI);
    adw_preferences_page_add(browsing, ADW_PREFERENCES_GROUP(searching));
    adw_preferences_page_add(browsing, ADW_PREFERENCES_GROUP(ownEngines));

    auto* reading = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(reading), "Pages");
    auto* spelling = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(spelling), "Check spelling while typing");
    adw_switch_row_set_active(ADW_SWITCH_ROW(spelling), profile.spellChecking);
    g_signal_connect(spelling, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().spellChecking = adw_switch_row_get_active(row);
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(reading), spelling);
    summit::gnome::AddSpellingLanguageRow(ADW_PREFERENCES_GROUP(reading), spelling);
    // Freezing hidden tabs (#617), as air/OS's Preferences › Browsing › Memory.
    auto* freeze = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(freeze), "Freeze tabs left in the background for 5 minutes");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(freeze), "A frozen tab's scripts pause until you select it; tabs with sound or calls stay awake.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(freeze), profile.freezeHiddenTabs);
    g_signal_connect(freeze, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().freezeHiddenTabs = adw_switch_row_get_active(row);
        Browser::shared().updateFreezing();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(reading), freeze);
    summit::gnome::AddPageToolRows(ADW_PREFERENCES_GROUP(reading));
    adw_preferences_page_add(browsing, ADW_PREFERENCES_GROUP(reading));
    summit::gnome::AddMouseGroup(browsing);
    summit::gnome::AddTranslationGroup(browsing);
    summit::gnome::AddSinceLastVisitGroup(browsing);
    summit::gnome::AddEnergyGroup(browsing);
    summit::gnome::AddWebAppsGroup(browsing);

    auto* appearance = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(appearance), "Window");
    auto* vertical = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(vertical), "Show vertical tabs in a sidebar");
    adw_switch_row_set_active(ADW_SWITCH_ROW(vertical), profile.verticalTabs);
    g_signal_connect(vertical, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().setVerticalTabs(adw_switch_row_get_active(row));
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(appearance), vertical);
    auto* side = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(side), "Side of the sidebar");
    static constexpr const char* sides[] = { "Left", "Right", nullptr };
    auto* sideNames = gtk_string_list_new(sides);
    adw_combo_row_set_model(ADW_COMBO_ROW(side), G_LIST_MODEL(sideNames));
    g_object_unref(sideNames);
    adw_combo_row_set_selected(ADW_COMBO_ROW(side), Browser::shared().sidebarOnRight());
    g_object_bind_property(vertical, "active", side, "sensitive", G_BINDING_SYNC_CREATE);
    g_signal_connect(side, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        Browser::shared().setSidebarOnRight(adw_combo_row_get_selected(row) == 1);
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(appearance), side);
    auto* sideAddress = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(sideAddress), "Show the address field in the sidebar");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(sideAddress),
        "With vertical tabs: Back, Forward, Reload and the address above the tabs. While the sidebar is collapsed they are in the toolbar.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(sideAddress), profile.addressInSidebar);
    g_object_bind_property(vertical, "active", sideAddress, "sensitive", G_BINDING_SYNC_CREATE);
    g_signal_connect(sideAddress, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().setAddressInSidebar(adw_switch_row_get_active(row));
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(appearance), sideAddress);
    // As air/OS's Preferences (also the menu's Bookmarks Bar, Ctrl+Shift+B).
    auto* barRow = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(barRow), "Show the bookmarks bar under the toolbar");
    adw_switch_row_set_active(ADW_SWITCH_ROW(barRow), Browser::shared().bookmarksBarShown());
    g_signal_connect(barRow, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().setBookmarksBarShown(adw_switch_row_get_active(row));
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(appearance), barRow);
    // Website colours (#643), as air/OS's Preferences › Appearance: off by default.
    auto* websiteColors = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(websiteColors), "Use website colors for the toolbar and the selected tab");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(websiteColors), "The page's theme color, else its background. Not in private windows.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(websiteColors), profile.useWebsiteColors);
    g_signal_connect(websiteColors, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().useWebsiteColors = adw_switch_row_get_active(row);
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(appearance), websiteColors);
    summit::gnome::AddLookRows(ADW_PREFERENCES_GROUP(appearance));
    adw_preferences_page_add(look, ADW_PREFERENCES_GROUP(appearance));

    auto* reader = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(reader), "Reader appearance");
    for (const auto& part : summit::desktop::ReaderParts()) {
        auto* row = adw_combo_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), part.label);
        auto* names = gtk_string_list_new(nullptr);
        for (const auto& [id, label] : part.choices)
            gtk_string_list_append(names, label.c_str());
        adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(names));
        g_object_unref(names);
        const auto now = Browser::shared().readerChoice(part.id);
        for (guint i = 0; i < part.choices.size(); ++i)
            if (part.choices[i].first == now)
                adw_combo_row_set_selected(ADW_COMBO_ROW(row), i);
        g_signal_connect(row, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer data) {
            const auto& part = *static_cast<const summit::desktop::ReaderPart*>(data);
            if (const guint index = adw_combo_row_get_selected(row); index < part.choices.size())
                Browser::shared().setReaderChoice(part.id, part.choices[index].first);
        }), const_cast<summit::desktop::ReaderPart*>(&part));
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(reader), row);
    }
    adw_preferences_page_add(look, ADW_PREFERENCES_GROUP(reader));

    // Accessibility (as air/OS's Preferences › Browsing; also the menu's
    // Accessibility submenu).
    auto* accessibility = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(accessibility), "Accessibility");
    using Aid = summit::desktop::Browser::Aid;
    struct AidRow { const char* title; Aid aid; };
    for (const auto& entry : { AidRow { "Move through pages with a text cursor (caret browsing, F7)", Aid::CaretBrowsing },
             AidRow { "Ask sites to reduce motion and animation", Aid::ReduceMotion },
             AidRow { "Ask sites for more contrast", Aid::IncreaseContrast },
             AidRow { "Override the colors pages choose (light text on black)", Aid::OverrideColors },
             AidRow { "Zoom text only", Aid::ZoomTextOnly } }) {
        auto* row = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), entry.title);
        adw_switch_row_set_active(ADW_SWITCH_ROW(row), Browser::shared().aid(entry.aid));
        g_object_set_data(G_OBJECT(row), "summit-aid", GINT_TO_POINTER(static_cast<int>(entry.aid)));
        g_signal_connect(row, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
            Browser::shared().setAid(static_cast<Aid>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "summit-aid"))), adw_switch_row_get_active(row));
        }), nullptr);
        adw_preferences_group_add(ADW_PREFERENCES_GROUP(accessibility), row);
    }
    static constexpr int kMinimumFontSizes[] = { 0, 9, 10, 11, 12, 14, 16, 18, 20, 24 };
    auto* fontSizes = gtk_string_list_new(nullptr);
    guint chosen = 0;
    for (guint i = 0; i < G_N_ELEMENTS(kMinimumFontSizes); ++i) {
        gtk_string_list_append(fontSizes, kMinimumFontSizes[i] ? (std::to_string(kMinimumFontSizes[i]) + " pixels").c_str() : "None");
        if (kMinimumFontSizes[i] == profile.minimumFontSize)
            chosen = i;
    }
    auto* fontSize = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(fontSize), "Smallest text size");
    adw_combo_row_set_model(ADW_COMBO_ROW(fontSize), G_LIST_MODEL(fontSizes));
    g_object_unref(fontSizes);
    adw_combo_row_set_selected(ADW_COMBO_ROW(fontSize), chosen);
    g_signal_connect(fontSize, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        Browser::shared().setMinimumFontSize(kMinimumFontSizes[std::min<guint>(adw_combo_row_get_selected(row), G_N_ELEMENTS(kMinimumFontSizes) - 1)]);
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(accessibility), fontSize);
    adw_preferences_page_add(look, ADW_PREFERENCES_GROUP(accessibility));

    auto* tracking = adw_preferences_group_new();
    auto* crossSite = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(crossSite), "Prevent cross-site tracking");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(crossSite), "Sites' embedded third parties keep no cookies unless you allow them. Always on in private windows.");
    adw_switch_row_set_active(ADW_SWITCH_ROW(crossSite), profile.preventCrossSiteTracking);
    g_signal_connect(crossSite, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().preventCrossSiteTracking = adw_switch_row_get_active(row);
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(tracking), crossSite);
    adw_preferences_page_add(privacy, ADW_PREFERENCES_GROUP(tracking));
    summit::gnome::AddProtectionPreferences(privacy);
    summit::gnome::AddTorGroup(privacy);

    // Hardened mode (#456, #517). Explicit choices in the shield take priority.
    auto* security = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(security), "Security");
    auto* hardened = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(hardened), "Hardened mode");
    adw_preferences_group_set_description(ADW_PREFERENCES_GROUP(security),
        "Hardened mode limits scripts, graphics and fonts. Bookmark a site or visit on two days to make it familiar. "
        "Private windows treat all sites as unfamiliar.");
    const char* modes[] = { "Only sites I choose", "Unfamiliar sites", "Every site", nullptr };
    auto* modeList = gtk_string_list_new(modes);
    adw_combo_row_set_model(ADW_COMBO_ROW(hardened), G_LIST_MODEL(modeList));
    g_object_unref(modeList);
    adw_combo_row_set_selected(ADW_COMBO_ROW(hardened), profile.hardenedEverywhere ? 2 : profile.hardenUnfamiliar ? 1 : 0);
    g_signal_connect(hardened, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().hardenedEverywhere = adw_combo_row_get_selected(row) == 2;
        Browser::shared().profile().hardenUnfamiliar = adw_combo_row_get_selected(row) == 1;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(security), hardened);
    adw_preferences_page_add(privacy, ADW_PREFERENCES_GROUP(security));
    summit::gnome::AddPasswordsGroup(autofill);
    summit::gnome::AddAutoFillGroup(autofill);

    auto* compatibility = adw_preferences_group_new();
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(compatibility), "Compatibility");
    auto* agents = gtk_string_list_new(nullptr);
    guint selectedAgent = 0;
    guint index = 0;
    for (auto& preset : summit::UserAgentPresets()) {
        gtk_string_list_append(agents, preset.name);
        if (profile.userAgent == preset.id)
            selectedAgent = index;
        ++index;
    }
    auto* agent = adw_combo_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(agent), "Identify as");
    adw_combo_row_set_model(ADW_COMBO_ROW(agent), G_LIST_MODEL(agents));
    adw_combo_row_set_selected(ADW_COMBO_ROW(agent), selectedAgent);
    g_object_unref(agents);
    g_signal_connect(agent, "notify::selected", G_CALLBACK(+[](AdwComboRow* row, GParamSpec*, gpointer) {
        auto& presets = summit::UserAgentPresets();
        guint selected = adw_combo_row_get_selected(row);
        if (selected >= presets.size())
            return;
        Browser::shared().profile().userAgent = presets[selected].id;
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(compatibility), agent);
    adw_preferences_page_add(privacy, ADW_PREFERENCES_GROUP(compatibility));
    summit::gnome::AddOwnConnectionsGroup(privacy);
    summit::gnome::AddSitePermissionsPage(dialog);
    // Containers (#634, #635): none without the extension host's list.
    summit::gnome::AddContainersPage(dialog);
    summit::gnome::AddNetworkPage(dialog);
    summit::gnome::AddSyncPage(dialog);
    // Keyboard shortcuts (#642).
    summit::gnome::AddShortcutsPage(dialog);
    summit::gnome::AddDeveloperPreferences(addPage("developer", "Developer", "applications-engineering-symbolic"));
    auto* experimental = adw_preferences_group_new();
    auto* minimap = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(minimap), "Show a page minimap while scrolling");
    adw_switch_row_set_active(ADW_SWITCH_ROW(minimap), Browser::shared().profile().pageMinimap);
    g_signal_connect(minimap, "notify::active", G_CALLBACK(+[](AdwSwitchRow* row, GParamSpec*, gpointer) {
        Browser::shared().profile().pageMinimap = adw_switch_row_get_active(row);
        Browser::shared().applySettings();
        Browser::shared().saveSoon();
    }), nullptr);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(experimental), minimap);
    adw_preferences_page_add(addPage("experimental", "Experimental", "applications-science-symbolic"), ADW_PREFERENCES_GROUP(experimental));
    summit::gnome::AddPreferencesSearch(dialog);
    // A section the address field's settings rows name (#631).
    const bool one = page.starts_with("setting:");
    if (!page.empty() && !one)
        summit::gnome::ShowPreferencesPage(dialog, std::string(summit::desktop::preferencesPage(page)));

    auto* window = gtk_application_get_active_window(application);
    summit::gnome::ClosePreferencesDialog(window);
    adw_dialog_present(dialog, GTK_WIDGET(window));
    // Or one of its settings (#740).
    if (one)
        summit::gnome::ShowSetting(dialog, page.substr(8));
}

} // namespace

int main(int argc, char** argv)
{
    argv = summit::desktop::TakeCommandLine(argc, argv);
    // The process that looks for video decoders (VideoCodecs.h).
    if (argc > 1 && !strcmp(argv[1], "--video-codecs"))
        return summit::desktop::PrintVideoCodecs();
    // The MCP profile tool's helper for Summit's own process (Profiler.h).
    if (argc > 1 && !strcmp(argv[1], "--mcp-profile"))
        return summit::desktop::profiler::HelperMain(argc, argv);
    // A crash of NVIDIA's driver while GTK starts (#755).
    summit::desktop::GuardStart(argc, argv);
    summit::desktop::AllowManyFiles();
    summit::gnome::WatchGraphicsLoss();
    // Everything Summit and its engine's processes make (the profile,
    // cookies, caches, downloads) is the user's alone (#431).
    umask(0077);
    summit::desktop::GateSandboxSwitches(argc, argv);
    summit::desktop::UpdateAppImageDesktopFile();
    // --profile=ID (#157): that profile's folders and D-Bus name.
    summit::desktop::TakeProfileArgument(argc, argv);
    summit::desktop::TakeAutomationArgument(argc, argv);
    // --safe-mode (#628): this start only, when it opens the windows.
    summit::desktop::TakeSafeModeArgument(argc, argv);
    // --no-first-run (#647).
    summit::desktop::TakeFirstRunArgument(argc, argv);
    gFirstPrivateURLs = summit::desktop::TakePrivateURLArguments(argc, argv);
    // Pages' own scroll bars and menus look like the desktop's.
    g_set_prgname("works.airos.Summit");
    g_set_application_name("Summit");
    // Under WebDriver: a browser of its own, never the running one's.
    auto* application = adw_application_new(summit::desktop::ApplicationID().c_str(),
        static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN | (summit::desktop::AutomationRequested() ? G_APPLICATION_NON_UNIQUE : 0)));
    g_signal_connect(application, "startup", G_CALLBACK(Startup), nullptr);
    g_signal_connect(application, "activate", G_CALLBACK(Activate), nullptr);
    g_signal_connect(application, "open", G_CALLBACK(Open), nullptr);
    // Push messages (#148) arrive only while Summit runs: when the last
    // window closes while a site may notify (Preferences › General), Summit
    // runs on without windows, as air/OS's. A notification says so once and
    // can quit it; starting Summit again (or the notification) opens the
    // windows, as a page a notification opens does.
    static bool background = false;
    g_signal_connect(application, "window-removed", G_CALLBACK(+[](GtkApplication* app, GtkWindow*, gpointer) {
        if (gtk_application_get_windows(app) || background || !Browser::shared().keepRunningForNotifications())
            return;
        background = true;
        g_application_hold(G_APPLICATION(app));
        static bool told = false;
        if (std::exchange(told, true))
            return;
        g_autoptr(GNotification) notification = g_notification_new("Summit is running in the background");
        g_notification_set_body(notification, "Sites you allowed can still send notifications. Quit Summit to stop them.");
        g_notification_add_button(notification, "Quit", "app.quit");
        g_application_send_notification(G_APPLICATION(app), "background", notification);
    }), nullptr);
    g_signal_connect(application, "window-added", G_CALLBACK(+[](GtkApplication* app, GtkWindow*, gpointer) {
        if (!std::exchange(background, false))
            return;
        g_application_withdraw_notification(G_APPLICATION(app), "background");
        g_application_release(G_APPLICATION(app));
    }), nullptr);
    // The desktop entry's actions: in the running Summit when there is one.
    g_application_add_main_option(G_APPLICATION(application), "new-window", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE, "Open a new window", nullptr);
    g_application_add_main_option(G_APPLICATION(application), "private-window", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE, "Open a new private window", nullptr);
    g_application_add_main_option(G_APPLICATION(application), "app", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_STRING, "Open an installed web app", "ID");
    g_signal_connect(application, "handle-local-options", G_CALLBACK(+[](GApplication* application, GVariantDict* options, gpointer) -> int {
        const char* app = nullptr;
        if (g_variant_dict_lookup(options, "app", "&s", &app) && app && *app) {
            GError* error = nullptr;
            if (g_application_register(application, nullptr, &error) && g_application_get_is_remote(application)) {
                g_action_group_activate_action(G_ACTION_GROUP(application), "open-app", g_variant_new_string(app));
                g_dbus_connection_flush_sync(g_application_get_dbus_connection(application), nullptr, nullptr);
                return 0;
            }
            g_clear_error(&error);
            gFirstWebApp = app;
            return -1;
        }
        if (!gFirstPrivateURLs.empty()) {
            GError* error = nullptr;
            if (g_application_register(application, nullptr, &error) && g_application_get_is_remote(application)) {
                g_action_group_activate_action(G_ACTION_GROUP(application), "open-private", summit::desktop::StringsVariant(gFirstPrivateURLs));
                g_dbus_connection_flush_sync(g_application_get_dbus_connection(application), nullptr, nullptr);
                return 0;
            }
            g_clear_error(&error);
            return -1;
        }
        bool isPrivate = g_variant_dict_contains(options, "private-window");
        if (!isPrivate && !g_variant_dict_contains(options, "new-window"))
            return -1;
        GError* error = nullptr;
        if (g_application_register(application, nullptr, &error) && g_application_get_is_remote(application)) {
            g_action_group_activate_action(G_ACTION_GROUP(application), isPrivate ? "new-private-window" : "new-window", nullptr);
            g_dbus_connection_flush_sync(g_application_get_dbus_connection(application), nullptr, nullptr);
            return 0;
        }
        g_clear_error(&error);
        gFirstWindowAsked = isPrivate ? 2 : 1;
        return -1;
    }), nullptr);
    g_signal_connect(application, "shutdown", G_CALLBACK(+[](GApplication*, gpointer) {
        Browser::shared().quit();
    }), nullptr);
    // Logging out (SIGTERM) or Ctrl+C quits as Quit does: the session is
    // saved and what Preferences say to clear when Summit quits is cleared.
    for (int signal : { SIGTERM, SIGINT, SIGHUP }) {
        g_unix_signal_add(signal, [](gpointer application) -> gboolean {
            Quit(G_APPLICATION(application)); // nobody may be there to answer
            return G_SOURCE_CONTINUE;
        }, application);
    }
    // GNOME closes the display before that signal comes (#842).
    g_signal_connect(application, "startup", G_CALLBACK(+[](GApplication* application, gpointer) {
        FollowSessionEnd([application] { Quit(application); });
    }), nullptr);
    // Its answer is there when GTK is (Startup).
    summit::desktop::BeginSandboxCheck();
    int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    if (auto* display = gdk_display_get_default(); display && !gdk_display_is_closed(display))
        gdk_display_sync(display); // the windows go now, not at the end
    summit::desktop::RecentFiles::Finish();
    Browser::startNext();
    return status;
}
