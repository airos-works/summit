#include "SystemPassword.h"

#include <gio/gio.h>

#include <memory>

namespace summit::desktop::password {

namespace {

constexpr const char* kAction = "works.airos.Summit.unlock-space";

struct Answer {
    bool known = false, authorized = false, challenge = false, dismissed = false;
    std::string error;
};

// SUMMIT_POLKIT_SESSION_BUS: a test's double of polkit.
GDBusConnection* Bus()
{
    static GDBusConnection* bus = g_bus_get_sync(g_strcmp0(g_getenv("SUMMIT_POLKIT_SESSION_BUS"), "1") ? G_BUS_TYPE_SYSTEM : G_BUS_TYPE_SESSION, nullptr, nullptr);
    return bus;
}

void Check(bool interactive, std::function<void(const Answer&)> done)
{
    auto* waiting = new std::function<void(const Answer&)>(std::move(done));
    if (!Bus()) {
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::function<void(const Answer&)>> done(static_cast<std::function<void(const Answer&)>*>(data));
            (*done)({});
        }, waiting);
        return;
    }
    GVariantBuilder subject, details;
    g_variant_builder_init(&subject, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&subject, "{sv}", "name", g_variant_new_string(g_dbus_connection_get_unique_name(Bus())));
    g_variant_builder_init(&details, G_VARIANT_TYPE("a{ss}"));
    g_dbus_connection_call(Bus(), "org.freedesktop.PolicyKit1", "/org/freedesktop/PolicyKit1/Authority", "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization",
        g_variant_new("((sa{sv})sa{ss}us)", "system-bus-name", &subject, kAction, &details, interactive ? 1u : 0u, ""), G_VARIANT_TYPE("((bba{ss}))"),
        G_DBUS_CALL_FLAGS_NONE, interactive ? G_MAXINT : 5000, nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::function<void(const Answer&)>> done(static_cast<std::function<void(const Answer&)>*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(GVariant) value = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            Answer answer;
            if (value) {
                gboolean authorized = FALSE, challenge = FALSE;
                g_autoptr(GVariant) details = nullptr;
                g_variant_get(value, "((bb@a{ss}))", &authorized, &challenge, &details);
                const char* dismissed = nullptr;
                answer = { true, bool(authorized), bool(challenge), g_variant_lookup(details, "polkit.dismissed", "&s", &dismissed) != FALSE, {} };
            } else if (error)
                answer.error = error->message;
            (*done)(answer);
        }, waiting);
}

} // namespace

void CanAsk(std::function<void(bool)> done)
{
    Check(false, [done = std::move(done)](const Answer& answer) { done(answer.known && !answer.authorized && answer.challenge); });
}

void Ask(std::function<void(const std::string&)> done)
{
    // Allowed without a question is no answer of the person's.
    CanAsk([done = std::move(done)](bool can) {
        if (!can)
            return done("The system can’t ask for your password now.");
        Check(true, [done](const Answer& answer) {
            if (answer.authorized)
                done({});
            else if (answer.dismissed)
                done("cancelled");
            else
                // polkit says "challenge" again when no dialog could show.
                done(answer.challenge ? "The system can’t ask for your password now." : "That was not the right password.");
        });
    });
}

} // namespace summit::desktop::password
