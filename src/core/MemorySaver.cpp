#include "MemorySaver.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace summit::memory {

namespace {
constexpr int64_t kMinute = 60000;
constexpr uint64_t kHysteresis = 256 * kMiB;
}

Mode ParseMode(std::string_view name)
{
    if (name == "off") return Mode::Off;
    if (name == "moderate") return Mode::Moderate;
    if (name == "maximum") return Mode::Maximum;
    return Mode::Balanced;
}

const char* ModeName(Mode mode)
{
    switch (mode) {
    case Mode::Off: return "off";
    case Mode::Moderate: return "moderate";
    case Mode::Maximum: return "maximum";
    case Mode::Balanced: break;
    }
    return "balanced";
}

const char* ModeLabel(Mode mode)
{
    switch (mode) {
    case Mode::Off: return "Off";
    case Mode::Moderate: return "Moderate";
    case Mode::Maximum: return "Maximum";
    case Mode::Balanced: break;
    }
    return "Balanced";
}

Budget BudgetFor(Mode mode, uint64_t ram)
{
    if (mode == Mode::Off || !ram) return {};
    const double gib = double(ram) / double(kGiB);
    struct Shape { double perGiB; size_t least, most; int64_t minutes; };
    const Shape shape = mode == Mode::Moderate ? Shape { 1, 12, 24, 60 } : mode == Mode::Maximum ? Shape { 0.25, 4, 8, 10 } : Shape { 0.5, 6, 14, 20 };
    Budget budget;
    budget.awake = std::clamp(size_t(std::lround(gib * shape.perGiB)), shape.least, shape.most);
    budget.idle = shape.minutes * kMinute;
    const uint64_t factor = mode == Mode::Moderate ? 2 : 1;
    budget.soft = std::clamp<uint64_t>(ram / 4, 1536 * kMiB, 3584 * kMiB) * factor;
    budget.hard = std::clamp<uint64_t>(ram / 100 * 35, 2560 * kMiB, 4608 * kMiB) * factor;
    return budget;
}

Budget PhoneBudgetFor(Mode mode, uint64_t ram, size_t most)
{
    if (mode == Mode::Off || !ram || !most) return {};
    const size_t awake = mode == Mode::Moderate ? most : mode == Mode::Maximum ? (most + 2) / 3 : (most * 2 + 2) / 3;
    Budget budget;
    budget.awake = std::min(most, std::max<size_t>(awake, 2));
    budget.idle = (mode == Mode::Moderate ? 60 : mode == Mode::Maximum ? 5 : 20) * kMinute;
    budget.soft = std::clamp<uint64_t>(ram / 5, 512 * kMiB, 2048 * kMiB);
    budget.hard = std::clamp<uint64_t>(ram / 10 * 3, 768 * kMiB, 3072 * kMiB);
    if (mode == Mode::Moderate) {
        budget.soft += budget.soft / 2;
        budget.hard += budget.hard / 2;
    }
    return budget;
}

Budget PhoneBudgetFor(Mode mode, uint64_t ram)
{
    const auto gib = ram / kGiB;
    return PhoneBudgetFor(mode, ram, gib < 3 ? 2 : gib < 5 ? 3 : gib < 7 ? 4 : gib < 11 ? 6 : 8);
}

Pressure WithSystemPressure(Budget& budget, uint64_t used, uint64_t shortage, bool severe, Pressure own)
{
    if (!budget.soft || !used || !shortage) return own;
    const Pressure pressure = severe || own == Pressure::Hard ? Pressure::Hard : Pressure::Soft;
    // TabsToUnload aims a hysteresis below the limit.
    uint64_t& limit = pressure == Pressure::Hard ? budget.hard : budget.soft;
    limit = std::min(limit, (used > shortage ? used - shortage : 0) + kHysteresis);
    return pressure;
}

Pressure PressureOf(uint64_t used, const Budget& budget, Pressure before)
{
    if (!budget.soft || !used) return Pressure::None;
    const auto over = [&](uint64_t limit, bool already) { return used >= (already ? limit - kHysteresis : limit); };
    if (over(budget.hard, before == Pressure::Hard)) return Pressure::Hard;
    return over(budget.soft, before != Pressure::None) ? Pressure::Soft : Pressure::None;
}

std::vector<uint64_t> TabsToUnload(const std::vector<Tab>& tabs, int64_t now, uint64_t used, const Budget& budget, Pressure pressure,
    const std::vector<std::string>& keepAwake)
{
    std::vector<uint64_t> chosen;
    if (!budget.awake) return chosen;
    const auto valued = [&](const Tab& tab) {
        return tab.switches >= 15 || (tab.reopened && now - tab.reopened < 120 * kMinute) || (tab.audibleUntil && now - tab.audibleUntil < kMinute);
    };
    const auto idle = [&](int64_t limit, bool spareValued) {
        std::vector<const Tab*> out;
        for (const auto& tab : tabs)
            if (energy::UnloadVeto(tab.tab, now, limit, keepAwake) == energy::Veto::None && !(spareValued && valued(tab))) out.push_back(&tab);
        return out;
    };
    if (pressure != Pressure::None) {
        const uint64_t limit = pressure == Pressure::Hard ? budget.hard : budget.soft;
        const uint64_t target = limit > kHysteresis ? limit - kHysteresis : 0;
        uint64_t over = used > target ? used - target : 0;
        auto list = idle(pressure == Pressure::Hard ? kMinute : 5 * kMinute, pressure != Pressure::Hard);
        if (used) std::erase_if(list, [](const Tab* tab) { return !tab->memory; });
        std::stable_sort(list.begin(), list.end(), [](const Tab* a, const Tab* b) {
            return std::tuple(a->pinned, -double(a->memory), a->tab.lastUsed) < std::tuple(b->pinned, -double(b->memory), b->tab.lastUsed);
        });
        for (const auto* tab : list) {
            if ((used && !over) || chosen.size() >= kMaxAtOnce) break;
            chosen.push_back(tab->tab.id);
            if (!used && pressure == Pressure::Soft) break;
            over -= std::min(over, tab->memory);
        }
    }
    const size_t awake = size_t(std::count_if(tabs.begin(), tabs.end(), [](const Tab& tab) { return !tab.tab.unloaded; })) - chosen.size();
    if (awake > budget.awake) {
        auto list = idle(budget.idle, true);
        std::stable_sort(list.begin(), list.end(), [](const Tab* a, const Tab* b) {
            return std::tuple(a->pinned, a->tab.lastUsed) < std::tuple(b->pinned, b->tab.lastUsed);
        });
        size_t extra = awake - budget.awake;
        for (const auto* tab : list) {
            if (!extra || chosen.size() >= kMaxAtOnce) break;
            if (std::find(chosen.begin(), chosen.end(), tab->tab.id) != chosen.end()) continue;
            chosen.push_back(tab->tab.id);
            --extra;
        }
    }
    return chosen;
}

} // namespace summit::memory
