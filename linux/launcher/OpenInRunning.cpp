// summit-open: hands what Summit was launched with (links from other
// applications, a new window) to the Summit that already runs, without
// loading the engine and the interface's toolkit first: their relocations
// alone take most of a tenth of a second for a process that only sends one
// message (#748). The launcher (linux/data/summit) tries this first.
//
// It says what GApplication says (org.freedesktop.Application, which both
// interfaces' GApplication answers), and does nothing when Summit does not
// run or when it was given anything else than addresses, --new-window,
// --private-window, --app and --profile: the launcher then starts the
// interface as before, which knows every option.
//
// Exit status: 0 when the running Summit has it, 3 when it was not handed over.

#include <gio/gio.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr int kNotHandedOver = 3;

// BrowserProfiles::ValidID's characters; the interface decides on the rest.
bool PlainProfileID(const std::string& id)
{
    return !id.empty() && id.size() <= 32 && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") == std::string::npos;
}

// What GApplication's launch passes on: the desktop's leave to raise the
// window, under Wayland and X11.
GVariant* PlatformData()
{
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
    if (const char* token = g_getenv("XDG_ACTIVATION_TOKEN"))
        g_variant_builder_add(&builder, "{sv}", "activation-token", g_variant_new_string(token));
    if (const char* startupID = g_getenv("DESKTOP_STARTUP_ID"))
        g_variant_builder_add(&builder, "{sv}", "desktop-startup-id", g_variant_new_string(startupID));
    return g_variant_builder_end(&builder);
}

// The connection that has the name on the bus, or nothing.
std::string OwnerOf(GDBusConnection* bus, const std::string& name)
{
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "GetNameOwner", g_variant_new("(s)", name.c_str()), G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr);
    const char* owner = nullptr;
    if (reply)
        g_variant_get(reply, "(&s)", &owner);
    return owner ? owner : "";
}

} // namespace

int main(int argc, char** argv)
{
    std::string profile = "default";
    std::string webApp;
    const char* window = nullptr;
    std::vector<std::string> addresses;
    for (int i = 1; i < argc; ++i) {
        const char* argument = argv[i];
        if (!strcmp(argument, "--new-window") || !strcmp(argument, "--private-window")) {
            if (window)
                return kNotHandedOver;
            window = strcmp(argument, "--new-window") ? "new-private-window" : "new-window";
        } else if (!strncmp(argument, "--app=", 6))
            webApp = argument + 6;
        else if (!strncmp(argument, "--profile=", 10))
            profile = argument + 10;
        else if (g_str_has_prefix(argument, "http://") || g_str_has_prefix(argument, "https://") || g_str_has_prefix(argument, "file:///"))
            addresses.push_back(argument);
        else if (argument[0] == '/') {
            g_autofree char* path = g_canonicalize_filename(argument, nullptr);
            g_autofree char* uri = g_filename_to_uri(path, nullptr, nullptr);
            if (!uri)
                return kNotHandedOver;
            addresses.push_back(uri);
        } else
            return kNotHandedOver;
    }
    // Copied above; not needed any more (TakeCommandLine, common/Browser.h).
    for (int i = 1; i < argc; ++i)
        explicit_bzero(argv[i], strlen(argv[i]));
    if (!PlainProfileID(profile) || (window != nullptr) + !webApp.empty() + !addresses.empty() > 1)
        return kNotHandedOver;
    for (const auto& text : addresses)
        if (!g_utf8_validate(text.c_str(), -1, nullptr))
            return kNotHandedOver;
    if (!g_utf8_validate(webApp.c_str(), -1, nullptr))
        return kNotHandedOver;

    g_autoptr(GError) error = nullptr;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (!bus)
        return kNotHandedOver;

    // ApplicationIDFor's names (common/Browser.cpp) and their GApplication paths.
    std::string name = "works.airos.Summit";
    std::string path = "/works/airos/Summit";
    if (profile != "default") {
        name += ".Profile_" + profile;
        path += "/Profile_" + profile;
    }

    const char* method = "Activate";
    GVariant* arguments = nullptr;
    if (!addresses.empty()) {
        method = "Open";
        GVariantBuilder uris;
        g_variant_builder_init(&uris, G_VARIANT_TYPE_STRING_ARRAY);
        for (const auto& address : addresses)
            g_variant_builder_add(&uris, "s", address.c_str());
        arguments = g_variant_new("(as@a{sv})", &uris, PlatformData());
    } else if (window || !webApp.empty()) {
        method = "ActivateAction";
        GVariantBuilder parameters;
        g_variant_builder_init(&parameters, G_VARIANT_TYPE("av"));
        if (!webApp.empty())
            g_variant_builder_add(&parameters, "v", g_variant_new_string(webApp.c_str()));
        arguments = g_variant_new("(sav@a{sv})", window ? window : "open-app", &parameters, PlatformData());
    } else
        arguments = g_variant_new("(@a{sv})", PlatformData());
    g_autoptr(GVariant) message = g_variant_ref_sink(arguments);

    // Never started by D-Bus here: the launcher does that.
    const std::string owner = OwnerOf(bus, name);
    if (owner.empty())
        return kNotHandedOver;
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, owner.c_str(), path.c_str(), "org.freedesktop.Application", method,
        message, nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, nullptr, &error);
    if (reply)
        return 0;
    // One that was quitting has left without an answer (#1317); the bus gives
    // the same error for that as for one that takes too long. The interface
    // starts then, or hands it to a Summit that was started meanwhile.
    if (OwnerOf(bus, name) != owner)
        return kNotHandedOver;
    // A Summit too busy to answer has the message all the same: starting
    // the interface would send it a second time.
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) || g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NO_REPLY)) {
        fprintf(stderr, "Summit is running but does not answer.\n");
        return 0;
    }
    return kNotHandedOver;
}
