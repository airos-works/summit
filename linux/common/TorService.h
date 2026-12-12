// Summit for Linux: its own tor for Tor windows (#556), as air/OS's
// ui/TorService.cpp (#330) and Android's TorService.kt (#357).
//
// Summit never uses or disturbs a tor of the system (its daemon, port 9050):
// it runs the distribution's tor program (SUMMIT_TOR names another) as a
// process of its own, with core/Tor's torrc: its data directory in the
// profile, SOCKS and control ports on 127.0.0.1 at ports tor picks, cookie
// authentication, isolation by SOCKS credentials, client only, the bridges
// of the settings (lyrebird, or obfs4proxy, from PATH for transports;
// Tor Browser's built-in bridges are built into Summit), and Summit's
// process as its owner (TAKEOWNERSHIP, __OwningControllerProcess): tor quits
// when Summit does, even when Summit is killed. Bootstrap progress comes
// from STATUS_CLIENT events; tor that makes no progress for a minute after a
// warning, or for three minutes, failed.
#pragma once

#include "core/Tor.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace summit::desktop {

// tor's state, as Tor windows' page and Preferences show it.
struct TorState {
    // "stopped", "starting", "connecting", "ready", "failed".
    std::string phase = "stopped";
    int progress = 0;
    std::string summary, warning, error, connection;
    uint16_t socksPort = 0;
    // No tor program was found (failed): the page says how to install it.
    bool missing = false;
    bool ready() const { return phase == "ready" && socksPort; }
    bool operator==(const TorState&) const = default;
};

class TorService {
public:
    // directory: the profile's Tor folder (its Data folder holds tor's state).
    // changed is called on the main loop with each new state.
    TorService(std::filesystem::path directory, std::function<void(const TorState&)> changed);
    ~TorService();

    // Starts tor with these settings, stopping one that runs.
    void start(const summit::tor::Settings&);
    // Stops tor (the last Tor window closed).
    void stop();
    const TorState& state() const { return fState; }
    // Started, and not failed.
    bool running() const { return fWanted && fState.phase != "failed"; }

    // The tor program (SUMMIT_TOR, else tor in PATH, /usr/bin or /usr/sbin;
    // "" for none), and the pluggable transport program ("" for none).
    static std::string torProgram();
    static std::string transportProgram();
    // Tor Browser's built-in bridges, built into Summit.
    static const summit::tor::BuiltInBridges* builtInBridges();

private:
    struct Task {
        bool start = false;
        summit::tor::Settings settings;
        int generation = 0;
    };
    void work();
    void run(const summit::tor::Settings&, int generation);
    bool stopped(int generation) const { return generation != fGeneration.load(); }
    void publish(int generation, const TorState&);
    void fail(int generation, TorState, const std::string& error);
    void killTor();
    void closeControl();

    std::filesystem::path fDirectory;
    std::function<void(const TorState&)> fChanged;
    std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
    TorState fState; // main thread's
    bool fWanted = false;

    std::thread fThread;
    std::mutex fMutex;
    std::condition_variable fCondition;
    std::deque<Task> fTasks;
    bool fQuit = false;
    std::atomic<int> fGeneration { 0 };
    // The worker's: tor's process and control connection (closed from the
    // main thread to end a run at once).
    std::atomic<int> fProcess { 0 };
    std::atomic<int> fControl { -1 };
};

} // namespace summit::desktop
