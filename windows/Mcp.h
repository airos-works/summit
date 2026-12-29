#pragma once

#include "Browser.h"
#include "core/McpHttp.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace summit::win {

// The debugging server (docs/mcp.md, #738): its settings are the profile's,
// Preferences > Developer. Main thread only; the tools (McpTools.cpp) run on
// the server's threads and come here for each step.
class McpService {
public:
    explicit McpService(Application&);
    ~McpService();
    // Starts, stops or restarts the server as the settings say.
    void apply();
    bool running() const { return m_http && m_http->IsRunning(); }
    std::wstring status() const;
    std::wstring clientConfiguration() const;
    void newToken();

    // What the address field says while a client uses the browser, else "".
    std::wstring description(const Window&) const;
    // The client that acts in a tab, or whose own tab it is.
    struct Control {
        std::string session, client;
        bool agentTab = false;
    };
    std::optional<Control> control(const Tab&) const;
    // Ends the session that has the tab, and closes the session's own tabs.
    void stop(const Tab&);
    void controlChanged();

private:
    uint16_t port() const;
    static bool ask(const mcp::Caller&);
    Application& m_app;
    std::shared_ptr<mcp::Server> m_server;
    std::unique_ptr<mcp::HttpServer> m_http;
    std::string m_error;
    UINT_PTR m_timer = 0;
    bool m_kept = false;
};

// What the tools share (Mcp.cpp).
namespace mcpx {
using mcp::Json;
// Runs start on the main thread and waits for its answer, which a callback may
// give later; a main thread that hangs is a tool error, not a wait.
Json onMainWait(std::function<void(std::function<void(Json)> reply, std::function<void(std::string)> fail)> start, int milliseconds = 10000);
Json sync(std::function<Json()>, int milliseconds = 10000);
std::string tabName(const Tab&);
// A window the tools may see: not a private one, unless allowed.
bool reachable(const Window&);
bool reachable(const Tab&); // not off the record (#902), unless the tools may see private windows
Window* frontWindow();
// "2.5" (window 2, tab 5), "5", or "" for the front window's shown tab.
// Notes that the client acts in it. A tool error when there is none.
Tab& resolveTab(const std::string& name);
}

// McpTools.cpp
void addTools(mcp::Server&);
}
