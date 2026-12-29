// Summit for Linux: websites installed as apps (#75), as air/OS has them
// (src/ui/WebApps): Install as App… reads the page's web app manifest (or its
// title and icons), asks, and makes a desktop entry
// (~/.local/share/applications/works.airos.Summit.app-ID.desktop, with the
// app's icon) that starts Summit with --app=ID; the app opens in a window of
// its own without tabs or address field, and links that leave its scope
// open in a browser window. The profile keeps the apps (Profile::webApps).
#pragma once

#include "core/Profile.h"

#include <memory>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;

class WebApps {
public:
    explicit WebApps(Browser&);
    ~WebApps();

    // Install as App… for the tab's page: asks, then installs and opens the
    // app (Browser::openWebAppWindow).
    void install(Tab&);
    // Removes the app's desktop entry, icon and record. False for none.
    bool remove(const std::string& id);
    const std::vector<summit::WebApp>& apps() const;

    // The desktop entry's file and the folder of the apps' icons.
    static std::string desktopFile(const std::string& id);

private:
    void installPlan(uint64_t windowId, const std::string& pageInfo, const std::string& error);
    // On a thread: the icon's file (PNG or SVG, in the profile's Apps folder), or "".
    static std::string saveIcon(const std::string& iconURL, const std::string& page, const std::string& path);
    bool writeDesktopEntry(const summit::WebApp&, const std::string& icon, std::string& error) const;

    Browser& fBrowser;
    std::shared_ptr<bool> fAlive;
};

} // namespace summit::desktop
