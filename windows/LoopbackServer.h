#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace summit::win {

struct LoopbackRequest {
    // Header names in lower case.
    std::string method, path, body;
    std::map<std::string, std::string> headers;
};

struct LoopbackResponse {
    int status = 404;
    std::vector<std::pair<std::string, std::string>> headers;
    // One of them: text, bytes that stay (a resource), or a file.
    std::string body;
    std::string_view fixed {};
    std::filesystem::path file {};
    uint64_t fileSize = 0;
};

// A small HTTP server for this computer only, on 127.0.0.1 and a port of its
// own: what other ports hand the engine through a URL scheme (the page
// translator's files), and tools that talk to Summit. Any program of the
// person can connect, so a handler asks for a secret. Requests that name
// another host are refused: a web page cannot come in under a name of its own.
class LoopbackServer {
public:
    // Called on threads of the server, also a moment after it is gone: it
    // may refer only to what it shares.
    using Handler = std::function<LoopbackResponse(const LoopbackRequest&)>;
    explicit LoopbackServer(Handler, size_t mostBody = 0);
    ~LoopbackServer();
    // 0 when it could not start.
    uint16_t port() const { return fPort; }

private:
    struct State;
    std::shared_ptr<State> fState;
    uint16_t fPort = 0;
};
}
