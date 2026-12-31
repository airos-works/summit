#pragma once
// Memory Saver (#735): a number of tabs kept awake by the machine's RAM, a
// share of the RAM Summit itself may take, and the heaviest idle tabs
// unloaded first. See docs/tabs-and-links.md. Besides the rules that already unload tabs (short system
// memory, Energy Saver: docs/tab-discarding.md), with the same exceptions
// (energy::UnloadVeto). Profile::memorySaver, not synced: it depends on the
// machine.
//
// A front end calls TabsToUnload about once a minute (and when the last
// check said more is due) with its tabs, their processes' memory and the
// total of Summit's processes, asks EnergySaver's kEditedFormScript of the
// ones named, and unloads them. Never while a window is being restored.
#include "EnergySaver.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace summit::memory {

enum class Mode { Off, Moderate, Balanced, Maximum };
Mode ParseMode(std::string_view); // "off", "moderate", "balanced", "maximum"; unknown: Balanced
const char* ModeName(Mode);
const char* ModeLabel(Mode);

constexpr uint64_t kMiB = 1024 * 1024, kGiB = 1024 * kMiB;

struct Budget {
    size_t awake = 0;       // loaded tabs to keep (0: no limit)
    int64_t idle = 0;       // only tabs unused for this long (ms)
    uint64_t soft = 0;      // Summit's memory above which heavy idle tabs go
    uint64_t hard = 0;      // above which they go sooner
};
// 16 GiB: Moderate 16 tabs after 60 minutes, Balanced 8 after 20, Maximum 4
// after 10; the memory limits are a quarter and 35 % of the RAM, within
// 1.5-3.5 GiB and 2.5-4.5 GiB (Moderate: twice that).
Budget BudgetFor(Mode, uint64_t ram);

// A phone or tablet, where the front end already keeps at most `most` pages
// (its limit for the device's RAM) and the system ends apps that take too
// much: Moderate keeps that many, Balanced two thirds, Maximum a third, at
// least two; the rest go after 60, 20 and 5 minutes. Summit's own memory:
// a fifth and 30 % of the RAM, within 0.5-2 GiB and 0.75-3 GiB (Moderate:
// half as much again).
Budget PhoneBudgetFor(Mode, uint64_t ram, size_t most);
// The Android RAM bands for devices without a separate low-RAM flag.
Budget PhoneBudgetFor(Mode, uint64_t ram);
// Which pressure Summit's own memory means; the way back needs 256 MiB less
// than the limit, so it doesn't flicker.
enum class Pressure { None, Soft, Hard };
Pressure PressureOf(uint64_t used, const Budget&, Pressure before);
// The system itself is short of memory: shortage more bytes should be free.
// Gives the pressure, and lowers the budget's limit of it so that
// TabsToUnload covers the shortage (never raises it). No shortage: before.
Pressure WithSystemPressure(Budget&, uint64_t used, uint64_t shortage, bool severe, Pressure own);

struct Tab {
    energy::Tab tab;
    uint64_t memory = 0;    // its process's, shared among the tabs in it; 0: unknown
    bool pinned = false;
    int64_t audibleUntil = 0;  // when it last played sound (ms, monotonic)
    int64_t reopened = 0;      // when it was loaded again soon after an unloading (0: not)
    uint32_t switches = 0;     // times it was selected in the last two hours
};
constexpr size_t kMaxAtOnce = 4;
// The tabs to unload now, at most kMaxAtOnce. Over the awake budget: the
// longest unused go. Under pressure: the heaviest first (Soft: unused for
// five minutes, Hard: for one), until the memory above the limit is covered.
// A tab that played in the last minute, was selected 15 times lately, or had
// to be loaded again within 30 minutes of an unloading (for two hours) stays,
// except under Hard. Pinned tabs count and go like others, after them.
// A system pressure notification without a byte count (used == 0) asks
// for one tab under Soft or up to kMaxAtOnce under Hard. Prefer the
// heaviest when known, otherwise the oldest.
std::vector<uint64_t> TabsToUnload(const std::vector<Tab>&, int64_t now, uint64_t used, const Budget&, Pressure,
    const std::vector<std::string>& keepAwake);

} // namespace summit::memory
