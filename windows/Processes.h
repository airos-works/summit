#pragma once

#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Summit's own processes, for the Task Manager and the MCP tools.
namespace summit::win {
struct Process {
    DWORD id = 0, parent = 0, threads = 0;
    std::string name;
};

struct CloseIt {
    void operator()(HANDLE handle) const { if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, CloseIt>;

inline uint64_t ticks(FILETIME time) { return uint64_t(time.dwHighDateTime) << 32 | time.dwLowDateTime; }
// Kernel and user time, in units of 100 ns.
uint64_t processTime(HANDLE process, uint64_t* created = nullptr);
// To ask it only; none when it is gone.
Handle openProcess(DWORD id);
// Summit, and every process it and they started.
std::vector<Process> processes();
// "browser", "web", "network", "gpu", "tor", "sync" or "other".
const char* role(const Process&);
}
