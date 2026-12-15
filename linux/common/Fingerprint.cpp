// Summit for Linux: fprintd as the confirmation of a passkey (Fingerprint.h).
#include "common/Fingerprint.h"

#include <cstdlib>
#include <cstring>
#include <gio/gio.h>
#include <memory>
#include <utility>

namespace summit::desktop {

namespace {

constexpr const char* kService = "net.reactivated.Fprint";
constexpr const char* kManagerPath = "/net/reactivated/Fprint/Manager";
constexpr const char* kManager = "net.reactivated.Fprint.Manager";
constexpr const char* kDevice = "net.reactivated.Fprint.Device";
// air/OS's: five fingers the reader does not know (or ten minutes).
constexpr int kTries = 5;

using Reply = std::function<void(GVariant* result, const GError* error)>;

void Call(GDBusConnection* bus, const std::string& path, const char* interface, const char* method, GVariant* parameters, Reply reply)
{
    if (!bus) {
        if (parameters)
            g_variant_unref(g_variant_ref_sink(parameters));
        GError* error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED, "no D-Bus");
        reply(nullptr, error);
        g_error_free(error);
        return;
    }
    // A finger may take a while; the reader's own calls answer at once.
    g_dbus_connection_call(bus, kService, path.c_str(), interface, method, parameters, nullptr, G_DBUS_CALL_FLAGS_NONE, 20000, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Reply> reply(static_cast<Reply*>(data));
            GError* error = nullptr;
            GVariant* value = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            (*reply)(value, error);
            if (value)
                g_variant_unref(value);
            g_clear_error(&error);
        }, new Reply(std::move(reply)));
}

} // namespace

Fingerprint& Fingerprint::shared()
{
    static Fingerprint fingerprint;
    return fingerprint;
}

GDBusConnection* Fingerprint::bus()
{
    static GDBusConnection* connection = [] {
        const char* session = getenv("SUMMIT_FPRINT_SESSION_BUS");
        return g_bus_get_sync(session && !strcmp(session, "1") ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM, nullptr, nullptr);
    }();
    return connection;
}

bool Fingerprint::confirms() const
{
    const char* setting = getenv("SUMMIT_PASSKEY_FINGERPRINT");
    return fAvailable && (!setting || strcmp(setting, "0"));
}

bool Fingerprint::confirmationNeeded() const
{
    constexpr int64_t kLasts = 5 * 60 * G_USEC_PER_SEC;
    return confirms() && (!fConfirmed || g_get_monotonic_time() - fConfirmed > kLasts);
}

void Fingerprint::confirmUser(std::function<void(const std::string&)> status, std::function<void(bool)> done)
{
    verify([this, status, done](Event event, int triesLeft) {
        switch (event) {
        case Event::Match:
            fConfirmed = g_get_monotonic_time();
            done(true);
            return;
        case Event::NoMatch:
            status(std::string("Not recognized. Try again.")
                + (triesLeft <= 2 ? " " + std::to_string(triesLeft) + (triesLeft == 1 ? " try left." : " tries left.") : ""));
            return;
        case Event::Retry:
            status("Lift your finger, then touch the reader again.");
            return;
        case Event::GaveUp:
        case Event::Failed:
            done(false);
            return;
        }
    }, 120);
}

void Fingerprint::refresh(std::function<void(bool)> done)
{
    // The default reader, then whether it knows a finger of this user ("":
    // the caller, as fprintd resolves it).
    Call(bus(), kManagerPath, kManager, "GetDefaultDevice", nullptr, [this, done](GVariant* result, const GError*) {
        if (!result) {
            fAvailable = false;
            if (done)
                done(false);
            return;
        }
        const char* path = nullptr;
        g_variant_get(result, "(&o)", &path);
        Call(bus(), path, kDevice, "ListEnrolledFingers", g_variant_new("(s)", ""), [this, done](GVariant* fingers, const GError*) {
            gsize count = 0;
            if (fingers) {
                GVariant* list = g_variant_get_child_value(fingers, 0);
                count = g_variant_n_children(list);
                g_variant_unref(list);
            }
            fAvailable = count > 0;
            if (done)
                done(fAvailable);
        });
    });
}

void Fingerprint::verify(Listener listener, unsigned giveUpSeconds)
{
    stop();
    fListener = std::move(listener);
    fGiveUpSeconds = giveUpSeconds;
    fUnknown = 0;
    const unsigned generation = ++fGeneration;
    Call(bus(), kManagerPath, kManager, "GetDefaultDevice", nullptr, [this, generation](GVariant* result, const GError* error) {
        if (generation != fGeneration)
            return;
        if (!result) {
            finish(Event::Failed);
            return;
        }
        const char* path = nullptr;
        g_variant_get(result, "(&o)", &path);
        const std::string device = path;
        Call(bus(), device, kDevice, "Claim", g_variant_new("(s)", ""), [this, generation, device](GVariant* claimed, const GError*) {
            if (generation != fGeneration) {
                // Given up meanwhile: let the reader go.
                if (claimed)
                    Call(bus(), device, kDevice, "Release", nullptr, [](GVariant*, const GError*) { });
                return;
            }
            if (!claimed) {
                finish(Event::Failed);
                return;
            }
            started(generation, device);
        });
    });
}

void Fingerprint::started(unsigned generation, const std::string& device)
{
    fDevice = device;
    fSignal = g_dbus_connection_signal_subscribe(bus(), kService, kDevice, "VerifyStatus", device.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, gpointer data) {
            const char* result = nullptr;
            gboolean done = FALSE;
            g_variant_get(parameters, "(&sb)", &result, &done);
            static_cast<Fingerprint*>(data)->status(result ? result : "", done);
        }, this, nullptr);
    fTimeout = g_timeout_add_seconds(fGiveUpSeconds, [](gpointer data) -> gboolean {
        auto* self = static_cast<Fingerprint*>(data);
        self->fTimeout = 0;
        self->finish(Event::GaveUp);
        return G_SOURCE_REMOVE;
    }, this);
    Call(bus(), device, kDevice, "VerifyStart", g_variant_new("(s)", "any"), [this, generation](GVariant* result, const GError*) {
        if (generation == fGeneration && !result)
            finish(Event::Failed);
    });
}

void Fingerprint::status(const std::string& result, bool done)
{
    if (!fListener)
        return;
    if (result == "verify-match") {
        finish(Event::Match);
        return;
    }
    if (result == "verify-no-match") {
        if (++fUnknown >= kTries) {
            finish(Event::GaveUp);
            return;
        }
        fListener(Event::NoMatch, kTries - fUnknown);
    } else if (result == "verify-retry-scan" || result == "verify-swipe-too-short" || result == "verify-finger-not-centered"
        || result == "verify-remove-and-retry")
        fListener(Event::Retry, kTries - fUnknown);
    else {
        // verify-disconnected, verify-unknown-error.
        finish(Event::Failed);
        return;
    }
    if (done)
        restart();
}

void Fingerprint::restart()
{
    const unsigned generation = fGeneration;
    const std::string device = fDevice;
    Call(bus(), device, kDevice, "VerifyStop", nullptr, [this, generation, device](GVariant*, const GError*) {
        if (generation != fGeneration)
            return;
        Call(bus(), device, kDevice, "VerifyStart", g_variant_new("(s)", "any"), [this, generation](GVariant* result, const GError*) {
            if (generation == fGeneration && !result)
                finish(Event::Failed);
        });
    });
}

void Fingerprint::finish(Event event, int triesLeft)
{
    Listener listener = std::move(fListener);
    fListener = nullptr;
    stop();
    if (listener)
        listener(event, triesLeft);
}

void Fingerprint::stop()
{
    ++fGeneration;
    fListener = nullptr;
    if (fTimeout)
        g_source_remove(std::exchange(fTimeout, 0));
    if (fSignal)
        g_dbus_connection_signal_unsubscribe(bus(), std::exchange(fSignal, 0));
    if (!fDevice.empty()) {
        const std::string device = std::exchange(fDevice, std::string());
        Call(bus(), device, kDevice, "VerifyStop", nullptr, [this, device](GVariant*, const GError*) {
            Call(bus(), device, kDevice, "Release", nullptr, [](GVariant*, const GError*) { });
        });
    }
}

} // namespace summit::desktop
