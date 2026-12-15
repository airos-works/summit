// Summit for Linux: the MCP tool profile (air/OS's McpDebugHelper profile):
// samples where a process's threads run. Each tick the threads the kernel
// shows running are stopped for a moment and their stacks unwound by
// elfutils' libdw (loaded when asked: GStreamer brings it along, and there
// are no frame pointers to walk), with ptrace: Yama lets Summit trace the
// engine processes it started; its own process is sampled by a short
// helper (summit-gnome/kde --mcp-profile) that it names as its tracer.
#pragma once

#include "core/Mcp.h"
#include <string>
#include <vector>

namespace summit::desktop::profiler {

struct Options {
    int pid = 0;
    double seconds = 3;
    int intervalMicros = 5000;
    int depth = 12;
    std::vector<int> threads; // empty: all
};

// The report (air/OS's fields: samples, threadsSampled, self, inclusive,
// byImage, threads with their top functions), or {"error": ...}. Blocks for
// the sampling time; any thread but the main loop's.
summit::mcp::Json Profile(const Options&);

// argv: --mcp-profile PID SECONDS INTERVAL_US DEPTH [TID...]; prints the
// report as JSON. For main(), before anything else starts.
int HelperMain(int argc, char** argv);

} // namespace summit::desktop::profiler
