/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once
#include <string>

struct ssl_ctx_st;

namespace Summit {
void enableWindowsRootUpdates(ssl_ctx_st*);
// The same with what is installed by now: Windows makes no request of its own,
// which would hold up the thread and go past the proxy.
void enableInstalledWindowsRoots(ssl_ctx_st*);
// The installed authorities that may vouch for a server, as PEM: those that
// curl takes for pages (CURLSSLOPT_NATIVE_CA). Empty when they can't be read.
std::string trustedRootsPEM();
}
