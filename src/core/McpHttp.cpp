#include "McpHttp.h"
#include "LogText.h"
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <mutex>
#include <system_error>
#include <thread>

namespace summit::mcp {
namespace {
#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;
// Another program's exclusive port, and one Windows keeps, give "no access".
bool AddressInUse(int error) { return error == WSAEADDRINUSE || error == WSAEACCES; }
int LastError() { return WSAGetLastError(); }
bool Interrupted() { return false; }
void Close(Socket socket) { closesocket(socket); }
int Poll(pollfd* waits, unsigned count, int milliseconds) { return WSAPoll(waits, count, milliseconds); }
void NotInherited(Socket socket) { SetHandleInformation(reinterpret_cast<HANDLE>(socket), HANDLE_FLAG_INHERIT, 0); }
void PrepareSockets()
{
    static const int started = [] { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data); }();
    (void)started;
}
// Private from the start: a process that starts between socket() and
// NotInherited() would keep the port.
Socket OpenSocket(int type)
{
    return WSASocketW(AF_INET, type, 0, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
}
// Two servers could share a port with SO_REUSEADDR.
constexpr int kListenOption = SO_EXCLUSIVEADDRUSE;
constexpr int kNoSignal = 0;
// Windows waits for sockets only: one that hears itself.
bool MakeSignal(Socket (&ends)[2])
{
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof(address);
    ends[0] = OpenSocket(SOCK_DGRAM);
    return ends[0] != kNoSocket && bind(ends[0], reinterpret_cast<sockaddr*>(&address), length) == 0
        && getsockname(ends[0], reinterpret_cast<sockaddr*>(&address), &length) == 0
        && connect(ends[0], reinterpret_cast<sockaddr*>(&address), length) == 0;
}
void Signal(const Socket (&ends)[2])
{
    const char stop = 0;
    send(ends[0], &stop, 1, 0);
}
#else
using Socket = int;
constexpr Socket kNoSocket = -1;
bool AddressInUse(int error) { return error == EADDRINUSE; }
int LastError() { return errno; }
bool Interrupted() { return errno == EINTR; }
void Close(Socket socket) { close(socket); }
int Poll(pollfd* waits, unsigned count, int milliseconds) { return poll(waits, count, milliseconds); }
void NotInherited(Socket socket) { fcntl(socket, F_SETFD, FD_CLOEXEC); }
void PrepareSockets() { }
Socket OpenSocket(int type) { return socket(AF_INET, type, 0); }
constexpr int kListenOption = SO_REUSEADDR;
// A client that has gone must not end Summit (SIGPIPE).
#ifdef MSG_NOSIGNAL
constexpr int kNoSignal = MSG_NOSIGNAL;
#else
constexpr int kNoSignal = 0;
#endif
bool MakeSignal(Socket (&ends)[2]) { return pipe(ends) == 0; }
void Signal(const Socket (&ends)[2])
{
    const char stop = 0;
    if (write(ends[1], &stop, 1) < 0) { }
}
#endif
std::string ErrorText(int error) { return std::system_category().message(error); }
void SetOption(Socket socket, int level, int option)
{
    const int on = 1;
    setsockopt(socket, level, option, reinterpret_cast<const char*>(&on), sizeof(on));
}

constexpr size_t kMaximumHeader = 64 * 1024;
constexpr size_t kMaximumBody = 32 * 1024 * 1024;
// A connection with no request for this long is closed.
constexpr int kIdleMilliseconds = 120 * 1000;

std::string Lower(std::string text)
{
    for (char& character : text) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return text;
}

std::string Trim(const std::string& text)
{
    const size_t start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return { };
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}

const char* StatusText(int status)
{
    switch (status) {
        case 200: return "OK";
        case 202: return "Accepted";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        default: return "Error";
    }
}

std::string Response(int status, const std::string& type, const std::string& body, bool keepAlive,
    const std::string& extra = { })
{
    std::string response = "HTTP/1.1 " + std::to_string(status) + " " + StatusText(status) + "\r\n";
    if (!type.empty()) response += "Content-Type: " + type + "\r\n";
    response += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    response += "Cache-Control: no-store\r\n";
    response += extra;
    response += keepAlive ? "Connection: keep-alive\r\n" : "Connection: close\r\n";
    response += "\r\n";
    response += body;
    return response;
}

// A connection that ends without an answer although its client did not close
// it: to the log, or nobody can tell why.
void NoteDropped(const char* when, int error, int events, long long waited)
{
    std::fprintf(stderr, "Summit MCP: connection lost while %s: %s (events 0x%x, after %lld ms)\n", log::Plain(when),
        error ? log::Plain(ErrorText(error)) : "no data", unsigned(events), waited);
}

bool SendAll(Socket socket, const std::string& data)
{
    size_t done = 0;
    while (done < data.size()) {
        // An int's worth at a time: Windows counts in ints.
        const auto written = send(socket, data.data() + done, static_cast<int>(std::min<size_t>(data.size() - done, 1 << 20)), kNoSignal);
        if (written < 0 && Interrupted()) continue;
        if (written <= 0) return false;
        done += static_cast<size_t>(written);
    }
    return true;
}
}

int ParseHttpRequest(std::string& buffer, HttpRequest& request)
{
    const size_t headerEnd = buffer.find("\r\n\r\n");
    if (headerEnd == std::string::npos) return buffer.size() > kMaximumHeader ? -1 : 0;
    if (headerEnd > kMaximumHeader) return -1;
    HttpRequest parsed;
    size_t lineStart = 0;
    bool first = true;
    while (lineStart < headerEnd) {
        size_t lineEnd = buffer.find("\r\n", lineStart);
        if (lineEnd == std::string::npos || lineEnd > headerEnd) lineEnd = headerEnd;
        const std::string line = buffer.substr(lineStart, lineEnd - lineStart);
        lineStart = lineEnd + 2;
        if (first) {
            first = false;
            const size_t space1 = line.find(' '), space2 = line.rfind(' ');
            if (space1 == std::string::npos || space2 == space1) return -1;
            parsed.method = line.substr(0, space1);
            parsed.path = line.substr(space1 + 1, space2 - space1 - 1);
            parsed.version = line.substr(space2 + 1);
            if (parsed.version.rfind("HTTP/1.", 0) != 0) return -1;
            continue;
        }
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        parsed.headers[Lower(Trim(line.substr(0, colon)))] = Trim(line.substr(colon + 1));
    }
    if (const size_t query = parsed.path.find('?'); query != std::string::npos) {
        parsed.query = parsed.path.substr(query + 1);
        parsed.path.erase(query);
    }
    parsed.keepAlive = parsed.version == "HTTP/1.1";
    if (auto connection = parsed.headers.find("connection"); connection != parsed.headers.end()) {
        const std::string value = Lower(connection->second);
        if (value == "close") parsed.keepAlive = false;
        else if (value == "keep-alive") parsed.keepAlive = true;
    }
    size_t offset = headerEnd + 4;
    if (auto encoding = parsed.headers.find("transfer-encoding");
        encoding != parsed.headers.end() && Lower(encoding->second).find("chunked") != std::string::npos) {
        std::string body;
        while (true) {
            const size_t sizeEnd = buffer.find("\r\n", offset);
            if (sizeEnd == std::string::npos) return 0;
            const unsigned long chunk = std::strtoul(buffer.substr(offset, sizeEnd - offset).c_str(), nullptr, 16);
            if (body.size() + chunk > kMaximumBody) return -1;
            offset = sizeEnd + 2;
            if (chunk == 0) {
                // Trailers end with an empty line.
                const size_t trailerEnd = buffer.find("\r\n", offset);
                if (trailerEnd == std::string::npos) return 0;
                offset = trailerEnd + 2;
                break;
            }
            if (buffer.size() < offset + chunk + 2) return 0;
            body.append(buffer, offset, chunk);
            offset += chunk + 2;
        }
        parsed.body = std::move(body);
    } else {
        size_t length = 0;
        if (auto field = parsed.headers.find("content-length"); field != parsed.headers.end()) {
            char* end = nullptr;
            length = std::strtoul(field->second.c_str(), &end, 10);
            if (end == field->second.c_str() || length > kMaximumBody) return -1;
        }
        if (buffer.size() < offset + length) return 0;
        parsed.body = buffer.substr(offset, length);
        offset += length;
    }
    buffer.erase(0, offset);
    request = std::move(parsed);
    return 1;
}

bool Authorized(const HttpRequest& request, const std::string& token)
{
    if (token.empty()) return false;
    std::string offered;
    if (auto field = request.headers.find("authorization"); field != request.headers.end()) {
        const std::string& value = field->second;
        if (value.size() > 7 && Lower(value.substr(0, 7)) == "bearer ") offered = Trim(value.substr(7));
    }
    if (offered.size() != token.size()) return false;
    unsigned char difference = 0;
    for (size_t i = 0; i < token.size(); ++i) difference |= static_cast<unsigned char>(offered[i] ^ token[i]);
    return difference == 0;
}

std::string RespondHttp(Server& server, const HttpOptions& options, const HttpRequest& request, bool& keepAlive)
{
    keepAlive = request.keepAlive;
    const bool health = request.path == "/health" && request.method == "GET";
    if (!health && request.path != "/mcp" && request.path != "/")
        return Response(404, "text/plain", "Summit: POST JSON-RPC to /mcp\n", keepAlive);
    // A web page cannot reach the server: browsers send an Origin header that
    // the server refuses (DNS rebinding), and the token is required anyway.
    if (auto origin = request.headers.find("origin"); origin != request.headers.end() && !origin->second.empty()
        && origin->second != "null")
        return Response(403, "text/plain", "Summit: requests from web pages are refused\n", keepAlive);
    if (!Authorized(request, options.token))
        return Response(401, "application/json", "{\"error\":\"bearer token required\"}\n", keepAlive,
            "WWW-Authenticate: Bearer\r\n");
    // With the token too (#488): it says that Summit runs here.
    if (health) {
        const Json answer = {{"ok", true}, {"server", "Summit"}, {"tools", server.ToolCount()}};
        return Response(200, "application/json", answer.dump() + "\n", keepAlive);
    }
    if (request.method == "GET")
        return Response(405, "text/plain", "Summit: no event stream; POST requests\n", keepAlive, "Allow: POST, DELETE\r\n");
    // Sessions (#648): each initialize starts one; a client names it in
    // Mcp-Session-Id, and DELETE ends it (its agent tabs close).
    auto& clients = Clients::Shared();
    const int64_t now = SteadySeconds();
    clients.Expire(now);
    std::string session;
    if (auto field = request.headers.find("mcp-session-id"); field != request.headers.end()) session = Trim(field->second);
    if (request.method == "DELETE") {
        if (!session.empty()) clients.End(session);
        return Response(200, { }, { }, keepAlive);
    }
    if (request.method != "POST") return Response(405, "text/plain", "Summit: use POST\n", keepAlive, "Allow: POST\r\n");
    Caller caller { {}, {}, request.peer, {} };
    const Json body = Json::parse(request.body, nullptr, false);
    if (body.is_object() && body.value("method", "") == "initialize") {
        std::string name;
        if (auto params = body.find("params"); params != body.end() && params->is_object())
            if (auto info = params->find("clientInfo"); info != params->end() && info->is_object())
                if (auto field = info->find("name"); field != info->end() && field->is_string()) name = *field;
        session = clients.Begin(name, request.peer, now);
        caller = *clients.Find(session);
    } else if (!session.empty()) {
        // An unknown session (Summit restarted, or it ended): the client
        // initializes again, as the protocol says.
        auto found = clients.Find(session);
        if (!found) return Response(404, "application/json", "{\"error\":\"unknown session: initialize again\"}\n", keepAlive);
        caller = *found;
        clients.Touch(session, now);
    }
    // A session the user stopped is refused; approval is asked at initialize.
    if (!caller.session.empty() && clients.Denied(caller.session))
        return Response(403, "application/json", "{\"error\":\"the user stopped this client (Summit)\"}\n", keepAlive);
    if (options.approve && !caller.session.empty() && clients.NeedsApproval(caller.session, options.askLocalClients, now)) {
        caller.gone = request.gone;
        const bool allowed = options.approve(caller);
        caller.gone = {};
        if (!allowed)
            return Response(403, "application/json", clients.Denied(caller.session)
                    ? "{\"error\":\"the user did not allow this client (Summit)\"}\n"
                    : "{\"error\":\"Summit's question about this client closed without an answer: connect again to be asked again\"}\n", keepAlive);
    }
    // Requests without a session (older clients): only from this computer
    // when clients are asked about.
    if (options.approve && caller.session.empty() && !LocalAddress(request.peer))
        return Response(403, "application/json", "{\"error\":\"initialize a session first\"}\n", keepAlive);
    SetCurrentCaller(caller);
    const std::string answer = server.Handle(request.body);
    SetCurrentCaller({});
    const std::string header = "Mcp-Session-Id: " + (caller.session.empty() ? std::string("summit") : caller.session) + "\r\n";
    if (answer.empty()) return Response(202, { }, { }, keepAlive, header);
    return Response(200, "application/json", answer, keepAlive, header);
}

namespace {
// A connection whose request is being answered. The question about its client
// can outlive the request, and looks from another thread.
struct Waiting {
    std::mutex lock;
    Socket socket = kNoSocket; // none once it is answered
    bool gone()
    {
        std::lock_guard guard(lock);
        if (socket == kNoSocket) return true;
        pollfd wait { socket, POLLIN, 0 };
        if (Poll(&wait, 1, 0) <= 0) return false;
        // Closed or broken; a next request that is there already is neither.
        char next;
        const auto got = recv(socket, &next, 1, MSG_PEEK);
        return !got || (got < 0 && !Interrupted());
    }
    void answered()
    {
        std::lock_guard guard(lock);
        socket = kNoSocket;
    }
};
}

struct HttpServer::State {
    std::atomic<bool> running { false };
    std::atomic<Socket> listener { kNoSocket };
    std::atomic<uint64_t> requests { 0 };
    mutable std::mutex lock;
    std::string lastPeer;
    // Stop() writes to it: the server's threads wait for their sockets and
    // this, without waking four times a second to look at running (#621).
    Socket stop[2] { kNoSocket, kNoSocket };
    ~State()
    {
        for (Socket end : stop)
            if (end != kNoSocket) Close(end);
    }
};

HttpServer::HttpServer(std::shared_ptr<Server> server, HttpOptions options)
    : fServer(std::move(server)), fOptions(std::move(options))
{
}

HttpServer::~HttpServer()
{
    Stop();
}

std::string HttpServer::Start()
{
    if (IsRunning()) return { };
    if (fOptions.token.empty() && !fOptions.handler) return "no access token";
    PrepareSockets();
    const Socket fd = OpenSocket(SOCK_STREAM);
    if (fd == kNoSocket) return ErrorText(LastError());
    // Processes Summit starts (the engine's, a restarted Summit) must not
    // keep the port.
    NotInherited(fd);
    SetOption(fd, SOL_SOCKET, kListenOption);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_port = htons(fOptions.port);
    if (inet_pton(AF_INET, fOptions.address.c_str(), &address.sin_addr) != 1) {
        Close(fd);
        return "not an IPv4 address: " + fOptions.address;
    }
    // A server just stopped closes its socket within a quarter of a second.
    // Sleeping may change errno (it does on macOS), so keep bind's.
    int failure = 0;
    for (int attempt = 0; attempt < 8; ++attempt) {
        failure = bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 ? 0 : LastError();
        if (!AddressInUse(failure)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (!failure && listen(fd, 16) < 0) failure = LastError();
    if (failure) {
        const std::string error = AddressInUse(failure) ? "port " + std::to_string(fOptions.port) + " is in use"
            : ErrorText(failure);
        Close(fd);
        return error;
    }
    socklen_t length = sizeof(address);
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) == 0) fBoundPort = ntohs(address.sin_port);
    auto state = std::make_shared<State>();
    state->listener = fd;
    if (!MakeSignal(state->stop)) {
        const int error = LastError();
        Close(fd);
        return ErrorText(error);
    }
    for (Socket end : state->stop)
        if (end != kNoSocket) NotInherited(end);
    state->running = true;
    fState = state;
    std::thread([state, server = fServer, options = fOptions] {
        while (state->running) {
            pollfd waits[] { { state->listener, POLLIN, 0 }, { state->stop[0], POLLIN, 0 } };
            const int ready = Poll(waits, 2, -1);
            if (!state->running) break;
            if (ready <= 0 || !(waits[0].revents & POLLIN)) continue;
            sockaddr_in peer {};
            socklen_t peerLength = sizeof(peer);
            const Socket connection = accept(state->listener, reinterpret_cast<sockaddr*>(&peer), &peerLength);
            if (connection == kNoSocket) {
                // Too many open files: the client still waits, so don't spin.
                pollfd stop { state->stop[0], POLLIN, 0 };
                if (!Interrupted()) Poll(&stop, 1, 100);
                continue;
            }
            NotInherited(connection);
            SetOption(connection, IPPROTO_TCP, TCP_NODELAY);
            char name[INET_ADDRSTRLEN] = "?";
            inet_ntop(AF_INET, &peer.sin_addr, name, sizeof(name));
            const std::string peerName = std::string(name) + ":" + std::to_string(ntohs(peer.sin_port));
            const std::string peerAddress = name;
            std::thread([state, server, options, connection, peerName, peerAddress] {
                std::string buffer;
                bool keepAlive = true;
                while (keepAlive && state->running) {
                    HttpRequest request;
                    int parsed = ParseHttpRequest(buffer, request);
                    while (parsed == 0 && state->running) {
                        pollfd waits[] { { connection, POLLIN, 0 }, { state->stop[0], POLLIN, 0 } };
                        // Stop() wakes it; an idle connection closes after kIdleMilliseconds.
                        int ready = 0;
                        const auto since = std::chrono::steady_clock::now();
                        do ready = Poll(waits, 2, kIdleMilliseconds);
                        while (ready < 0 && Interrupted());
                        if (ready <= 0 || !state->running || !(waits[0].revents & (POLLIN | POLLHUP | POLLERR))) {
                            const int error = ready < 0 ? LastError() : 0;
                            const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since).count();
                            // An idle one closes; long before its time it was no idle one.
                            if (state->running && (ready || waited + 1000 < kIdleMilliseconds))
                                NoteDropped("waiting", error, waits[0].revents, waited);
                            parsed = -1;
                            break;
                        }
                        char chunk[65536];
                        const auto got = recv(connection, chunk, sizeof(chunk), 0);
                        if (got < 0 && Interrupted()) continue; // a signal, not the end
                        if (got < 0) NoteDropped("reading", LastError(), waits[0].revents, 0);
                        if (got <= 0) { parsed = -1; break; }
                        buffer.append(chunk, static_cast<size_t>(got));
                        parsed = ParseHttpRequest(buffer, request);
                    }
                    if (parsed != 1) {
                        if (parsed < 0 && !buffer.empty())
                            SendAll(connection, Response(400, "text/plain", "Summit: bad request\n", false));
                        break;
                    }
                    {
                        std::lock_guard lock(state->lock);
                        state->lastPeer = peerName;
                    }
                    request.peer = peerAddress;
                    ++state->requests;
                    auto waiting = std::make_shared<Waiting>();
                    waiting->socket = connection;
                    request.gone = [waiting] { return waiting->gone(); };
                    const std::string answer = options.handler ? options.handler(request, keepAlive)
                        : RespondHttp(*server, options, request, keepAlive);
                    waiting->answered();
                    if (!SendAll(connection, answer)) {
                        NoteDropped("answering", LastError(), 0, 0);
                        break;
                    }
                }
                Close(connection);
            }).detach();
        }
        const Socket listener = state->listener.exchange(kNoSocket);
        if (listener != kNoSocket) Close(listener);
    }).detach();
    return { };
}

void HttpServer::Stop()
{
    if (!fState) return;
    fState->running = false;
    Signal(fState->stop);
    fState.reset();
}

bool HttpServer::IsRunning() const
{
    return fState && fState->running;
}

uint64_t HttpServer::RequestCount() const
{
    return fState ? fState->requests.load() : 0;
}

std::string HttpServer::LastPeer() const
{
    if (!fState) return { };
    std::lock_guard lock(fState->lock);
    return fState->lastPeer;
}
}
