#pragma once
#include "core/Profile.h"
#include <windows.h>
#include <string>

namespace summit { struct Image; }
namespace summit::win {
struct Application;
struct Tab;
struct Window;

// Websites installed as apps (#947), as on the other platforms: a shortcut in
// the Start menu with the site's icon that starts Summit with --app=ID, an entry
// in Windows' list of installed apps that removes it (--uninstall-app=ID), and a
// window of its own without tabs or address field. The profile keeps the apps
// (Profile::webApps).
class WebApps {
public:
    explicit WebApps(Application& app) : fApp(app) { }
    void install(Tab&); // asks first
    bool remove(const std::string& id);
    // Its window, or a new one.
    Window* open(const std::string& id);
    // The window's own place in the taskbar, with the app's name and icon.
    void dress(Window&) const;
    // --uninstall-app while no Summit runs; an exit code.
    static int removeAlone(const std::wstring& id);

private:
    void plan(Tab&, const std::string& pageInfo);
    void drawIcon(Tab&, const std::string& pageInfo, WebApp, const std::string& iconURL);
    void finish(int64_t tab, WebApp, const Image& icon);
    Application& fApp;
};
}
