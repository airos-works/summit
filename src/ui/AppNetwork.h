#pragma once
// The network settings of Summit's own requests (#329, #338): the profile's
// proxy and secure DNS, the way of every summit::network::OwnRequest. The engine's requests get the same settings
// per session (BWebKitContext::SetNetworkSettings).
#include "core/NetworkSettings.h"
#include "core/ProxyScript.h"
#include <Messenger.h>
#include <optional>
#include <string>
#include <vector>

namespace summit {
// A zero port with the option enabled means no transfer can leave yet.
void SetAppUpdateTor(bool enabled, uint16_t port = 0, bool connecting = false);

// Sets the settings that the next requests use, those of sync's helper too, and
// installs the hooks. Any thread. Before anything that makes requests starts.
// paused: the network lock's reason (#419); nothing leaves until it is empty.
void SetAppNetwork(const network::NetworkChoices&, const std::vector<std::string>& systemNameServers, const std::string& paused);
// Whether these settings have a proxy of Summit's: the user's or an
// extension's, also as a script. Any thread.
bool AppNetworkHasProxy();
// The proxy that a session (its BWebKitContext) was given, and the one it uses
// for an address, as network::ProxyFor() answers. Any thread.
void SetSessionProxy(const void* context, const network::ProxySettings&);
std::string SessionProxyFor(const void* context, const std::string& url);
// The name and password that the person typed for a proxy ("host:port") on a
// page: Summit's own requests and sync use them too. Any thread.
void SetProxyAccount(const std::string& server, const std::string& user, const std::string& password);
void ForgetProxyAccount(const std::string& server);
// The system's name servers (resolv.conf), for automatic secure DNS.
std::vector<std::string> SystemNameServers();

// The proxy script that a session (its context) uses, for its error page.
// Any thread.
struct SessionProxyScript {
    network::ProxyScriptFrom from = network::ProxyScriptFrom::Preferences;
    std::string name; // the extension's
    std::string script; // its address or text
    std::string address; // empty when it is given as text
};
void SetSessionProxyScript(const void* session, std::optional<SessionProxyScript>);
std::optional<SessionProxyScript> ProxyScriptOfSession(const void* session);
// Which network this is: the addresses, the routes' name servers and the
// wireless network's name. Another text is another network.
std::string NetworkIdentity();

// Captive portals (#343). The probe is Safari's (Summit's own requests say
// they are Safari's): a network that answers it with anything but its
// "Success" page (a redirect, a sign-in page) holds the connection until the
// user signs in. Asked only after a page failed to load, and not under a
// manual or PAC proxy (the portal is not on the way); SUMMIT_CAPTIVE_PORTAL=0
// turns it off.
inline constexpr const char* kCaptivePortalProbeURL = "http://captive.apple.com/hotspot-detect.html";
// Sent to the window that asked when a portal answers, once until the probe
// gets its "Success" page again.
inline constexpr uint32 kCaptivePortalFound = 'cpfd';
// Probes in a thread, at most every 20 seconds (always when force: the
// portal's tab finished a load and may have signed in).
void CheckForCaptivePortal(BMessenger target, bool force = false);
}
