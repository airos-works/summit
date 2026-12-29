#include "TorService.h"
#if SUMMIT_MODERN_WEBKIT
#include <FindDirectory.h>
#include <Path.h>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace summit {
namespace {
using Clock = std::chrono::steady_clock;

std::string ReadFile(const std::filesystem::path& path, size_t limit = 1 << 20)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::string text;
    text.resize(limit);
    file.read(text.data(), std::streamsize(limit));
    text.resize(size_t(file.gcount()));
    return text;
}

bool WriteFile(const std::filesystem::path& path, const std::string& text)
{
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << text;
        if (!file.flush()) return false;
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    return !error;
}

// The last lines of tor's log, for the error page.
std::string LogTail(const std::filesystem::path& log, size_t lines = 6)
{
    const auto text = ReadFile(log, 1 << 22);
    std::vector<std::string> all;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);)
        if (line.find("[warn]") != std::string::npos || line.find("[err]") != std::string::npos) all.push_back(line);
    std::string tail;
    for (size_t i = all.size() > lines ? all.size() - lines : 0; i < all.size(); ++i) tail += all[i] + "\n";
    return tail;
}
}

const char* TorService::PhaseName(Phase phase)
{
    switch (phase) {
        case Phase::Stopped: return "stopped";
        case Phase::Starting: return "starting";
        case Phase::Connecting: return "connecting";
        case Phase::Ready: return "ready";
        case Phase::Failed: return "failed";
    }
    return "stopped";
}

nlohmann::json TorService::State::ToJSON() const
{
    return { { "phase", PhaseName(phase) }, { "progress", progress }, { "summary", summary }, { "warning", warning },
        { "error", error }, { "missing", missing }, { "connection", connection }, { "socksPort", socksPort },
        { "generation", generation } };
}

std::filesystem::path TorService::ComponentDirectory()
{
    std::error_code error;
    if (const char* forced = std::getenv("SUMMIT_TOR_DIR"); forced && *forced)
        return std::filesystem::exists(std::filesystem::path(forced) / "tor", error) ? std::filesystem::path(forced) : std::filesystem::path();
    // The package's folder (installed for the system or, with pkgman -H, for
    // the user), then folders of one's own.
    for (auto which : { B_SYSTEM_LIB_DIRECTORY, B_USER_LIB_DIRECTORY, B_SYSTEM_NONPACKAGED_LIB_DIRECTORY,
             B_USER_NONPACKAGED_LIB_DIRECTORY }) {
        BPath path;
        if (find_directory(which, &path) != B_OK) continue;
        std::filesystem::path folder = std::filesystem::path(path.Path()) / "summit-tor";
        if (std::filesystem::exists(folder / "tor", error)) return folder;
    }
    return {};
}

TorService::TorService(std::filesystem::path profileDirectory, BMessenger target)
    : fDirectory(std::move(profileDirectory) / "Tor"), fTarget(target)
{
}

TorService::~TorService() { Stop(); }

TorService::State TorService::Current() const
{
    std::lock_guard lock(fLock);
    return fState;
}

void TorService::Publish(const State& state)
{
    {
        std::lock_guard lock(fLock);
        // A stopped runner's last words do not count.
        if (state.generation != fState.generation) return;
        fState = state;
    }
    BMessage changed(kTorStateChanged);
    changed.AddString("state", state.ToJSON().dump().c_str());
    fTarget.SendMessage(&changed);
}

void TorService::Start(const tor::Settings& settings)
{
    Stop();
    fStopping = false;
    uint64_t generation;
    {
        std::lock_guard lock(fLock);
        generation = fState.generation + 1;
        fState = State {};
        fState.phase = Phase::Starting;
        fState.generation = generation;
        fState.summary = "Starting Tor";
    }
    Publish(Current());
    fThread = std::thread([this, settings, generation] { Run(settings, generation); });
}

void TorService::KillTor()
{
    const pid_t process = fProcess.exchange(-1);
    if (process <= 0) return;
    kill(process, SIGTERM);
    // tor closes its circuits and goes within a second; then it is made to.
    for (int i = 0; i < 40; ++i) {
        int status;
        const pid_t done = waitpid(process, &status, WNOHANG);
        if (done == process || (done < 0 && errno == ECHILD)) return;
        usleep(50000);
    }
    kill(process, SIGKILL);
    int status;
    while (waitpid(process, &status, 0) < 0 && errno == EINTR) { }
}

void TorService::Stop()
{
    fStopping = true;
    if (const int socket = fSocket.load(); socket >= 0) shutdown(socket, SHUT_RDWR);
    if (fThread.joinable()) fThread.join();
    KillTor();
    std::lock_guard lock(fLock);
    if (fState.phase != Phase::Stopped) {
        fState.phase = Phase::Stopped;
        fState.socksPort = 0;
        fState.progress = 0;
        ++fState.generation;
    }
}

bool TorService::Command(const std::string& line, tor::Reply* reply)
{
    const int socket = fSocket.load();
    if (socket < 0) return false;
    const std::string text = line + "\r\n";
    for (size_t sent = 0; sent < text.size();) {
        const ssize_t done = send(socket, text.data() + sent, text.size() - sent, MSG_NOSIGNAL);
        if (done <= 0) {
            if (done < 0 && errno == EINTR) continue;
            return false;
        }
        sent += size_t(done);
    }
    // Events (650) may come before the answer: the runner reads them later.
    std::string events;
    const auto deadline = Clock::now() + std::chrono::seconds(20);
    while (Clock::now() < deadline && !fStopping) {
        while (auto taken = tor::TakeReply(fBuffer)) {
            if (taken->status == 650) {
                for (auto& eventLine : taken->lines) events += "650 " + eventLine + "\r\n";
                continue;
            }
            fBuffer = events + fBuffer;
            if (reply) *reply = std::move(*taken);
            return true;
        }
        pollfd waiting { socket, POLLIN, 0 };
        if (poll(&waiting, 1, 500) <= 0) continue;
        char chunk[4096];
        const ssize_t got = recv(socket, chunk, sizeof(chunk), 0);
        if (got <= 0) break;
        fBuffer.append(chunk, size_t(got));
    }
    fBuffer = events + fBuffer;
    return false;
}

void TorService::Run(tor::Settings settings, uint64_t generation)
{
    State state;
    state.generation = generation;
    state.phase = Phase::Starting;
    auto fail = [&](const std::string& error, bool missing = false) {
        state.phase = Phase::Failed;
        state.error = error;
        state.missing = missing;
        state.socksPort = 0;
        Publish(state);
        if (const int socket = fSocket.exchange(-1); socket >= 0) close(socket);
        KillTor();
    };
    const auto component = ComponentDirectory();
    if (component.empty()) {
        fail("Summit's Tor component is not installed.", true);
        return;
    }
    std::optional<tor::BuiltInBridges> builtIn;
    if (const auto json = ReadFile(component / "bridges.json"); !json.empty()) builtIn = tor::ParseBuiltInBridges(json);
    state.connection = tor::DescribeConnection(settings, builtIn ? &*builtIn : nullptr);
    std::error_code error;
    std::filesystem::create_directories(fDirectory, error);
    std::filesystem::permissions(fDirectory, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, error);
    tor::Paths paths;
    paths.tor = (component / "tor").string();
    if (std::filesystem::exists(component / "lyrebird", error)) paths.lyrebird = (component / "lyrebird").string();
    paths.dataDirectory = (fDirectory / "Data").string();
    paths.controlPortFile = (fDirectory / "control-port").string();
    paths.cookieFile = (fDirectory / "control_auth_cookie").string();
    paths.logFile = (fDirectory / "tor.log").string();
    std::filesystem::create_directories(paths.dataDirectory, error);
    std::filesystem::permissions(paths.dataDirectory, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, error);
    std::string problem;
    const auto torrc = tor::Torrc(settings, builtIn ? &*builtIn : nullptr, paths, int(getpid()), &problem);
    if (torrc.empty()) {
        fail(problem);
        return;
    }
    const auto torrcPath = fDirectory / "torrc", defaultsPath = fDirectory / "torrc-defaults";
    // Both are left behind by a tor that was killed.
    std::filesystem::remove(paths.controlPortFile, error);
    std::filesystem::remove(paths.cookieFile, error);
    std::filesystem::remove(paths.logFile, error);
    if (!WriteFile(torrcPath, torrc) || !WriteFile(defaultsPath, "")) {
        fail("Summit could not write tor's configuration in " + fDirectory.string() + ".");
        return;
    }
    // tor alone, with this configuration only: not a system torrc, and not
    // Summit's sockets and files.
    std::vector<std::string> arguments { paths.tor, "-f", torrcPath.string(), "--defaults-torrc", defaultsPath.string() };
    std::vector<char*> argv;
    for (auto& argument : arguments) argv.push_back(argument.data());
    argv.push_back(nullptr);
    // fork and exec, the child closing every other descriptor itself: with
    // posix_spawn's close actions, a descriptor another thread closed
    // between the list being made and the fork failed the spawn, and tor
    // never started. The child calls only async-signal-safe functions.
    std::vector<char*> environment;
    for (char** variable = environ; *variable; ++variable) environment.push_back(*variable);
    environment.push_back(nullptr);
    const int limit = std::min(getdtablesize(), 4096);
    const pid_t process = fork();
    if (process == 0) {
        const int null = open("/dev/null", O_RDWR);
        if (null >= 0) {
            dup2(null, STDIN_FILENO);
            dup2(null, STDOUT_FILENO);
            dup2(null, STDERR_FILENO);
        }
        for (int fd = 3; fd < limit; ++fd) close(fd);
        // tor gets default signal handling: a child keeps the forking
        // thread's blocked signals and the signals Summit ignores, and tor
        // watches its pluggable transports through them (with them
        // inherited, bridges never got past "Asking for networkstatus
        // consensus").
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        for (int sig = 1; sig < NSIG; ++sig) signal(sig, SIG_DFL);
        execve(argv[0], argv.data(), environment.data());
        _exit(127);
    }
    if (process < 0) {
        fail("Summit could not start tor: " + std::string(std::strerror(errno)) + ".");
        return;
    }
    fProcess = process;
    std::fprintf(stderr, "Summit: started tor (team %d) for Tor windows\n", int(process));
    state.summary = "Starting Tor";
    Publish(state);
    // The control port, once tor has written where it is, and then the cookie
    // to use it with: tor makes a new one at every start.
    std::optional<uint16_t> controlPort;
    std::string cookie;
    for (auto until = Clock::now() + std::chrono::seconds(30); Clock::now() < until && !fStopping;) {
        int status;
        if (waitpid(process, &status, WNOHANG) == process) {
            fProcess = -1;
            const auto tail = LogTail(paths.logFile);
            const std::string how = WIFEXITED(status) ? " (exit status " + std::to_string(WEXITSTATUS(status)) + ")"
                : WIFSIGNALED(status) ? " (signal " + std::to_string(WTERMSIG(status)) + ")" : "";
            fail("tor stopped as it started" + how + (tail.empty() ? std::string(".") : ":\n" + tail));
            return;
        }
        if (!controlPort) controlPort = tor::ParseListenerPort(ReadFile(paths.controlPortFile, 4096));
        if (controlPort && (cookie = ReadFile(paths.cookieFile, 64)).size() == 32) break;
        usleep(controlPort ? 20000 : 100000);
    }
    if (fStopping) return;
    if (!controlPort) {
        fail("tor did not open its control port in time.");
        return;
    }
    if (cookie.size() != 32) {
        fail("tor did not write its control port cookie in time.");
        return;
    }
    const int socket = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(*controlPort);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (socket < 0 || connect(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        if (socket >= 0) close(socket);
        fail("Summit could not connect to tor's control port.");
        return;
    }
    fcntl(socket, F_SETFD, FD_CLOEXEC);
    fSocket = socket;
    fBuffer.clear();
    tor::Reply reply;
    if (!Command("AUTHENTICATE " + tor::HexEncode(cookie), &reply) || !reply.ok()) {
        fail("tor did not accept Summit's control port cookie.");
        return;
    }
    // tor goes when this connection closes, whatever happens to Summit.
    Command("TAKEOWNERSHIP", &reply);
    Command("RESETCONF __OwningControllerProcess", &reply);
    if (!Command("SETEVENTS STATUS_CLIENT", &reply) || !reply.ok()) {
        fail("tor's control port did not take Summit's commands.");
        return;
    }
    uint16_t socksPort = 0;
    if (Command("GETINFO net/listeners/socks", &reply) && reply.ok() && !reply.lines.empty())
        socksPort = tor::ParseListenerPort(reply.lines.front()).value_or(0);
    if (!socksPort) {
        fail("tor did not open its SOCKS port.");
        return;
    }
    state.phase = Phase::Connecting;
    auto lastProgress = Clock::now();
    auto apply = [&](const tor::Bootstrap& bootstrap) {
        if (bootstrap.progress > state.progress) {
            lastProgress = Clock::now();
            state.warning.clear();
        }
        state.progress = std::max(state.progress, bootstrap.progress);
        if (!bootstrap.summary.empty()) state.summary = bootstrap.summary;
        if (bootstrap.problem && !bootstrap.warning.empty()) state.warning = bootstrap.warning;
        if (state.progress >= 100) {
            state.phase = Phase::Ready;
            state.socksPort = socksPort;
            state.warning.clear();
        }
        Publish(state);
    };
    if (Command("GETINFO status/bootstrap-phase", &reply) && reply.ok() && !reply.lines.empty())
        if (auto bootstrap = tor::ParseBootstrap(reply.lines.front())) apply(*bootstrap);
    // Events until Summit stops tor (or tor goes).
    while (!fStopping) {
        while (auto taken = tor::TakeReply(fBuffer))
            for (const auto& line : taken->lines)
                if (auto bootstrap = tor::ParseBootstrap(line)) apply(*bootstrap);
        if (state.phase == Phase::Connecting) {
            // No progress for a while after tor warned (a blocked network, a
            // bridge that does not answer), or none at all for long: it failed.
            const auto stalled = Clock::now() - lastProgress;
            if ((!state.warning.empty() && stalled > std::chrono::seconds(60)) || stalled > std::chrono::seconds(180)) {
                fail(state.warning.empty() ? "tor could not connect to the Tor network." : "tor could not connect to the Tor network: "
                    + state.warning + ".");
                return;
            }
        }
        pollfd waiting { socket, POLLIN, 0 };
        if (poll(&waiting, 1, 1000) <= 0) continue;
        char chunk[4096];
        const ssize_t got = recv(socket, chunk, sizeof(chunk), 0);
        if (got <= 0) {
            if (fStopping) break;
            const auto tail = LogTail(paths.logFile);
            fail("tor stopped" + (tail.empty() ? std::string(".") : ":\n" + tail));
            return;
        }
        fBuffer.append(chunk, size_t(got));
    }
    if (const int open = fSocket.exchange(-1); open >= 0) close(open);
}
}
#endif
