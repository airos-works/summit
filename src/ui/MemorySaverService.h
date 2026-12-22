#pragma once
// Memory Saver (#735) on air/OS: every window publishes its tabs with the
// application's kEnergyTick, the application measures Summit's processes
// about once a minute and picks the tabs to unload with the shared rules
// (core/MemorySaver.h), and their windows unload them (kMemorySaverUnload)
// after asking the page whether a form has changes.
#include "core/MemorySaver.h"
#include <Messenger.h>
#include <OS.h>
#include <map>
#include <string>
#include <vector>

namespace summit {

struct MemorySaverTab {
    memory::Tab tab;    // its id is the window's own
    int process = 0;
};
// Any thread. An empty list withdraws the window.
void PublishMemorySaverTabs(uint64 window, const BMessenger& messenger, std::vector<MemorySaverTab> tabs);

// The application's, on its thread.
class MemorySaverService {
public:
    // mode: Profile::memorySaver.
    void Tick(memory::Mode mode, const std::vector<std::string>& keepAwake);

private:
    bigtime_t fChecked = 0;
    bool fMoreDue = false;
    // Processes whose tabs were told to unload, and when: they take a while
    // to end, and their memory is as good as free.
    std::map<int, bigtime_t> fLeaving;
    memory::Pressure fPressure = memory::Pressure::None;
};
// The machine's RAM (SUMMIT_MEMORY_MIB for tests).
uint64 MemorySaverRAM();
// What a mode does on this machine, for Preferences.
std::string MemorySaverText(memory::Mode mode);

} // namespace summit
