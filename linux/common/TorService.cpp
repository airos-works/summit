// Summit for Linux: its own tor for Tor windows (TorService.h).
#include "common/TorService.h"
#include "core/LogText.h"

#include "common/Protections.h" // BuiltInResource

#include <glib.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <vector>

extern char** environ;

namespace summit::desktop {

namespace {

using Clock = std::chrono::steady_clock;

int64_t Milliseconds(Clock::duration duration)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

// The end of tor's log, for the page when it failed.
std::string LogTail(const std::filesystem::path& path)
{
    std::istringstream text(ReadFile(path));
    std::vector<std::string> lines;
    for (std::string line; std::getline(text, line);) {
        if (!line.empty())
            lines.push_back(line);
    }
    std::string tail;
    for (size_t i = lines.size() > 6 ? lines.size() - 6 : 0; i < lines.size(); ++i)
        tail += (tail.empty() ? "" : "\n") + lines[i];
    return tail;
}

std::string FindProgram(std::initializer_list<const char*> names, std::initializer_list<const char*> folders)
{
    for (const char* name : names) {
        if (gchar* found = g_find_program_in_path(name)) {
            std::string path = found;
            g_free(found);
            return path;
        }
        for (const char* folder : folders) {
            std::string path = std::string(folder) + "/" + name;
            if (access(path.c_str(), X_OK) == 0)
                return path;
        }
    }
    return {};
}

// tor's control connection (control-spec.txt): commands and their replies,
// and the asynchronous events (650) that come between.
class Control {
public:
    explicit Control(int socket) : fSocket(socket) { }

    // The next complete reply within timeout; nullopt on a timeout. Throws
    // when the connection closed.
    std::optional<summit::tor::Reply> read(int timeoutMilliseconds)
    {
        const auto until = Clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
        while (true) {
            if (auto reply = summit::tor::TakeReply(fBuffer))
                return reply;
            const int64_t left = Milliseconds(until - Clock::now());
            if (left <= 0)
                return std::nullopt;
            pollfd ready { fSocket, POLLIN, 0 };
            int polled = poll(&ready, 1, static_cast<int>(left));
            if (polled < 0 && errno == EINTR)
                continue;
            if (polled <= 0)
                return std::nullopt;
            char chunk[4096];
            ssize_t got = recv(fSocket, chunk, sizeof(chunk), 0);
            if (got < 0 && errno == EINTR)
                continue;
            if (got <= 0)
                throw std::runtime_error("tor closed its control port");
            fBuffer.append(chunk, static_cast<size_t>(got));
        }
    }

    // Sends a command and waits (up to 20 s) for its reply; nullopt when tor
    // did not answer.
    std::optional<summit::tor::Reply> command(const std::string& line)
    {
        const std::string sent = line + "\r\n";
        if (send(fSocket, sent.data(), sent.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(sent.size()))
            return std::nullopt;
        const auto until = Clock::now() + std::chrono::seconds(20);
        while (Clock::now() < until) {
            std::optional<summit::tor::Reply> reply;
            try {
                reply = read(1000);
            } catch (...) {
                return std::nullopt;
            }
            if (!reply)
                continue;
            if (reply->status == 650) {
                events.insert(events.end(), reply->lines.begin(), reply->lines.end());
                continue;
            }
            return reply;
        }
        return std::nullopt;
    }

    // Event lines that came while a command waited for its reply.
    std::vector<std::string> events;

private:
    int fSocket;
    std::string fBuffer;
};

} // namespace

TorService::TorService(std::filesystem::path directory, std::function<void(const TorState&)> changed)
    : fDirectory(std::move(directory))
    , fChanged(std::move(changed))
{
    fThread = std::thread([this] { work(); });
}

TorService::~TorService()
{
    *fAlive = false;
    {
        std::lock_guard lock(fMutex);
        fQuit = true;
    }
    ++fGeneration;
    closeControl();
    fCondition.notify_all();
    fThread.join();
}

std::string TorService::torProgram()
{
    if (const char* chosen = g_getenv("SUMMIT_TOR"); chosen && *chosen)
        return access(chosen, X_OK) == 0 ? chosen : std::string();
    return FindProgram({ "tor" }, { "/usr/bin", "/usr/sbin", "/usr/local/bin" });
}

std::string TorService::transportProgram()
{
    // lyrebird has every transport tor's ClientTransportPlugin line names;
    // obfs4proxy (older distributions) the obfs4 and meek ones.
    return FindProgram({ "lyrebird", "obfs4proxy" }, { "/usr/bin", "/usr/local/bin" });
}

const summit::tor::BuiltInBridges* TorService::builtInBridges()
{
    static const std::optional<summit::tor::BuiltInBridges> bridges = [] {
        auto parsed = summit::tor::ParseBuiltInBridges(std::string(BuiltInResource("tor/bridges.json")));
        if (parsed)
            parsed->source = "Tor Browser's built-in bridges, built into Summit";
        return parsed;
    }();
    return bridges ? &*bridges : nullptr;
}

void TorService::start(const summit::tor::Settings& settings)
{
    fWanted = true;
    const int generation = ++fGeneration;
    closeControl();
    TorState starting;
    starting.phase = "starting";
    starting.summary = "Starting Tor";
    publish(generation, starting);
    {
        std::lock_guard lock(fMutex);
        fTasks.push_back({ true, settings, generation });
    }
    fCondition.notify_all();
}

void TorService::stop()
{
    fWanted = false;
    const int generation = ++fGeneration;
    closeControl();
    publish(generation, TorState());
    {
        std::lock_guard lock(fMutex);
        fTasks.push_back({ false, {}, generation });
    }
    fCondition.notify_all();
}

void TorService::closeControl()
{
    // The worker closes it; this ends its wait at once.
    if (int socket = fControl.load(); socket >= 0)
        shutdown(socket, SHUT_RDWR);
}

void TorService::publish(int generation, const TorState& state)
{
    struct Post {
        std::weak_ptr<bool> alive;
        TorService* service;
        int generation;
        TorState state;
    };
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        auto* post = static_cast<Post*>(data);
        if (!post->alive.expired() && post->generation == post->service->fGeneration.load()) {
            post->service->fState = post->state;
            post->service->fChanged(post->state);
        }
        return G_SOURCE_REMOVE;
    }, new Post { fAlive, this, generation, state }, [](gpointer data) { delete static_cast<Post*>(data); });
}

void TorService::fail(int generation, TorState state, const std::string& error)
{
    if (int socket = fControl.exchange(-1); socket >= 0)
        close(socket);
    killTor();
    state.phase = "failed";
    state.error = error;
    state.socksPort = 0;
    if (log::Names())
        g_warning("Summit: Tor: %s", log::Plain(error));
    publish(generation, state);
}

void TorService::killTor()
{
    const int pid = fProcess.exchange(0);
    if (pid <= 0)
        return;
    // tor closes its circuits and goes within a second; then it is made to.
    kill(pid, SIGTERM);
    for (int i = 0; i < 40; ++i) {
        if (waitpid(pid, nullptr, WNOHANG) == pid)
            return;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    kill(pid, SIGKILL);
    waitpid(pid, nullptr, 0);
}

void TorService::work()
{
    while (true) {
        Task task;
        {
            std::unique_lock lock(fMutex);
            fCondition.wait(lock, [this] { return fQuit || !fTasks.empty(); });
            if (fQuit)
                break;
            task = std::move(fTasks.front());
            fTasks.pop_front();
        }
        // The tor of an earlier run, if it left one.
        killTor();
        if (!task.start || stopped(task.generation))
            continue;
        try {
            run(task.settings, task.generation);
        } catch (const std::exception& error) {
            fail(task.generation, TorState(), std::string("Summit could not run tor: ") + error.what());
        }
        if (int socket = fControl.exchange(-1); socket >= 0)
            close(socket);
    }
    if (int socket = fControl.exchange(-1); socket >= 0)
        close(socket);
    killTor();
}

void TorService::run(const summit::tor::Settings& settings, int generation)
{
    TorState state;
    state.phase = "starting";
    state.summary = "Starting Tor";
    const auto* builtIn = builtInBridges();
    state.connection = summit::tor::DescribeConnection(settings, builtIn);
    const std::string tor = torProgram();
    if (tor.empty()) {
        state.missing = true;
        return fail(generation, state, "Tor windows need the tor program, which is not installed.");
    }
    std::error_code ignored;
    const auto data = fDirectory / "Data";
    std::filesystem::create_directories(data, ignored);
    chmod(fDirectory.c_str(), 0700);
    chmod(data.c_str(), 0700);
    const auto controlPortFile = fDirectory / "control-port";
    const auto cookieFile = fDirectory / "control_auth_cookie";
    const auto logFile = fDirectory / "tor.log";
    summit::tor::Paths paths;
    paths.tor = tor;
    paths.lyrebird = transportProgram();
    paths.dataDirectory = data.string();
    paths.controlPortFile = controlPortFile.string();
    paths.cookieFile = cookieFile.string();
    paths.logFile = logFile.string();
    std::string error;
    const std::string torrc = summit::tor::Torrc(settings, builtIn, paths, getpid(), &error);
    if (torrc.empty())
        return fail(generation, state, error.empty() ? "Summit could not write tor's configuration." : error);
    const auto torrcFile = fDirectory / "torrc";
    const auto defaults = fDirectory / "torrc-defaults";
    // Both are left behind by a tor that was killed.
    std::filesystem::remove(controlPortFile, ignored);
    std::filesystem::remove(cookieFile, ignored);
    std::filesystem::remove(logFile, ignored);
    {
        std::ofstream(torrcFile, std::ios::trunc) << torrc;
        std::ofstream(defaults, std::ios::trunc);
    }
    if (stopped(generation))
        return;

    // tor alone, with this configuration only (no system torrc), its output
    // in its log, none of Summit's files open.
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
#if defined(__GLIBC__) && __GLIBC_PREREQ(2, 34)
    posix_spawn_file_actions_addclosefrom_np(&actions, 3);
#endif
    const std::string torrcPath = torrcFile.string(), defaultsPath = defaults.string();
    std::vector<char*> argv { const_cast<char*>(tor.c_str()), const_cast<char*>("-f"), const_cast<char*>(torrcPath.c_str()),
        const_cast<char*>("--defaults-torrc"), const_cast<char*>(defaultsPath.c_str()), nullptr };
    pid_t pid = 0;
    int spawned = posix_spawn(&pid, tor.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (spawned)
        return fail(generation, state, std::string("Summit could not start tor (") + strerror(spawned) + ").");
    fProcess = pid;
    if (log::Names())
        g_message("Summit: started tor (%d) for Tor windows: %s", pid, log::Plain(tor));

    // The control port, once tor has written where it is, and then the cookie
    // to use it with: tor makes a new one at every start.
    uint16_t controlPort = 0;
    std::string cookie;
    const auto until = Clock::now() + std::chrono::seconds(30);
    while (Clock::now() < until && !stopped(generation)) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid) {
            fProcess = 0;
            const std::string tail = LogTail(logFile);
            return fail(generation, state, "tor stopped as it started" + (tail.empty() ? std::string(".") : ":\n" + tail));
        }
        if (!controlPort && std::filesystem::exists(controlPortFile))
            controlPort = summit::tor::ParseListenerPort(ReadFile(controlPortFile)).value_or(0);
        if (controlPort && (cookie = ReadFile(cookieFile)).size() == 32)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (stopped(generation))
        return;
    if (!controlPort)
        return fail(generation, state, "tor did not open its control port in time.");
    if (cookie.size() != 32)
        return fail(generation, state, "tor did not write its control port cookie in time.");
    int socket = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(controlPort);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (socket < 0 || connect(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address))) {
        if (socket >= 0)
            close(socket);
        return fail(generation, state, "Summit could not connect to tor's control port.");
    }
    fControl = socket;
    if (stopped(generation))
        return;
    Control control(socket);
    auto authenticated = control.command("AUTHENTICATE " + summit::tor::HexEncode(cookie));
    if (!authenticated || !authenticated->ok())
        return fail(generation, state, "tor did not accept Summit's control port cookie.");
    // tor goes when this connection closes, whatever happens to Summit.
    control.command("TAKEOWNERSHIP");
    control.command("RESETCONF __OwningControllerProcess");
    auto events = control.command("SETEVENTS STATUS_CLIENT");
    if (!events || !events->ok())
        return fail(generation, state, "tor's control port did not take Summit's commands.");
    uint16_t socksPort = 0;
    if (auto listeners = control.command("GETINFO net/listeners/socks"); listeners && listeners->ok() && !listeners->lines.empty())
        socksPort = summit::tor::ParseListenerPort(listeners->lines.front()).value_or(0);
    if (!socksPort)
        return fail(generation, state, "tor did not open its SOCKS port.");

    state.phase = "connecting";
    auto lastProgress = Clock::now();
    auto take = [&](const std::string& line) {
        auto bootstrap = summit::tor::ParseBootstrap(line);
        if (!bootstrap)
            return;
        TorState next = state;
        if (bootstrap->progress > next.progress) {
            lastProgress = Clock::now();
            next.warning.clear();
        }
        next.progress = std::max(next.progress, bootstrap->progress);
        if (!bootstrap->summary.empty())
            next.summary = bootstrap->summary;
        if (bootstrap->problem && !bootstrap->warning.empty())
            next.warning = bootstrap->warning;
        if (next.progress >= 100) {
            next.phase = "ready";
            next.socksPort = socksPort;
            next.warning.clear();
        }
        if (!(next == state)) {
            state = next;
            publish(generation, state);
        }
    };
    if (auto phase = control.command("GETINFO status/bootstrap-phase"); phase && !phase->lines.empty())
        take(phase->lines.front());
    for (const auto& event : std::exchange(control.events, {}))
        take(event);
    publish(generation, state);
    // Events until Summit stops tor (or tor goes).
    while (!stopped(generation)) {
        std::optional<summit::tor::Reply> reply;
        try {
            reply = control.read(1000);
        } catch (...) {
            if (stopped(generation))
                break;
            const std::string tail = LogTail(logFile);
            return fail(generation, state, "tor stopped" + (tail.empty() ? std::string(".") : ":\n" + tail));
        }
        if (reply) {
            for (const auto& line : reply->lines)
                take(line);
        }
        if (state.phase == "connecting") {
            // No progress for a while after tor warned (a blocked network, a
            // bridge that does not answer), or none at all for long: it failed.
            const int64_t stalled = Milliseconds(Clock::now() - lastProgress);
            if ((!state.warning.empty() && stalled > 60'000) || stalled > 180'000)
                return fail(generation, state, state.warning.empty() ? "tor could not connect to the Tor network."
                    : "tor could not connect to the Tor network: " + state.warning + ".");
        }
    }
}

} // namespace summit::desktop
