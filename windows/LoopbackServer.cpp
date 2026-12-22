#include <winsock2.h>
#include <ws2tcpip.h>
#include "LoopbackServer.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>

namespace summit::win {
namespace {
constexpr size_t kMostHeaders = 32768, kMostConnections = 32;

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
    return text;
}

std::string trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return std::string(text);
}

bool sendAll(SOCKET socket, std::string_view data)
{
    while (!data.empty()) {
        const int sent = send(socket, data.data(), int(std::min<size_t>(data.size(), 1 << 20)), 0);
        if (sent <= 0) return false;
        data.remove_prefix(size_t(sent));
    }
    return true;
}

const char* reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 405: return "Method Not Allowed";
    case 413: return "Content Too Large";
    case 500: return "Internal Server Error";
    default: return "Not Found";
    }
}

bool answer(SOCKET socket, const LoopbackResponse& response, bool head, bool close)
{
    const bool file = !response.file.empty();
    const uint64_t length = file ? response.fileSize : response.fixed.empty() ? response.body.size() : response.fixed.size();
    std::string text = "HTTP/1.1 " + std::to_string(response.status) + " " + reason(response.status) + "\r\nContent-Length: " + std::to_string(length)
        + (close ? "\r\nConnection: close\r\n" : "\r\n");
    for (const auto& [name, value] : response.headers) text += name + ": " + value + "\r\n";
    if (!sendAll(socket, text + "\r\n")) return false;
    if (head) return true;
    if (!file) return sendAll(socket, response.fixed.empty() ? std::string_view(response.body) : response.fixed);
    std::ifstream input(response.file, std::ios::binary);
    std::vector<char> buffer(1 << 18);
    for (uint64_t left = length; left;) {
        input.read(buffer.data(), std::streamsize(std::min<uint64_t>(left, buffer.size())));
        const auto count = input.gcount();
        if (count <= 0 || !sendAll(socket, { buffer.data(), size_t(count) })) return false;
        left -= uint64_t(count);
    }
    return true;
}
}

struct LoopbackServer::State {
    Handler handler;
    size_t mostBody = 0;
    std::string host;
    std::mutex mutex;
    std::set<SOCKET> connections;
    SOCKET listener = INVALID_SOCKET;
    bool stopping = false;

    void serve(SOCKET socket)
    {
        std::string data;
        std::array<char, 16384> buffer;
        auto more = [&] {
            const int count = recv(socket, buffer.data(), int(buffer.size()), 0);
            if (count <= 0) return false;
            data.append(buffer.data(), size_t(count));
            return true;
        };
        auto refuse = [&](int status) { answer(socket, { status, {}, {} }, false, true); };
        for (;;) {
            size_t end;
            while ((end = data.find("\r\n\r\n")) == data.npos) {
                if (data.size() > kMostHeaders) return refuse(400);
                if (!more()) return;
            }
            LoopbackRequest request;
            const auto head = data.substr(0, end);
            data.erase(0, end + 4);
            size_t at = head.find("\r\n");
            const auto line = head.substr(0, at);
            const auto first = line.find(' '), second = line.find(' ', first == line.npos ? first : first + 1);
            if (first == line.npos || second == line.npos || !line.substr(second + 1).starts_with("HTTP/1.")) return refuse(400);
            request.method = line.substr(0, first);
            request.path = line.substr(first + 1, second - first - 1);
            while (at != head.npos) {
                const auto next = head.find("\r\n", at + 2);
                const auto field = head.substr(at + 2, next == head.npos ? next : next - at - 2);
                if (const auto colon = field.find(':'); colon != field.npos)
                    request.headers[lower(field.substr(0, colon))] = trim(std::string_view(field).substr(colon + 1));
                at = next;
            }
            if (request.headers["host"] != host) return refuse(403);
            size_t length = 0;
            if (const auto& given = request.headers["content-length"]; !given.empty()) {
                const auto [rest, error] = std::from_chars(given.data(), given.data() + given.size(), length);
                if (error != std::errc() || rest != given.data() + given.size()) return refuse(400);
            }
            // Neither the engine nor a tool here sends chunks.
            if (length > mostBody || !request.headers["transfer-encoding"].empty()) return refuse(413);
            while (data.size() < length) if (!more()) return;
            request.body = data.substr(0, length);
            data.erase(0, length);
            const bool close = lower(request.headers["connection"]) == "close";
            LoopbackResponse response;
            try {
                response = handler(request);
            } catch (...) {
                response = { 500, {}, {} };
            }
            if (!answer(socket, response, request.method == "HEAD", close) || close) return;
        }
    }
};

LoopbackServer::LoopbackServer(Handler handler, size_t mostBody) : fState(std::make_shared<State>())
{
    static const bool started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    if (!started) return;
    fState->handler = std::move(handler);
    fState->mostBody = mostBody;
    const auto listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) return;
    const BOOL own = TRUE;
    setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&own), sizeof(own));
    SetHandleInformation(reinterpret_cast<HANDLE>(listener), HANDLE_FLAG_INHERIT, 0);
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) || listen(listener, SOMAXCONN)
        || getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size)) {
        closesocket(listener);
        return;
    }
    fPort = ntohs(address.sin_port);
    fState->listener = listener;
    fState->host = "127.0.0.1:" + std::to_string(fPort);
    std::thread([state = fState, listener] {
        for (;;) {
            const auto connection = accept(listener, nullptr, nullptr);
            if (connection == INVALID_SOCKET) return;
            SetHandleInformation(reinterpret_cast<HANDLE>(connection), HANDLE_FLAG_INHERIT, 0);
            const DWORD wait = 60000;
            setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof(wait));
            {
                std::lock_guard lock(state->mutex);
                if (state->stopping || state->connections.size() >= kMostConnections) {
                    closesocket(connection);
                    if (state->stopping) return;
                    continue;
                }
                state->connections.insert(connection);
            }
            std::thread([state, connection] {
                state->serve(connection);
                std::lock_guard lock(state->mutex);
                state->connections.erase(connection);
                closesocket(connection);
            }).detach();
        }
    }).detach();
}

LoopbackServer::~LoopbackServer()
{
    std::lock_guard lock(fState->mutex);
    fState->stopping = true;
    if (fState->listener != INVALID_SOCKET) closesocket(fState->listener);
    // Their threads see the end and close them.
    for (auto connection : fState->connections) shutdown(connection, SD_BOTH);
}
}
