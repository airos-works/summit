#pragma once
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"

#include <optional>
#include <string>

namespace summit::android {

// The proxy that a session is given: value is an extension's proxy.settings or
// the system's proxy in that form, or empty for Settings'. Null for one that
// cannot be followed.
std::optional<summit::network::ProxySettings> SessionProxy(const std::string& value, bool privateTab = false);

// Before any request: from here on Summit's own requests go the way of the
// ordinary tabs' session. Nothing is sent before that way is known.
void OpenAppNetwork();

// The way of the ordinary tabs' session.
summit::network::RequestWay OrdinaryWay();

// While it lives, this thread's requests are for a private tab and go the way
// of the private tabs' session instead.
class PrivateRequests {
public:
    explicit PrivateRequests(bool on);
    ~PrivateRequests();
    PrivateRequests(const PrivateRequests&) = delete;
    PrivateRequests& operator=(const PrivateRequests&) = delete;

private:
    bool fBefore;
};

} // namespace summit::android
