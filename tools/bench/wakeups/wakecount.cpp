// wakecount SECONDS [PATTERN...]
// Counts, per team and per thread, how often a thread went from waiting to
// running (a "wakeup": switched in after it had blocked, not after it was
// preempted) during SECONDS, using the kernel's system profiler scheduling
// events (the ones scheduling_recorder records), and each team's CPU time
// (get_team_usage_info, user + kernel) over the same interval.
// Teams whose name contains a PATTERN get a per-thread breakdown.
// Build: x86_64-unknown-haiku-g++ -O2 --sysroot=SYSROOT -I SYSROOT/boot/system/develop/headers/private/system
//        -I SYSROOT/boot/system/develop/headers/private/kernel wakecount.cpp -o wakecount
#include <OS.h>
#include <system_profiler_defs.h>

extern "C" {
status_t _kern_system_profiler_start(struct system_profiler_parameters*);
status_t _kern_system_profiler_next_buffer(size_t bytesRead, uint64* _droppedEvents);
status_t _kern_system_profiler_stop();
}

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

struct ThreadRecord { team_id team = -1; std::string name; uint64 wakeups = 0, switches = 0; int lastOut = 0; };
struct TeamRecord { std::string name; bigtime_t cpuStart = -1, cpuEnd = -1; uint64 wakeups = 0, switches = 0; };

static std::map<thread_id, ThreadRecord> sThreads;
static std::map<team_id, TeamRecord> sTeams;
static bool sStop = false;

static bigtime_t TeamCPU(team_id team)
{
    team_usage_info usage;
    if (get_team_usage_info(team, B_TEAM_USAGE_SELF, &usage) != B_OK) return -1;
    return usage.user_time + usage.kernel_time;
}

static void Snapshot(bool end)
{
    int32 cookie = 0;
    team_info team;
    while (get_next_team_info(&cookie, &team) == B_OK) {
        auto& record = sTeams[team.team];
        if (record.name.empty()) {
            const char* name = team.args;
            const char* slash = std::strchr(name, ' ');
            std::string first(name, slash ? slash - name : std::strlen(name));
            if (auto pos = first.rfind('/'); pos != std::string::npos) first = first.substr(pos + 1);
            record.name = first;
        }
        (end ? record.cpuEnd : record.cpuStart) = TeamCPU(team.team);
        int32 threadCookie = 0;
        thread_info thread;
        while (get_next_thread_info(team.team, &threadCookie, &thread) == B_OK) {
            auto& t = sThreads[thread.thread];
            t.team = team.team;
            if (t.name.empty() || end) t.name = thread.name;
        }
    }
}

static void Process(const uint8* buffer, size_t size)
{
    const uint8* end = buffer + size;
    while (buffer < end) {
        auto* header = (const system_profiler_event_header*)buffer;
        buffer += sizeof(system_profiler_event_header);
        if (header->event == B_SYSTEM_PROFILER_BUFFER_END) break;
        switch (header->event) {
        case B_SYSTEM_PROFILER_TEAM_ADDED: {
            auto* event = (const system_profiler_team_added*)buffer;
            auto& team = sTeams[event->team];
            if (team.name.empty()) {
                std::string name = event->name;
                if (auto pos = name.rfind('/'); pos != std::string::npos) name = name.substr(pos + 1);
                team.name = name;
            }
            break;
        }
        case B_SYSTEM_PROFILER_THREAD_ADDED: {
            auto* event = (const system_profiler_thread_added*)buffer;
            auto& thread = sThreads[event->thread];
            thread.team = event->team;
            thread.name = event->name;
            break;
        }
        case B_SYSTEM_PROFILER_THREAD_SCHEDULED: {
            auto* event = (const system_profiler_thread_scheduled*)buffer;
            if (event->previous_thread != event->thread) {
                sThreads[event->previous_thread].lastOut = event->previous_thread_state;
                auto& in = sThreads[event->thread];
                in.switches++;
                // Switched in after it blocked (or first seen): a wakeup.
                // After a preemption (left READY) it is not.
                if (in.lastOut != B_THREAD_READY) in.wakeups++;
                in.lastOut = 0;
            }
            break;
        }
        }
        buffer += header->size;
    }
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: wakecount SECONDS [TEAM-NAME-PATTERN...]\n");
        return 2;
    }
    const double seconds = std::atof(argv[1]);
    Snapshot(false);
    const size_t areaSize = 16 * 1024 * 1024;
    system_profiler_buffer_header* header;
    area_id area = create_area("wakecount buffer", (void**)&header, B_ANY_ADDRESS, areaSize, B_NO_LOCK,
        B_READ_AREA | B_WRITE_AREA);
    if (area < 0) { std::fprintf(stderr, "create_area: %s\n", strerror(area)); return 1; }
    uint8* base = (uint8*)(header + 1);
    const size_t capacity = areaSize - (base - (uint8*)header);
    system_profiler_parameters parameters = {};
    parameters.buffer_area = area;
    parameters.flags = B_SYSTEM_PROFILER_TEAM_EVENTS | B_SYSTEM_PROFILER_THREAD_EVENTS | B_SYSTEM_PROFILER_SCHEDULING_EVENTS;
    parameters.locking_lookup_size = 64 * 1024;
    status_t error = _kern_system_profiler_start(&parameters);
    if (error != B_OK) { std::fprintf(stderr, "system_profiler_start: %s\n", strerror(error)); return 1; }
    const bigtime_t start = system_time(), deadline = start + bigtime_t(seconds * 1000000);
    uint64 dropped = 0;
    while (!sStop) {
        size_t bufferStart = header->start, bufferSize = header->size;
        if (bufferStart + bufferSize <= capacity) Process(base + bufferStart, bufferSize);
        else {
            size_t rest = bufferStart + bufferSize - capacity;
            Process(base + bufferStart, bufferSize - rest);
            Process(base, rest);
        }
        if (system_time() >= deadline) break;
        uint64 lost = 0;
        error = _kern_system_profiler_next_buffer(bufferSize, &lost);
        dropped += lost;
        if (error != B_OK && error != B_INTERRUPTED) { std::fprintf(stderr, "next_buffer: %s\n", strerror(error)); break; }
    }
    _kern_system_profiler_stop();
    const double elapsed = (system_time() - start) / 1e6;
    Snapshot(true);
    const team_id self = getpid();
    for (auto& [id, thread] : sThreads) {
        if (thread.team < 0) continue;
        auto& team = sTeams[thread.team];
        team.wakeups += thread.wakeups;
        team.switches += thread.switches;
    }
    std::vector<std::pair<team_id, TeamRecord*>> teams;
    for (auto& [id, team] : sTeams) if (id != self && id != 1) teams.emplace_back(id, &team);
    std::sort(teams.begin(), teams.end(), [](auto& a, auto& b) { return a.second->wakeups > b.second->wakeups; });
    std::printf("# %.1f s, %llu events dropped; wakeups = switched in after blocking\n", elapsed, (unsigned long long)dropped);
    std::printf("%-6s %-28s %10s %9s %10s %7s\n", "team", "name", "wakeups", "wakeups/s", "cpu_ms", "cpu_%");
    uint64 total = 0;
    for (auto& [id, team] : teams) {
        total += team->wakeups;
        if (!team->wakeups && (team->cpuEnd < 0 || team->cpuStart < 0 || team->cpuEnd == team->cpuStart)) continue;
        const double cpu = team->cpuEnd >= 0 && team->cpuStart >= 0 ? (team->cpuEnd - team->cpuStart) / 1000.0 : -1;
        std::printf("%-6d %-28.28s %10llu %9.2f %10.1f %7.3f\n", (int)id, team->name.c_str(), (unsigned long long)team->wakeups,
            team->wakeups / elapsed, cpu, cpu >= 0 ? cpu / 10.0 / elapsed : -1);
    }
    std::printf("# all user teams: %.1f wakeups/s\n", total / elapsed);
    for (int i = 2; i < argc; ++i) {
        for (auto& [id, team] : teams) {
            if (team->name.find(argv[i]) == std::string::npos) continue;
            std::printf("\n## threads of %d %s\n", (int)id, team->name.c_str());
            std::vector<ThreadRecord*> threads;
            for (auto& [tid, thread] : sThreads) if (thread.team == id && thread.wakeups) threads.push_back(&thread);
            std::sort(threads.begin(), threads.end(), [](auto* a, auto* b) { return a->wakeups > b->wakeups; });
            for (auto* thread : threads)
                std::printf("  %-32.32s %8llu %8.2f/s\n", thread->name.c_str(), (unsigned long long)thread->wakeups, thread->wakeups / elapsed);
        }
    }
    delete_area(area);
    return 0;
}
