// Summit for Linux: CPU sampling for the MCP tool profile (Profiler.h).
#include "common/Profiler.h"

#include "common/McpTools.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <dlfcn.h>
#include <glib.h>
#include <map>
#include <memory>
#include <set>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>

namespace summit::desktop::profiler {

using summit::mcp::Json;

namespace {

// libdw's interface, declared here: it is loaded when asked, so neither the
// build nor the package needs elfutils' headers.
struct Dwfl;
struct Dwfl_Module;
struct Dwfl_Frame;
struct Elf;
using Addr = uint64_t;
struct DwflCallbacks {
    int (*findElf)(Dwfl_Module*, void**, const char*, Addr, char**, Elf**);
    int (*findDebuginfo)(Dwfl_Module*, void**, const char*, Addr, const char*, const char*, uint32_t, char**);
    int (*sectionAddress)(Dwfl_Module*, void**, const char*, Addr, const char*, uint32_t, const void*, Addr*);
    char** debuginfoPath;
};

struct Libdw {
    bool loaded = false;
    std::string problem;
    Dwfl* (*begin)(const DwflCallbacks*) = nullptr;
    void (*end)(Dwfl*) = nullptr;
    int (*procReport)(Dwfl*, pid_t) = nullptr;
    int (*reportEnd)(Dwfl*, int (*)(Dwfl_Module*, void*, const char*, Addr, void*), void*) = nullptr;
    int (*procAttach)(Dwfl*, pid_t, bool) = nullptr;
    int (*getthreadFrames)(Dwfl*, pid_t, int (*)(Dwfl_Frame*, void*), void*) = nullptr;
    bool (*framePc)(Dwfl_Frame*, Addr*, bool*) = nullptr;
    Dwfl_Module* (*addrModule)(Dwfl*, Addr) = nullptr;
    const char* (*moduleAddrName)(Dwfl_Module*, Addr) = nullptr;
    const char* (*moduleInfo)(Dwfl_Module*, void***, Addr*, Addr*, Addr*, Addr*, const char**, const char**) = nullptr;
    const char* (*errmsg)(int) = nullptr;
    void* findElf = nullptr;
    void* findDebuginfo = nullptr;
};

const Libdw& Lib()
{
    static const Libdw lib = [] {
        Libdw lib;
        void* handle = dlopen("libdw.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!handle) {
            lib.problem = "elfutils' libdw.so.1 is not installed (Debian/Ubuntu libdw1, Fedora elfutils-libs): it unwinds the stacks";
            return lib;
        }
        bool complete = true;
        auto symbol = [&](auto& function, const char* name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(handle, name));
            complete = complete && function;
        };
        symbol(lib.begin, "dwfl_begin");
        symbol(lib.end, "dwfl_end");
        symbol(lib.procReport, "dwfl_linux_proc_report");
        symbol(lib.reportEnd, "dwfl_report_end");
        symbol(lib.procAttach, "dwfl_linux_proc_attach");
        symbol(lib.getthreadFrames, "dwfl_getthread_frames");
        symbol(lib.framePc, "dwfl_frame_pc");
        symbol(lib.addrModule, "dwfl_addrmodule");
        symbol(lib.moduleAddrName, "dwfl_module_addrname");
        symbol(lib.moduleInfo, "dwfl_module_info");
        symbol(lib.errmsg, "dwfl_errmsg");
        lib.findElf = dlsym(handle, "dwfl_linux_proc_find_elf");
        lib.findDebuginfo = dlsym(handle, "dwfl_standard_find_debuginfo");
        complete = complete && lib.findElf && lib.findDebuginfo;
        if (!complete)
            lib.problem = "libdw.so.1 lacks the unwinder (elfutils 0.158 or newer is needed)";
        lib.loaded = complete;
        return lib;
    }();
    return lib;
}

std::string LastError(const Libdw& lib)
{
    const char* message = lib.errmsg(-1);
    return message ? message : "unknown";
}

struct Walk {
    const Libdw* lib;
    size_t depth;
    std::vector<Addr> pcs;
};

int TakeFrame(Dwfl_Frame* frame, void* data)
{
    auto* walk = static_cast<Walk*>(data);
    Addr pc = 0;
    bool activation = false;
    if (!walk->lib->framePc(frame, &pc, &activation))
        return 1;
    // A return address points after its call: look up the call.
    walk->pcs.push_back(activation || walk->pcs.empty() ? pc : pc - 1);
    return walk->pcs.size() >= walk->depth ? 1 : 0;
}

std::string Demangle(const char* name)
{
    int status = 0;
    char* plain = abi::__cxa_demangle(name, nullptr, nullptr, &status);
    if (!plain)
        return name;
    std::string result = plain;
    free(plain);
    // Templates and argument lists make long names; air/OS's are the
    // exported names, short.
    if (result.size() > 160)
        result = result.substr(0, 157) + "...";
    return result;
}

double Percent(uint64_t part, uint64_t whole)
{
    return whole ? std::round(1000.0 * part / whole) / 10 : 0.0;
}

Json ViaHelper(const Options& options)
{
    // Yama lets ancestors trace; Summit's own process is sampled by a child
    // it names as its tracer once it has started.
    std::vector<std::string> argv = { "/proc/self/exe", "--mcp-profile", std::to_string(options.pid), std::to_string(options.seconds),
        std::to_string(options.intervalMicros), std::to_string(options.depth) };
    for (int thread : options.threads)
        argv.push_back(std::to_string(thread));
    std::vector<char*> pointers;
    for (auto& argument : argv)
        pointers.push_back(argument.data());
    pointers.push_back(nullptr);
    GPid child = 0;
    gint inFd = -1, outFd = -1;
    GError* error = nullptr;
    if (!g_spawn_async_with_pipes(nullptr, pointers.data(), nullptr, static_cast<GSpawnFlags>(G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDERR_TO_DEV_NULL),
            nullptr, nullptr, &child, &inFd, &outFd, nullptr, &error)) {
        Json failed = { { "error", std::string("the profiler helper could not start: ") + (error ? error->message : "") } };
        g_clear_error(&error);
        return failed;
    }
    prctl(PR_SET_PTRACER, static_cast<unsigned long>(child), 0, 0, 0);
    // The helper waits for this byte, so it attaches only once it may.
    const char go = 1;
    if (write(inFd, &go, 1) != 1) { }
    close(inFd);
    std::string all;
    char buffer[65536];
    for (ssize_t n; (n = read(outFd, buffer, sizeof(buffer))) > 0;)
        all.append(buffer, static_cast<size_t>(n));
    close(outFd);
    int status = 0;
    waitpid(child, &status, 0);
    g_spawn_close_pid(child);
    prctl(PR_SET_PTRACER, 0, 0, 0, 0);
    Json result = Json::parse(all, nullptr, false);
    if (!result.is_object())
        return { { "error", "the profiler helper answered nothing (exit " + std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : -1) + ")" } };
    return result;
}

} // namespace

Json Profile(const Options& options)
{
    if (options.pid == getpid())
        return ViaHelper(options);
    const Libdw& lib = Lib();
    if (!lib.loaded)
        return { { "error", lib.problem } };

    static char* debuginfoPath = nullptr;
    DwflCallbacks callbacks {};
    callbacks.findElf = reinterpret_cast<decltype(callbacks.findElf)>(lib.findElf);
    callbacks.findDebuginfo = reinterpret_cast<decltype(callbacks.findDebuginfo)>(lib.findDebuginfo);
    callbacks.debuginfoPath = &debuginfoPath;
    std::unique_ptr<Dwfl, void (*)(Dwfl*)> dwfl(lib.begin(&callbacks), lib.end);
    if (!dwfl)
        return { { "error", "libdw: " + LastError(lib) } };
    if (lib.procReport(dwfl.get(), options.pid) != 0)
        return { { "error", "cannot read the libraries of process " + std::to_string(options.pid) + ": " + LastError(lib) } };
    lib.reportEnd(dwfl.get(), nullptr, nullptr);
    if (lib.procAttach(dwfl.get(), options.pid, false) != 0)
        return { { "error", "cannot attach to process " + std::to_string(options.pid) + ": " + LastError(lib) } };

    const std::set<int> wanted(options.threads.begin(), options.threads.end());
    struct Sampled {
        std::string name;
        uint64_t samples = 0;
        uint64_t startTicks = 0, endTicks = 0;
        bool seen = false;
    };
    std::map<int, Sampled> threads;
    for (const auto& [tid, stat] : mcpx::Threads(options.pid)) {
        if (!wanted.empty() && !wanted.count(tid))
            continue;
        Sampled& sampled = threads[tid];
        sampled.name = stat.comm;
        sampled.startTicks = sampled.endTicks = stat.ticks;
    }
    if (threads.empty())
        return { { "error", "process " + std::to_string(options.pid) + " has no such thread (or is gone)" } };

    // Stacks by thread: one per sample.
    std::vector<std::pair<int, std::vector<Addr>>> stacks;
    uint64_t failed = 0;
    std::string failure;
    const auto started = std::chrono::steady_clock::now();
    const auto until = started + std::chrono::microseconds(static_cast<int64_t>(options.seconds * 1e6));
    const auto interval = std::chrono::microseconds(options.intervalMicros);
    uint64_t ticks = 0;
    while (std::chrono::steady_clock::now() < until) {
        const auto tickStarted = std::chrono::steady_clock::now();
        ++ticks;
        const auto now = mcpx::Threads(options.pid);
        if (now.empty())
            break;
        for (const auto& [tid, stat] : now) {
            if (!wanted.empty() && !wanted.count(tid))
                continue;
            Sampled& sampled = threads[tid];
            if (sampled.name.empty()) {
                sampled.name = stat.comm;
                sampled.startTicks = stat.ticks;
            }
            sampled.endTicks = stat.ticks;
            // On the CPU now (the kernel's R): where it runs.
            if (stat.state != 'R')
                continue;
            Walk walk { &lib, static_cast<size_t>(options.depth), {} };
            lib.getthreadFrames(dwfl.get(), tid, TakeFrame, &walk);
            if (walk.pcs.empty()) {
                ++failed;
                failure = LastError(lib);
                continue;
            }
            ++sampled.samples;
            stacks.emplace_back(tid, std::move(walk.pcs));
        }
        const auto next = tickStarted + interval;
        if (next > std::chrono::steady_clock::now())
            std::this_thread::sleep_until(std::min(next, until));
    }
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    if (stacks.empty() && failed)
        return { { "error", "no stack could be read (" + failure + "): the system may not let Summit trace process " + std::to_string(options.pid) } };

    // Names: the symbol at each address (exported or in the symbol table),
    // else the library and offset.
    struct Place {
        std::string function, image;
    };
    std::unordered_map<Addr, Place> places;
    auto place = [&](Addr pc) -> const Place& {
        auto found = places.find(pc);
        if (found != places.end())
            return found->second;
        Place where;
        if (Dwfl_Module* module = lib.addrModule(dwfl.get(), pc)) {
            Addr start = 0;
            const char* path = lib.moduleInfo(module, nullptr, &start, nullptr, nullptr, nullptr, nullptr, nullptr);
            const char* slash = path ? strrchr(path, '/') : nullptr;
            where.image = slash ? slash + 1 : (path ? path : "?");
            if (const char* name = lib.moduleAddrName(module, pc))
                where.function = Demangle(name);
            else {
                char offset[32];
                snprintf(offset, sizeof(offset), "+0x%llx", static_cast<unsigned long long>(pc - start));
                where.function = where.image + offset;
            }
        } else {
            char address[32];
            snprintf(address, sizeof(address), "0x%llx", static_cast<unsigned long long>(pc));
            where.image = "(JIT or unknown)";
            where.function = std::string(address) + " (JIT or unknown)";
        }
        return places.emplace(pc, std::move(where)).first->second;
    };

    std::map<std::string, uint64_t> self, inclusive, images;
    std::map<int, std::map<std::string, uint64_t>> selfByThread;
    for (const auto& [tid, pcs] : stacks) {
        const Place& top = place(pcs.front());
        ++self[top.function];
        ++images[top.image];
        ++selfByThread[tid][top.function];
        std::set<std::string> onStack;
        for (Addr pc : pcs)
            onStack.insert(place(pc).function);
        for (const auto& function : onStack)
            ++inclusive[function];
    }
    const uint64_t total = stacks.size();
    auto topList = [total](const std::map<std::string, uint64_t>& counts, size_t limit) {
        std::vector<std::pair<std::string, uint64_t>> sorted(counts.begin(), counts.end());
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        Json list = Json::array();
        for (size_t i = 0; i < sorted.size() && i < limit; ++i)
            list.push_back({ { "function", sorted[i].first }, { "samples", sorted[i].second }, { "percent", Percent(sorted[i].second, total) } });
        return list;
    };
    std::vector<std::pair<uint64_t, int>> busiest;
    for (const auto& [tid, sampled] : threads)
        busiest.emplace_back(sampled.samples, tid);
    std::sort(busiest.rbegin(), busiest.rend());
    const double tick = static_cast<double>(sysconf(_SC_CLK_TCK));
    Json perThread = Json::array();
    for (const auto& [samples, tid] : busiest) {
        if (!samples)
            break;
        const Sampled& sampled = threads[tid];
        Json entry = { { "thread", tid }, { "name", sampled.name }, { "samples", samples }, { "percent", Percent(samples, total) } };
        if (sampled.endTicks > sampled.startTicks && tick > 0)
            entry["cpuSeconds"] = (sampled.endTicks - sampled.startTicks) / tick;
        entry["top"] = topList(selfByThread[tid], 6);
        perThread.push_back(entry);
    }
    Json result = { { "pid", options.pid }, { "seconds", elapsed }, { "intervalMicros", options.intervalMicros }, { "ticks", ticks },
        { "stackDepth", options.depth }, { "samples", total }, { "threadsSampled", threads.size() }, { "self", topList(self, 40) },
        { "byImage", topList(images, 15) }, { "threads", perThread } };
    if (options.depth > 1)
        result["inclusive"] = topList(inclusive, 40);
    if (failed)
        result["unreadStacks"] = failed;
    if (!total)
        result["note"] = "no thread ran on a CPU when sampled: the process was idle";
    return result;
}

int HelperMain(int argc, char** argv)
{
    if (argc < 6) {
        std::printf("%s\n", Json { { "error", "usage: --mcp-profile PID SECONDS INTERVAL_US DEPTH [TID...]" } }.dump().c_str());
        return 2;
    }
    // Wait until the parent allows tracing (PR_SET_PTRACER).
    char go = 0;
    if (read(0, &go, 1) != 1) { }
    Options options;
    options.pid = atoi(argv[2]);
    options.seconds = std::clamp(atof(argv[3]), 0.1, 60.0);
    options.intervalMicros = std::clamp(atoi(argv[4]), 100, 1000000);
    options.depth = std::clamp(atoi(argv[5]), 1, 64);
    for (int i = 6; i < argc; ++i)
        options.threads.push_back(atoi(argv[i]));
    std::printf("%s\n", Profile(options).dump(-1, ' ', false, Json::error_handler_t::replace).c_str());
    return 0;
}

} // namespace summit::desktop::profiler
