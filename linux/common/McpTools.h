// Summit for Linux: what the MCP tools share across files (Mcp.cpp,
// McpPageTools.cpp, McpBrowserTools.cpp). Internal to the MCP server.
#pragma once

#include "core/Mcp.h"
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace summit::desktop {

class Browser;
class Tab;
class Window;

namespace mcpx {

using summit::mcp::Json;

// Runs start on the main loop and waits for its answer (start may answer
// later, from a callback), at most timeoutMs; a hung main thread is a tool
// error, not a wait.
Json OnMain(std::function<void(std::function<void(Json)> reply, std::function<void(std::string)> fail)> start, int timeoutMs = 10000);
// A synchronous step on the main loop.
Json Sync(std::function<Json()> fn, int timeoutMs = 10000);

// Whether the tools reach private windows (Preferences › Developer).
extern bool gPrivateAllowed;
std::string TabId(const Window&, const Tab&);
Window* FrontWindow(Browser&);
// "2.5" (window 2, tab 5), "5" (tab 5 in any window), "" (the front
// window's shown tab). Main loop only; a tool error when there is none.
Tab& ResolveTab(Browser&, const std::string& id);
std::string CurrentURL(const Tab&);
// One touchpad wheel event of dy view pixels (down) at the middle of the
// tab's view, or the gesture's end. Main loop only.
void WheelStep(Tab&, double dy, bool end);

// /proc.
std::string ReadFile(const std::string& path, size_t limit = 1 << 20);
struct ProcStat {
    int pid = 0, parent = 0;
    std::string comm;
    char state = '?';
    uint64_t ticks = 0; // utime + stime
};
// Summit and every process it started (the engine's, through bwrap).
std::vector<ProcStat> SummitProcesses();
// browser, web, network, gpu, sandbox or other.
std::string Role(const ProcStat&);
Json ProcessJson(const ProcStat&);
// The "pid" argument (default Summit's own), checked to be Summit's.
int ProcessArgument(const Json& arguments);
std::map<int, ProcStat> Threads(int pid);

} // namespace mcpx

namespace mcp_tools {
// The page tools on the Web Inspector protocol (McpPageTools.cpp).
void RegisterPageTools(summit::mcp::Server&, Browser&);
// The browser's own data and settings, and the system (McpBrowserTools.cpp).
void RegisterBrowserTools(summit::mcp::Server&, Browser&);
}

} // namespace summit::desktop
