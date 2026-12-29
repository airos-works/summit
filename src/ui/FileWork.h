#pragma once
// Files the person picked (exported bookmarks and feeds, a feed list to
// import) are read and written beside the window: they may be on a network
// drive or a stick that takes its time (#837).
#include <Entry.h>
#include <Message.h>
#include <Messenger.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace summit {
// The whole file or, when it cannot be written, the one there was before;
// then the reason is returned.
inline std::string WriteWholeFile(const std::string& path, const std::string& contents)
{
    static std::atomic<unsigned> number { 0 };
    std::error_code ignored;
    // Through a link, the file it leads to.
    const auto real = std::filesystem::canonical(path, ignored);
    const std::string target = real.empty() ? path : real.string();
    const std::string temporary = target + ".part" + std::to_string(++number);
    errno = 0;
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file << contents;
    file.close();
    if (!file || std::rename(temporary.c_str(), target.c_str()) != 0) {
        const std::string reason = std::strerror(errno ? errno : B_IO_ERROR);
        std::remove(temporary.c_str());
        return reason;
    }
    return {};
}

struct FileWork {
    std::mutex lock;
    std::condition_variable changed;
    int running = 0;
};
inline FileWork gFileWork;

// work() in a thread; the message it returns goes to the target.
inline void WorkOnFile(const BMessenger& target, std::function<BMessage()> work)
{
    {
        std::lock_guard lock(gFileWork.lock);
        ++gFileWork.running;
    }
    std::thread([target, work = std::move(work)]() mutable {
        BMessage answer = work();
        work = nullptr;
        target.SendMessage(&answer);
        std::lock_guard lock(gFileWork.lock);
        --gFileWork.running;
        gFileWork.changed.notify_all();
    }).detach();
}

// For the end of the program: waits for what is still being written, this
// long at most.
inline void FinishFileWork(std::chrono::seconds longest)
{
    std::unique_lock lock(gFileWork.lock);
    gFileWork.changed.wait_for(lock, longest, [] { return gFileWork.running == 0; });
}
}
