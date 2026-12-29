// The environment for programs of the system's that Summit starts.
#pragma once

#include "DesktopScript.h"

#include <gio/gio.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace summit::desktop {

// For g_app_info_launch*(), whose caller frees it. In the AppImage it takes
// away what linux/data/AppRun sets for Summit alone: another program would
// load modules of the AppImage, which are gone when Summit quits (#840).
inline GAppLaunchContext* LaunchContext()
{
    auto* context = g_app_launch_context_new();
    RestoreEnvironment(context);
    const char* image = g_getenv("APPDIR");
    if (!image || !*image)
        return context;
    for (const char* name : { "APPDIR", "APPIMAGE", "ARGV0", "OWD", "GTK_PATH", "GDK_PIXBUF_MODULE_FILE", "GIO_EXTRA_MODULES", "LD_LIBRARY_PATH",
             "XDG_DATA_DIRS", "GST_PLUGIN_SYSTEM_PATH_1_0", "GST_PLUGIN_SCANNER", "GST_PLUGIN_SCANNER_1_0", "GST_REGISTRY_1_0" }) {
        // A list keeps what is not the AppImage's; a value of the person's own stays.
        const char* value = g_getenv(name);
        if (!value)
            continue;
        const std::string_view all = value;
        std::string kept;
        for (size_t start = 0; start <= all.size();) {
            const size_t end = std::min(all.find(':', start), all.size());
            if (const auto part = all.substr(start, end - start); !part.empty() && !part.starts_with(image))
                kept += (kept.empty() ? "" : ":") + std::string(part);
            start = end + 1;
        }
        const std::string_view key = name;
        const bool own = key == "APPDIR" || key == "APPIMAGE" || key == "ARGV0" || key == "OWD" || key == "GDK_PIXBUF_MODULE_FILE" || key == "GST_REGISTRY_1_0";
        if (own || kept.empty())
            g_app_launch_context_unsetenv(context, name);
        else
            g_app_launch_context_setenv(context, name, kept.c_str());
    }
    return context;
}

} // namespace summit::desktop
