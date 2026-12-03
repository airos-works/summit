#pragma once
// The network settings of Summit's own requests (#329, #338): the profile's
// proxy and secure DNS, given to every libcurl handle the application makes
// (summit::network::ApplyToCurl). The engine's requests get the same settings
// per session (BWebKitContext::SetNetworkSettings).
#include "core/NetworkSettings.h"
#include <string>
#include <vector>

namespace summit {
// Sets the settings that the next requests use and installs the hook. Any thread.
void SetAppNetwork(const network::NetworkChoices&, const std::vector<std::string>& systemNameServers);
// The system's name servers (resolv.conf), for automatic secure DNS.
std::vector<std::string> SystemNameServers();
}
