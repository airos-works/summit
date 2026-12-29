#include "SessionEnd.h"

#include "common/Browser.h"

#include <gio/gio.h>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace summit::desktop {

namespace {

constexpr const char* kManager = "org.gnome.SessionManager";
constexpr const char* kClient = "org.gnome.SessionManager.ClientPrivate";
constexpr auto kLongestSave = std::chrono::seconds(2);

struct Client {
    GDBusConnection* bus;
    std::string path; // the session manager's object for Summit
    std::function<void()> end;
    bool ending = false;
};
Client* sClient; // for the process's life

void Answer(GDBusConnection* bus, const std::string& path)
{
    g_dbus_connection_call(bus, kManager, path.c_str(), kClient, "EndSessionResponse", g_variant_new("(bs)", TRUE, ""),
        nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, nullptr, nullptr, nullptr);
    // The answer must leave before this process does.
    g_dbus_connection_flush_sync(bus, nullptr, nullptr);
}

void EndNow(bool answer)
{
    if (std::exchange(sClient->ending, true))
        return;
    // Whichever is first: everything is saved, or the time is up (a disk that does not answer).
    struct Wait {
        std::mutex mutex;
        std::condition_variable changed;
        bool answered = false;
        void answerOnce(GDBusConnection* bus, const std::string& path)
        {
            std::lock_guard lock(mutex);
            if (!std::exchange(answered, true))
                Answer(bus, path);
            changed.notify_all();
        }
    };
    auto wait = std::make_shared<Wait>();
    if (answer) {
        std::thread([wait, bus = sClient->bus, path = sClient->path] {
            {
                std::unique_lock lock(wait->mutex);
                if (wait->changed.wait_for(lock, kLongestSave, [&] { return wait->answered; }))
                    return;
            }
            wait->answerOnce(bus, path);
        }).detach();
    }
    Browser::shared().quit();
    if (answer)
        wait->answerOnce(sClient->bus, sClient->path);
    sClient->end();
}

void Signal(GDBusConnection*, const char*, const char*, const char*, const char* name, GVariant*, gpointer)
{
    if (!g_strcmp0(name, "QueryEndSession")) {
        // May the session end? Nothing in Summit speaks against it. What it has now is saved already here: a logout
        // that is called off changes nothing for it.
        Answer(sClient->bus, sClient->path);
        if (!sClient->ending)
            Browser::shared().saveNow();
    } else if (!g_strcmp0(name, "EndSession"))
        EndNow(true);
    else if (!g_strcmp0(name, "Stop"))
        EndNow(false);
}

} // namespace

void FollowSessionEnd(std::function<void()> end)
{
    auto* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus || sClient)
        return;
    sClient = new Client { bus, { }, std::move(end) };
    const char* startup = g_getenv("DESKTOP_AUTOSTART_ID");
    g_dbus_connection_call(bus, kManager, "/org/gnome/SessionManager", kManager, "RegisterClient",
        g_variant_new("(ss)", "works.airos.Summit", startup ? startup : ""), G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, nullptr, [](GObject* bus, GAsyncResult* result, gpointer) {
            g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), result, nullptr);
            if (!reply)
                return; // Another desktop, or none.
            const char* path = nullptr;
            g_variant_get(reply, "(&o)", &path);
            sClient->path = path;
            g_dbus_connection_signal_subscribe(G_DBUS_CONNECTION(bus), kManager, kClient, nullptr, path, nullptr,
                G_DBUS_SIGNAL_FLAGS_NONE, Signal, nullptr, nullptr);
        }, nullptr);
}

} // namespace summit::desktop
