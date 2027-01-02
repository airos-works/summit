#include "ProfileWriter.h"
#include "LogText.h"
#include <algorithm>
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
    fChanged.notify_all();
    fThread.join();
}

void ProfileWriter::OnTrouble(std::function<void(const std::string&)> trouble)
{
    std::lock_guard lock(fMutex);
    fTrouble = std::move(trouble);
}

void ProfileWriter::BeforeWriting(std::function<void(Profile&)> prepare)
{
    fPrepare = std::move(prepare);
}

uint64_t ProfileWriter::Schedule(const Profile& profile, const std::filesystem::path& path, bool removal)
{
    uint64_t revision;
    auto next = std::make_unique<Snapshot>(Snapshot{profile, path, removal});
    if (fPrepare) fPrepare(next->profile);
    {
        std::lock_guard lock(fMutex);
        if (!fThread.joinable()) fThread = std::thread(&ProfileWriter::Run, this);
        // A single writer always finishes the older revision first. Only an
        // unstarted write can be superseded, and only by a full snapshot.
        next->removal |= fPending && fPending->removal;
        fPending.swap(next);
        revision = ++fIssued;
    }
    fChanged.notify_all();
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
    if (fPending || fFailed || fWriting) {
        fFlush = true;
        fChanged.notify_all();
        fChanged.wait(lock, [&] { return !fFlush; });
    }
    return fError;
}

void ProfileWriter::Run()
{
    std::unique_lock lock(fMutex);
    for (;;) {
        const auto woken = [&] { return fPending || fFlush || fStop; };
        if (fFailed) fChanged.wait_until(lock, fRetry, woken);
        else fChanged.wait(lock, woken);
        if (fStop) return;
        const bool again = !fPending;
        std::unique_ptr<Snapshot> snapshot;
        if (again) {
            snapshot = std::move(fFailed);
        } else {
            // Coalesce a burst without extending the deadline on each edit.
            fChanged.wait_for(lock, std::chrono::milliseconds(200), [&] { return fFlush; });
            snapshot = std::move(fPending);
            snapshot->removal |= fFailed && fFailed->removal;
            fFailed.reset(); // the later snapshot has its changes too
        }
        const auto revision = fIssued;
        fWriting = true;
        lock.unlock();
        std::string error;
        bool gone = false;
        if (snapshot) {
            // A profile deleted since then does not come back.
            std::error_code ignored;
            const auto folder = [&] { return std::filesystem::exists(snapshot->path.parent_path(), ignored); };
            gone = again && snapshot->folder && !folder();
            const auto save = [&] {
                return snapshot->removal ? snapshot->profile.SaveRemoval(snapshot->path, error) : snapshot->profile.Save(snapshot->path, error);
            };
            if (!gone && !save()) {
                if (error.empty()) error = "unknown error";
                snapshot->folder = folder();
                if (!again) std::fprintf(stderr, "Summit: saving the profile: %s\n", log::Private(error));
            } else
                snapshot.reset();
        }
        lock.lock();
        const bool failed = !error.empty(), told = fWait.count() > 0;
        fWait = failed ? std::min(std::chrono::seconds(30), std::max(std::chrono::seconds(1), fWait * 2)) : std::chrono::seconds(0);
        fRetry = std::chrono::steady_clock::now() + fWait;
        fFailed = std::move(snapshot);
        fError = error;
        fCompleted = revision;
        fWriting = false;
        if (!fPending) fFlush = false;
        fChanged.notify_all();
        if (fTrouble && failed != told && !gone) {
            lock.unlock();
            fTrouble(error);
            lock.lock();
        }
    }
}
}
