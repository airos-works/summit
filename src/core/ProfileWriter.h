#pragma once

#include "Profile.h"
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace summit {
// One profile, one owner (the event loop or Android's profile lock). The
// owner serializes calls, and flushes before changing paths or processing
// backups. The worker touches only its private snapshot, never the owner.
class ProfileWriter {
public:
    ~ProfileWriter();
    // Return the revision. A later coalesced snapshot includes it too.
    uint64_t Schedule(const Profile& profile, const std::filesystem::path& path);
    // Non-blocking acknowledgement for a caller such as sync.
    bool Completed(uint64_t revision, bool& success);
    // Force the latest snapshot to disk, including any write already running.
    // Returns an empty string on success.
    std::string Flush();

private:
    void Run();
    struct Snapshot {
        Profile profile;
        std::filesystem::path path;
    };
    std::mutex fMutex;
    std::condition_variable fChanged;
    std::unique_ptr<Snapshot> fPending;
    uint64_t fIssued = 0, fCompleted = 0;
    bool fWriting = false, fFlush = false, fStop = false;
    std::string fError;
    std::thread fThread;
};
}
