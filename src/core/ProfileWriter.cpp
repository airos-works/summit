#include "ProfileWriter.h"
#include <chrono>
#include <cstdio>

namespace summit {
ProfileWriter::~ProfileWriter()
{
    if (!fThread.joinable()) return;
    Flush();
    {
        std::lock_guard lock(fMutex);
        fStop = true;
    }
    fChanged.notify_one();
    fThread.join();
}

void ProfileWriter::Schedule(const Profile& profile, const std::filesystem::path& path)
{
    auto next = std::make_unique<Snapshot>(profile, path);
    {
        std::lock_guard lock(fMutex);
        if (!fThread.joinable()) fThread = std::thread(&ProfileWriter::Run, this);
        // A single writer always finishes the older revision first. Only an
        // unstarted write can be superseded, and only by a full snapshot.
        fPending.swap(next);
    }
    fChanged.notify_one();
}

std::string ProfileWriter::Flush()
{
    std::unique_lock lock(fMutex);
    if (fPending || fWriting) {
        fFlush = true;
        fChanged.notify_one();
        fChanged.wait(lock, [&] { return !fPending && !fWriting; });
        fFlush = false;
    }
    return fError;
}

void ProfileWriter::Run()
{
    std::unique_lock lock(fMutex);
    for (;;) {
        fChanged.wait(lock, [&] { return fPending || fStop; });
        if (fStop) return;
        // Coalesce a burst without extending the deadline on each edit.
        fChanged.wait_for(lock, std::chrono::milliseconds(200), [&] { return fFlush; });
        auto snapshot = std::move(fPending);
        fWriting = true;
        lock.unlock();
        std::string error;
        if (!snapshot->profile.Save(snapshot->path, error))
            std::fprintf(stderr, "Summit: saving the profile: %s\n", error.c_str());
        snapshot.reset();
        lock.lock();
        fError = std::move(error);
        fWriting = false;
        fChanged.notify_all();
    }
}
}
