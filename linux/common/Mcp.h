// Summit for Linux: the built-in MCP server (docs/mcp.md), as air/OS's
// McpService: a debugging client such as Claude Code looks inside the
// running browser on the machine that shows a problem. Off unless
// Preferences › Developer turns it on (profile "mcpEnabled"; the testing
// switches SUMMIT_MCP, SUMMIT_MCP_PORT, SUMMIT_MCP_TOKEN, SUMMIT_MCP_LOCAL,
// SUMMIT_MCP_PRIVATE override it for test copies).
//
// The protocol and its HTTP transport are the shared core's (core/Mcp,
// core/McpHttp: POST /mcp with "Authorization: Bearer <token>"). The tools
// are Linux's: windows and tabs, navigation, screenshots, scripts and the
// DOM, real pointer and key input (WPE events), downloads, extensions, the
// protections, Summit's and the engine's processes, their threads, memory
// and CPU (/proc), the graphics stack, the environment and a log of
// everything written to standard error since the server started.
//
// Tools run on the server's connection threads; what belongs to the
// browser is asked of the main loop with a timeout, so a hung main thread
// is reported rather than waited on.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace summit::mcp {
class Server;
class HttpServer;
}

namespace summit::desktop {

class Browser;

class McpService {
public:
    explicit McpService(Browser&);
    ~McpService();

    // The profile's settings (or the environment's) changed: the server
    // starts, stops or listens again.
    void apply();
    // A new random token (64 hex digits), saved in the profile; clients with
    // the old one can no longer connect.
    void newToken();

    bool running() const;
    // The settings in force, with where they come from.
    bool enabled() const;
    uint16_t port() const;
    bool localOnly() const;
    bool privateWindows() const;
    std::string token() const;
    bool fromEnvironment() const;
    // For Preferences: "Listening on http://127.0.0.1:7790/mcp · 31 tools ·
    // 12 requests, last from 127.0.0.1", or why it is not.
    std::string status() const;
    // The client configuration: an mcpServers entry and a claude command.
    std::string clientConfiguration() const;
    // For the windows' badge (#488): "" when no client can connect.
    std::string remoteControlDescription() const;

private:
    void registerTools();
    std::string ensureToken();

    Browser& fBrowser;
    std::shared_ptr<summit::mcp::Server> fServer;
    std::unique_ptr<summit::mcp::HttpServer> fHttp;
    std::string fError;
    std::string fListening;
};

} // namespace summit::desktop
