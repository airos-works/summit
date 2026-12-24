#include "Processes.h"

#include "Browser.h"
#include <algorithm>
#include <tlhelp32.h>

namespace summit::win {
// Kernel and user time, in units of 100 ns.
uint64_t processTime(HANDLE process, uint64_t* created)
{
    FILETIME start {}, end {}, kernel {}, user {};
    if (!process || !GetProcessTimes(process, &start, &end, &kernel, &user)) return 0;
    if (created) *created = ticks(start);
    return ticks(kernel) + ticks(user);
}

Handle openProcess(DWORD id) { return Handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id)); }

// Summit, and every process it and they started.
std::vector<Process> processes()
{
    std::vector<Process> all, ours;
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry { sizeof(entry) };
    if (snapshot.get() != INVALID_HANDLE_VALUE)
        for (auto more = Process32FirstW(snapshot.get(), &entry); more; more = Process32NextW(snapshot.get(), &entry))
            all.push_back({ entry.th32ProcessID, entry.th32ParentProcessID, entry.cntThreads, utf8(entry.szExeFile) });
    for (const auto& process : all) if (process.id == GetCurrentProcessId()) ours.push_back(process);
    for (size_t i = 0; i < ours.size(); ++i) {
        uint64_t parentStart = 0;
        processTime(openProcess(ours[i].id).get(), &parentStart);
        for (const auto& process : all) {
            if (process.parent != ours[i].id || std::ranges::find(ours, process.id, &Process::id) != ours.end()) continue;
            // A number that was used again is not the parent's.
            uint64_t start = 0;
            processTime(openProcess(process.id).get(), &start);
            if (start >= parentStart) ours.push_back(process);
        }
    }
    return ours;
}

const char* role(const Process& process)
{
    if (process.id == GetCurrentProcessId()) return "browser";
    if (process.name == "WebKitWebProcess.exe") return "web";
    if (process.name == "WebKitNetworkProcess.exe") return "network";
    if (process.name == "WebKitGPUProcess.exe") return "gpu";
    if (process.name == "tor.exe" || process.name == "lyrebird.exe") return "tor";
    if (process.name == "summit-rclone.exe") return "sync";
    return "other";
}
}
