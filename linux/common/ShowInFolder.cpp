#include "ShowInFolder.h"

#include "OtherPrograms.h"
#include "core/LogText.h"

#include <gio/gio.h>
#include <gio/gunixfdlist.h>

#include <fcntl.h>
#include <filesystem>
#include <memory>
#include <unistd.h>
#include <utility>

namespace summit::desktop {

namespace {

constexpr int kPatience = 3000;

struct Attempt {
    std::string path, folder;
    bool selects = false; // there is a file to select
    bool hangs = false; // FileManager1 is there and does not answer
    std::function<void(bool)> done;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    guint answer = 0, patience = 0; // the portal's

    ~Attempt()
    {
        stopWaiting();
        g_clear_object(&bus);
    }
    void stopWaiting()
    {
        if (answer)
            g_dbus_connection_signal_unsubscribe(bus, std::exchange(answer, 0));
        if (patience)
            g_source_remove(std::exchange(patience, 0));
    }
};
using Shared = std::shared_ptr<Attempt>;

Shared Take(gpointer data)
{
    std::unique_ptr<Shared> held(static_cast<Shared*>(data));
    return std::move(*held);
}

void OpenFolder(const Shared& attempt)
{
    std::error_code error;
    g_autofree gchar* uri = g_filename_to_uri(attempt->folder.c_str(), nullptr, nullptr);
    if (!uri || !std::filesystem::is_directory(attempt->folder, error))
        return attempt->done(false);
    g_autoptr(GAppLaunchContext) context = LaunchContext();
    g_app_info_launch_default_for_uri_async(uri, context, nullptr, [](GObject*, GAsyncResult* result, gpointer data) {
        const auto attempt = Take(data);
        g_autoptr(GError) error = nullptr;
        const bool opened = g_app_info_launch_default_for_uri_finish(result, &error);
        if (!opened)
            g_message("Summit: no program opens the folder: %s", error ? log::Private(error->message) : "");
        attempt->done(opened);
    }, new Shared(attempt));
}

void AskPortal(const Shared& attempt)
{
    const int file = attempt->bus ? open(attempt->path.c_str(), O_PATH | O_CLOEXEC) : -1;
    if (file < 0)
        return OpenFolder(attempt);
    // The portal answers with a signal, which may come before the call's
    // reply: its object is known beforehand, from this connection's name.
    static unsigned count = 0;
    const std::string token = "summit_folder_" + std::to_string(++count);
    std::string sender = g_dbus_connection_get_unique_name(attempt->bus) + 1;
    for (auto& c : sender)
        if (c == '.')
            c = '_';
    const std::string object = "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
    attempt->answer = g_dbus_connection_signal_subscribe(attempt->bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Request",
        "Response", object.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE, [](GDBusConnection*, const char*, const char*, const char*,
            const char*, GVariant* parameters, gpointer data) {
            const auto attempt = *static_cast<Shared*>(data);
            guint32 response = 2;
            if (g_variant_is_of_type(parameters, G_VARIANT_TYPE("(ua{sv})")))
                g_variant_get_child(parameters, 0, "u", &response);
            attempt->stopWaiting();
            // 1: the person called it off in a dialog of the portal's.
            if (response > 1)
                OpenFolder(attempt);
            else
                attempt->done(true);
        }, new Shared(attempt), [](gpointer data) { delete static_cast<Shared*>(data); });
    g_autoptr(GUnixFDList) files = g_unix_fd_list_new_from_array(&file, 1); // which closes it
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(token.c_str()));
    g_dbus_connection_call_with_unix_fd_list(attempt->bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.OpenURI", "OpenDirectory", g_variant_new("(sha{sv})", "", 0, &options), G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NONE, kPatience, files, nullptr, [](GObject* bus, GAsyncResult* result, gpointer data) {
            const auto attempt = Take(data);
            g_autoptr(GVariant) reply = g_dbus_connection_call_with_unix_fd_list_finish(G_DBUS_CONNECTION(bus), nullptr, result, nullptr);
            if (!attempt->answer)
                return; // answered already
            if (!reply) {
                attempt->stopWaiting();
                return OpenFolder(attempt);
            }
            // It works on it. No answer in time: it asks the person something, or
            // waits for the FileManager1 that did not answer here either.
            attempt->patience = g_timeout_add_full(G_PRIORITY_DEFAULT, kPatience, [](gpointer data) -> gboolean {
                const auto attempt = *static_cast<Shared*>(data);
                attempt->patience = 0;
                attempt->stopWaiting();
                if (attempt->hangs)
                    OpenFolder(attempt);
                else
                    attempt->done(true);
                return G_SOURCE_REMOVE;
            }, new Shared(attempt), [](gpointer data) { delete static_cast<Shared*>(data); });
        }, new Shared(attempt));
}

} // namespace

void ShowInFolder(const std::string& path, std::function<void(bool)> done)
{
    auto attempt = std::make_shared<Attempt>();
    std::error_code error;
    const auto status = std::filesystem::status(path, error);
    attempt->path = path;
    attempt->selects = std::filesystem::exists(status) && !std::filesystem::is_directory(status);
    attempt->folder = std::filesystem::is_directory(status) ? path : std::filesystem::path(path).parent_path().string();
    attempt->done = std::move(done);
    if (!attempt->selects || !attempt->bus)
        return OpenFolder(attempt);
    g_autofree gchar* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
    const char* items[] = { uri, nullptr };
    g_dbus_connection_call(attempt->bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1",
        "ShowItems", g_variant_new("(^ass)", items, ""), nullptr, G_DBUS_CALL_FLAGS_NONE, kPatience, nullptr,
        [](GObject* bus, GAsyncResult* result, gpointer data) {
            const auto attempt = Take(data);
            g_autoptr(GError) error = nullptr;
            g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), result, &error);
            attempt->hangs = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT);
            if (reply)
                attempt->done(true);
            else
                AskPortal(attempt);
        }, new Shared(attempt));
}

} // namespace summit::desktop
