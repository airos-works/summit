// Summit for Linux: open tabs of other devices and Send to Device (#725,
// core/SyncTabs.h), shared by GNOME and KDE. Nothing here happens until Open
// tabs is on in What to sync.
#include "common/Browser.h"

#include "core/SyncTabs.h"

#include <algorithm>
#include <ctime>

namespace summit::desktop {
namespace {

bool Ordinary(const Window* window) { return window && !window->isPrivate() && !window->isTor() && !window->small() && window->webApp().empty(); }

} // namespace

std::vector<sync::SyncedTab> Browser::tabsForSync() const
{
    std::vector<sync::SyncedTab> tabs;
    for (const auto& window : fWindows) {
        if (!Ordinary(window.get()))
            continue;
        for (const auto& tab : window->tabs())
            // A container's own history stays here, and so do its open tabs.
            if (!tab->unrecorded() && tab->answered() && !tab->isTor() && !hasOwnHistory(tab->container()))
                tabs.push_back({ tab->url(), tab->title(), tab->lastUsed() });
    }
    return tabs;
}

bool Browser::syncsTabs() const
{
    if (!fSync)
        return false;
    const auto status = fSync->GetStatus();
    return status.connected && !status.locked && (status.categories & sync::Tabs);
}

bool Browser::syncLocked() const
{
    if (!fSync)
        return false;
    const auto status = fSync->GetStatus();
    return status.connected && status.locked;
}

std::vector<sync::DeviceTabs> Browser::deviceTabs() const
{
    return syncsTabs() ? fSync->Devices() : std::vector<sync::DeviceTabs>();
}

std::string Browser::deviceDetail(const sync::DeviceTabs& device) { return sync::DeviceDetail(device, std::time(nullptr)); }

std::string Browser::sendTab(const std::string& device, const std::string& url, const std::string& title)
{
    if (!fSync)
        return "Set up Summit Sync first.";
    std::string name;
    for (const auto& other : fSync->Devices())
        if (other.id == device)
            name = other.name;
    const auto wrong = fSync->SendTab(device, url, title);
    return wrong.empty() ? "Sending to " + name + "." : wrong;
}

void Browser::takeSentTabs()
{
    if (fProfile.sentTabs.empty() || openSentTabs(nullptr))
        return;
    // No window: Summit runs on for notifications. A click opens them, as
    // does the next window, also after a restart.
    bool fresh = false;
    for (const auto& sent : fProfile.sentTabs)
        fresh |= fAnnouncedSentTabs.insert(sent.id).second;
    if (!fresh)
        return;
    desktopNotification(sync::ArrivalText(fProfile.sentTabs), {}, "Open", [this] {
        if (fProfile.sentTabs.empty())
            return;
        Window* window = newNormalWindow();
        if (openSentTabs(window) && window->delegate())
            window->delegate()->presentWindow();
    });
}

bool Browser::openSentTabs(Window* target)
{
    if (!Ordinary(target))
        target = Ordinary(fFocused) ? fFocused : nullptr;
    for (auto it = fWindows.rbegin(); !target && it != fWindows.rend(); ++it)
        if (Ordinary(it->get()))
            target = it->get();
    // Without a profile that can be saved they would open every time.
    if (!target || fProfile.sentTabs.empty() || !fProfileWritable)
        return false;
    const auto tabs = fProfile.sentTabs;
    uint64_t first = 0;
    for (const auto& sent : tabs) {
        fProfile.SentTabOpened(sent.id);
        // Asked again here: what another device wrote is not trusted.
        if (!sync::CanSendTab(sent.url))
            continue;
        auto& tab = target->newTab(sent.url, false, nullptr, 0, 0, sent.title);
        if (!first)
            first = tab.id();
    }
    // The open tabs and that they no longer wait, in one save.
    saveSession();
    // Not when it shows already, as the only tab of a new window.
    if (first && target->delegate() && (tabs.size() > 1 || !target->selected() || target->selected()->id() != first))
        target->delegate()->actionNotice(sync::ArrivalText(tabs), { { tabs.size() > 1 ? "Show First Tab" : "Show Tab", [id = target->id(), first] {
            for (const auto& window : Browser::shared().windows())
                if (window->id() == id)
                    if (auto* tab = window->find(first))
                        window->select(*tab);
        } } });
    return true;
}

// org.freedesktop.Notifications, which GNOME Shell and Plasma serve.
void Browser::desktopNotification(const std::string& title, const std::string& body, const char* label, std::function<void()> clicked)
{
    static GDBusConnection* bus = nullptr;
    static std::map<guint32, std::function<void()>> shown;
    if (!bus) {
        bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
        if (!bus)
            return;
        g_dbus_connection_signal_subscribe(bus, nullptr, "org.freedesktop.Notifications", "ActionInvoked", "/org/freedesktop/Notifications",
            nullptr, G_DBUS_SIGNAL_FLAGS_NONE, [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, gpointer) {
                guint32 id = 0;
                const char* action = nullptr;
                g_variant_get(parameters, "(u&s)", &id, &action);
                if (auto found = shown.extract(id); found && !Browser::shared().fQuitting)
                    found.mapped()();
            }, nullptr, nullptr);
    }
    g_autofree char* escaped = g_markup_escape_text(body.c_str(), -1);
    GVariantBuilder actions;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&actions, "s", "default");
    g_variant_builder_add(&actions, "s", label);
    GVariantBuilder hints;
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("works.airos.Summit"));
    g_dbus_connection_call(bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
        g_variant_new("(susssasa{sv}i)", "Summit", 0u, "works.airos.Summit", title.c_str(), escaped, &actions, &hints, -1), G_VARIANT_TYPE("(u)"),
        G_DBUS_CALL_FLAGS_NONE, -1, nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::function<void()>> clicked(static_cast<std::function<void()>*>(data));
            g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
            guint32 id = 0;
            if (reply)
                g_variant_get(reply, "(u)", &id);
            if (id)
                shown[id] = std::move(*clicked);
            while (shown.size() > 20)
                shown.erase(shown.begin());
        }, new std::function<void()>(std::move(clicked)));
}

} // namespace summit::desktop
