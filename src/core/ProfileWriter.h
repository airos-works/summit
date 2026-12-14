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
    void Schedule(const Profile& profile, const std::filesystem::path& path);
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
    bool fWriting = false, fFlush = false, fStop = false;
    std::string fError;
    std::thread fThread;
};
}
