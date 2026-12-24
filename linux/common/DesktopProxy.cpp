#include "DesktopProxy.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <sstream>

namespace summit::desktop {

static std::string Trimmed(std::string text)
{
    const auto space = [](unsigned char c) { return std::isspace(c) != 0; };
    text.erase(text.begin(), std::find_if_not(text.begin(), text.end(), space));
    text.erase(std::find_if_not(text.rbegin(), text.rend(), space).base(), text.end());
    return text;
}

static std::vector<std::string> Words(const std::string& text)
{
    std::vector<std::string> words(1);
    for (const char c : text) {
        if (c == ',' || c == ';' || std::isspace(static_cast<unsigned char>(c)))
            words.emplace_back();
        else
            words.back() += c;
    }
    std::erase(words, "");
    return words;
}

// "http://proxy.example 8080", as the settings write it, or with a colon.
// Nothing for what is no server.
static std::optional<std::string> Server(const std::string& value, const char* scheme)
{
    std::string rest = value, name = scheme;
    if (const auto end = value.find("://"); end != std::string::npos) {
        name = value.substr(0, end);
        rest = Trimmed(value.substr(end + 3));
    }
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name == "socks" || name == "socks5h")
        name = "socks5";
    if (name == "socks4")
        name = "socks4a";
    if (name != "http" && name != "https" && name != "socks5" && name != "socks4a")
        return std::nullopt;
    std::string port;
    if (const auto space = rest.find_first_of(" \t"); space != std::string::npos) {
        port = Trimmed(rest.substr(space));
        rest.erase(space);
    }
    while (!rest.empty() && rest.back() == '/')
        rest.pop_back();
    // A name and password in the address stay with it.
    const auto at = rest.rfind('@');
    const std::string user = at == std::string::npos ? std::string() : rest.substr(0, at + 1);
    std::string host = at == std::string::npos ? rest : rest.substr(at + 1);
    if (port.empty()) {
        const auto colon = host.rfind(':'), bracket = host.rfind(']');
        if (colon != std::string::npos && (bracket == std::string::npos ? host.find(':') == colon : bracket < colon)) {
            port = host.substr(colon + 1);
            host.erase(colon);
        }
    }
    if (port.empty())
        port = name == "http" ? "80" : name == "https" ? "443" : "1080";
    if (host.find(':') != std::string::npos && host.front() != '[')
        host = "[" + host + "]";
    if (host.empty() || host.find_first_of("/?# \t") != std::string::npos || port.size() > 5
        || !std::all_of(port.begin(), port.end(), [](unsigned char c) { return std::isdigit(c) != 0; }) || std::atoi(port.c_str()) < 1 || std::atoi(port.c_str()) > 65535)
        return std::nullopt;
    return name + "://" + user + host + ":" + port;
}

static std::map<std::string, std::string> KdeSettings(const std::vector<std::string>& files)
{
    std::map<std::string, std::string> settings;
    for (const auto& text : files) {
        std::istringstream lines(text);
        bool inside = false;
        for (std::string line; std::getline(lines, line);) {
            line = Trimmed(line);
            if (line.empty() || line.front() == '#')
                continue;
            if (line.front() == '[') {
                inside = line.starts_with("[Proxy Settings]");
                continue;
            }
            const auto equals = line.find('=');
            if (!inside || equals == std::string::npos)
                continue;
            // "httpProxy[$e]": how the value is written, no part of the name.
            settings[Trimmed(line.substr(0, std::min(line.find('['), equals)))] = Trimmed(line.substr(equals + 1));
        }
    }
    return settings;
}

DesktopProxySetting KdeProxySetting(const std::vector<std::string>& files, const std::function<std::string(const std::string&)>& environment)
{
    using Kind = DesktopProxySetting::Kind;
    DesktopProxySetting setting;
    auto settings = KdeSettings(files);
    const std::string type = settings["ProxyType"];
    if (type == "2") {
        setting.kind = Kind::Script;
        setting.script = settings["Proxy Config Script"];
        if (setting.script.empty())
            setting.script = "no address is given"; // no script, but not "no proxy" either
    } else if (type == "3")
        setting.kind = Kind::Find;
    else if (auto servers = KdeProxy(files, environment)) {
        setting.kind = Kind::Servers;
        setting.servers = std::move(*servers);
    } else {
        // Servers that are only for the listed sites are the library's.
        std::string reversed = settings["ReversedException"];
        std::transform(reversed.begin(), reversed.end(), reversed.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if ((type != "1" && type != "4") || (reversed != "true" && reversed != "1"))
            setting.kind = Kind::None;
    }
    return setting;
}

std::optional<DesktopProxy> KdeProxy(const std::vector<std::string>& files, const std::function<std::string(const std::string&)>& environment)
{
    auto settings = KdeSettings(files);
    const std::string type = settings["ProxyType"];
    if (type != "1" && type != "4") // servers, or the variables that name them
        return std::nullopt;
    const auto value = [&](const char* key) {
        const std::string text = settings[key];
        if (type == "1")
            return text;
        for (const auto& name : Words(text))
            if (auto set = Trimmed(environment(name)); !set.empty())
                return set;
        return std::string();
    };
    DesktopProxy proxy;
    const auto server = [&](const char* key, const char* scheme) {
        const std::string text = value(key);
        if (text.empty())
            return std::string();
        auto found = Server(text, scheme);
        if (!found)
            proxy.unusable = true;
        return found.value_or("");
    };
    proxy.http = server("httpProxy", "http");
    proxy.https = server("httpsProxy", "http");
    proxy.socks = server("socksProxy", "socks5");
    std::string reversed = settings["ReversedException"];
    std::transform(reversed.begin(), reversed.end(), reversed.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    proxy.ignore = Words(value("NoProxyFor"));
    // Only for the listed sites: libproxy knows that, and GLib has no words for it.
    if ((reversed == "true" || reversed == "1") && !proxy.ignore.empty()) {
        if (proxy.unusable || (!proxy.socks.empty() && (proxy.http.empty() || proxy.https.empty())))
            proxy.unusable = true;
        else
            return std::nullopt;
    }
    if (proxy.http.empty() && proxy.https.empty() && proxy.socks.empty() && !proxy.unusable)
        return std::nullopt;
    return proxy;
}

DesktopProxySetting GnomeProxySetting(const GnomeServers& servers)
{
    DesktopProxySetting setting;
    auto& proxy = setting.servers;
    const auto address = [&](const GnomeServers::Server& server, const std::string& start) {
        if (server.host.empty())
            return std::string();
        if (server.port <= 0 || server.port > 65535)
            proxy.unusable = true; // half filled in is not no proxy
        const bool number = server.host.find(':') != std::string::npos && server.host.front() != '[';
        return start + (number ? "[" + server.host + "]" : server.host) + ":" + std::to_string(server.port);
    };
    proxy.http = address(servers.http, "http://" + servers.account);
    proxy.https = address(servers.https, "http://");
    proxy.socks = address(servers.socks, "socks://");
    if (proxy.https.empty())
        proxy.https = proxy.http;
    if (proxy.socks.empty() && servers.same)
        proxy.socks = proxy.http;
    proxy.ignore = servers.ignore;
    setting.kind = proxy.http.empty() && proxy.https.empty() && proxy.socks.empty() ? DesktopProxySetting::Kind::None : DesktopProxySetting::Kind::Servers;
    return setting;
}

DesktopProxyWay WayFor(DesktopProxySetting::Kind kind, bool scriptsCopy, bool gnome, bool libraryIsGnomes)
{
    using Kind = DesktopProxySetting::Kind;
    // The network process has no session bus, so GNOME's setting goes over
    // from here, each time it is another one.
    const bool own = scriptsCopy || (gnome && libraryIsGnomes);
    switch (kind) {
    case Kind::Servers:
        return own || !gnome ? DesktopProxyWay::Servers : DesktopProxyWay::Library;
    case Kind::None:
        return own ? DesktopProxyWay::None : DesktopProxyWay::Library;
    default:
        return scriptsCopy ? DesktopProxyWay::Closed : DesktopProxyWay::Library;
    }
}

std::vector<std::string> KdeProxyFiles()
{
    const auto variable = [](const char* name) {
        const char* value = std::getenv(name);
        return std::string(value ? value : "");
    };
    if (variable("XDG_CURRENT_DESKTOP").find("KDE") == std::string::npos && variable("KDE_FULL_SESSION").empty())
        return {};
    std::string folders = variable("XDG_CONFIG_DIRS"), own = variable("XDG_CONFIG_HOME");
    if (folders.empty())
        folders = "/etc/xdg";
    std::vector<std::string> files;
    std::istringstream list(folders);
    for (std::string folder; std::getline(list, folder, ':');)
        if (!folder.empty())
            files.insert(files.begin(), folder + "/kioslaverc");
    files.push_back((own.empty() ? variable("HOME") + "/.config" : own) + "/kioslaverc");
    return files;
}

} // namespace summit::desktop
