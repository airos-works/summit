// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "DefaultBrowser.h"

#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>

namespace summit::desktop {

namespace {
constexpr const char* kDesktopFile = "works.airos.Summit.desktop";
}

DefaultBrowserState QueryDefaultBrowser()
{
    DefaultBrowserState state;
    if (GAppInfo* current = g_app_info_get_default_for_uri_scheme("https")) {
        const char* id = g_app_info_get_id(current);
        state.isDefault = id && !g_strcmp0(id, kDesktopFile);
        if (const char* name = g_app_info_get_display_name(current))
            state.current = name;
        g_object_unref(current);
    }
    return state;
}

std::string MakeDefaultBrowser()
{
    GDesktopAppInfo* info = g_desktop_app_info_new(kDesktopFile);
    if (!info)
        return "Summit's desktop file (works.airos.Summit.desktop) is not installed: install Summit's package first.";
    // xdg-settings knows each desktop's own setting (KDE's BrowserApplication,
    // GNOME's through GIO); a desktop without it still gets GIO's defaults.
    if (gchar* program = g_find_program_in_path("xdg-settings")) {
        const gchar* argv[] = { program, "set", "default-web-browser", kDesktopFile, nullptr };
        g_spawn_sync(nullptr, const_cast<gchar**>(argv), nullptr, static_cast<GSpawnFlags>(G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL),
            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        g_free(program);
    }
    std::string error;
    for (const char* type : { "x-scheme-handler/http", "x-scheme-handler/https", "text/html", "application/xhtml+xml" }) {
        GError* failure = nullptr;
        if (!g_app_info_set_as_default_for_type(G_APP_INFO(info), type, &failure)) {
            if (error.empty())
                error = failure ? failure->message : "Summit could not be made the default browser.";
            g_clear_error(&failure);
        }
    }
    g_object_unref(info);
    if (error.empty() && !QueryDefaultBrowser().isDefault)
        error = "The desktop kept another browser for web links.";
    return error;
}

} // namespace summit::desktop
