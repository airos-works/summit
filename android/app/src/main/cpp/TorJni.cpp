// The Android app's bridge for Tor tabs (#357): core/Tor (the torrc, the
// control protocol's bootstrap lines, the page of new Tor tabs, onion names
// and bridges: the same code and tests as air/OS's Tor windows, #330-#332),
// the engine's Tor session (webkit_summit_network_session_set_tor, which
// sends every request of the session through tor's SOCKS port with circuits
// per site) and starting tor (fork and exec as air/OS's TorService does).
// Kotlin: works.airos.summit.browser.TorNative.
#include "core/Tor.h"

#include <android/log.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace {

using SetTorFunction = void (*)(void* session, const char* settingsJSON);

SetTorFunction setTorFunction()
{
    static SetTorFunction function = [] {
        SetTorFunction found = nullptr;
        // The engine is loaded (by wpeview) before this is used.
        if (void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD))
            found = reinterpret_cast<SetTorFunction>(dlsym(webkit, "webkit_summit_network_session_set_tor"));
        if (!found)
            __android_log_print(ANDROID_LOG_WARN, "Summit", "the engine has no Tor sessions: Tor tabs are off");
        return found;
    }();
    return function;
}

std::string ToString(JNIEnv* env, jstring value)
{
    if (!value)
        return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string result(chars ? chars : "");
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    return result;
}

jstring ToJava(JNIEnv* env, const std::string& value)
{
    return env->NewStringUTF(value.c_str());
}

nlohmann::json Parse(const std::string& text)
{
    return nlohmann::json::parse(text, nullptr, false);
}

std::optional<summit::tor::BuiltInBridges> BuiltIn(const std::string& json)
{
    if (json.empty())
        return std::nullopt;
    return summit::tor::ParseBuiltInBridges(json);
}

} // namespace

#define SUMMIT_TOR_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_TorNative_##name

// Whether the engine can make a session the Tor session; without that a Tor
// tab would load in the clear, so the app offers none.
SUMMIT_TOR_JNI(jboolean, engineSupportsTor)(JNIEnv*, jclass)
{
    return setTorFunction() != nullptr;
}

// Makes the network session the Tor session (settings: engineSettings'
// JSON), or an ordinary one again (empty).
SUMMIT_TOR_JNI(jboolean, setSessionTor)(JNIEnv* env, jclass, jlong session, jstring settings)
{
    auto function = setTorFunction();
    if (!session || !function)
        return false;
    function(reinterpret_cast<void*>(session), ToString(env, settings).c_str());
    return true;
}

// The session's settings: tor's SOCKS port (0: not ready, nothing loads), the
// isolation secret and each site's circuit generation ({"site": n}).
SUMMIT_TOR_JNI(jstring, engineSettings)(JNIEnv* env, jclass, jint port, jstring secret, jstring generations)
{
    std::map<std::string, int> sites;
    auto json = Parse(ToString(env, generations));
    if (json.is_object()) {
        for (auto& [site, generation] : json.items())
            if (generation.is_number_integer())
                sites[site] = generation.get<int>();
    }
    return ToJava(env, summit::tor::EngineSettingsJSON(uint16_t(port), ToString(env, secret), sites));
}

SUMMIT_TOR_JNI(jstring, newSecret)(JNIEnv* env, jclass)
{
    return ToJava(env, summit::tor::NewSecret());
}

// {"torrc": text} or {"error": why}. settings: Settings' JSON; bridges:
// bridges.json; paths: {"tor", "lyrebird", "data", "controlPortFile",
// "cookieFile", "logFile"}.
SUMMIT_TOR_JNI(jstring, torrc)(JNIEnv* env, jclass, jstring settings, jstring bridges, jstring paths, jint owningProcess)
{
    auto builtIn = BuiltIn(ToString(env, bridges));
    auto json = Parse(ToString(env, paths));
    summit::tor::Paths p;
    if (json.is_object()) {
        p.tor = json.value("tor", "");
        p.lyrebird = json.value("lyrebird", "");
        p.dataDirectory = json.value("data", "");
        p.controlPortFile = json.value("controlPortFile", "");
        p.cookieFile = json.value("cookieFile", "");
        p.logFile = json.value("logFile", "");
    }
    std::string error;
    auto text = summit::tor::Torrc(summit::tor::FromJSON(Parse(ToString(env, settings))), builtIn ? &*builtIn : nullptr, p, owningProcess, &error);
    nlohmann::json result = nlohmann::json::object();
    if (text.empty())
        result["error"] = error.empty() ? "Summit could not write tor's configuration." : error;
    else
        result["torrc"] = text;
    return ToJava(env, result.dump());
}

// A STATUS_CLIENT event's or GETINFO status/bootstrap-phase's line:
// {"progress", "summary", "problem", "warning"}, or "" when it is not one.
SUMMIT_TOR_JNI(jstring, bootstrap)(JNIEnv* env, jclass, jstring line)
{
    auto bootstrap = summit::tor::ParseBootstrap(ToString(env, line));
    if (!bootstrap)
        return ToJava(env, "");
    nlohmann::json result { { "progress", bootstrap->progress }, { "summary", bootstrap->summary },
        { "problem", bootstrap->problem }, { "warning", bootstrap->warning } };
    return ToJava(env, result.dump());
}

// The port of "PORT=127.0.0.1:N" or "net/listeners/socks=\"127.0.0.1:N\"" (0: none).
SUMMIT_TOR_JNI(jint, listenerPort)(JNIEnv* env, jclass, jstring text)
{
    return summit::tor::ParseListenerPort(ToString(env, text)).value_or(0);
}

// The page of new Tor tabs (summit:tor) for tor's state ({"phase",
// "progress", "summary", "warning", "error", "connection"}).
SUMMIT_TOR_JNI(jstring, page)(JNIEnv* env, jclass, jstring state, jstring token)
{
    summit::tor::TorPage page;
    auto json = Parse(ToString(env, state));
    if (json.is_object()) {
        page.phase = json.value("phase", "starting");
        page.progress = json.value("progress", 0);
        page.summary = json.value("summary", "");
        page.warning = json.value("warning", "");
        page.error = json.value("error", "");
        page.connection = json.value("connection", "");
    }
    if (page.phase == "stopped")
        page.phase = "starting";
    page.token = ToString(env, token);
    page.mobile = true;
    return ToJava(env, summit::tor::RenderTorPage(page));
}

// A link of the page ("summit-tor:retry?token=…"): {"action", "token"}, or "".
SUMMIT_TOR_JNI(jstring, pageLink)(JNIEnv* env, jclass, jstring url)
{
    auto link = summit::tor::ParseTorPageLink(ToString(env, url));
    if (!link)
        return ToJava(env, "");
    return ToJava(env, nlohmann::json { { "action", link->action }, { "token", link->token } }.dump());
}

SUMMIT_TOR_JNI(jboolean, isOnionHost)(JNIEnv* env, jclass, jstring host)
{
    return summit::tor::IsOnionHost(ToString(env, host));
}

// What typed text means when it names an onion site (an http:// URL for a
// bare onion host), or "".
SUMMIT_TOR_JNI(jstring, onionAddress)(JNIEnv* env, jclass, jstring typed)
{
    return ToJava(env, summit::tor::OnionAddress(ToString(env, typed)).value_or(""));
}

// The onion address a page's Onion-Location offers, or "".
SUMMIT_TOR_JNI(jstring, onionLocationOffer)(JNIEnv* env, jclass, jstring pageURL, jstring header)
{
    return ToJava(env, summit::tor::OnionLocationOffer(ToString(env, pageURL), ToString(env, header)).value_or(""));
}

SUMMIT_TOR_JNI(jstring, describeConnection)(JNIEnv* env, jclass, jstring settings, jstring bridges)
{
    auto builtIn = BuiltIn(ToString(env, bridges));
    return ToJava(env, summit::tor::DescribeConnection(summit::tor::FromJSON(Parse(ToString(env, settings))), builtIn ? &*builtIn : nullptr));
}

// The bridge choices of the settings: [{"id", "label"}].
SUMMIT_TOR_JNI(jstring, bridgeChoices)(JNIEnv* env, jclass)
{
    nlohmann::json list = nlohmann::json::array();
    for (const auto& choice : summit::tor::BridgeChoices())
        list.push_back({ { "id", choice.id }, { "label", choice.label } });
    return ToJava(env, list.dump());
}

// Settings' JSON as core reads it (unknown choices dropped).
SUMMIT_TOR_JNI(jstring, normalizeSettings)(JNIEnv* env, jclass, jstring settings)
{
    return ToJava(env, summit::tor::ToJSON(summit::tor::FromJSON(Parse(ToString(env, settings)))).dump());
}

// What is wrong with pasted bridge lines: {"count": usable lines, "errors": [...]}.
SUMMIT_TOR_JNI(jstring, checkBridges)(JNIEnv* env, jclass, jstring text)
{
    std::vector<std::string> errors;
    auto lines = summit::tor::ParseBridgeLines(ToString(env, text), &errors);
    return ToJava(env, nlohmann::json { { "count", lines.size() }, { "errors", errors } }.dump());
}

// Starts a program (tor) with these arguments: its process id, or -errno.
// Fork and exec as air/OS's TorService: the child closes every other
// descriptor, has stdio on /dev/null and default signal handling (a program
// inherits the signals the app ignores, and tor watches its pluggable
// transports through them), and calls only async-signal-safe functions.
SUMMIT_TOR_JNI(jint, spawn)(JNIEnv* env, jclass, jobjectArray arguments)
{
    std::vector<std::string> strings;
    const jsize count = arguments ? env->GetArrayLength(arguments) : 0;
    for (jsize i = 0; i < count; ++i) {
        auto value = static_cast<jstring>(env->GetObjectArrayElement(arguments, i));
        strings.push_back(ToString(env, value));
        env->DeleteLocalRef(value);
    }
    if (strings.empty())
        return -EINVAL;
    std::vector<char*> argv;
    for (auto& string : strings)
        argv.push_back(string.data());
    argv.push_back(nullptr);
    std::vector<char*> environment;
    for (char** variable = environ; *variable; ++variable)
        environment.push_back(*variable);
    environment.push_back(nullptr);
    rlimit limit {};
    const int descriptors = getrlimit(RLIMIT_NOFILE, &limit) == 0 && limit.rlim_cur < 65536 ? int(limit.rlim_cur) : 4096;
    const pid_t process = fork();
    if (process == 0) {
        const int null = open("/dev/null", O_RDWR);
        if (null >= 0) {
            dup2(null, STDIN_FILENO);
            dup2(null, STDOUT_FILENO);
            dup2(null, STDERR_FILENO);
        }
        for (int fd = 3; fd < descriptors; ++fd)
            close(fd);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        for (int sig = 1; sig < NSIG; ++sig)
            signal(sig, SIG_DFL);
        execve(argv[0], argv.data(), environment.data());
        _exit(127);
    }
    if (process < 0)
        return -errno;
    return process;
}

// Whether the program ended: "" while it runs, else how ("exit status 1",
// "signal 9"). block waits for it.
SUMMIT_TOR_JNI(jstring, reap)(JNIEnv* env, jclass, jint process, jboolean block)
{
    int status = 0;
    pid_t done;
    do
        done = waitpid(process, &status, block ? 0 : WNOHANG);
    while (done < 0 && errno == EINTR);
    if (done == 0)
        return ToJava(env, "");
    if (done < 0)
        return ToJava(env, "gone");
    if (WIFEXITED(status))
        return ToJava(env, "exit status " + std::to_string(WEXITSTATUS(status)));
    if (WIFSIGNALED(status))
        return ToJava(env, "signal " + std::to_string(WTERMSIG(status)));
    return ToJava(env, "ended");
}
