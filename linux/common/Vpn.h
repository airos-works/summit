// Summit for Linux: the toolbar's VPN button and the network lock (#333,
// #419), as air/OS's (src/ui/Vpn.h). air/OS drives its own Proton VPN app;
// on Linux, Proton's app (and every other VPN) is a NetworkManager
// connection, so Summit watches NetworkManager's active VPN and WireGuard
// connections over D-Bus, deactivates them, activates a saved Proton
// connection, and opens Proton's app for the rest (signing in, choosing a
// server). SUMMIT_VPN_SESSION_BUS=1 asks a NetworkManager on the session bus
// instead (tests).
#pragma once

#include <gio/gio.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace summit::desktop {

class Browser;

struct VpnState {
    enum Connection { Disconnected, Connecting, Connected, Disconnecting };
    // NetworkManager answered (no NetworkManager: no VPN to show).
    bool available = false;
    // Proton's Linux app is installed (protonvpn-app, its desktop file).
    bool installed = false;
    Connection connection = Disconnected;
    // The active VPN is Proton's; its NetworkManager name ("ProtonVPN
    // NL#42") and server ("NL#42"), and the address it gives this machine.
    bool proton = false;
    std::string name, server, address;
    // NetworkManager's object of the active connection, and of a saved
    // Proton connection Connect activates.
    std::string active, saved;
    bool up() const { return connection == Connected; }
    // This computer has Proton VPN: its app, or a connection of Proton's in
    // NetworkManager. Without it the toolbar shows no VPN button.
    bool hasProton() const { return installed || proton || !saved.empty(); }
    bool busy() const { return connection == Connecting || connection == Disconnecting; }
    bool operator==(const VpnState&) const = default;
};

// One line for the menu and the tooltip: "Connected to NL#42 (Proton VPN)".
std::string VpnSummary(const VpnState&);

class Vpn {
public:
    explicit Vpn(Browser&);
    ~Vpn();

    // Watches NetworkManager while a window shows the button or the network
    // lock is on (Browser::vpnSettingsChanged).
    void setWatching(bool);
    const VpnState& state() const { return fState; }
    void checkProxyTimeZone(std::function<void(std::string)>);
    // Activates the saved Proton connection, else opens Proton's app.
    void connect();
    void disconnect();
    void showApp();
    // Proton's download page for Linux.
    static constexpr const char* kDownloadPage = "https://protonvpn.com/download-linux";
    // Proton's browser extension (#333 route 1, as on air/OS).
    static constexpr const char* kExtensionPage = "https://chromewebstore.google.com/detail/proton-vpn-fast-secure/jplgfhpmjnbigmhklmmbgecoobifkmpa";

private:
    void refreshSoon();
    void refresh();
    void answered(VpnState&&);
    GBusType busType() const;

    Browser& fBrowser;
    VpnState fState;
    bool fWatching = false, fRefreshing = false, fAgain = false, fFirst = true;
    GDBusConnection* fBus = nullptr;
    guint fSubscription = 0, fSoon = 0, fPoll = 0;
    std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
};

} // namespace summit::desktop
