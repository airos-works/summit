/*
 * Copyright (C) 2026 Summit contributors
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

// The web process's main thread runs the page: scripts, style, layout and
// paint recording. On phones with a prime core (Snapdragon 8+ Gen 1: one X2,
// three A710, four A510) Android's scheduler mostly left it on the middle
// cores, and on devices without the Performance Hint API (ADPF) an app has
// no other way to ask for more. Speedometer 3.1 on the OPPO Find N2 went from
// ~6.6 to ~8.6 with this thread on the X2 (summit#308). Firefox does the same
// for its style threads when ADPF is missing (bug 1850573).
//
// Only while the process shows a page (the engine says so through
// webkit_summit_web_process_has_visible_page) and Summit is in front (the
// process is in the top-app cpuset): every web process is bound as
// important, so all of them are top-app while Summit is, and a hidden tab's
// process must not share the core with the one on screen. Android resets
// every thread's affinity when it moves a process between cpusets, so a
// helper thread checks twice a second and pins again. Threads the main
// thread starts inherit its mask; the helper gives those every core again.
//
// Under light load the phone parks the prime core (WALT core control); the
// kernel then refuses a mask of only parked cores and breaks the pin, and the
// thread ran on the A510s: a Speedometer-style step that toggles one class
// took 2.7 ms against 1.5 ms on the middle cores. While the prime core is
// parked, the thread may use the next class too, and the scheduler keeps it
// on a middle core for as long as that mask allows, so while the page is busy
// the helper tries to pin it again every 50 ms, not every half second:
// Speedometer 11.49 against 11.39, five alternating rounds, every run ahead
// (only the prime core, without the fallback: 9.22). A new process loads its
// page at once (every cross-site navigation gets one), so until the page is
// first on screen the helper checks every 100 ms, not every 2 s: a Nuxt news
// page loaded in 326 against 382 ms, six alternating fresh-process loads, all
// faster. JavaScriptCore's compiler
// and collector helper threads, the canvas raster thread, the compositor and
// the tile painters get that class while the page is on screen (see
// jitCores() and isMiddleCoreThread()).

#include "MainThreadPlacement.h"

#include "Logging.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace MainThreadPlacement {

namespace {

int cpuCount()
{
    long count = sysconf(_SC_NPROCESSORS_CONF);
    return static_cast<int>(std::clamp<long>(count, 1, CPU_SETSIZE));
}

void setAll(cpu_set_t& set)
{
    CPU_ZERO(&set);
    for (int cpu = 0; cpu < cpuCount(); ++cpu)
        CPU_SET(cpu, &set);
}

long readNumber(const char* path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    char buffer[32] = {};
    ssize_t length = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    return length > 0 ? strtol(buffer, nullptr, 10) : -1;
}

enum class NextClass : uint8_t { Never, IfSingle, Always };

// The cores with the highest maximum frequency, with those of the second
// highest too always or when there is only one of the fastest kind ("big",
// Firefox's rule). False when every core is alike or the frequencies cannot be
// read.
bool fastestCores(NextClass nextClass, cpu_set_t& set)
{
    std::vector<long> frequencies;
    for (int cpu = 0; cpu < cpuCount(); ++cpu) {
        char path[96];
        snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
        long frequency = readNumber(path);
        if (frequency <= 0)
            return false;
        frequencies.push_back(frequency);
    }
    std::vector<long> distinct = frequencies;
    std::sort(distinct.begin(), distinct.end());
    distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
    if (distinct.size() < 2)
        return false;
    long threshold = distinct.back();
    if (nextClass == NextClass::Always
        || (nextClass == NextClass::IfSingle && std::count(frequencies.begin(), frequencies.end(), threshold) < 2))
        threshold = distinct[distinct.size() - 2];
    CPU_ZERO(&set);
    for (int cpu = 0; cpu < cpuCount(); ++cpu) {
        if (frequencies[cpu] >= threshold)
            CPU_SET(cpu, &set);
    }
    return true;
}

bool parseCpuList(const char* spec, cpu_set_t& set)
{
    CPU_ZERO(&set);
    bool any = false;
    for (const char* p = spec; *p;) {
        char* end = nullptr;
        long first = strtol(p, &end, 10);
        if (end == p)
            return false;
        long last = first;
        if (*end == '-') {
            p = end + 1;
            last = strtol(p, &end, 10);
            if (end == p)
                return false;
        }
        for (long cpu = first; cpu <= last && cpu < cpuCount(); ++cpu) {
            CPU_SET(static_cast<int>(cpu), &set);
            any = true;
        }
        if (*end && *end != ',')
            return false;
        p = *end == ',' ? end + 1 : end;
    }
    return any;
}

// SUMMIT_WEB_MAIN_CPUS (debug builds read files/summit.env): "off", "prime"
// (the default: the fastest cores, and the next class while those are
// parked), "big" (Firefox's rule), or a CPU list such as "4-7".
bool placementCores(cpu_set_t& set, cpu_set_t& whileParked)
{
    const char* spec = getenv("SUMMIT_WEB_MAIN_CPUS");
    if (!spec || !*spec)
        spec = "prime";
    if (!strcmp(spec, "off"))
        return false;
    bool found;
    if (!strcmp(spec, "prime"))
        found = fastestCores(NextClass::Never, set) && fastestCores(NextClass::Always, whileParked);
    else if (!strcmp(spec, "big"))
        found = fastestCores(NextClass::IfSingle, set);
    else
        found = parseCpuList(spec, set);
    // Only a third class makes a fallback: with two, the next one is the
    // little cores.
    cpu_set_t all;
    setAll(all);
    if (found && (strcmp(spec, "prime") || CPU_EQUAL(&whileParked, &all)))
        whileParked = set;
    return found;
}

// Without the cpuset file (a kernel without CONFIG_PROC_PID_CPUSET) the
// engine's word decides alone; a background cpuset's cores exclude the
// pinned ones anyway, and the kernel refuses such a mask.
bool inTopApp(pid_t tid)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/task/%d/cpuset", tid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return errno == ENOENT;
    char buffer[64] = {};
    ssize_t length = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    return length > 0 && !strncmp(buffer, "/top-app", 8) && (buffer[8] == '\n' || !buffer[8]);
}

bool isSubset(const cpu_set_t& inner, const cpu_set_t& outer)
{
    cpu_set_t both;
    CPU_AND(&both, &inner, &outer);
    return CPU_EQUAL(&both, &inner);
}

bool threadNameStartsWith(pid_t tid, const char* prefix)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/task/%d/comm", tid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    char buffer[32] = {};
    ssize_t length = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    return length > 0 && !strncmp(buffer, prefix, strlen(prefix));
}

// JavaScriptCore's compiler threads (JITWorker) ran on the A510s 80 % of the
// time in Speedometer, so optimized code arrived late; on the A710s
// Speedometer gained 2 % (8.81 against 8.63, four alternating rounds). They
// take the middle class of cores: those the main thread may use while the
// prime core is parked, without the prime core. None on SoCs with two
// classes. SUMMIT_WEB_JIT_CPUS (debug builds): "off" or a CPU list.
bool jitCores(const cpu_set_t& pinned, const cpu_set_t& whileParked, cpu_set_t& set)
{
    const char* spec = getenv("SUMMIT_WEB_JIT_CPUS");
    if (spec && *spec)
        return strcmp(spec, "off") && parseCpuList(spec, set);
    CPU_ZERO(&set);
    for (int cpu = 0; cpu < cpuCount(); ++cpu) {
        if (CPU_ISSET(cpu, &whileParked) && !CPU_ISSET(cpu, &pinned))
            CPU_SET(cpu, &set);
    }
    return CPU_COUNT(&set);
}

// Which threads get the middle cores: the JIT's; the canvas raster thread
// (summit#307), which ran on the X2 47 % of the time in Speedometer's
// Charts-chartjs, taking turns with the main thread pinned there (on the
// A710s the three canvas suites scored 9.55 against 9.09); and the
// collector's marking helpers (HeapHelper), on the A510s 64 % of the time,
// which the main thread waits for in each collection (Speedometer 9.22
// against 8.84). Four alternating rounds each. Then the compositor
// ("ThreadedCompositor", whose 15-character thread name keeps the end) and
// the tile painters (SkiaCPUWorker), on the A510s 64 % of the time: with
// both, Speedometer 10.60 / 10.58 against 9.13 / 9.15, script and rendering
// time each -11 %, the compositor alone 10.32 / 10.32, the painters alone
// none; Summit's CPU energy for a run 4.58 against 4.80 mAh (batterystats).
// SUMMIT_WEB_MID_THREADS (debug builds): comma-separated thread name prefixes.
bool isMiddleCoreThread(pid_t tid)
{
    static const std::vector<std::string> prefixes = [] {
        std::vector<std::string> result;
        const char* spec = getenv("SUMMIT_WEB_MID_THREADS");
        std::string list = spec && *spec ? spec : "JITWorker,CanvasRaster,HeapHelper,eadedCompositor,SkiaCPUWorker";
        size_t start = 0;
        while (start <= list.size()) {
            size_t comma = list.find(',', start);
            std::string item = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            if (!item.empty())
                result.push_back(item);
            if (comma == std::string::npos)
                break;
            start = comma + 1;
        }
        return result;
    }();
    for (auto& prefix : prefixes) {
        if (threadNameStartsWith(tid, prefix.c_str()))
            return true;
    }
    return false;
}

// Threads other than the main thread whose mask is within the pinned cores
// inherited it: they get every core again (the kernel keeps them within the
// process's cpuset). With jit set, JITWorker threads get those cores instead.
void releaseInheritedPins(pid_t mainTid, const cpu_set_t& pinned, const cpu_set_t& all, const cpu_set_t* jit)
{
    DIR* directory = opendir("/proc/self/task");
    if (!directory)
        return;
    while (dirent* entry = readdir(directory)) {
        pid_t tid = static_cast<pid_t>(atoi(entry->d_name));
        if (tid <= 0 || tid == mainTid)
            continue;
        cpu_set_t current;
        if (sched_getaffinity(tid, sizeof(current), &current))
            continue;
        if (jit && isMiddleCoreThread(tid)) {
            if (!CPU_EQUAL(&current, jit))
                sched_setaffinity(tid, sizeof(*jit), jit);
            continue;
        }
        if (isSubset(current, pinned))
            sched_setaffinity(tid, sizeof(all), &all);
    }
    closedir(directory);
}

// The thread's time on a CPU so far (ns), from schedstat.
long long threadRunTime(pid_t tid)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/task/%d/schedstat", tid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    char buffer[64] = {};
    ssize_t length = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    return length > 0 ? strtoll(buffer, nullptr, 10) : -1;
}

// Pins the main thread to the fastest cores; while those are parked (the
// kernel refuses the mask), to the next class too. True when pinned.
bool pinMainThread(pid_t tid, const cpu_set_t& pinned, const cpu_set_t& whileParked)
{
    cpu_set_t current;
    if (!sched_getaffinity(tid, sizeof(current), &current) && CPU_EQUAL(&current, &pinned))
        return true;
    if (!sched_setaffinity(tid, sizeof(pinned), &pinned))
        return true;
    sched_setaffinity(tid, sizeof(whileParked), &whileParked);
    return false;
}

} // namespace

void start()
{
    cpu_set_t pinned;
    cpu_set_t whileParked;
    if (!placementCores(pinned, whileParked))
        return;
    cpu_set_t all;
    setAll(all);
    if (CPU_EQUAL(&pinned, &all))
        return;

    pid_t mainTid = gettid();
    cpu_set_t jit;
    bool placeJIT = jitCores(pinned, whileParked, jit);
    Logging::logDebug("MainThreadPlacement: main thread %d on %d fastest cores (%d while parked), %d for the JIT, while on screen",
        mainTid, CPU_COUNT(&pinned), CPU_COUNT(&whileParked), placeJIT ? CPU_COUNT(&jit) : 0);
    std::thread([mainTid, pinned, whileParked, all, jit, placeJIT] {
        sched_setaffinity(0, sizeof(all), &all);
        // The engine is loaded by now: this thread starts with WebProcessMain.
        using HasVisiblePage = bool();
        auto* hasVisiblePage = reinterpret_cast<HasVisiblePage*>(
            dlsym(RTLD_DEFAULT, "webkit_summit_web_process_has_visible_page"));
        bool wasOnScreen = false;
        bool everOnScreen = false;
        int startChecks = 0;
        long long lastRunTime = threadRunTime(mainTid);
        // SUMMIT_WEB_FAST_REPIN=0 (debug builds): only the half-second check.
        static const bool fastRepin = [] {
            const char* spec = getenv("SUMMIT_WEB_FAST_REPIN");
            return !spec || strcmp(spec, "0");
        }();
        // SUMMIT_WEB_FAST_START=0 (debug builds): the two-second check also
        // before the page is first on screen.
        static const bool fastStart = [] {
            const char* spec = getenv("SUMMIT_WEB_FAST_START");
            return !spec || strcmp(spec, "0");
        }();
        for (;;) {
            bool onScreen = inTopApp(mainTid) && (!hasVisiblePage || hasVisiblePage());
            bool pinnedNow = true;
            if (onScreen) {
                // The kernel narrows masks to the cores that are not parked at
                // the moment and refuses one of parked cores only.
                pinnedNow = pinMainThread(mainTid, pinned, whileParked);
                releaseInheritedPins(mainTid, whileParked, all, placeJIT ? &jit : nullptr);
            } else if (wasOnScreen) {
                sched_setaffinity(mainTid, sizeof(all), &all);
                releaseInheritedPins(mainTid, whileParked, all, nullptr);
            }
            wasOnScreen = onScreen;
            everOnScreen |= onScreen;
            // A new process loads its page right away (every cross-site
            // navigation gets one), so until the page is first on screen,
            // check every 100 ms for up to 10 s, not every 2 s.
            if (!onScreen && !everOnScreen && fastStart && startChecks < 100) {
                ++startChecks;
                usleep(100000);
                continue;
            }
            long long runTime = threadRunTime(mainTid);
            bool busy = runTime - lastRunTime > 50'000'000; // over 10 % of the last half second
            lastRunTime = runTime;
            if (!onScreen || pinnedNow || !busy || !fastRepin) {
                usleep(onScreen ? 500000 : 2000000);
                continue;
            }
            // On the fallback cores while the page is busy: the scheduler
            // keeps the thread on a middle core for as long as the mask allows
            // it, also once the prime core is back, so try to pin again every
            // 50 ms until the kernel takes the mask (the next check measures
            // the work over these 500 ms).
            for (int i = 0; i < 10 && !pinnedNow; ++i) {
                usleep(50000);
                pinnedNow = pinMainThread(mainTid, pinned, whileParked);
            }
        }
    }).detach();
}

} // namespace MainThreadPlacement
