#pragma once

#include "Profile.h"
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace summit {
// One profile, one owner (the event loop or Android's profile lock). The
// owner serializes calls, and flushes before changing paths or processing
// backups. The worker touches only its private snapshot, never the owner.
//
// A save that failed (a full disk) is tried again by itself, after 1, 2, 4 ...
// at most 30 seconds, until it succeeds or a later snapshot takes its place
// (#837). Schedule() and Flush() do not wait for that.
class ProfileWriter {
public:
    ~ProfileWriter();
    // Called on the worker's thread, maybe after the Flush() that failed has
    // returned: with the reason when saving failed, once however often it is
    // tried again, and with nothing when it succeeded after that. Set before
    // the first Schedule(); it must not call this writer.
    void OnTrouble(std::function<void(const std::string& error)>);
    // Takes out of each snapshot what the profile has in memory only. Called
    // within Schedule(), so under the owner's lock. Set before the first one.
    void BeforeWriting(std::function<void(Profile& snapshot)>);
    // Return the revision. A later coalesced snapshot includes it too.
    // removal: something was removed that the copy beside the file is not to
    // keep either (Profile::SaveRemoval); so is then the later snapshot.
    uint64_t Schedule(const Profile& profile, const std::filesystem::path& path, bool removal = false);
    // Non-blocking acknowledgement for a caller such as sync.
    bool Completed(uint64_t revision, bool& success);
    // Force the latest snapshot to disk, including any write already running
    // and one that failed before. Returns an empty string on success.
    std::string Flush();

private:
    void Run();
    struct Snapshot {
        Profile profile;
        std::filesystem::path path;
        bool removal = false;
        bool folder = false; // there was one when saving failed
    };
    std::mutex fMutex;
    std::condition_variable fChanged;
    std::unique_ptr<Snapshot> fPending, fFailed;
    std::chrono::steady_clock::time_point fRetry;
    std::chrono::seconds fWait { 0 };
    uint64_t fIssued = 0, fCompleted = 0;
    // fFlush: Flush() waits until the latest snapshot was tried once more.
    bool fWriting = false, fFlush = false, fStop = false;
    std::string fError;
    std::function<void(const std::string&)> fTrouble;
    std::function<void(Profile&)> fPrepare;
    std::thread fThread;
};
}
