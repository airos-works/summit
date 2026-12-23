#include "BusyTabs.h"
#include "PictureInPicture.h"
#include <WebKit/WKPagePrivate.h>
#include <set>

namespace summit::win {
namespace {
// Kernel and user time in microseconds.
std::optional<int64_t> processorTime(int pid)
{
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!process) return {};
    FILETIME start, end, kernel, user;
    const bool known = GetProcessTimes(process, &start, &end, &kernel, &user);
    CloseHandle(process);
    if (!known) return {};
    const auto ticks = [](FILETIME time) { return int64_t(uint64_t(time.dwHighDateTime) << 32 | time.dwLowDateTime); };
    return (ticks(kernel) + ticks(user)) / 10;
}

bool seenNow(const Tab& tab) { return tab.window.onScreen(tab) && !tab.window.minimized; }
}

BusyTabs::BusyTabs(Application& app) : app(app) { apply(); }
BusyTabs::~BusyTabs() { if (timer) KillTimer(nullptr, timer); }

void BusyTabs::apply()
{
    if (app.profile.busyTabWarnings == bool(timer)) return;
    if (timer) {
        KillTimer(nullptr, std::exchange(timer, 0));
        monitor.Record(int64_t(GetTickCount64()), {});
        warning.reset();
        show(nullptr);
        return;
    }
    timer = SetTimer(nullptr, 0, UINT(monitor.config().interval), [](HWND, UINT, UINT_PTR, DWORD) {
        if (auto* app = Application::shared; app && app->busyTabs) app->busyTabs->check();
    });
}

void BusyTabs::check()
{
    if (app.ending || app.restoring) return;
    const auto now = int64_t(GetTickCount64());
    std::vector<energy::BusyMonitor::TabInfo> tabs;
    std::map<int64_t, int64_t> present;
    for (const auto& window : app.windows)
        for (const auto& tab : window->tabs) {
            if (!tab->page) continue;
            energy::BusyMonitor::TabInfo info;
            info.id = uint64_t(tab->id);
            info.pid = WKPageGetProcessIdentifier(tab->page);
            if (info.pid <= 0) continue;
            info.url = tab->record.url;
            info.hidden = !seenNow(*tab);
            // One that was never shown is hidden since it was first met.
            const auto before = seen.find(tab->id);
            info.hiddenSince = present[tab->id] = !info.hidden || before == seen.end() ? now : before->second;
            // Nothing is said about private pages.
            info.exempt = window->privateMode || (tab->audible && !tab->muted) || tab->captureKinds() || tab->popped
                || (app.pip && app.pip->shows(*tab)) || energy::KeepAwake(app.profile.keepAwakeSites, info.url);
            tabs.push_back(std::move(info));
        }
    seen = std::move(present);
    // Its tabs may be shown, unloaded or closed by now.
    if (warning && !stands()) {
        warning.reset();
        show(nullptr);
    }
    if (!energy::BusyMonitor::Wanted(tabs)) {
        // Sampling starts over when it is wanted again.
        monitor.Record(now, {});
        return;
    }
    std::set<int> processes;
    for (const auto& tab : tabs) processes.insert(tab.pid);
    std::vector<energy::BusyMonitor::Sample> samples;
    for (const auto pid : processes)
        if (const auto time = processorTime(pid)) samples.push_back({ pid, *time });
    monitor.Record(now, samples);
    // The next one waits for the answer to this one.
    if (warning) return;
    auto warnings = monitor.Warnings(now, tabs);
    if (warnings.empty()) return;
    const auto* first = tabWithID(int64_t(warnings.front().tabs.front()));
    if (!first) return;
    auto* window = &first->window;
    if (window->minimized || window->occluded || window->compact)
        for (const auto& other : app.windows)
            if (!other->privateMode && !other->compact && !other->minimized && !other->occluded && !other->closing) window = other.get();
    warning = std::move(warnings.front());
    show(window);
}

bool BusyTabs::stands() const
{
    if (std::ranges::none_of(app.windows, [this](auto& window) { return window.get() == place && !window->closing; })) return false;
    return std::ranges::any_of(warning->tabs, [](auto id) {
        const auto* tab = tabWithID(int64_t(id));
        return tab && tab->page && !seenNow(*tab);
    });
}

void BusyTabs::show(Window* window)
{
    const auto* before = std::exchange(place, window);
    for (const auto& each : app.windows)
        if ((each.get() == before || each.get() == window) && each->tab()) each->translationChanged(*each->tab());
}

std::optional<TranslationNotice> BusyTabs::notice(const Window& window) const
{
    if (!warning || &window != place) return {};
    return TranslationNotice { DisplayText(warning->site, 60) + " is using a lot of power in a background tab ("
            + energy::CpuText(warning->cores) + " of a processor core for two minutes).",
        { { warning->tabs.size() > 1 ? "Unload tabs" : "Unload tab", "unload" }, { "Keep running", "keep" }, { "Always for this site", "always" } } };
}

void BusyTabs::command(const std::string& answer)
{
    if (!warning) return;
    const auto about = *std::exchange(warning, std::nullopt);
    auto* window = app.windows.end() == std::ranges::find_if(app.windows, [this](auto& each) { return each.get() == place; }) ? nullptr : const_cast<Window*>(place);
    show(nullptr);
    if (answer == "always") {
        // The list of Preferences: never warned about or unloaded.
        const auto site = energy::NormalizeSite(about.site);
        auto& sites = app.profile.keepAwakeSites;
        if (!site.empty() && std::ranges::find(sites, site) == sites.end()) {
            sites.push_back(site);
            app.schedule();
        }
    } else if (answer == "unload") {
        size_t count = 0;
        for (const auto id : about.tabs)
            if (auto* tab = tabWithID(int64_t(id)); tab && tab->page && !tab->window.onScreen(*tab)) {
                tab->unload();
                tab->unloadedAt = TabUseNow();
                tab->window.invalidate();
                ++count;
            }
        if (count && window) window->showToast(L"Unloaded " + std::to_wstring(count) + (count == 1 ? L" tab of " : L" tabs of ") + wide(DisplayText(about.site, 60))
            + (count == 1 ? L". It loads again when selected." : L". They load again when selected."));
    } else monitor.Quiet(about.site, int64_t(GetTickCount64()));
}

void Application::applyBusyTabs()
{
    if (busyTabs) busyTabs->apply();
    else if (profile.busyTabWarnings) busyTabs = std::make_unique<BusyTabs>(*this);
}
}
