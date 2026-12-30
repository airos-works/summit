#include "SyncTransport.h"
#include "Favicon.h"
#include "LinkPrivacy.h"
#include "SyncVault.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string_view>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#ifdef __HAIKU__
#include <OS.h>
#include <image.h>
#else
#include <spawn.h>
#endif
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef SUMMIT_SYNC_IN_PROCESS
extern "C" unsigned long long SummitSyncStart(int socket);
extern "C" void SummitSyncStop(unsigned long long token);
#elif defined(__APPLE__)
// Apple's headers leave the declaration POSIX asks for to the program.
extern char** environ;
#endif

namespace summit::sync {
namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kMissing = "The Summit Sync helper is missing. Reinstall Summit to use sync.";
#ifndef SUMMIT_SYNC_IN_PROCESS
constexpr auto kLaunch = "Couldn’t start the Summit Sync helper. Try restarting Summit.";
#endif
constexpr auto kConnection = "Couldn’t reach your storage. Check your connection and try again.";
constexpr auto kStorage = "Your cloud storage couldn’t finish the transfer. Try again later.";
#ifdef __APPLE__
constexpr int kNoSignal = 0; // SO_NOSIGPIPE on the socket instead.
#elif !defined(_WIN32)
constexpr int kNoSignal = MSG_NOSIGNAL;
#endif
constexpr auto kMaximum = 32 * 1024 * 1024;

void Fail(const std::string& code, const std::string& provider)
{
    if (code == "input") {
        if (provider == "drive") throw Error("Enter both the Google OAuth client ID and secret, or leave both blank.");
        if (provider == "protondrive") throw Error("Enter your Proton username or email and your Proton password.");
        if (provider == "webdav" || provider == "nextcloud")
            throw Error("Enter the HTTPS WebDAV folder address without a username, password, query or fragment.");
        throw Error("Check the storage account fields.");
    }
    if (code == "signin") throw SignInNeeded("Sign in to your storage again. Check your credentials and any two-factor code.");
    if (code == "network") throw Error("Sync can’t use the proxy or secure DNS chosen in the settings. Check them and try again.");
    if (code == "proxy") throw Error("Couldn’t reach your storage through the proxy. Check the proxy’s address, name and password.");
    if (code == "busy") throw Error("The provider is limiting requests. Wait an hour before trying again.");
    if (code == "activate") throw Error("Open drive.proton.me once to set up Proton Drive, then try again.");
    if (code == "certificate") throw Error("Summit couldn’t verify the storage server’s certificate.");
    if (code == "oauthbusy") throw Error("The Google sign-in port is unavailable. Finish or cancel any other sign-in and try again.");
    if (code == "exists") throw Error("The file already exists on the drive. Sync again to merge changes.");
    if (code == "invalid") throw Error("The vault contains duplicate, damaged or oversized files. Check your storage.");
    if (code == "missing") throw Error("The drive changed during sync. Try again to get the latest changes.");
    throw Error(kConnection);
}
}

// One helper per transfer, including the initial OAuth exchange. There is
// no command interpreter or user-specified executable. Only the JSON pipe
// carries the storage sign-in. Discard backend stderr even on startup.
struct Transport::Process {
    const std::atomic<bool>& cancelled;
    Clock::time_point deadline;
    void Check() const
    {
        if (cancelled) throw Error("Sync cancelled.");
        if (Clock::now() > deadline) throw Error("Sync timed out. Check your connection and try again.");
    }

#ifdef _WIN32
    struct Handle {
        HANDLE value = INVALID_HANDLE_VALUE;
        ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    };
    Handle process, input, output;
    Process(const std::filesystem::path& executable, const std::atomic<bool>& stop) : cancelled(stop)
    {
        SECURITY_ATTRIBUTES attributes {sizeof(attributes), nullptr, TRUE};
        Handle read, write, errors;
        errors.value = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (errors.value == INVALID_HANDLE_VALUE || !CreatePipe(&read.value, &input.value, &attributes, 0)
            || !CreatePipe(&output.value, &write.value, &attributes, 0)
            || !SetHandleInformation(input.value, HANDLE_FLAG_INHERIT, 0)
            || !SetHandleInformation(output.value, HANDLE_FLAG_INHERIT, 0))
            throw Error(kStorage);
        STARTUPINFOEXW startup {};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = read.value;
        startup.StartupInfo.hStdOutput = write.value;
        startup.StartupInfo.hStdError = errors.value;
        HANDLE inherited[] {read.value, write.value, errors.value};
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<unsigned char> storage(size);
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size)) throw Error(kStorage);
        PROCESS_INFORMATION info {};
        bool started = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                inherited, sizeof(inherited), nullptr, nullptr)
            && CreateProcessW(executable.c_str(), nullptr, nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                nullptr, nullptr, &startup.StartupInfo, &info);
        const auto error = started ? ERROR_SUCCESS : GetLastError();
        DeleteProcThreadAttributeList(startup.lpAttributeList);
        if (!started) throw Error(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? kMissing : kLaunch);
        process.value = info.hProcess;
        CloseHandle(info.hThread);
    }

    ~Process()
    {
        CloseHandle(input.value);
        input.value = INVALID_HANDLE_VALUE;
        if (WaitForSingleObject(process.value, 50) == WAIT_TIMEOUT) {
            TerminateProcess(process.value, 1);
            WaitForSingleObject(process.value, 1000);
        }
    }

    size_t Transfer(bool writing, char* data, size_t size)
    {
        DWORD transferred = 0;
        Check();
        if (writing) {
            if (!WriteFile(input.value, data, static_cast<DWORD>(size), &transferred, nullptr) || !transferred)
                throw Error(kStorage);
        } else {
            DWORD ready = 0;
            for (;;) {
                Check();
                if (!PeekNamedPipe(output.value, nullptr, 0, nullptr, &ready, nullptr)) throw Error(kStorage);
                if (ready) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            if (!ReadFile(output.value, data, std::min(ready, static_cast<DWORD>(size)), &transferred, nullptr) || !transferred)
                throw Error(kStorage);
        }
        return transferred;
    }
#else
    int socket = -1;
#ifdef SUMMIT_SYNC_IN_PROCESS
    unsigned long long transfer = 0;
#else
    pid_t child = -1;
#endif
    Process(const std::filesystem::path& executable, const std::atomic<bool>& stop) : cancelled(stop)
    {
        int fds[2];
#ifdef __APPLE__
        // No SOCK_CLOEXEC, and MSG_NOSIGNAL only on recent systems.
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds)) throw Error(kStorage);
        const int on = 1;
        for (const int fd : fds) {
            fcntl(fd, F_SETFD, FD_CLOEXEC);
            setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
        }
#else
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds)) throw Error(kStorage);
#endif
#ifdef SUMMIT_SYNC_IN_PROCESS
        (void)executable;
        transfer = SummitSyncStart(fds[1]); // the transport owns this endpoint
#else
#ifdef __HAIKU__
        // As for WebKit's helpers, use load_image. File actions make
        // posix_spawn fork the whole browser, which can fail on R1/beta6.
        // Only the descriptor number is passed on the command line.
        int error = 0;
        const int channel = fcntl(fds[1], F_DUPFD, 3);
        // R1/beta6 can leave the copy the close-on-exec mark of a descriptor
        // that had this number before Summit was started.
        if (channel < 0 || fcntl(channel, F_SETFD, 0) < 0) {
            error = errno;
            if (channel >= 0) close(channel);
        }
        else {
            char number[16];
            std::snprintf(number, sizeof(number), "%d", channel);
            const char* argv[] = {executable.c_str(), number, nullptr};
            child = load_image(2, argv, const_cast<const char**>(environ));
            close(channel);
            if (child < 0) error = child == B_ENTRY_NOT_FOUND ? ENOENT : EIO;
            else if (resume_thread(child) != B_OK) {
                kill_team(child);
                error = EIO;
            }
        }
#else
        posix_spawn_file_actions_t actions;
        int error = posix_spawn_file_actions_init(&actions);
        if (!error) {
            error = posix_spawn_file_actions_adddup2(&actions, fds[1], STDIN_FILENO);
            if (!error) error = posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
            if (!error) error = posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
#if defined(__GLIBC__) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 34)
            if (!error) error = posix_spawn_file_actions_addclosefrom_np(&actions, 3);
#endif
#endif
            char* argv[] = {const_cast<char*>(executable.c_str()), nullptr};
            posix_spawnattr_t* attributes = nullptr;
#ifdef __APPLE__
            // As addclosefrom above: only the file actions' descriptors are passed on.
            posix_spawnattr_t closeOthers;
            if (!error) error = posix_spawnattr_init(&closeOthers);
            if (!error) {
                attributes = &closeOthers;
                error = posix_spawnattr_setflags(attributes, POSIX_SPAWN_CLOEXEC_DEFAULT);
            }
#endif
            if (!error) error = posix_spawn(&child, executable.c_str(), &actions, attributes, argv, environ);
            if (attributes) posix_spawnattr_destroy(attributes);
            posix_spawn_file_actions_destroy(&actions);
        }
#endif
        close(fds[1]);
        if (error) {
            close(fds[0]);
            throw Error(error == ENOENT ? kMissing : kLaunch);
        }
#endif
        socket = fds[0];
    }

    ~Process()
    {
        close(socket);
#ifdef SUMMIT_SYNC_IN_PROCESS
        SummitSyncStop(transfer);
#else
        if (child <= 0) return;
        // Reap even a cancelled OAuth listener or stalled backend.
        if (waitpid(child, nullptr, WNOHANG) == 0) {
            kill(child, SIGKILL);
            while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) { }
        }
#endif
    }

    size_t Transfer(bool writing, char* data, size_t size)
    {
        for (;;) {
            Check();
            pollfd p {socket, static_cast<short>(writing ? POLLOUT : POLLIN), 0};
            const int polled = poll(&p, 1, 100);
            if (!polled || (polled < 0 && errno == EINTR)) continue;
            if (polled < 0 || !(p.revents & p.events)) throw Error(kStorage);
            const auto count = writing ? send(socket, data, size, kNoSignal | MSG_DONTWAIT)
                                       : recv(socket, data, size, MSG_DONTWAIT);
            if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
            if (count <= 0) throw Error(kStorage);
            return static_cast<size_t>(count);
        }
    }
#endif

    void Send(std::string line, bool opening)
    {
        deadline = Clock::now() + std::chrono::seconds(opening ? 370 : 130);
        line += '\n';
        try {
            size_t written = 0;
            while (written < line.size())
                written += Transfer(true, line.data() + written, std::min<size_t>(65536, line.size() - written));
        } catch (...) {
            Erase(line);
            throw;
        }
        Erase(line);
    }

    nlohmann::json Receive()
    {
        std::array<char, 65536> buffer;
        std::string line;
        do {
            const size_t count = Transfer(false, buffer.data(), buffer.size());
            line.append(buffer.data(), count);
            if (line.size() > 48 * 1024 * 1024) throw Error(kStorage);
        } while (line.back() != '\n');
        auto reply = nlohmann::json::parse(line, nullptr, false);
        Erase(line);
        if (!reply.is_object()) throw Error(kStorage);
        return reply;
    }
};

namespace {
std::mutex gNetworkLock;
HelperNetworkSource gNetwork;

// The hosts of a storage: a WebDAV folder's own, else the provider's. A
// provider can name more of its own for the files.
std::vector<std::string> StorageHosts(const std::string& provider, std::string url)
{
    if (provider == "drive") return {"www.googleapis.com", "oauth2.googleapis.com"};
    if (provider == "protondrive") return {"drive-api.proton.me"};
    const auto start = url.find("://");
    if (start == url.npos) return {};
    url.erase(0, start + 3);
    url.erase(std::min(url.find_first_of("/?#"), url.size()));
    if (url.starts_with('[')) return {url.substr(1, url.find(']') - 1)};
    url.erase(std::min(url.find(':'), url.size()));
    return {url};
}
}

void SetHelperNetworkSource(HelperNetworkSource source)
{
    std::lock_guard lock(gNetworkLock);
    gNetwork = std::move(source);
}

Transport::Transport(const std::filesystem::path& executable, const std::atomic<bool>& stop, Authorize authorize, Refreshed refreshed)
    : fAuthorize(std::move(authorize)), fRefreshed(std::move(refreshed))
{
    if (!executable.is_absolute()) throw Error(kMissing);
    fProcess = std::make_unique<Process>(executable, stop);
}

Transport::~Transport() = default;

nlohmann::json Transport::Request(nlohmann::json request)
{
    fProcess->Send(request.dump(), request.at("op") == "open");
    auto reply = fProcess->Receive();
    if (reply.contains("authorize")) {
        auto url = reply.at("authorize").get<std::string>();
        constexpr std::string_view prefix = "http://127.0.0.1:53682/auth?state=";
        if (request.at("op") != "open" || request.at("provider") != "drive" || !url.starts_with(prefix)
            || url.size() > 512 || url.size() == prefix.size()
            || url.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-", prefix.size()) != url.npos)
            throw Error(kStorage);
        fAuthorize(std::move(url));
        reply = fProcess->Receive();
    }
    if (auto session = reply.find("session"); session != reply.end()) fRefreshed(session->get<Session>());
    if (auto error = reply.find("error"); error != reply.end()) Fail(error->get<std::string>(), request.value("provider", ""));
    return reply;
}

void Transport::Open(const std::string& vault, const Connection& account, const Session& previous)
{
    nlohmann::json request{{"op", "open"}, {"vault", vault}, {"provider", account.provider}};
    if (!previous.empty()) request["session"] = previous;
    else if (account.provider == "drive") {
        request["clientID"] = account.clientID;
        request["clientSecret"] = account.clientSecret;
    } else {
        request["user"] = account.account;
        request["password"] = account.password;
        if (account.provider == "protondrive") {
            request["mailbox"] = account.mailbox;
            request["code"] = account.code;
        } else request["url"] = account.url;
    }
    HelperNetworkSource source;
    {
        std::lock_guard lock(gNetworkLock);
        source = gNetwork;
    }
    if (source) {
        auto url = account.url;
        if (const auto kept = previous.find("url"); kept != previous.end()) url = kept->second;
        if (const auto network = source(StorageHosts(account.provider, url))) {
            if (!network->refuse.empty()) throw Error(network->refuse);
#ifdef SUMMIT_SYNC_IN_PROCESS
            // The helper's network overrides mutate process-global DNS and
            // proxy settings. Never apply them to the browser itself.
            Fail("network", account.provider);
#endif
            auto& given = request["network"] = nlohmann::json::object();
            for (const auto& [name, value] : { std::pair { "proxy", &network->proxy }, std::pair { "proxyUser", &network->proxyUser },
                     std::pair { "proxyPassword", &network->proxyPassword }, std::pair { "dns", &network->dns } })
                if (!value->empty()) given[name] = *value;
            if (!network->direct.empty()) given["direct"] = network->direct;
            if (!network->dnsAddresses.empty()) given["dnsAddresses"] = network->dnsAddresses;
        }
    }
    if (!Request(std::move(request)).contains("session")) throw Error(kStorage);
}

std::set<std::string> Transport::List()
{
    return Request({{"op", "list"}}).value("files", std::set<std::string>());
}

std::string Transport::Read(const std::string& name)
{
    auto reply = Request({{"op", "read"}, {"name", name}});
    auto data = linkprivacy::Base64Decode(reply.at("blob").get_ref<const std::string&>());
    if (!data || data->empty() || data->size() > kMaximum) throw Error(kStorage);
    return std::move(*data);
}

void Transport::Write(const std::string& name, const std::string& data)
{
    if (data.size() > kMaximum) throw Error("The encrypted vault exceeds the 32 MiB limit.");
    Request({{"op", "write"}, {"name", name}, {"blob", Base64(data)}});
    if (Read(name) != data) throw Error("Couldn’t verify the upload. The previous version was kept.");
}

void Transport::Retire(const std::string& name)
{
    Request({{"op", "retire"}, {"name", name}});
}
} // namespace summit::sync
