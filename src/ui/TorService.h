#pragma once
// Summit's own tor for Tor windows (#330, #332). The application starts it
// when the first Tor window opens and stops it when the last one closes. It
// never uses or disturbs a tor of the system: its data directory is in the
// profile (Tor/), its SOCKS and control ports are loopback ports tor picks,
// and its control port needs the cookie only Summit reads. tor also quits by
// itself when Summit goes (TAKEOWNERSHIP and __OwningControllerProcess).
//
// tor, lyrebird and the built-in bridges come from the summit_tor package
// (lib/summit-tor); SUMMIT_TOR_DIR names another folder that has them.
#if SUMMIT_MODERN_WEBKIT
#include "core/Tor.h"
#include <Messenger.h>
#include <OS.h>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace summit {
// Sent to the target whenever the state changes ("state": the State's JSON).
constexpr uint32 kTorStateChanged = 'tsch';

class TorService {
public:
    enum class Phase { Stopped, Starting, Connecting, Ready, Failed };
    struct State {
        Phase phase = Phase::Stopped;
        int progress = 0;
        std::string summary;
        // While connecting: what tor last warned about.
        std::string warning;
        // Failed: why. missing: the Tor component is not installed.
        std::string error;
        bool missing = false;
        // How tor connects ("the public Tor network", "Snowflake"...).
        std::string connection;
        uint16_t socksPort = 0;
        uint64_t generation = 0; // counts starts
        nlohmann::json ToJSON() const;
    };
    TorService(std::filesystem::path profileDirectory, BMessenger target);
    ~TorService();
    TorService(const TorService&) = delete;
    TorService& operator=(const TorService&) = delete;
    // Starts tor with settings (again, when it runs).
    void Start(const tor::Settings& settings);
    // Stops tor and waits for it.
    void Stop();
    State Current() const;
    // Where the Tor component is: a folder with tor (and lyrebird, bridges.json), or empty.
    static std::filesystem::path ComponentDirectory();
    static const char* PhaseName(Phase);

private:
    void Run(tor::Settings settings, uint64_t generation);
    void Publish(const State& state);
    bool Command(const std::string& line, tor::Reply* reply);
    void KillTor();
    std::filesystem::path fDirectory;
    BMessenger fTarget;
    mutable std::mutex fLock;
    State fState;
    std::thread fThread;
    std::atomic<bool> fStopping { false };
    std::atomic<int> fSocket { -1 };
    std::atomic<pid_t> fProcess { -1 };
    // The control connection's unread bytes (the runner's thread only).
    std::string fBuffer;
};
}
#endif
