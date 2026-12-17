#pragma once
// The toolbar's VPN button (#333): it shows and drives the system's Proton VPN
// app (airos-works/proton-vpn-airos-app, part of air/OS) through the messages
// the app's Deskbar tray icon uses, and where the app is missing it offers the
// app's package (air/OS) or Proton's browser extension.
#if SUMMIT_MODERN_WEBKIT
#include <Button.h>
#include <Looper.h>
#include <Messenger.h>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

class BMessageRunner;

namespace summit {

struct VpnState {
    enum Connection : int32 { Disconnected = 0, Connecting = 1, Connected = 2, Disconnecting = 3, Error = 4 };
    // The Proton VPN app is installed, running, signed in.
    bool installed = false;
    bool running = false;
    bool loggedIn = false;
    // Known once the running app has answered.
    bool answered = false;
    Connection connection = Disconnected;
    bool reconnecting = false;
    // With a server: its name (NL#42), exit country (ISO code), city; the
    // address the VPN gives this machine once the app's agent says it.
    std::string server, exitCountry, city, address;
    // The plan may choose a country (free plans get the fastest server), and
    // the countries it may connect to: code, name.
    bool countryChoice = false;
    std::vector<std::pair<std::string, std::string>> countries;
    bool Up() const { return connection == Connected; }
    bool Busy() const { return connection == Connecting || connection == Disconnecting; }
};

// The country's name, from the app's list, else its code.
std::string VpnCountryName(const VpnState&, const std::string& code);
// One line for the menu and tooltip: "Connected to Netherlands (NL#42)".
std::string VpnSummary(const VpnState&);

// Watches the app for the whole application: while a window listens it asks
// the app for its state every few seconds (every half second while it
// connects or disconnects) and tells the listeners when it changed
// (kVpnChanged, with "exit_changed" true when the connection came up, went
// down or moved to another server: pages' traffic now leaves elsewhere).
class VpnService final : public BLooper {
public:
    static VpnService& Default();
    static constexpr const char* kAppSignature = "application/x-vnd.ProtonVPN";
    static constexpr uint32 kVpnChanged = 'vpnc';

    void AddListener(const BMessenger&);
    void RemoveListener(const BMessenger&);
    VpnState State() const;
    // Asks now (with the country list when countries).
    void Refresh(bool countries = false);
    // code: "" for the fastest server, else a country code. Starts the app
    // when it is not running.
    void Connect(const std::string& code);
    void Disconnect();
    void ShowApp();

    void MessageReceived(BMessage*) override;

private:
    VpnService();
    void Poll(bool countries);
    void Answered(const BMessage&);
    void SetState(VpnState&&);
    void Schedule();
    void Send(uint32 what, const char* code = nullptr);

    mutable std::mutex fLock;
    VpnState fState;
    std::vector<BMessenger> fListeners;
    std::unique_ptr<BMessageRunner> fPoll;
    bool fWatchingRoster = false;
    bigtime_t fPollInterval = 0;
    bigtime_t fCountriesAt = 0;
};

// The button: "VPN" in a pill, grey while off, amber while it connects, green
// with the exit country while connected. A click sends kVpnMenu to the window
// ("where", "button" as ToolButton's menus).
class VpnButton final : public BButton {
public:
    VpnButton();
    void SetState(const VpnState&);
    void Draw(BRect update) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    void MouseDown(BPoint where) override;
    BSize MinSize() override;
    BSize MaxSize() override;
    BSize PreferredSize() override;
    static constexpr uint32 kVpnMenu = 'vpnm';
private:
    std::string fText = "VPN";
    std::string fTip;
    VpnState::Connection fConnection = VpnState::Disconnected;
    bool fHover = false;
};

// The menu's commands, to the window: kVpnCommand with "action" (connect,
// disconnect, show, install, extension, hide) and "code" for connect.
constexpr uint32 kVpnCommand = 'vpna';

} // namespace summit
#endif
