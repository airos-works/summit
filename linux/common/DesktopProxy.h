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
    std::string http, https;
    std::string socks; // for everything that the two do not have; with GNOME's "same proxy" the HTTP one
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
// The desktop's whole setting. Unknown: Summit does not read this desktop's,
// and the system's library answers. Find: a script is looked for (WPAD).
struct DesktopProxySetting {
    enum class Kind { Unknown, None, Servers, Script, Find } kind = Kind::Unknown;
    DesktopProxy servers;
    std::string script; // an address or a path
};
DesktopProxySetting KdeProxySetting(const std::vector<std::string>& files,
    const std::function<std::string(const std::string&)>& environment);
// GNOME's servers as its settings have them, and what GNOME's own library
// makes of them.
struct GnomeServers {
    struct Server {
        std::string host;
        int port = 0;
    } http, https, socks;
    std::string account; // "name:password@" for the HTTP one
    bool same = true; // GNOME's "use-same-proxy"
    std::vector<std::string> ignore;
};
DesktopProxySetting GnomeProxySetting(const GnomeServers&);

// What the engine and Summit's own requests get for a setting: what GLib's
// library says by itself, no proxy, the servers, or nothing at all.
enum class DesktopProxyWay { Library, None, Servers, Closed };
// For a script it is ProxyScriptChoice's to say. scriptsCopy: the library
// answers with Summit's copy of a script, whatever the setting is by now.
// gnome: the setting is GNOME's, and libraryIsGnomes: GLib's library reads the
// same one here (a sandbox's asks the portal).
DesktopProxyWay WayFor(DesktopProxySetting::Kind, bool scriptsCopy, bool gnome, bool libraryIsGnomes);
// Where KDE has them for this person, the most important last. Empty in other desktops.
std::vector<std::string> KdeProxyFiles();

} // namespace summit::desktop
