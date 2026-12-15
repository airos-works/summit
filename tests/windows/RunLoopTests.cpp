// Exercise WebKit's Windows message pump on an isolated test thread.
#include <concepts>
#include <span>
#include <wtf/Platform.h>
#include <wtf/RunLoop.h>
#include <JavaScriptCore/JavaScript.h>
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <thread>

using WTF::RunLoop;

static bool rearm(RunLoop& loop)
{
    unsigned ticks = 0;
    auto timer = loop.scheduleTimer(0_s, [&] { ++ticks; });
    // cycle() queues the elapsed timer behind this already posted task.
    loop.dispatch([&] { timer->startOneShot(60_s); });
    RunLoop::cycle();
    if (ticks || !timer->isActive()) {
        std::puts("Delivered the old timer deadline after rearming");
        return false;
    }

    // Repeated DOM updates may keep moving the same deadline. A busy
    // thread must leave room for input and IPC in its Windows queue.
    for (int i = 0; i < 20000; ++i)
        timer->startOneShot(60_s);
    if (!PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0)) {
        std::puts("Rescheduling a local timer filled the message queue");
        return false;
    }
    timer->startOneShot(0_s);
    RunLoop::cycle();
    return ticks == 1 && !timer->isActive();
}

static bool busyQueue(RunLoop& loop)
{
    // Fill this test's queue only. The limit is configurable.
    unsigned count = 0;
    while (count < 100000 && PostThreadMessageW(GetCurrentThreadId(), WM_NULL, 0, 0))
        ++count;
    if (!count || count == 100000 || GetLastError() != ERROR_NOT_ENOUGH_QUOTA) {
        std::puts("Could not reproduce a full Windows message queue");
        return false;
    }

    unsigned ticks = 0, work = 0;
    std::thread submit([&] {
        loop.dispatchAfter(0_s, [&] { ++ticks; });
        loop.dispatch([&] { ++work; });
    });
    submit.join();
    // Drain the backlog, retry due timers and check for duplicate delivery.
    for (int i = 0; i < 3; ++i)
        RunLoop::cycle();
    std::printf("Drained %u messages, delivered %u task and %u timer\n", count, work, ticks);
    return work == 1 && ticks == 1;
}

static bool wakeAndWait(RunLoop& loop)
{
    // An earlier cross-thread timer must interrupt the wait, and a
    // near deadline must still be honored when the queue drains.
    bool fired = false;
    auto watchdog = loop.scheduleTimer(5_s, [&] { loop.stop(); });
    std::thread submit([&] {
        Sleep(1);
        auto start = std::chrono::steady_clock::now();
        loop.dispatchAfter(8_ms, [&, start] {
            fired = std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(8);
            loop.stop();
        });
    });
    RunLoop::run();
    submit.join();
    watchdog->stop();
    if (!fired)
        std::puts("Missed the short timer or delivered it before its deadline");
    return fired;
}

int main()
{
    auto context = JSGlobalContextCreate(nullptr);
    auto& loop = RunLoop::currentSingleton();
    RunLoop::cycle();
    bool ok = rearm(loop) && busyQueue(loop) && wakeAndWait(loop);
    JSGlobalContextRelease(context);
    return ok ? 0 : 1;
}
