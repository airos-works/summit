#include "DesktopScript.h"

#include "DesktopProxy.h"
#include "core/OwnRequest.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>
#include <unistd.h>
#include <thread>
#include <vector>

namespace summit::desktop {

using summit::network::ProxyScriptFault;

static constexpr const char* kFind = "http://wpad/wpad.dat"; // as libproxy, which knows no DHCP answer either

static std::vector<std::pair<std::string, std::optional<std::string>>>& Changed()
{
    static std::vector<std::pair<std::string, std::optional<std::string>>> changed;
    return changed;
}

static void SetVariable(const char* name, const std::string& value)
{
    const char* before = g_getenv(name);
    Changed().emplace_back(name, before ? std::optional<std::string>(before) : std::nullopt);
    if (value.empty())
        g_unsetenv(name);
    else
        g_setenv(name, value.c_str(), TRUE);
}

std::string OwnVariable(const char* name)
{
    for (const auto& [changed, before] : Changed())
        if (changed == name)
            return before.value_or("");
    const char* value = g_getenv(name);
    return value ? value : "";
}

gchar** SystemEnvironment()
{
    gchar** all = g_get_environ();
    for (const auto& [name, before] : Changed())
        all = before ? g_environ_setenv(all, name.c_str(), before->c_str(), TRUE) : g_environ_unsetenv(all, name.c_str());
    return all;
}

void RestoreEnvironment(GAppLaunchContext* context)
{
    for (const auto& [name, before] : Changed()) {
        if (before)
            g_app_launch_context_setenv(context, name.c_str(), before->c_str());
        else
            g_app_launch_context_unsetenv(context, name.c_str());
    }
}

// Where the computer is connected: its default routes. The system's signal
// also comes for a container or an address that is renewed.
static std::string NetworkPlace()
{
    std::string place, line;
    std::ifstream four("/proc/net/route");
    for (std::getline(four, line); std::getline(four, line);) {
        std::istringstream words(line);
        std::string interface, destination, gateway;
        if (words >> interface >> destination >> gateway && destination == "00000000")
            place += interface + " " + gateway + "\n";
    }
    std::ifstream six("/proc/net/ipv6_route");
    while (std::getline(six, line)) {
        std::istringstream words(line);
        std::string destination, length, source, sourceLength, gateway, word, interface;
        words >> destination >> length >> source >> sourceLength >> gateway;
        while (words >> word)
            interface = word;
        if (length == "00" && interface != "lo")
            place += interface + " " + gateway + "\n";
    }
    return place;
}

// GNOME's setting, or null in other desktops.
static GSettings* GnomeProxy()
{
    static GSettings* settings = []() -> GSettings* {
        auto* source = g_settings_schema_source_get_default();
        auto* schema = source && OwnVariable("XDG_CURRENT_DESKTOP").find("GNOME") != std::string::npos
            ? g_settings_schema_source_lookup(source, "org.gnome.system.proxy", TRUE) : nullptr;
        if (!schema)
            return nullptr;
        g_settings_schema_unref(schema);
        return g_settings_new("org.gnome.system.proxy");
    }();
    return settings;
}

// Whether GLib's library here is the one that reads that setting.
static bool LibraryReadsGnome()
{
    static const bool reads = [] {
        if (!GnomeProxy())
            return false;
        g_network_monitor_get_default(); // first, as in prepare()
        return !g_strcmp0(G_OBJECT_TYPE_NAME(g_proxy_resolver_get_default()), "GProxyResolverGnome");
    }();
    return reads;
}

static std::string GnomeText(GSettings* settings, const char* key)
{
    g_autofree char* text = g_settings_get_string(settings, key);
    return text;
}

static DesktopProxySetting GnomeProxySetting(GSettings* settings)
{
    using Kind = DesktopProxySetting::Kind;
    DesktopProxySetting setting;
    const auto mode = GnomeText(settings, "mode");
    if (mode == "auto") {
        setting.script = GnomeText(settings, "autoconfig-url");
        setting.kind = setting.script.empty() ? Kind::Find : Kind::Script;
        return setting;
    }
    if (mode != "manual") {
        setting.kind = Kind::None;
        return setting;
    }
    GnomeServers servers;
    const auto read = [&](const char* name, GnomeServers::Server& server) {
        g_autoptr(GSettings) child = g_settings_get_child(settings, name);
        server = { GnomeText(child, "host"), g_settings_get_int(child, "port") };
        if (g_strcmp0(name, "http") || !g_settings_get_boolean(child, "use-authentication"))
            return;
        g_autofree char* user = g_uri_escape_string(GnomeText(child, "authentication-user").c_str(), nullptr, FALSE);
        g_autofree char* password = g_uri_escape_string(GnomeText(child, "authentication-password").c_str(), nullptr, FALSE);
        servers.account = std::string(user) + ":" + password + "@";
    };
    read("http", servers.http);
    read("https", servers.https);
    read("socks", servers.socks);
    servers.same = g_settings_get_boolean(settings, "use-same-proxy");
    g_auto(GStrv) ignore = g_settings_get_strv(settings, "ignore-hosts");
    for (char** host = ignore; host && *host; ++host)
        servers.ignore.emplace_back(*host);
    return GnomeProxySetting(servers);
}

static DesktopProxySetting ReadDesktopProxy()
{
    if (const auto files = KdeProxyFiles(); !files.empty()) {
        std::vector<std::string> texts;
        for (const auto& path : files) {
            std::ifstream file(path);
            std::ostringstream text;
            if (file)
                text << file.rdbuf();
            texts.push_back(text.str());
        }
        return KdeProxySetting(texts, [](const std::string& name) { return OwnVariable(name.c_str()); });
    }
    if (auto* settings = GnomeProxy())
        return GnomeProxySetting(settings);
    return {};
}

static size_t Take(char* data, size_t size, size_t count, void* context)
{
    auto& text = *static_cast<std::string*>(context);
    if (text.size() + size * count > 1024 * 1024)
        return 0;
    text.append(data, size * count);
    return size * count;
}

// The script's text, or what is wrong with it.
static std::optional<ProxyScriptFault> Load(const std::string& address, std::string& text)
{
    if (address.starts_with("http://") || address.starts_with("https://")) {
        // The script says what the proxy is, so it is asked for without one,
        // and in the system's DNS, which knows an office's names.
        summit::network::OwnRequest request(address, [](CURL* curl, const std::string&, bool& proxied) {
            proxied = false;
            return curl_easy_setopt(curl, CURLOPT_PROXY, "") == CURLE_OK;
        });
        request.Protocols("http,https", "http,https", 5);
        request.TimeLimit(std::chrono::seconds(10));
        request.Body(Take, &text);
        if (request.Perform() != CURLE_OK || request.Status() != 200)
            return ProxyScriptFault::NotLoaded;
    } else {
        g_autoptr(GFile) file = g_file_new_for_commandline_arg(address.c_str());
        g_autofree char* path = g_file_get_path(file);
        std::ifstream in(path ? path : "", std::ios::binary);
        std::ostringstream all;
        if (!path || !in || !(all << in.rdbuf()))
            return ProxyScriptFault::NotLoaded;
        text = all.str();
    }
    return summit::network::LooksLikeProxyScript(text) ? std::nullopt : std::optional(ProxyScriptFault::NotAScript);
}

DesktopScript& DesktopScript::shared()
{
    static auto* script = new DesktopScript;
    return *script;
}

void DesktopScript::prepare(const std::filesystem::path& folder, const std::string& own, std::function<void()> answered)
{
    fAnswered = std::move(answered);
    fPlace = NetworkPlace();
    if (own.empty()) {
        const auto setting = ReadDesktopProxy();
        if (setting.kind != DesktopProxySetting::Kind::Script && setting.kind != DesktopProxySetting::Kind::Find)
            return;
    }
    fCopy = folder / "proxy-script.pac";
    g_autofree char* address = g_filename_to_uri(fCopy.c_str(), nullptr, nullptr);
    if (!address)
        return;
    fPrepared = true;
    SetVariable("GIO_USE_PROXY_RESOLVER", "libproxy");
    SetVariable("PX_FORCE_CONFIG", "config-env");
    for (const char* name : { "http_proxy", "https_proxy" })
        SetVariable(name, "pac+" + std::string(address));
    for (const char* name : { "no_proxy", "all_proxy", "ftp_proxy" })
        SetVariable(name, "");
    // Both here, in this order: made first by two threads at the same moment
    // they wait for each other for good.
    g_network_monitor_get_default();
    g_proxy_resolver_get_default();
}

void DesktopScript::use(const std::string& script)
{
    if (script == fScript)
        return;
    fScript = script;
    fNormal.Use(script);
    fPrivate.Use(script);
    fFault = ProxyScriptFault::NotLoaded;
    fLate = !script.empty() && !fPrepared;
}

ProxyChoice DesktopScript::ownChoice(const std::string& script, bool isPrivate)
{
    fDetect = false;
    fOwn = true;
    return follow(script, isPrivate);
}

ProxyChoice DesktopScript::follow(const std::string& script, bool isPrivate)
{
    use(script);
    if (state(isPrivate).Stops()) {
        fetch(false);
        return ProxyChoice::Paused();
    }
    ProxyChoice choice;
    // Without it: as the person said, or none was found.
    if (state(isPrivate).Without())
        choice.mode = ProxyChoice::Mode::None;
    return choice;
}

ProxyChoice DesktopScript::choice(bool isPrivate)
{
    using Kind = DesktopProxySetting::Kind;
    const auto setting = ReadDesktopProxy();
    ProxyChoice none;
    none.mode = ProxyChoice::Mode::None;
    fDetect = setting.kind == Kind::Find;
    fOwn = false;
    if (setting.kind == Kind::Script || (fDetect && fPrepared))
        return follow(fDetect ? kFind : setting.script, isPrivate);
    use({});
    switch (WayFor(setting.kind, fPrepared, GnomeProxy(), !fPrepared && LibraryReadsGnome())) {
    case DesktopProxyWay::Servers:
        return ProxyChoice::Of(setting.servers);
    case DesktopProxyWay::None:
        return none;
    case DesktopProxyWay::Closed:
        return ProxyChoice::Paused();
    case DesktopProxyWay::Library:
        break;
    }
    return ProxyChoice();
}

summit::network::ProxyScriptPage DesktopScript::page(bool noAnswer) const
{
    using summit::network::ProxyScriptFrom;
    auto page = summit::network::ProxyScriptProblem(fOwn ? ProxyScriptFrom::Preferences : ProxyScriptFrom::System,
        noAnswer ? ProxyScriptFault::NoAnswer : fFault, "your desktop’s settings", fScript);
    if (noAnswer)
        return page;
    if (fLate) {
        page.title = "Summit has to start again for the proxy script";
        page.paragraphs.front() = (fOwn ? "This proxy script was set in Preferences while Summit was running: "
                                        : "Your desktop’s settings changed while Summit was running. They name this proxy script now: ") + fScript + ". Nothing was sent.";
        page.paragraphs.back() = "Quit Summit and start it again to use the script. “" + page.without
            + "” goes to the sites directly, until the network changes or Summit quits.";
    } else if (fNormal.Waiting() || fPrivate.Waiting()) {
        page.title = "Loading the proxy script";
        page.paragraphs.front() = std::string("Summit is loading the proxy script ") + (fOwn ? "set in Preferences: " : "of your desktop’s settings: ") + fScript + ". The page follows.";
    }
    return page;
}

void DesktopScript::wanted()
{
    fetch(false);
}

void DesktopScript::tryAgain()
{
    if (!fPrepared && fAnswered)
        fAnswered();
    fetch(true);
}

void DesktopScript::loadWithout(bool isPrivate, bool noAnswer)
{
    (isPrivate ? fPrivate : fNormal).LoadWithout(noAnswer);
    if (fAnswered)
        fAnswered();
}

void DesktopScript::watch(std::function<void()> changed)
{
    auto* settings = GnomeProxy();
    if (!settings)
        return;
    static std::function<void()> tell;
    static guint waiting = 0;
    static bool atOnce = false;
    tell = std::move(changed);
    // An address comes letter by letter as it is typed in GNOME's Settings, and
    // each other proxy ends what is loading; switched on or off counts at once.
    const auto heard = +[](GSettings*, const char* key, gpointer) {
        const bool mode = !g_strcmp0(key, "mode");
        if (atOnce)
            return;
        atOnce = mode;
        g_clear_handle_id(&waiting, g_source_remove);
        waiting = g_timeout_add_once(mode ? 0 : 300, [](gpointer) {
            waiting = 0;
            atOnce = false;
            tell();
        }, nullptr);
    };
    g_signal_connect(settings, "changed", G_CALLBACK(heard), nullptr);
    // The servers have settings of their own, which say it themselves.
    for (const char* name : { "http", "https", "socks" })
        g_signal_connect(g_settings_get_child(settings, name), "changed", G_CALLBACK(heard), nullptr); // kept as long as Summit runs
}

void DesktopScript::networkChanged()
{
    auto place = NetworkPlace();
    if (place == fPlace)
        return;
    fPlace = std::move(place);
    fMoved = g_get_monotonic_time();
    fNormal.NetworkChanged();
    fPrivate.NetworkChanged();
}

void DesktopScript::fetch(bool byPerson)
{
    if (!fPrepared) {
        fNormal.Loaded(false);
        fPrivate.Loaded(false);
        return;
    }
    if (fFetching || fScript.empty() || !fNormal.FetchNow(g_get_monotonic_time() / G_USEC_PER_SEC, byPerson))
        return;
    fFetching = true;
    struct Answer {
        std::string script, place, known, name; // known: the text that the library runs, and its copy's name
        std::string text;
        std::optional<ProxyScriptFault> fault;
        bool found = false; // there is a script, whether the library runs it or not
        bool late = false;
    };
    auto* answer = new Answer { fScript, fPlace, fText, fName, {}, {} };
    // libproxy, here and in the network process, reads the copy again after
    // the same signal of the system; a new copy waits for that.
    const auto wait = fMoved ? std::clamp<gint64>(fMoved + G_USEC_PER_SEC - g_get_monotonic_time(), 0, G_USEC_PER_SEC) : 0;
    const bool moved = fMoved && g_get_monotonic_time() - fMoved < 5 * G_USEC_PER_SEC;
    std::thread([answer, wait, moved, copy = fCopy] {
        g_usleep(wait);
        // Whether the library runs this copy. It says "no proxy" with one that
        // it cannot read, and as long as GLib takes the computer for offline:
        // for a second or two when one of two networks goes.
        const auto runs = [moved](const std::string& name) {
            const auto right = summit::network::GuardedProxyScriptAnswer(name);
            for (int i = 0; i < (moved ? 16 : 1); ++i) {
                if (i)
                    g_usleep(G_USEC_PER_SEC / 4);
                g_auto(GStrv) proxies = g_proxy_resolver_lookup(g_proxy_resolver_get_default(), summit::network::kProxyScriptQuestion, nullptr, nullptr);
                if (proxies && proxies[0] && right == proxies[0]) {
                    // The network process's library may be a moment behind.
                    if (i)
                        g_usleep(G_USEC_PER_SEC);
                    return true;
                }
            }
            return false;
        };
        answer->fault = Load(answer->script, answer->text);
        answer->found = !answer->fault;
        if (!answer->fault && answer->text == answer->known) {
            if (!runs(answer->name))
                answer->fault = ProxyScriptFault::NotLoaded;
        } else if (!answer->fault) {
            static int number = 0; // one fetch at a time
            const std::string name = "copy" + std::to_string(getpid()) + "x" + std::to_string(++number);
            const auto fresh = copy.string() + ".new", before = copy.string() + ".old";
            std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
            out << summit::network::GuardedProxyScript(answer->text, name);
            out.close();
            std::error_code error;
            if (!answer->known.empty())
                std::filesystem::copy_file(copy, before, std::filesystem::copy_options::overwrite_existing, error);
            if (out && !error)
                std::filesystem::rename(fresh, copy, error);
            if (out && !error && runs(name))
                answer->name = name;
            else {
                answer->late = !answer->known.empty();
                answer->fault = ProxyScriptFault::NotAScript;
                if (answer->late) {
                    std::filesystem::rename(before, copy, error);
                    if (error || !runs(answer->name)) {
                        answer->late = false;
                        answer->fault = ProxyScriptFault::NotLoaded;
                    }
                } else
                    std::filesystem::remove(copy, error);
            }
        }
        // Not when the main thread has nothing else to do: pages wait for it.
        g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
            std::unique_ptr<Answer> answer(static_cast<Answer*>(data));
            auto& self = shared();
            self.fFetching = false;
            if (!answer->fault) {
                self.fInUse = answer->script;
                self.fText = std::move(answer->text);
                self.fName = answer->name;
            }
            // The library runs the copy of before. For the same address that
            // will do until the network changes or Summit starts again.
            if (answer->late && self.fInUse == answer->script) {
                answer->fault.reset();
                g_message("Summit: the proxy script has changed; the new one counts later");
            }
            if (self.fScript != answer->script || self.fPlace != answer->place) {
                self.fetch(false);
                return G_SOURCE_REMOVE;
            }
            self.fFault = answer->fault.value_or(ProxyScriptFault::NotLoaded);
            self.fLate = answer->fault && answer->late;
            g_message("Summit: the proxy script %s", !answer->fault ? "is loaded" : self.fDetect && !answer->found ? "was not found"
                : *answer->fault == ProxyScriptFault::NotAScript ? "is none" : "could not be loaded");
            for (auto* state : { &self.fNormal, &self.fPrivate }) {
                state->Loaded(!answer->fault);
                if (answer->fault && self.fDetect && !answer->found)
                    state->LoadWithout(); // none found: there is no proxy
            }
            if (self.fAnswered)
                self.fAnswered();
            return G_SOURCE_REMOVE;
        }, answer, nullptr);
    }).detach();
}

} // namespace summit::desktop
