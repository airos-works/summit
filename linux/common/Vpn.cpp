#include "Vpn.h"
#include "OtherPrograms.h"

#include "Browser.h"
#include "core/LogText.h"

#include <gio/gdesktopappinfo.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <thread>
#include <vector>

namespace summit::desktop {

namespace {

constexpr const char* kService = "org.freedesktop.NetworkManager";
constexpr const char* kPath = "/org/freedesktop/NetworkManager";
constexpr const char* kProtonDesktopFile = "proton.vpn.app.gtk.desktop";

std::string Lower(std::string text)
{
    for (auto& character : text)
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

// Proton's app names its connections "ProtonVPN …" (its kill switch's
// "pvpn-killswitch…" are no VPN).
bool IsProton(const std::string& id)
{
    const auto lower = Lower(id);
    return lower.find("proton") != std::string::npos && lower.rfind("pvpn-", 0) != 0;
}

bool IsKillSwitch(const std::string& id)
{
    return Lower(id).rfind("pvpn-", 0) == 0;
}

// The server in "ProtonVPN NL#42" (or the name itself).
std::string ServerOf(const std::string& id)
{
    const auto hash = id.find('#');
    if (hash == std::string::npos)
        return {};
    auto start = id.rfind(' ', hash);
    start = start == std::string::npos ? 0 : start + 1;
    auto end = id.find(' ', hash);
    return id.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

GVariant* Property(GDBusConnection* bus, const std::string& path, const char* interface, const char* name)
{
    GVariant* reply = g_dbus_connection_call_sync(bus, kService, path.c_str(), "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", interface, name), G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, nullptr);
    if (!reply)
        return nullptr;
    GVariant* value = nullptr;
    g_variant_get(reply, "(v)", &value);
    g_variant_unref(reply);
    return value;
}

std::string StringProperty(GDBusConnection* bus, const std::string& path, const char* interface, const char* name)
{
    GVariant* value = Property(bus, path, interface, name);
    std::string text;
    if (value && (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) || g_variant_is_of_type(value, G_VARIANT_TYPE_OBJECT_PATH)))
        text = g_variant_get_string(value, nullptr);
    if (value)
        g_variant_unref(value);
    return text;
}

std::vector<std::string> Paths(GVariant* value)
{
    std::vector<std::string> paths;
    if (value && g_variant_is_of_type(value, G_VARIANT_TYPE_OBJECT_PATH_ARRAY)) {
        gsize count = 0;
        const char** items = g_variant_get_objv(value, &count);
        for (gsize i = 0; i < count; ++i)
            paths.emplace_back(items[i]);
        g_free(items);
    }
    return paths;
}

// The state, asked with blocking calls (a thread of its own).
VpnState Ask(GBusType type)
{
    VpnState state;
    {
        g_autofree char* program = g_find_program_in_path("protonvpn-app");
        GDesktopAppInfo* info = g_desktop_app_info_new(kProtonDesktopFile);
        state.installed = program || info;
        if (info)
            g_object_unref(info);
    }
    GDBusConnection* bus = g_bus_get_sync(type, nullptr, nullptr);
    if (!bus)
        return state;
    GVariant* active = Property(bus, kPath, "org.freedesktop.NetworkManager", "ActiveConnections");
    if (!active) {
        g_object_unref(bus);
        return state;
    }
    state.available = true;
    // Proton's first, then any other VPN; an activated one before one that
    // comes or goes.
    int best = -1;
    for (const auto& path : Paths(active)) {
        const char* interface = "org.freedesktop.NetworkManager.Connection.Active";
        const std::string id = StringProperty(bus, path, interface, "Id");
        const std::string type = StringProperty(bus, path, interface, "Type");
        GVariant* vpn = Property(bus, path, interface, "Vpn");
        const bool isVpn = (vpn && g_variant_get_boolean(vpn)) || type == "wireguard";
        if (vpn)
            g_variant_unref(vpn);
        if (!isVpn || IsKillSwitch(id))
            continue;
        guint32 connectionState = 0;
        if (GVariant* value = Property(bus, path, interface, "State")) {
            connectionState = g_variant_get_uint32(value);
            g_variant_unref(value);
        }
        // 1 activating, 2 activated, 3 deactivating.
        if (connectionState < 1 || connectionState > 3)
            continue;
        const int rank = (IsProton(id) ? 4 : 0) + (connectionState == 2 ? 2 : 1);
        if (rank <= best)
            continue;
        best = rank;
        state.connection = connectionState == 2 ? VpnState::Connected : connectionState == 1 ? VpnState::Connecting : VpnState::Disconnecting;
        state.proton = IsProton(id);
        state.name = id;
        state.server = ServerOf(id);
        state.active = path;
        state.address.clear();
        const std::string ip4 = StringProperty(bus, path, interface, "Ip4Config");
        if (!ip4.empty() && ip4 != "/") {
            if (GVariant* data = Property(bus, ip4, "org.freedesktop.NetworkManager.IP4Config", "AddressData")) {
                if (g_variant_n_children(data)) {
                    GVariant* first = g_variant_get_child_value(data, 0);
                    const char* address = nullptr;
                    if (g_variant_lookup(first, "address", "&s", &address) && address)
                        state.address = address;
                    g_variant_unref(first);
                }
                g_variant_unref(data);
            }
        }
    }
    g_variant_unref(active);
    // A saved Proton connection to activate (the last one listed).
    GVariant* list = g_dbus_connection_call_sync(bus, kService, "/org/freedesktop/NetworkManager/Settings",
        "org.freedesktop.NetworkManager.Settings", "ListConnections", nullptr, G_VARIANT_TYPE("(ao)"), G_DBUS_CALL_FLAGS_NONE, 3000,
        nullptr, nullptr);
    if (list) {
        GVariant* paths = g_variant_get_child_value(list, 0);
        for (const auto& path : Paths(paths)) {
            GVariant* settings = g_dbus_connection_call_sync(bus, kService, path.c_str(), "org.freedesktop.NetworkManager.Settings.Connection",
                "GetSettings", nullptr, G_VARIANT_TYPE("(a{sa{sv}})"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, nullptr);
            if (!settings)
                continue;
            GVariant* all = g_variant_get_child_value(settings, 0);
            GVariant* connection = g_variant_lookup_value(all, "connection", G_VARIANT_TYPE_VARDICT);
            const char* id = nullptr;
            const char* type = nullptr;
            if (connection && g_variant_lookup(connection, "id", "&s", &id) && g_variant_lookup(connection, "type", "&s", &type) && id && type
                && (!g_strcmp0(type, "vpn") || !g_strcmp0(type, "wireguard")) && IsProton(id))
                state.saved = path;
            if (connection)
                g_variant_unref(connection);
            g_variant_unref(all);
            g_variant_unref(settings);
        }
        g_variant_unref(paths);
        g_variant_unref(list);
    }
    g_object_unref(bus);
    return state;
}

} // namespace

std::string VpnSummary(const VpnState& state)
{
    if (!state.available)
        return state.installed ? "Proton VPN: NetworkManager is not running" : "Proton VPN is not installed";
    std::string where = state.server.empty() ? state.name : state.server;
    if (!state.proton && !where.empty())
        where += " (not Proton VPN)";
    switch (state.connection) {
    case VpnState::Connected:
        return where.empty() ? "Connected" : "Connected to " + where;
    case VpnState::Connecting:
        return where.empty() ? "Connecting…" : "Connecting to " + where + "…";
    case VpnState::Disconnecting:
        return "Disconnecting…";
    case VpnState::Disconnected:
        break;
    }
    return state.installed ? "Not connected" : "Proton VPN is not installed";
}

void Vpn::checkProxyTimeZone(std::function<void(std::string)> done)
{
    auto proxy = fBrowser.profile().network.proxy;
    // GIO uses a bare HTTP proxy for http only. Check through the
    // configured HTTPS proxy or SOCKS fallback, never directly.
    if (!fBrowser.networkPaused().empty() || fBrowser.extensions().controlsProxy(false)
        || !proxy.Manual() || (proxy.https.empty() && proxy.socks.empty())) {
        done({});
        return;
    }
    std::thread([this, alive = fAlive, proxy, done = std::move(done)] {
        auto route = proxy;
        route.http.clear();
        if (!route.https.empty())
            route.socks.clear();
        auto zone = summit::network::CheckProxyTimeZone(route);
        auto deliver = [this, alive, proxy, done, zone] {
            if (!*alive)
                return;
            bool current = fBrowser.profile().network.proxy == proxy && fBrowser.networkPaused().empty()
                && !fBrowser.extensions().controlsProxy(false);
            done(current ? zone : std::string());
        };
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<decltype(deliver)> reply(static_cast<decltype(deliver)*>(data));
            (*reply)();
        }, new decltype(deliver)(std::move(deliver)));
    }).detach();
}

Vpn::Vpn(Browser& browser)
    : fBrowser(browser)
{
}

Vpn::~Vpn()
{
    *fAlive = false;
    setWatching(false);
}

GBusType Vpn::busType() const
{
    const char* session = std::getenv("SUMMIT_VPN_SESSION_BUS");
    return session && *session == '1' ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM;
}

void Vpn::setWatching(bool watching)
{
    if (watching == fWatching)
        return;
    fWatching = watching;
    if (!watching) {
        if (fSubscription && fBus)
            g_dbus_connection_signal_unsubscribe(fBus, fSubscription);
        fSubscription = 0;
        g_clear_object(&fBus);
        if (fSoon)
            g_source_remove(fSoon);
        if (fPoll)
            g_source_remove(fPoll);
        fSoon = fPoll = 0;
        return;
    }
    fFirst = true;
    fBus = g_bus_get_sync(busType(), nullptr, nullptr);
    // Every change NetworkManager announces (connections come and go, their
    // states, addresses): asked again a moment later, once.
    if (fBus)
        fSubscription = g_dbus_connection_signal_subscribe(fBus, kService, nullptr, nullptr, nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant*, gpointer data) {
                static_cast<Vpn*>(data)->refreshSoon();
            }, this, nullptr);
    // And now and then: Proton's app installed or removed, NetworkManager
    // started.
    fPoll = g_timeout_add_seconds(30, [](gpointer data) -> gboolean {
        static_cast<Vpn*>(data)->refresh();
        return G_SOURCE_CONTINUE;
    }, this);
    refresh();
}

void Vpn::refreshSoon()
{
    if (fSoon)
        return;
    fSoon = g_timeout_add(250, [](gpointer data) -> gboolean {
        auto* self = static_cast<Vpn*>(data);
        self->fSoon = 0;
        self->refresh();
        return G_SOURCE_REMOVE;
    }, this);
}

void Vpn::refresh()
{
    if (fRefreshing) {
        fAgain = true;
        return;
    }
    fRefreshing = true;
    std::thread([this, alive = fAlive, type = busType()] {
        auto* state = new VpnState(Ask(type));
        struct Answer {
            Vpn* self;
            std::shared_ptr<bool> alive;
            VpnState* state;
        };
        g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
            std::unique_ptr<Answer> answer(static_cast<Answer*>(data));
            std::unique_ptr<VpnState> state(answer->state);
            if (*answer->alive)
                answer->self->answered(std::move(*state));
            return G_SOURCE_REMOVE;
        }, new Answer { this, alive, state }, nullptr);
    }).detach();
}

void Vpn::answered(VpnState&& state)
{
    fRefreshing = false;
    if (fAgain) {
        fAgain = false;
        refresh();
    }
    if (!fWatching)
        return;
    const bool first = fFirst;
    fFirst = false;
    if (state == fState && !first)
        return;
    VpnState before = std::move(fState);
    fState = std::move(state);
    // Pages' traffic now leaves elsewhere: the VPN came up, went down or
    // moved to another server.
    const bool exitChanged = !first
        && (before.up() != fState.up() || (fState.up() && (before.name != fState.name || before.address != fState.address)));
    fBrowser.vpnChanged(exitChanged);
}

void Vpn::connect()
{
    if (fState.saved.empty() || !fBus) {
        showApp();
        return;
    }
    g_dbus_connection_call(fBus, kService, kPath, "org.freedesktop.NetworkManager", "ActivateConnection",
        g_variant_new("(ooo)", fState.saved.c_str(), "/", "/"), G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 30000, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            GError* error = nullptr;
            GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            auto alive = std::unique_ptr<std::shared_ptr<bool>>(static_cast<std::shared_ptr<bool>*>(data));
            if (reply)
                g_variant_unref(reply);
            if (error) {
                // NetworkManager may refuse (polkit) or the connection may
                // need Proton's app: it opens.
                g_message("Summit: VPN connect: %s", log::Private(error->message));
                g_error_free(error);
                if (**alive)
                    Browser::shared().vpn().showApp();
            }
        }, new std::shared_ptr<bool>(fAlive));
}

void Vpn::disconnect()
{
    if (fState.active.empty() || !fBus)
        return;
    g_dbus_connection_call(fBus, kService, kPath, "org.freedesktop.NetworkManager", "DeactivateConnection",
        g_variant_new("(o)", fState.active.c_str()), nullptr, G_DBUS_CALL_FLAGS_NONE, 30000, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer) {
            GError* error = nullptr;
            GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            if (reply)
                g_variant_unref(reply);
            if (error) {
                g_message("Summit: VPN disconnect: %s", log::Private(error->message));
                g_error_free(error);
            }
        }, nullptr);
}

void Vpn::showApp()
{
    if (GDesktopAppInfo* info = g_desktop_app_info_new(kProtonDesktopFile)) {
        GError* error = nullptr;
        g_autoptr(GAppLaunchContext) context = LaunchContext();
        if (!g_app_info_launch(G_APP_INFO(info), nullptr, context, &error)) {
            g_message("Summit: cannot start Proton VPN: %s", error ? log::Private(error->message) : "");
            g_clear_error(&error);
        }
        g_object_unref(info);
        return;
    }
    if (g_autofree char* program = g_find_program_in_path("protonvpn-app")) {
        const char* argv[] = { program, nullptr };
        GError* error = nullptr;
        g_auto(GStrv) environment = SystemEnvironment();
        if (!g_spawn_async(nullptr, const_cast<char**>(argv), environment, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, &error)) {
            g_message("Summit: cannot start Proton VPN: %s", error ? log::Private(error->message) : "");
            g_clear_error(&error);
        }
        return;
    }
    // Not installed: Proton's download page.
    Window* window = fBrowser.focusedWindow();
    if (!window && !fBrowser.windows().empty())
        window = fBrowser.windows().front().get();
    if (window)
        window->newTab(kDownloadPage);
}

} // namespace summit::desktop
