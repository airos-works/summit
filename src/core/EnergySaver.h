#pragma once
// Energy Saver (#626, docs/energy-saver.md) and busy background tabs (#640,
// docs/task-manager.md): the rules every front end follows.
//
// - Energy Saver is Off, On battery (the default) or Always. While it saves,
//   pages run in WebKit's low power mode (30 rendering updates a second),
//   background tabs unused for a set time are unloaded unless a veto keeps
//   them, and Summit's own periodic work runs less often.
// - A web process whose tabs have all been hidden for two minutes and that
//   used at least 0.7 of a core over those two minutes is "busy": the window
//   says so, once per site, with Keep Running and Unload.
// - The task manager's rows: one per process with its tabs and pages, CPU and
//   memory.
//
// Times are milliseconds on a monotonic clock unless named otherwise.
#include <nlohmann/json.hpp>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace summit::energy {

enum class Mode { Off, OnBattery, Always };
// "off", "battery", "always"; anything else is the default, On battery.
Mode ParseMode(std::string_view);
const char* ModeName(Mode);

// What the system says about its power: a battery that discharges, and the
// system's own power-saving profile (power-profiles-daemon's power-saver on
// Linux, Android's Battery Saver). known: there is a battery or profile at
// all (a desktop or a VM has neither).
struct PowerState {
    bool known = false;
    bool onBattery = false;
    bool systemSaver = false;
};
// Whether Energy Saver saves now: Always; On battery while the machine runs on
// its battery or the system saves power.
bool Saving(Mode, const PowerState&);

// Summit's own periodic work (feed checks, filter list updates, sync) runs
// this many times less often while saving. The front ends set the state;
// schedulers anywhere read it.
inline constexpr int kBackgroundWorkFactor = 4;
void SetSavingNow(bool);
bool SavingNow();
// interval, or kBackgroundWorkFactor times it while saving (any unit).
int64_t BackgroundInterval(int64_t interval);

// "Keep these sites awake": host names (lowercase, no scheme, port or path);
// a rule covers its subdomains ("example.com" keeps www.example.com awake).
// NormalizeSite() makes a rule from what the person typed ("https://Mail.
// Example.com/inbox" -> "mail.example.com", "*.example.com" ->
// "example.com"); empty when it names no host.
std::string NormalizeSite(std::string_view input);
// The rules in a line of them, with commas, semicolons or spaces between; the
// first word that is no site goes into notASite.
std::vector<std::string> SiteList(std::string_view text, std::string* notASite = nullptr);
bool KeepAwake(const std::vector<std::string>& sites, std::string_view url);
// The choices of "Unload tabs not used for": minutes, 0 for never.
const std::vector<int>& UnloadChoices();
std::string UnloadLabel(int minutes);

// A background tab, as the unloading pass sees it.
struct Tab {
    uint64_t id = 0;
    std::string url;
    // When it was last shown or used (ms, monotonic).
    int64_t lastUsed = 0;
    bool shown = false;           // on screen (selected, tiled, previewed)
    bool unloaded = false;        // no page (unloaded, or not loaded yet)
    bool audible = false;         // plays sound
    bool capturing = false;       // camera, microphone or screen
    bool keepsScreenOn = false;   // a wake lock
    bool discardable = true;      // false: an extension said so (tabs.update autoDiscardable)
    bool offTheRecord = false;    // a private visit whose session would end
    bool busy = false;            // DevTools, Reader, PiP, full screen, a crash or error page
    bool postPage = false;        // its page was the answer to a form sent (POST)
    bool editedForm = false;      // a form field the person changed and did not send
    bool downloading = false;     // a download it started is running
};
enum class Veto { None, Shown, Unloaded, Recent, Media, Post, Form, Download, KeepAwake, NotDiscardable, OffTheRecord, Busy };
const char* VetoText(Veto);
// Why tab stays loaded at now with the limit (ms) and keep-awake list.
Veto UnloadVeto(const Tab&, int64_t now, int64_t limit, const std::vector<std::string>& keepAwake);
// The tabs to unload now, the longest unused first, at most max. limit <= 0:
// none (never).
std::vector<uint64_t> TabsToUnload(const std::vector<Tab>&, int64_t now, int64_t limit, const std::vector<std::string>& keepAwake, size_t max = 4);
// When the next tab's limit is reached, for a front end that sleeps until
// then; nullopt when no tab is waiting for one.
std::optional<int64_t> NextUnloadDue(const std::vector<Tab>&, int64_t now, int64_t limit, const std::vector<std::string>& keepAwake);

// Page check for Tab::editedForm: run in Summit's own script world, it
// answers true when a text field, text area, check box, radio button or
// list of the page differs from what the page loaded with.
extern const char* const kEditedFormScript;

// Unloading by hand (#919): everything that would end with the tab's page,
// what cannot be made good first. The menu names it all and asks before it
// unloads; several tabs at once (Unload Other Tabs, a group's) leave such tabs
// awake and say how many. The automatic rules above are not used for it, nor
// it by them. Not a running download: it goes on without its page.
enum class Loss { Form, Unknown, Capture, Sound };
using Losses = std::set<Loss>;
// Form: Tab::editedForm, asked of the page just now, whatever else the tab
// does. Unknown is the front end's, for a page that did not answer.
Losses UnloadLosses(const Tab&);
// The question for one or more tabs (with one entry for each, empty where
// nothing is lost): its title, its text and its button.
std::string UnloadQuestion(const std::vector<std::string>& titles);
std::string UnloadWarning(const std::vector<Losses>& tabs);
extern const char* const kUnloadAnyway;
// The message after several: how many were unloaded, and why the others
// stay awake (kept: one for each).
std::string UnloadedText(size_t unloaded, const std::vector<Losses>& kept);

// Busy background tabs (#640).
class BusyMonitor {
public:
    struct Config {
        double cores = 0.7;            // at least this share of one core...
        int64_t window = 120000;       // ...over this long
        int64_t hidden = 120000;       // every tab of the process hidden this long
        int64_t quiet = 2 * 3600000;   // a site warned about is quiet this long
        int64_t interval = 10000;      // sampling period
    };
    BusyMonitor() = default;
    explicit BusyMonitor(Config config) : fConfig(config) { }
    const Config& config() const { return fConfig; }

    struct TabInfo {
        uint64_t id = 0;
        int pid = 0;
        std::string url;
        bool hidden = false;
        int64_t hiddenSince = 0;
        // Never warned about: audible, capturing, picture in picture,
        // private windows, kept-awake sites.
        bool exempt = false;
    };
    struct Sample {
        int pid = 0;
        int64_t cpuMicros = 0;  // CPU time the process used in all
    };
    // Whether sampling is wanted at all: some tab has a page and is hidden.
    static bool Wanted(const std::vector<TabInfo>&);
    // A sample of the processes at now; processes no longer named are
    // forgotten.
    void Record(int64_t now, const std::vector<Sample>&);
    // The share of a core process pid used over the last window, when the
    // samples cover a whole window.
    std::optional<double> Usage(int pid, int64_t now) const;

    struct Warning {
        std::string site;              // registrable domain
        std::vector<uint64_t> tabs;
        double cores = 0;              // the busiest process's share
    };
    // Sites to warn about now, given the tabs; each warned site is quiet for
    // Config::quiet afterwards.
    std::vector<Warning> Warnings(int64_t now, const std::vector<TabInfo>&);
    // Keep Running: quiet for Config::quiet (the notice already made it so;
    // this restarts the time).
    void Quiet(const std::string& site, int64_t now);

private:
    Config fConfig;
    std::map<int, std::deque<std::pair<int64_t, int64_t>>> fSamples;
    std::map<std::string, int64_t> fQuietUntil;
};

// The task manager (#640).
struct TaskProcess {
    int pid = 0;
    std::string role;          // "browser", "web", "network", "gpu", or another program's name
    int64_t cpuMicros = 0;     // CPU time used in all
    int64_t memoryBytes = 0;   // resident
};
struct TaskTab {
    std::string id;            // the front end's tab name ("WINDOW.TAB")
    std::string title, url;
    int pid = 0;
    bool shown = false, unloaded = false, privateWindow = false;
    bool locked = false; // of a locked space (#1377): has no name
};
// A page of the engine that is not a tab's: an extension's background page
// or popup, a service worker's.
struct TaskPage {
    int pid = 0;
    std::string url;
};
struct TaskRow {
    int pid = 0;
    std::string role;
    std::string title;          // what the row stands for
    std::vector<std::string> tabs, pages;
    double cpu = 0;             // share of one core over the last period, 0-N
    int64_t memoryBytes = 0;
};
// Rows for the processes in now: CPU from the difference with before over
// elapsed microseconds. The browser first, then web processes by CPU, then
// the others. Unloaded tabs (no process) come last, one row each.
std::vector<TaskRow> TaskRows(const std::vector<TaskProcess>& before, const std::vector<TaskProcess>& now, int64_t elapsedMicros,
    const std::vector<TaskTab>& tabs, const std::vector<TaskPage>& pages);
nlohmann::json TaskRowsJSON(const std::vector<TaskRow>&);
// "123 MB", "1.4 GB"; "12 %" (of one core, as ProcessController shows).
std::string MemoryText(int64_t bytes);
std::string CpuText(double cores);

} // namespace summit::energy
