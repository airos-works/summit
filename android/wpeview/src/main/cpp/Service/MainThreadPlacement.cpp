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

#include "MainThreadPlacement.h"

#include "Logging.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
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

// The cores with the highest maximum frequency ("prime"), or with the two
// highest when there is only one of the fastest kind ("big", Firefox's rule).
// Empty when every core is alike or the frequencies cannot be read.
bool fastestCores(bool includeNextClass, cpu_set_t& set)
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
    if (includeNextClass && std::count(frequencies.begin(), frequencies.end(), threshold) < 2)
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

// SUMMIT_WEB_MAIN_CPUS (debug builds read files/summit.env): "off", "prime",
// "big", or a CPU list such as "4-7".
bool placementCores(cpu_set_t& set)
{
    const char* spec = getenv("SUMMIT_WEB_MAIN_CPUS");
    if (!spec || !*spec)
        spec = "prime";
    if (!strcmp(spec, "off"))
        return false;
    if (!strcmp(spec, "prime") || !strcmp(spec, "big"))
        return fastestCores(!strcmp(spec, "big"), set);
    return parseCpuList(spec, set);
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

// Threads other than the main thread whose mask is within the pinned cores
// inherited it: they get every core again (the kernel keeps them within the
// process's cpuset).
void releaseInheritedPins(pid_t mainTid, const cpu_set_t& pinned, const cpu_set_t& all)
{
    DIR* directory = opendir("/proc/self/task");
    if (!directory)
        return;
    while (dirent* entry = readdir(directory)) {
        pid_t tid = static_cast<pid_t>(atoi(entry->d_name));
        if (tid <= 0 || tid == mainTid)
            continue;
        cpu_set_t current;
        if (!sched_getaffinity(tid, sizeof(current), &current) && isSubset(current, pinned))
            sched_setaffinity(tid, sizeof(all), &all);
    }
    closedir(directory);
}

} // namespace

void start()
{
    cpu_set_t pinned;
    if (!placementCores(pinned))
        return;
    cpu_set_t all;
    setAll(all);
    if (CPU_EQUAL(&pinned, &all))
        return;

    pid_t mainTid = gettid();
    Logging::logDebug("MainThreadPlacement: main thread %d on %d fastest cores while on screen", mainTid,
        CPU_COUNT(&pinned));
    std::thread([mainTid, pinned, all] {
        sched_setaffinity(0, sizeof(all), &all);
        // The engine is loaded by now: this thread starts with WebProcessMain.
        using HasVisiblePage = bool();
        auto* hasVisiblePage = reinterpret_cast<HasVisiblePage*>(
            dlsym(RTLD_DEFAULT, "webkit_summit_web_process_has_visible_page"));
        bool wasOnScreen = false;
        for (;;) {
            bool onScreen = inTopApp(mainTid) && (!hasVisiblePage || hasVisiblePage());
            if (onScreen) {
                cpu_set_t current;
                // The kernel narrows masks to the cores that are not paused at
                // the moment; asking again restores the rest.
                if (sched_getaffinity(mainTid, sizeof(current), &current) || !CPU_EQUAL(&current, &pinned))
                    sched_setaffinity(mainTid, sizeof(pinned), &pinned);
                releaseInheritedPins(mainTid, pinned, all);
            } else if (wasOnScreen) {
                sched_setaffinity(mainTid, sizeof(all), &all);
                releaseInheritedPins(mainTid, pinned, all);
            }
            wasOnScreen = onScreen;
            usleep(onScreen ? 500000 : 2000000);
        }
    }).detach();
}

} // namespace MainThreadPlacement
