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

uint64_t ProfileWriter::Schedule(const Profile& profile, const std::filesystem::path& path)
{
    uint64_t revision;
    auto next = std::make_unique<Snapshot>(profile, path);
    {
        std::lock_guard lock(fMutex);
        if (!fThread.joinable()) fThread = std::thread(&ProfileWriter::Run, this);
        // A single writer always finishes the older revision first. Only an
        // unstarted write can be superseded, and only by a full snapshot.
        fPending.swap(next);
        revision = ++fIssued;
    }
    fChanged.notify_one();
    return revision;
}

bool ProfileWriter::Completed(uint64_t revision, bool& success)
{
    std::lock_guard lock(fMutex);
    if (fCompleted < revision) return false;
    success = fError.empty();
    return true;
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
        const auto revision = fIssued;
        fWriting = true;
        lock.unlock();
        std::string error;
        if (!snapshot->profile.Save(snapshot->path, error))
            std::fprintf(stderr, "Summit: saving the profile: %s\n", error.c_str());
        snapshot.reset();
        lock.lock();
        fError = std::move(error);
        fCompleted = revision;
        fWriting = false;
        fChanged.notify_all();
    }
}
}
