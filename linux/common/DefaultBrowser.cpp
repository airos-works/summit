// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "DefaultBrowser.h"

#include <cerrno>
#include <cstring>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

namespace summit::desktop {

namespace {
constexpr const char* kDesktopFile = "works.airos.Summit.desktop";
// In the desktop file written for an AppImage: the AppImage it starts.
constexpr const char* kAppImageKey = "X-Summit-AppImage";

// The AppImage's runtime sets both: the .AppImage file and where it is mounted.
const char* appImagePath()
{
    return g_getenv("APPDIR") ? g_getenv("APPIMAGE") : nullptr;
}

// An argument of a desktop file's Exec key, quoted ("Exec key" in the Desktop
// Entry Specification); GKeyFile adds its own escaping when it saves.
std::string execArgument(const char* argument)
{
    std::string quoted = "\"";
    for (const char* c = argument; *c; ++c) {
        if (strchr("\"`$\\", *c))
            quoted += '\\';
        quoted += *c;
    }
    return quoted + "\"";
}

// The desktop file inside an AppImage is only on Summit's own XDG_DATA_DIRS
// (AppRun) and starts `summit`, which nothing else can: other programs need
// one in the user's applications folder that starts the AppImage where it
// is. Written when `create`; otherwise only one written before is updated,
// after the AppImage moved or was updated into a new file.
std::string writeAppImageDesktopFile(const char* appImage, bool create)
{
    g_autofree char* target = g_build_filename(g_get_user_data_dir(), "applications", kDesktopFile, nullptr);
    g_autoptr(GKeyFile) existing = g_key_file_new();
    if (g_key_file_load_from_file(existing, target, G_KEY_FILE_NONE, nullptr)) {
        g_autofree char* written = g_key_file_get_string(existing, G_KEY_FILE_DESKTOP_GROUP, kAppImageKey, nullptr);
        if (!create && (!written || !g_strcmp0(written, appImage)))
            return { };
    } else if (!create)
        return { };

    g_autofree char* source = g_build_filename(g_getenv("APPDIR"), kDesktopFile, nullptr);
    g_autoptr(GKeyFile) file = g_key_file_new();
    if (!g_key_file_load_from_file(file, source, static_cast<GKeyFileFlags>(G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS), nullptr))
        return "Summit's desktop file is missing from the AppImage.";
    const std::string program = execArgument(appImage);
    gsize count = 0;
    g_auto(GStrv) groups = g_key_file_get_groups(file, &count);
    for (gsize i = 0; i < count; ++i) {
        g_autofree char* exec = g_key_file_get_string(file, groups[i], "Exec", nullptr);
        if (exec && g_str_has_prefix(exec, "summit") && (!exec[6] || exec[6] == ' '))
            g_key_file_set_string(file, groups[i], "Exec", (program + (exec + 6)).c_str());
        g_key_file_remove_key(file, groups[i], "TryExec", nullptr);
    }
    g_key_file_remove_key(file, G_KEY_FILE_DESKTOP_GROUP, "X-AppImage-Version", nullptr);
    g_key_file_set_string(file, G_KEY_FILE_DESKTOP_GROUP, kAppImageKey, appImage);

    // Its icon, by name as the packages install it.
    g_autofree char* icon = g_build_filename(g_get_user_data_dir(), "icons", "hicolor", "256x256", "apps", "works.airos.Summit.png", nullptr);
    if (!g_file_test(icon, G_FILE_TEST_EXISTS)) {
        g_autofree char* iconDir = g_path_get_dirname(icon);
        g_autofree char* bundled = g_build_filename(g_getenv("APPDIR"), "works.airos.Summit.png", nullptr);
        g_autoptr(GFile) from = g_file_new_for_path(bundled);
        g_autoptr(GFile) to = g_file_new_for_path(icon);
        if (!g_mkdir_with_parents(iconDir, 0755))
            g_file_copy(from, to, G_FILE_COPY_NONE, nullptr, nullptr, nullptr, nullptr);
    }

    g_autofree char* directory = g_path_get_dirname(target);
    g_autoptr(GError) error = nullptr;
    if (g_mkdir_with_parents(directory, 0755) || !g_key_file_save_to_file(file, target, &error))
        return std::string("Summit could not write its desktop file: ") + (error ? error->message : g_strerror(errno));
    return { };
}
}

void UpdateAppImageDesktopFile()
{
    if (const char* appImage = appImagePath())
        writeAppImageDesktopFile(appImage, false);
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
    // GIO finds the desktop file by its name, the AppImage's own or the one
    // written for it; the defaults name it, and other programs find the latter.
    if (const char* appImage = appImagePath()) {
        if (auto error = writeAppImageDesktopFile(appImage, true); !error.empty())
            return error;
    }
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
