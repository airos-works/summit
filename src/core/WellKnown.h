#pragma once
// A site's list of related origins (/.well-known/webauthn, WebAuthn Level 3,
// 5.11), which the engine asks the application for when a page wants a passkey
// of another site.
#include "OwnRequest.h"

#include <cstdint>
#include <string>
#include <vector>

namespace summit::network {

struct WellKnown {
    long status = 0;
    std::string mimeType;
    std::string error; // in words; empty when there was an answer
    std::vector<uint8_t> body;
};

// By the way of the page's own session, and not at all when it fails. Not in
// the local network, unless the page is there itself. No cookies, credentials
// or referrer; https only, 64 KiB and 10 seconds in all. Blocks.
WellKnown FetchWellKnown(const std::string& page, const std::string& url, const std::string& userAgent, RequestWay);

} // namespace summit::network
