// Summit for Windows: its own tor for Tor windows (TorService.h).
#include "TorService.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace summit::win {
namespace {

using Clock = std::chrono::steady_clock;
constexpr UINT stateMessage = WM_APP + 1;
constexpr uintptr_t noSocket = ~uintptr_t(0);

int64_t milliseconds(Clock::duration duration)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
}

std::string narrow(const std::wstring& text)
{
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), result.data(), n, nullptr, nullptr);
    return result;
}

std::string readFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

// The end of tor's log, for the page when it failed.
std::string logTail(const std::filesystem::path& path)
{
    std::istringstream text(readFile(path));
    std::vector<std::string> lines;
    for (std::string line; std::getline(text, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) lines.push_back(line);
    }
    std::string tail;
    for (size_t i = lines.size() > 6 ? lines.size() - 6 : 0; i < lines.size(); ++i)
        tail += (tail.empty() ? "" : "\n") + lines[i];
    return tail;
}

// tor splits ClientTransportPlugin at spaces, and some tor builds read their
// arguments in the ANSI code page. The 8.3 name avoids both where Windows
// keeps one.
std::string plainPath(const std::filesystem::path& path)
{
    wchar_t buffer[MAX_PATH];
    DWORD length = GetShortPathNameW(path.c_str(), buffer, MAX_PATH);
    if (length && length < MAX_PATH) return narrow(std::wstring(buffer, length));
    return narrow(path.wstring());
}

std::wstring wideShort(const std::filesystem::path& path)
{
    wchar_t buffer[MAX_PATH];
    DWORD length = GetShortPathNameW(path.c_str(), buffer, MAX_PATH);
    return length && length < MAX_PATH ? std::wstring(buffer, length) : path.wstring();
}

// tor's control connection (control-spec.txt): commands and their replies,
// and the asynchronous events (650) that come between.
class Control {
public:
    explicit Control(SOCKET socket) : fSocket(socket) { }

    // The next complete reply within timeout; nullopt on a timeout. Throws
    // when the connection closed.
    std::optional<summit::tor::Reply> read(int timeoutMilliseconds)
    {
        const auto until = Clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
        while (true) {
            if (auto reply = summit::tor::TakeReply(fBuffer)) return reply;
            const int64_t left = milliseconds(until - Clock::now());
            if (left <= 0) return std::nullopt;
            fd_set ready;
            FD_ZERO(&ready);
            FD_SET(fSocket, &ready);
            timeval wait { long(left / 1000), long(left % 1000 * 1000) };
            int selected = select(0, &ready, nullptr, nullptr, &wait);
            if (selected == SOCKET_ERROR) throw std::runtime_error("tor's control connection failed");
            if (!selected) return std::nullopt;
            char chunk[4096];
            int got = recv(fSocket, chunk, sizeof(chunk), 0);
            if (got <= 0) throw std::runtime_error("tor closed its control port");
            fBuffer.append(chunk, size_t(got));
        }
    }

    // Sends a command and waits (up to 20 s) for its reply; nullopt when tor
    // did not answer.
    std::optional<summit::tor::Reply> command(const std::string& line)
    {
        const std::string sent = line + "\r\n";
        if (send(fSocket, sent.data(), int(sent.size()), 0) != int(sent.size())) return std::nullopt;
        const auto until = Clock::now() + std::chrono::seconds(20);
        while (Clock::now() < until) {
            std::optional<summit::tor::Reply> reply;
            try {
                reply = read(1000);
            } catch (...) {
                return std::nullopt;
            }
            if (!reply) continue;
            if (reply->status == 650) {
                events.insert(events.end(), reply->lines.begin(), reply->lines.end());
                continue;
            }
            return reply;
        }
        return std::nullopt;
    }

    std::vector<std::string> events;

private:
    SOCKET fSocket;
    std::string fBuffer;
};

}

TorService::TorService(std::filesystem::path directory, std::function<void(const TorState&)> changed)
    : fDirectory(std::move(directory))
    , fChanged(std::move(changed))
{
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    WNDCLASSEXW type { sizeof(type) };
    type.lpfnWndProc = proc;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = L"SummitTorService";
    RegisterClassExW(&type);
    fWindow = CreateWindowExW(0, type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, type.hInstance, nullptr);
    SetWindowLongPtrW(fWindow, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    fThread = std::thread([this] { work(); });
}

TorService::~TorService()
{
    {
        std::lock_guard lock(fMutex);
        fQuit = true;
    }
    ++fGeneration;
    closeControl();
    fCondition.notify_all();
    fThread.join();
    if (fWindow) DestroyWindow(fWindow);
    // States posted after this are dropped with the window's queue.
    WSACleanup();
}

LRESULT CALLBACK TorService::proc(HWND window, UINT message, WPARAM generation, LPARAM data)
{
    if (message != stateMessage) return DefWindowProcW(window, message, generation, data);
    std::unique_ptr<TorState> state(reinterpret_cast<TorState*>(data));
    auto* service = reinterpret_cast<TorService*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (service && int(generation) == service->fGeneration.load()) {
        service->fState = *state;
        service->fChanged(service->fState);
    }
    return 0;
}

std::filesystem::path TorService::folder()
{
    wchar_t chosen[32768];
    DWORD length = GetEnvironmentVariableW(L"SUMMIT_TOR_DIR", chosen, std::size(chosen));
    if (length && length < std::size(chosen)) return std::filesystem::path(std::wstring(chosen, length));
    wchar_t path[32768];
    length = GetModuleFileNameW(nullptr, path, std::size(path));
    return std::filesystem::path(std::wstring(path, length)).parent_path() / L"Tor";
}

const summit::tor::BuiltInBridges* TorService::builtInBridges()
{
    static const std::optional<summit::tor::BuiltInBridges> bridges = [] {
        auto parsed = summit::tor::ParseBuiltInBridges(readFile(folder() / L"bridges.json"));
        if (parsed) parsed->source = "Tor Browser's built-in bridges, installed with Summit";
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
    std::lock_guard lock(fControlMutex);
    if (fControl != noSocket) shutdown(SOCKET(fControl), SD_BOTH);
}

void TorService::closeSocket()
{
    std::lock_guard lock(fControlMutex);
    if (fControl != noSocket) closesocket(SOCKET(fControl));
    fControl = noSocket;
}

void TorService::publish(int generation, const TorState& state)
{
    auto* copy = new TorState(state);
    if (!fWindow || !PostMessageW(fWindow, stateMessage, WPARAM(generation), reinterpret_cast<LPARAM>(copy)))
        delete copy;
}

void TorService::fail(int generation, TorState state, const std::string& error)
{
    closeSocket();
    killTor();
    state.phase = "failed";
    state.error = error;
    state.socksPort = 0;
    OutputDebugStringA(("Summit: Tor: " + error + "\n").c_str());
    publish(generation, state);
}

void TorService::killTor()
{
    if (!fProcess) return;
    // Without its owning controller tor closes its circuits and goes within
    // a second; then the job ends it and lyrebird.
    if (WaitForSingleObject(fProcess, 2000) == WAIT_TIMEOUT && fJob) TerminateJobObject(fJob, 1);
    WaitForSingleObject(fProcess, 2000);
    CloseHandle(fProcess);
    fProcess = nullptr;
    if (fJob) CloseHandle(fJob);
    fJob = nullptr;
}

void TorService::work()
{
    while (true) {
        Task task;
        {
            std::unique_lock lock(fMutex);
            fCondition.wait(lock, [this] { return fQuit || !fTasks.empty(); });
            if (fQuit) break;
            task = std::move(fTasks.front());
            fTasks.pop_front();
        }
        // The tor of an earlier run, if it left one.
        killTor();
        if (!task.start || stopped(task.generation)) continue;
        try {
            run(task.settings, task.generation);
        } catch (const std::exception& error) {
            fail(task.generation, TorState(), std::string("Summit could not run tor: ") + error.what());
        }
        closeSocket();
    }
    closeSocket();
    killTor();
}

void TorService::run(const summit::tor::Settings& settings, int generation)
{
    TorState state;
    state.phase = "starting";
    state.summary = "Starting Tor";
    const auto* builtIn = builtInBridges();
    state.connection = summit::tor::DescribeConnection(settings, builtIn);
    const auto tor = folder() / L"tor.exe";
    if (!std::filesystem::is_regular_file(tor))
        return fail(generation, state, "Summit's Tor component is missing. Reinstall Summit to restore it.");
    std::error_code ignored;
    const auto data = fDirectory / L"Data";
    std::filesystem::create_directories(data, ignored);
    const auto controlPortFile = fDirectory / L"control-port";
    const auto cookieFile = fDirectory / L"control_auth_cookie";
    const auto logFile = fDirectory / L"tor.log";
    const auto lyrebird = folder() / L"lyrebird.exe";
    std::filesystem::remove(controlPortFile, ignored);
    std::filesystem::remove(logFile, ignored);
    { std::ofstream(logFile, std::ios::trunc); }
    { std::ofstream(cookieFile, std::ios::trunc); }
    summit::tor::Paths paths;
    paths.tor = plainPath(tor);
    // tor takes the plugin's path unquoted: forward slashes, which Windows
    // accepts, and no spaces (Torrc refuses those).
    paths.lyrebird = std::filesystem::is_regular_file(lyrebird) ? plainPath(lyrebird) : std::string();
    std::replace(paths.lyrebird.begin(), paths.lyrebird.end(), '\\', '/');
    paths.dataDirectory = plainPath(data);
    paths.controlPortFile = plainPath(fDirectory) + "\\control-port";
    paths.cookieFile = plainPath(cookieFile);
    paths.logFile = plainPath(logFile);
    std::string error;
    const std::string torrc = summit::tor::Torrc(settings, builtIn, paths, int(GetCurrentProcessId()), &error);
    if (torrc.empty())
        return fail(generation, state, error.empty() ? "Summit could not write tor's configuration." : error);
    const auto torrcFile = fDirectory / L"torrc";
    const auto defaults = fDirectory / L"torrc-defaults";
    {
        std::ofstream(torrcFile, std::ios::binary | std::ios::trunc) << torrc;
        std::ofstream(defaults, std::ios::trunc);
    }
    if (stopped(generation)) return;

    // tor alone, with this configuration only, in a job that ends with Summit.
    // tor reads its arguments in the ANSI code page: short names.
    std::wstring command = L"\"" + tor.wstring() + L"\" -f \"" + wideShort(torrcFile)
        + L"\" --defaults-torrc \"" + wideShort(defaults) + L"\"";
    STARTUPINFOW startup { sizeof(startup) };
    PROCESS_INFORMATION process {};
    fJob = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!fJob || !SetInformationJobObject(fJob, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return fail(generation, state, "Summit could not prepare a job for tor.");
    if (!CreateProcessW(tor.c_str(), command.data(), nullptr, nullptr, FALSE,
            CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, fDirectory.c_str(), &startup, &process))
        return fail(generation, state, "Summit could not start tor (error " + std::to_string(GetLastError()) + ").");
    fProcess = process.hProcess;
    if (!AssignProcessToJobObject(fJob, process.hProcess)) {
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hThread);
        return fail(generation, state, "Summit could not put tor in its job.");
    }
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);

    // The control port, once tor has written where it is.
    uint16_t controlPort = 0;
    const auto until = Clock::now() + std::chrono::seconds(30);
    while (Clock::now() < until && !stopped(generation)) {
        if (WaitForSingleObject(fProcess, 0) == WAIT_OBJECT_0) {
            const std::string tail = logTail(logFile);
            return fail(generation, state, "tor stopped as it started" + (tail.empty() ? std::string(".") : ":\n" + tail));
        }
        if (auto port = summit::tor::ParseListenerPort(readFile(controlPortFile))) {
            controlPort = *port;
            break;
        }
        Sleep(100);
    }
    if (stopped(generation)) return;
    if (!controlPort) return fail(generation, state, "tor did not open its control port in time.");
    SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(controlPort);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (socket == INVALID_SOCKET || connect(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address))) {
        if (socket != INVALID_SOCKET) closesocket(socket);
        return fail(generation, state, "Summit could not connect to tor's control port.");
    }
    {
        std::lock_guard lock(fControlMutex);
        fControl = uintptr_t(socket);
    }
    if (stopped(generation)) return;
    Control control(socket);
    // tor writes its cookie after the port's file.
    std::string cookie = readFile(cookieFile);
    while (cookie.size() != 32 && Clock::now() < until && !stopped(generation)) {
        Sleep(20);
        cookie = readFile(cookieFile);
    }
    auto authenticated = cookie.size() == 32 ? control.command("AUTHENTICATE " + summit::tor::HexEncode(cookie)) : std::nullopt;
    if (!authenticated || !authenticated->ok())
        return fail(generation, state, "tor did not accept Summit's control port cookie.");
    // tor goes when this connection closes, whatever happens to Summit.
    control.command("TAKEOWNERSHIP");
    control.command("RESETCONF __OwningControllerProcess");
    auto events = control.command("SETEVENTS STATUS_CLIENT");
    if (!events || !events->ok()) return fail(generation, state, "tor's control port did not take Summit's commands.");
    uint16_t socksPort = 0;
    if (auto listeners = control.command("GETINFO net/listeners/socks"); listeners && listeners->ok() && !listeners->lines.empty())
        socksPort = summit::tor::ParseListenerPort(listeners->lines.front()).value_or(0);
    if (!socksPort) return fail(generation, state, "tor did not open its SOCKS port.");

    state.phase = "connecting";
    auto lastProgress = Clock::now();
    auto take = [&](const std::string& line) {
        auto bootstrap = summit::tor::ParseBootstrap(line);
        if (!bootstrap) return;
        TorState next = state;
        if (bootstrap->progress > next.progress) {
            lastProgress = Clock::now();
            next.warning.clear();
        }
        next.progress = std::max(next.progress, bootstrap->progress);
        if (!bootstrap->summary.empty()) next.summary = bootstrap->summary;
        if (bootstrap->problem && !bootstrap->warning.empty()) next.warning = bootstrap->warning;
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
            if (stopped(generation)) break;
            const std::string tail = logTail(logFile);
            return fail(generation, state, "tor stopped" + (tail.empty() ? std::string(".") : ":\n" + tail));
        }
        if (reply)
            for (const auto& line : reply->lines) take(line);
        if (state.phase == "connecting") {
            // No progress for a while after tor warned (a blocked network, a
            // bridge that does not answer), or none at all for long: it failed.
            const int64_t stalled = milliseconds(Clock::now() - lastProgress);
            if ((!state.warning.empty() && stalled > 60'000) || stalled > 180'000)
                return fail(generation, state, state.warning.empty() ? "tor could not connect to the Tor network."
                    : "tor could not connect to the Tor network: " + state.warning + ".");
        }
    }
}

}
