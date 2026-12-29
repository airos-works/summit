// Energy Saver (#626) and busy background tabs and the task manager (#640):
// when Energy Saver saves, which tabs unload and which stay (vetoes), the
// keep-awake list, busy-tab warnings and the task manager's rows.
#include "core/EnergySaver.h"
#include "core/Profile.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

using namespace summit::energy;

int main()
{
    constexpr int64_t minute = 60000;

    // Modes and power.
    CHECK(ParseMode("off") == Mode::Off && ParseMode("always") == Mode::Always && ParseMode("battery") == Mode::OnBattery);
    CHECK(ParseMode("") == Mode::OnBattery && ParseMode("nonsense") == Mode::OnBattery);
    CHECK(std::string(ModeName(Mode::Off)) == "off" && std::string(ModeName(Mode::OnBattery)) == "battery");
    PowerState mains { true, false, false }, battery { true, true, false }, saver { true, false, true }, none;
    CHECK(!Saving(Mode::OnBattery, mains) && Saving(Mode::OnBattery, battery) && Saving(Mode::OnBattery, saver));
    CHECK(!Saving(Mode::OnBattery, none) && Saving(Mode::Always, none) && Saving(Mode::Always, mains));
    CHECK(!Saving(Mode::Off, battery) && !Saving(Mode::Off, saver));
    SetSavingNow(false);
    CHECK(BackgroundInterval(60) == 60);
    SetSavingNow(true);
    CHECK(SavingNow() && BackgroundInterval(60) == 60 * kBackgroundWorkFactor);
    SetSavingNow(false);

    // Keep-awake sites.
    CHECK(NormalizeSite("https://Mail.Example.com/inbox?x=1") == "mail.example.com");
    CHECK(NormalizeSite("*.example.com") == "example.com" && NormalizeSite(" example.com:8080 ") == "example.com");
    CHECK(NormalizeSite("user@example.org/") == "example.org");
    std::string wrong;
    CHECK((SiteList(" a.example, https://b.example/x;a.example\nc.example ", &wrong) == std::vector<std::string> { "a.example", "b.example", "c.example" }) && wrong.empty());
    CHECK((SiteList("a.example *!, ?? b.example", &wrong) == std::vector<std::string> { "a.example", "b.example" }) && wrong == "*!");
    CHECK(SiteList(" ,; ", nullptr).empty());
    CHECK(NormalizeSite("").empty() && NormalizeSite("https://").empty() && NormalizeSite("exa mple").size() && NormalizeSite("a*b.com").empty());
    CHECK(NormalizeSite("ex<ample.com").empty());
    const std::vector<std::string> awake { "example.com", "music.site.net" };
    CHECK(KeepAwake(awake, "https://example.com/") && KeepAwake(awake, "https://www.example.com/a"));
    CHECK(!KeepAwake(awake, "https://notexample.com/") && !KeepAwake(awake, "https://site.net/"));
    CHECK(KeepAwake(awake, "https://music.site.net/play") && !KeepAwake(awake, "summit:start") && !KeepAwake({}, "https://example.com/"));
    CHECK(UnloadLabel(5) == "5 minutes" && UnloadLabel(60) == "1 hour" && UnloadLabel(240) == "4 hours" && UnloadLabel(0) == "Never");
    CHECK(UnloadChoices().front() == 5 && UnloadChoices().back() == 0);

    // Unloading: long-unused background tabs, the longest first; vetoes.
    const int64_t now = 1000 * minute;
    auto tab = [&](uint64_t id, int64_t unusedMinutes) {
        Tab t;
        t.id = id;
        t.url = "https://site" + std::to_string(id) + ".example/";
        t.lastUsed = now - unusedMinutes * minute;
        return t;
    };
    std::vector<Tab> tabs { tab(1, 40), tab(2, 90), tab(3, 10), tab(4, 31) };
    auto due = TabsToUnload(tabs, now, 30 * minute, {});
    CHECK(due.size() == 3 && due[0] == 2 && due[1] == 1 && due[2] == 4);
    CHECK(TabsToUnload(tabs, now, 30 * minute, {}, 1) == std::vector<uint64_t> { 2 });
    CHECK(TabsToUnload(tabs, now, 0, {}).empty());  // never
    CHECK(TabsToUnload(tabs, now, 120 * minute, {}).empty());
    // The next due time: tab 3 is due in 20 minutes; with all due, now.
    CHECK(NextUnloadDue({ tab(3, 10) }, now, 30 * minute, {}) == now + 20 * minute);
    CHECK(NextUnloadDue(tabs, now, 30 * minute, {}) == now);
    CHECK(!NextUnloadDue(tabs, now, 0, {}));

    // Every veto keeps a tab that is due.
    auto vetoed = [&](auto change) {
        Tab t = tab(9, 600);
        change(t);
        return UnloadVeto(t, now, 30 * minute, awake);
    };
    CHECK(vetoed([](Tab&) { }) == Veto::None);
    CHECK(vetoed([](Tab& t) { t.shown = true; }) == Veto::Shown);
    CHECK(vetoed([](Tab& t) { t.unloaded = true; }) == Veto::Unloaded);
    CHECK(vetoed([](Tab& t) { t.audible = true; }) == Veto::Media);
    CHECK(vetoed([](Tab& t) { t.capturing = true; }) == Veto::Media);
    CHECK(vetoed([](Tab& t) { t.keepsScreenOn = true; }) == Veto::Media);
    CHECK(vetoed([](Tab& t) { t.postPage = true; }) == Veto::Post);
    CHECK(vetoed([](Tab& t) { t.editedForm = true; }) == Veto::Form);
    CHECK(vetoed([](Tab& t) { t.downloading = true; }) == Veto::Download);
    CHECK(vetoed([](Tab& t) { t.discardable = false; }) == Veto::NotDiscardable);
    CHECK(vetoed([](Tab& t) { t.offTheRecord = true; }) == Veto::OffTheRecord);
    CHECK(vetoed([](Tab& t) { t.busy = true; }) == Veto::Busy);
    CHECK(vetoed([](Tab& t) { t.url = "https://www.example.com/x"; }) == Veto::KeepAwake);
    CHECK(vetoed([](Tab& t) { t.lastUsed = now - minute; }) == Veto::Recent);
    // Unloading by hand (#919): everything that ends with the page, typed
    // text first.
    auto loses = [&](auto change) {
        Tab t = tab(9, 0);
        change(t);
        return UnloadLosses(t);
    };
    CHECK(loses([](Tab&) { }).empty());
    CHECK((loses([](Tab& t) { t.audible = true; }) == Losses { Loss::Sound }));
    CHECK((loses([](Tab& t) { t.capturing = true; }) == Losses { Loss::Capture }));
    CHECK((loses([](Tab& t) { t.editedForm = true; }) == Losses { Loss::Form }));
    CHECK((loses([](Tab& t) { t.audible = t.editedForm = true; }) == Losses { Loss::Form, Loss::Sound }));
    CHECK((loses([](Tab& t) { t.capturing = t.editedForm = true; }) == Losses { Loss::Form, Loss::Capture }));
    CHECK((loses([](Tab& t) { t.capturing = t.audible = true; }) == Losses { Loss::Capture, Loss::Sound }));
    CHECK((loses([](Tab& t) { t.capturing = t.audible = t.editedForm = true; }) == Losses { Loss::Form, Loss::Capture, Loss::Sound }));
    CHECK(loses([](Tab& t) { t.unloaded = t.audible = t.editedForm = true; }).empty());
    // What only the automatic rules look at does not hold the menu up.
    CHECK(loses([](Tab& t) { t.discardable = false; t.downloading = t.postPage = t.busy = true; t.url = "https://www.example.com/x"; }).empty());

    CHECK(UnloadQuestion({}) == "Unload this tab?" && UnloadQuestion({ "" }) == "Unload this tab?");
    CHECK(UnloadQuestion({ "A page" }) == "Unload “A page”?");
    CHECK(UnloadQuestion({ std::string(59, 'a') + "é and more" }) == "Unload “" + std::string(59, 'a') + "é…”?");
    CHECK(UnloadQuestion({ "A", "B", "C" }) == "Unload 3 tabs?");

    const std::string typed = "The page has typed text or changed choices that were not sent, which would be lost. ";
    const std::string again = "The page loads again when you select the tab.";
    CHECK(UnloadWarning({ {} }) == again);
    CHECK(UnloadWarning({ { Loss::Form } }) == typed + again);
    CHECK(UnloadWarning({ { Loss::Sound, Loss::Form } }) == typed + "It is also playing sound, which stops. " + again);
    CHECK(UnloadWarning({ { Loss::Capture, Loss::Form } })
        == typed + "It is also using the camera or the microphone, or sharing the screen, which ends. " + again);
    CHECK(UnloadWarning({ { Loss::Sound, Loss::Capture } })
        == "The page is using the camera or the microphone, or sharing the screen, which ends. It is also playing sound, which stops. " + again);
    CHECK(UnloadWarning({ { Loss::Unknown, Loss::Sound } })
        == "The page does not answer, so Summit cannot tell whether typed text would be lost. It is also playing sound, which stops. " + again);
    CHECK(UnloadWarning({ { Loss::Form, Loss::Sound }, {}, { Loss::Form } })
        == "2 tabs have typed text or changed choices that were not sent, which would be lost. 1 tab is playing sound, which stops. "
           "The pages load again when you select the tabs.");

    CHECK(UnloadedText(0, {}) == "There was no tab to unload.");
    CHECK(UnloadedText(1, {}) == "Unloaded 1 tab; it loads again when selected.");
    CHECK(UnloadedText(3, { { Loss::Form }, { Loss::Sound, Loss::Form }, { Loss::Form } })
        == "Unloaded 3 tabs; they load again when selected. 3 tabs stay awake (typed text, sound).");
    CHECK(UnloadedText(0, { { Loss::Capture } }) == "1 tab stays awake (camera, microphone or screen in use).");
    for (auto veto : { Veto::Post, Veto::Form, Veto::Download, Veto::Media, Veto::KeepAwake })
        CHECK(std::string(VetoText(veto)).size() > 5);
    {
        std::vector<Tab> mixed { tab(1, 100), tab(2, 100), tab(3, 100), tab(4, 100), tab(5, 100), tab(6, 100) };
        mixed[0].audible = true;
        mixed[1].postPage = true;
        mixed[2].editedForm = true;
        mixed[3].downloading = true;
        mixed[4].capturing = true;
        CHECK(TabsToUnload(mixed, now, 30 * minute, {}) == std::vector<uint64_t> { 6 });
    }
    CHECK(std::string(kEditedFormScript).find("defaultValue") != std::string::npos);

    // Busy tabs: 0.7 of a core for two minutes, all of the process's tabs
    // hidden two minutes, once per site, then quiet for two hours.
    {
        BusyMonitor monitor;
        const int64_t start = 5000 * minute;
        std::vector<BusyMonitor::TabInfo> infos {
            { 1, 100, "https://www.spinner.example/", true, start, false },
            { 2, 200, "https://idle.example/", true, start, false },
            { 3, 300, "https://busy-but-shown.example/", false, 0, false },
            { 4, 400, "https://music.example/", true, start, true },
        };
        CHECK(BusyMonitor::Wanted(infos));
        CHECK(!BusyMonitor::Wanted({ { 5, 0, "https://unloaded.example/", true, start, false } }));
        CHECK(!BusyMonitor::Wanted({ { 6, 600, "https://shown.example/", false, 0, false } }));
        int64_t cpu100 = 0, cpu200 = 0, cpu300 = 0, cpu400 = 0;
        std::vector<BusyMonitor::Warning> first;
        int64_t firstAt = 0;
        for (int64_t t = start; t <= start + 4 * minute; t += 10000) {
            monitor.Record(t, { { 100, cpu100 }, { 200, cpu200 }, { 300, cpu300 }, { 400, cpu400 } });
            auto warnings = monitor.Warnings(t, infos);
            if (!warnings.empty() && first.empty()) {
                first = warnings;
                firstAt = t;
            } else
                CHECK(warnings.empty());  // once, then quiet
            cpu100 += 9000 * 1000;   // 0.9 core
            cpu200 += 100 * 1000;    // 0.01 core
            cpu300 += 10000 * 1000;  // a whole core, but shown
            cpu400 += 10000 * 1000;  // a whole core, but exempt (audible)
        }
        CHECK(first.size() == 1 && first[0].site == "spinner.example" && first[0].tabs == std::vector<uint64_t> { 1 });
        CHECK(first.size() == 1 && first[0].cores > 0.85 && first[0].cores < 0.95);
        // About two minutes after the tab went behind and the samples started.
        CHECK(firstAt >= start + 2 * minute && firstAt <= start + 2 * minute + 20000);
        CHECK(monitor.Usage(200, start + 4 * minute).value_or(1) < 0.05);
        // Two hours later it warns again.
        int64_t t = start + 2 * 60 * minute + 3 * minute;
        for (int64_t s = t - 3 * minute; s <= t; s += 10000) {
            cpu100 += 9000 * 1000;
            monitor.Record(s, { { 100, cpu100 } });
        }
        auto again = monitor.Warnings(t, { infos[0] });
        CHECK(again.size() == 1 && again[0].site == "spinner.example");
        // Keep Running quiets the site again.
        monitor.Quiet("spinner.example", t + 10000);
        cpu100 += 9000 * 1000;
        monitor.Record(t + 10000, { { 100, cpu100 } });
        CHECK(monitor.Warnings(t + 10000, { infos[0] }).empty());
        // A process that shares a shown tab is not warned about.
        BusyMonitor shared;
        std::vector<BusyMonitor::TabInfo> pair { { 1, 100, "https://a.example/", true, start, false }, { 2, 100, "https://b.example/", false, 0, false } };
        int64_t cpu = 0;
        bool warned = false;
        for (int64_t s = start; s <= start + 3 * minute; s += 10000) {
            shared.Record(s, { { 100, cpu } });
            warned |= !shared.Warnings(s, pair).empty();
            cpu += 10000 * 1000;
        }
        CHECK(!warned);
        // A tab hidden for less than two minutes is not warned about, even busy.
        BusyMonitor recent;
        cpu = 0;
        warned = false;
        for (int64_t s = start; s <= start + 3 * minute; s += 10000) {
            recent.Record(s, { { 100, cpu } });
            warned |= !recent.Warnings(s, { { 1, 100, "https://a.example/", true, start + 2 * minute, false } }).empty();
            cpu += 10000 * 1000;
        }
        CHECK(!warned);
    }

    // Task manager rows.
    {
        std::vector<TaskProcess> before { { 1, "browser", 1000000, 0 }, { 10, "web", 0, 0 }, { 11, "web", 0, 0 }, { 20, "network", 0, 0 } };
        std::vector<TaskProcess> after { { 1, "browser", 1100000, 200 << 20 }, { 10, "web", 1500000, 300 << 20 }, { 11, "web", 20000, 100 << 20 },
            { 12, "web", 5000, 50 << 20 }, { 20, "network", 10000, 40 << 20 } };
        std::vector<TaskTab> tabTasks { { "1.1", "Spinner", "https://spinner.example/", 10, false, false, false },
            { "1.2", "Other", "https://other.example/", 11, true, false, false }, { "1.3", "Again", "https://other.example/2", 11, false, false, false },
            { "1.4", "Asleep", "https://asleep.example/", 0, false, true, false }, { "2.1", "Secret", "https://secret.example/", 13, false, false, true } };
        std::vector<TaskPage> pages { { 12, "webkit-extension://abc/background.html" } };
        auto rows = TaskRows(before, after, 2000000, tabTasks, pages);
        CHECK(rows.size() == 6);
        CHECK(rows[0].role == "browser" && rows[0].title == "Summit" && rows[0].cpu > 0.049 && rows[0].cpu < 0.051);
        CHECK(rows[1].pid == 10 && rows[1].title == "Tab: Spinner" && rows[1].cpu > 0.74 && rows[1].cpu < 0.76);
        CHECK(rows[2].pid == 11 && rows[2].title == "Tab: Other (+1 more)" && rows[2].tabs.size() == 2);
        CHECK(rows[3].pid == 12 && rows[3].title == "Extension" && rows[3].cpu == 0);  // new: no CPU yet
        CHECK(rows[4].role == "network" && rows[4].title == "Network");
        CHECK(rows[5].role == "unloaded" && rows[5].title == "Tab: Asleep (unloaded)" && rows[5].tabs == std::vector<std::string> { "1.4" });
        auto json = TaskRowsJSON(rows);
        CHECK(json.size() == 6 && json[1]["cpuPercent"] == 75.0 && json[1]["memoryMiB"] == 300.0 && json[1]["pid"] == 10);
        CHECK(!json[5].contains("pid") && json[3]["pages"].size() == 1);
        CHECK(MemoryText(300 << 20) == "300 MB" && MemoryText(int64_t(1536) << 20) == "1.5 GB" && MemoryText(0) == "–");
        CHECK(CpuText(0.75) == "75 %" && CpuText(0.012) == "1.2 %" && CpuText(0) == "0 %");
        // A private tab's title is not shown.
        auto privateRows = TaskRows({}, { { 13, "web", 0, 1 } }, 1000000, tabTasks, {});
        CHECK(privateRows.size() == 2 && privateRows[0].title == "Tab: Private tab");
    }

    // Preferences round trip.
    {
        summit::Profile profile;
        CHECK(profile.energySaver == "battery" && profile.unloadUnusedMinutes == 30 && profile.keepAwakeSites.empty() && profile.busyTabWarnings);
        profile.energySaver = "always";
        profile.unloadUnusedMinutes = 5;
        profile.keepAwakeSites = { "example.com" };
        profile.busyTabWarnings = false;
        std::string error;
        auto loaded = summit::Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
        CHECK(loaded.energySaver == "always" && loaded.unloadUnusedMinutes == 5 && loaded.keepAwakeSites == std::vector<std::string> { "example.com" }
            && !loaded.busyTabWarnings);
        auto json = nlohmann::json::parse(profile.Serialize());
        json["energySaver"]["mode"] = "bogus";
        json["energySaver"]["unloadAfterMinutes"] = -3;
        auto fixed = summit::Profile::FromJSON(json, error);
        CHECK(fixed.energySaver == "battery" && fixed.unloadUnusedMinutes == 0);
    }

    if (failures) std::fprintf(stderr, "%d failures\n", failures);
    else std::puts("energy saver: all passed");
    return failures ? 1 : 0;
}
