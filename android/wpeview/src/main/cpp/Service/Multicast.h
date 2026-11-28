/*
 * Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

// Android's Wi-Fi drivers drop multicast packets for apps that do not hold a WifiManager.MulticastLock, to save
// battery. The engine's mDNS responder (WebRTC host candidates, MDNSResponderSummit in the network process) needs
// them while it runs; it asks for the lock through the handler installed here, which calls
// NetworkProcessService.setMulticastWanted().
namespace Multicast {
// Gives the engine the handler, in the network process, before it starts.
void installHandler();
} // namespace Multicast
