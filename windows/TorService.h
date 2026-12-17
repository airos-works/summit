// Summit for Windows: its own tor for Tor windows (#609), as air/OS's
// ui/TorService.cpp (#330), Android's TorService.kt (#357) and Linux's
// common/TorService.cpp (#556).
//
// tor.exe and lyrebird.exe come with Setup, in the version's Tor folder, with
// Tor Browser's built-in bridges. Summit starts tor when the first Tor window
// opens, with core/Tor's torrc: its data in the profile's Tor folder, SOCKS
// and control ports on 127.0.0.1 at ports tor picks, cookie authentication,
// isolation by SOCKS credentials, client only, and Summit as its owner
// (TAKEOWNERSHIP, __OwningControllerProcess). tor runs in a job object that
// closes with Summit, so tor and lyrebird end even if Summit is killed.
// Bootstrap progress comes from STATUS_CLIENT events; tor that makes no
// progress for a minute after a warning, or for three minutes, failed.
#pragma once

#include "core/Tor.h"
#include <windows.h>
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

namespace summit::win {

// tor's state, as Tor windows show it.
struct TorState {
    // "stopped", "starting", "connecting", "ready", "failed".
    std::string phase = "stopped";
    int progress = 0;
    std::string summary, warning, error, connection;
    uint16_t socksPort = 0;
    bool ready() const { return phase == "ready" && socksPort; }
    bool operator==(const TorState&) const = default;
};

class TorService {
public:
    // directory: the profile's Tor folder (its Data folder holds tor's state).
    // changed is called on the UI thread with each new state.
    TorService(std::filesystem::path directory, std::function<void(const TorState&)> changed);
    ~TorService();
    TorService(const TorService&) = delete;
    TorService& operator=(const TorService&) = delete;

    // Starts tor with these settings, stopping one that runs.
    void start(const summit::tor::Settings&);
    // Stops tor (the last Tor window closed).
    void stop();
    const TorState& state() const { return fState; }
    bool running() const { return fWanted && fState.phase != "failed"; }

    // The Tor folder beside Summit.exe (SUMMIT_TOR_DIR names another).
    static std::filesystem::path folder();
    static const summit::tor::BuiltInBridges* builtInBridges();

private:
    struct Task {
        bool start = false;
        summit::tor::Settings settings;
        int generation = 0;
    };
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    void work();
    void run(const summit::tor::Settings&, int generation);
    bool stopped(int generation) const { return generation != fGeneration.load(); }
    void publish(int generation, const TorState&);
    void fail(int generation, TorState, const std::string& error);
    void killTor();
    void closeControl();
    void closeSocket();

    std::filesystem::path fDirectory;
    std::function<void(const TorState&)> fChanged;
    HWND fWindow = nullptr;
    TorState fState; // the UI thread's
    bool fWanted = false;

    std::thread fThread;
    std::mutex fMutex;
    std::condition_variable fCondition;
    std::deque<Task> fTasks;
    bool fQuit = false;
    std::atomic<int> fGeneration { 0 };
    // The worker's: tor's job and process, and the control connection (shut
    // down from the UI thread to end a run at once).
    HANDLE fJob = nullptr;
    HANDLE fProcess = nullptr;
    std::mutex fControlMutex;
    uintptr_t fControl = ~uintptr_t(0);
};

}
