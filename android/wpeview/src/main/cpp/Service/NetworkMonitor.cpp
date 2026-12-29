// Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
#include "NetworkMonitor.h"

#include <atomic>
#include <gio/gio.h>

// Android apps cannot read the routing table. Supply GIO's default monitor
// in the network service only, before WebKit connects its first listener.
namespace {
struct AndroidMonitor {
    GObject parent;
};
using AndroidMonitorClass = GObjectClass;

enum Property { Available = 1, Metered, Connectivity };
std::atomic<bool> online { true };

void initableInit(GInitableIface* iface)
{
    iface->init = [](GInitable*, GCancellable*, GError**) -> gboolean { return TRUE; };
}

void monitorInit(GNetworkMonitorInterface* iface)
{
    // Like GIO's fallback monitor, a default route is only an indication.
    // Localhost remains reachable without one (including adb reverse).
    iface->can_reach = [](GNetworkMonitor*, GSocketConnectable* address, GCancellable* cancel, GError** error) -> gboolean {
        if (g_cancellable_set_error_if_cancelled(cancel, error))
            return FALSE;
        if (online.load() || G_IS_UNIX_SOCKET_ADDRESS(address))
            return TRUE;
        if (G_IS_INET_SOCKET_ADDRESS(address)
            && g_inet_address_get_is_loopback(g_inet_socket_address_get_address(G_INET_SOCKET_ADDRESS(address))))
            return TRUE;
        if (G_IS_NETWORK_ADDRESS(address)) {
            const char* host = g_network_address_get_hostname(G_NETWORK_ADDRESS(address));
            g_autoptr(GInetAddress) ip = g_inet_address_new_from_string(host);
            if (!g_ascii_strcasecmp(host, "localhost") || (ip && g_inet_address_get_is_loopback(ip)))
                return TRUE;
        }
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NETWORK_UNREACHABLE, "No default network");
        return FALSE;
    };
}

G_DEFINE_TYPE_WITH_CODE(AndroidMonitor, android_monitor, G_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE(G_TYPE_INITABLE, initableInit)
    G_IMPLEMENT_INTERFACE(G_TYPE_NETWORK_MONITOR, monitorInit))

void android_monitor_init(AndroidMonitor*) { }

void android_monitor_class_init(AndroidMonitorClass* klass)
{
    klass->get_property = [](GObject* object, guint id, GValue* value, GParamSpec* spec) {
        switch (id) {
        case Available:
            g_value_set_boolean(value, online.load());
            break;
        case Metered:
            g_value_set_boolean(value, FALSE);
            break;
        case Connectivity:
            g_value_set_enum(value, online.load() ? G_NETWORK_CONNECTIVITY_FULL : G_NETWORK_CONNECTIVITY_LOCAL);
            break;
        default:
            G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, spec);
        }
    };
    g_object_class_override_property(klass, Available, "network-available");
    g_object_class_override_property(klass, Metered, "network-metered");
    g_object_class_override_property(klass, Connectivity, "connectivity");
}
} // namespace

namespace NetworkMonitor {
void setAvailable(bool available)
{
    if (online.exchange(available) == available)
        return;
    // The Android callback runs on a different thread from WebKit. Read the
    // current state when dispatched so a handover never sends stale state.
    g_idle_add([](gpointer) -> gboolean {
        auto* monitor = g_network_monitor_get_default();
        if (G_TYPE_CHECK_INSTANCE_TYPE(monitor, android_monitor_get_type())) {
            g_object_notify(G_OBJECT(monitor), "network-available");
            g_object_notify(G_OBJECT(monitor), "connectivity");
            g_signal_emit_by_name(monitor, "network-changed", online.load());
        }
        return G_SOURCE_REMOVE;
    }, nullptr);
}

void install()
{
    g_io_extension_point_register(G_NETWORK_MONITOR_EXTENSION_POINT_NAME);
    g_io_extension_point_implement(G_NETWORK_MONITOR_EXTENSION_POINT_NAME, android_monitor_get_type(), "summit-android", 100);
}
} // namespace NetworkMonitor
