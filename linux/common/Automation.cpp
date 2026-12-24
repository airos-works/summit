// Summit for Linux: remote automation (WebDriver), as air/OS's --automation
// (main.cpp StartAutomation, docs/webdriver.md). The engine's WPEWebDriver
// starts Summit with --automation and WEBKIT_INSPECTOR_SERVER (the address
// it listens on, 127.0.0.1 only); each of its sessions opens windows of its
// own (create-web-view), whose pages it controls.
#include "Browser.h"

#include "core/BrowserProfiles.h"
#include "core/LogText.h"

#include <cstring>

namespace summit::desktop {

namespace {
bool sAutomationRequested = false;
}

void TakeAutomationArgument(int& argc, char** argv)
{
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--automation"))
            sAutomationRequested = true;
        else
            argv[kept++] = argv[i];
    }
    argv[kept] = nullptr;
    argc = kept;
}

bool AutomationRequested()
{
    // Decided once (its refusals are said once).
    static const bool allowed = [] {
        if (!sAutomationRequested)
            return false;
        const char* address = g_getenv("WEBKIT_INSPECTOR_SERVER");
        if (!address || !*address) {
            fprintf(stderr, "Summit: --automation is for WebDriver (WPEWebDriver), which sets WEBKIT_INSPECTOR_SERVER\n");
            return false;
        }
        // This computer only (#488): the socket has no authentication.
        // SUMMIT_REMOTE_AUTOMATION=1 (a testing switch) allows another address.
        const char* remote = g_getenv("SUMMIT_REMOTE_AUTOMATION");
        if (!g_str_has_prefix(address, "127.") && !g_str_has_prefix(address, "localhost:") && !(remote && !strcmp(remote, "1"))) {
            fprintf(stderr, "Summit: refused remote automation on %s: only 127.0.0.1 is allowed\n", log::Plain(address));
            return false;
        }
        return true;
    }();
    return allowed;
}

extern "C" void webkit_summit_automation_session_set_switch_handler(WebKitAutomationSession*, void (*)(WebKitWebView*, void*), void*);

namespace {

WebKitWebView* CreateAutomationView(WebKitAutomationSession*, gpointer asTab)
{
    return Browser::shared().automationView(GPOINTER_TO_INT(asTab));
}

void AutomationStarted(WebKitWebContext*, WebKitAutomationSession* session, gpointer)
{
    WebKitApplicationInfo* info = webkit_application_info_new();
    webkit_application_info_set_name(info, "Summit");
    unsigned major = 0, minor = 0, micro = 0;
    sscanf(SUMMIT_VERSION, "%u.%u.%u", &major, &minor, &micro);
    webkit_application_info_set_version(info, major, minor, micro);
    webkit_automation_session_set_application_info(session, info);
    webkit_application_info_unref(info);
    webkit_summit_automation_session_set_switch_handler(session, +[](WebKitWebView* view, void*) {
        Browser::shared().switchToAutomationView(view);
    }, nullptr);
    g_signal_connect(session, "create-web-view::window", G_CALLBACK(CreateAutomationView), GINT_TO_POINTER(0));
    g_signal_connect(session, "create-web-view::tab", G_CALLBACK(CreateAutomationView), GINT_TO_POINTER(1));
    g_message("Summit: remote automation session %s", log::Plain(webkit_automation_session_get_id(session)));
}

} // namespace

WebKitWebView* Browser::automationView(bool asTab)
{
    Window* window = nullptr;
    if (asTab) {
        for (auto& each : fWindows)
            if (!each->isPrivate() && each->webApp().empty())
                window = each.get();
        if (fFocused && !fFocused->isPrivate() && fFocused->webApp().empty())
            window = fFocused;
    }
    if (!window && windowFactory)
        window = windowFactory(false);
    if (!window)
        return nullptr;
    // WebDriver's New Window leaves the current one in front (the driver
    // switches to it when it wants: SwitchToAutomationView).
    Tab& tab = window->newTab("about:blank", !asTab);
    if (!tab.view())
        createPage(tab);
    return tab.view();
}

void Browser::switchToAutomationView(WebKitWebView* view)
{
    for (auto& window : fWindows)
        for (auto& tab : window->tabs())
            if (tab->view() == view) {
                if (window->selected() != tab.get())
                    window->select(*tab);
                if (window->delegate())
                    window->delegate()->presentWindow();
                return;
            }
}

void Browser::startAutomation()
{
    // The everyday profile only when Preferences › Developer allows it, as
    // Chrome refuses its default profile and Safari asks for "Allow Remote
    // Automation"; a profile of its own (--profile) is for tests.
    if (CurrentProfileID() == summit::BrowserProfiles::kDefaultID && !fProfile.automationAllowed) {
        fprintf(stderr, "Summit: refused remote automation of your own profile: allow it in Preferences › General › Developer, "
            "or start Summit with --profile and another profile\n");
        fAutomation = false;
        return;
    }
    webkit_web_context_set_automation_allowed(fContext, TRUE);
    g_signal_connect(fContext, "automation-started", G_CALLBACK(AutomationStarted), nullptr);
    fprintf(stderr, "Summit: remote automation on %s\n", log::Plain(g_getenv("WEBKIT_INSPECTOR_SERVER")));
}

} // namespace summit::desktop
