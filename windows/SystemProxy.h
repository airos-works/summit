#pragma once

#include "core/RequestRoute.h"

#include <functional>

// Which proxy the person's choice means on this Windows account: for Summit
// and for SummitUpdate, which are separate programs.

// A string of Windows' Internet Settings of this account, or "".
std::string InternetSetting(const wchar_t* name);

// Calls `changed` on a thread of Windows' pool after each change of these
// settings, whoever wrote them, until the program ends. Once for the program.
void WatchInternetSettings(std::function<void()> changed);

// The person's proxy, or Windows' when they follow that. A set-up script (PAC)
// uses mode "pac", with "wpad:" for automatic discovery (#879). One field stands for http and
// https, as in the engine: with only an HTTP proxy, https addresses go through
// it too (#875). The saved settings stay as they are.
summit::network::ProxySettings ProxyInForce(summit::network::ProxySettings chosen);

// PlayReady opens connections outside the browser. Discovery may block and
// must run on a worker. A configured script is a proxy even if it can return DIRECT.
bool WindowsMediaMayConnect(const summit::network::ProxySettings&, bool environmentProxy, unsigned long discoveryError = 0);

// These can block on a setup script. Call them on the request's thread.
std::optional<summit::network::RequestRoute> WindowsRequestRoute(const summit::network::ProxySettings&, const std::string& url);
summit::sync::HelperNetwork WindowsSyncRoute(const summit::network::ProxySettings&, const summit::network::ResolvedDNS&, const std::vector<std::string>& hosts);
