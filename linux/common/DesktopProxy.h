#pragma once
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace summit::desktop {

// The proxy that KDE's settings name, read from its own files (kioslaverc):
// libproxy, which GLib asks there, uses a SOCKS proxy for neither http nor
// https and says that there is none.
struct DesktopProxy {
    // Addresses for GLib ("socks5://127.0.0.1:1080"), or empty.
    std::string http, https, socks;
    std::vector<std::string> ignore; // the exceptions
    // A proxy is set and cannot be followed: nothing may go out without it.
    bool unusable = false;
    bool operator==(const DesktopProxy&) const = default;
};
// The files' texts, the most important last; environment is asked for the
// variables that they name. Nothing when the settings name no servers (no
// proxy, a script): the system answers then.
std::optional<DesktopProxy> KdeProxy(const std::vector<std::string>& files,
    const std::function<std::string(const std::string&)>& environment);
// Where KDE has them for this person, the most important last. Empty in other desktops.
std::vector<std::string> KdeProxyFiles();

} // namespace summit::desktop
