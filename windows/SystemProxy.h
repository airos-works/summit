#pragma once

#include "core/NetworkSettings.h"

#include <functional>

// Which proxy the person's choice means on this Windows account: for Summit
// and for SummitUpdate, which are separate programs.

// A string of Windows' Internet Settings of this account, or "".
std::string InternetSetting(const wchar_t* name);

// Calls `changed` on a thread of Windows' pool after each change of these
// settings, whoever wrote them, until the program ends. Once for the program.
void WatchInternetSettings(std::function<void()> changed);

// The person's proxy, or Windows' when they follow that. A set-up script (PAC)
// cannot be followed yet (#879): mode "pac". One field stands for http and
// https, as in the engine: with only an HTTP proxy, https addresses go through
// it too (#875). The saved settings stay as they are.
summit::network::ProxySettings ProxyInForce(summit::network::ProxySettings chosen);
