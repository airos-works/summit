// Summit for Linux: Energy Saver (#626, docs/energy-saver.md), busy
// background tabs and unresponsive pages (#640, docs/task-manager.md), as
// air/OS's (src/ui/BrowserWindowEnergy.cpp, src/main.cpp UpdateEnergySaver).
// The rules are core/EnergySaver's; this is the Linux side: the power state
// (UPower over D-Bus, GLib's power profile monitor), /proc for CPU time, the
// engine's web processes and the tabs' notices.
#include "Browser.h"
#include "TaskManager.h"
#include "WorldScripts.h"
#include "core/LogText.h"

#include <dlfcn.h>
#include <gio/gio.h>
#include <glib.h>

#include <cstdlib>
#include <set>

namespace summit::desktop {

namespace energy = summit::energy;

namespace {

int64_t MonotonicMs()
{
    return g_get_monotonic_time() / 1000;
}

// A battery in the computer (not a mouse's or a keyboard's): "on mains"
// then means something; without one the log says "no battery".
bool HasBattery()
{
    GDir* dir = g_dir_open("/sys/class/power_supply", 0, nullptr);
    if (!dir)
        return false;
    bool found = false;
    while (const char* name = g_dir_read_name(dir)) {
        const std::string base = std::string("/sys/class/power_supply/") + name;
        gchar* type = nullptr;
        gchar* scope = nullptr;
        if (g_file_get_contents((base + "/type").c_str(), &type, nullptr, nullptr) && g_str_has_prefix(type, "Battery")) {
            g_file_get_contents((base + "/scope").c_str(), &scope, nullptr, nullptr);
            found = !scope || !g_str_has_prefix(scope, "Device");
        }
        g_free(type);
        g_free(scope);
        if (found)
            break;
    }
    g_dir_close(dir);
    return found;
}

// The engine's low power mode (Summit's engine addition; an older engine
// has none): pages' animations at 30 fps.
using SetLowPowerMode = void (*)(gboolean);
SetLowPowerMode LowPowerModeFunction()
{
    static SetLowPowerMode function = reinterpret_cast<SetLowPowerMode>(dlsym(RTLD_DEFAULT, "webkit_summit_set_low_power_mode"));
    return function;
}

const char* const kUnresponsiveText = "This page isn't responding. You can wait for it, or end it (its process ends).";

// The running downloads' pages (a download knows the page that started it
// while it runs).
std::set<WebKitWebView*> DownloadingViews(Downloads& downloads)
{
    std::set<WebKitWebView*> views;
    for (const auto& item : downloads.items())
        if (item->download && item->record.state == DownloadStatus::State::Active)
            if (auto* view = webkit_download_get_web_view(item->download))
                views.insert(view);
    return views;
}

// A tab as Energy Saver's rules see it (Browser fills in what is private
// to the tab: a form's answer, a changed form, a download).
energy::Tab EnergyTab(const Window& window, const Tab& tab)
{
    energy::Tab state;
    state.id = tab.id();
    state.url = tab.url();
    state.lastUsed = tab.energyLastUsed();
    state.shown = window.onScreen(tab);
    state.unloaded = !tab.view();
    state.audible = tab.playingAudio() && !tab.muted();
    state.capturing = tab.capturing();
    state.discardable = tab.fAutoDiscardable;
    state.offTheRecord = tab.offTheRecord() != nullptr;
    state.busy = tab.loading() || tab.crashed() || tab.unresponsive() || tab.readerActive() || tab.responsive().active;
    return state;
}

struct FormQuery {
    uint64_t tab;
    WebKitWebView* view;
    int64_t idle;
    UnloadReason reason;
};

} // namespace

static std::string BusyText(const std::string& site, double cores)
{
    return site + " is using a lot of power in a background tab (" + energy::CpuText(cores) + " of a processor core for two minutes).";
}

void WindowDelegate::busyTabWarning(const std::string& site, const std::vector<uint64_t>& tabs, double cores)
{
    const std::string text = BusyText(site, cores);
    auto answer = [site, tabs](const char* action) {
        return [site, tabs, action] { Browser::shared().answerBusyTabs(site, tabs, action); };
    };
    actionNotice(text, { { "Keep Running", answer("keep") }, { "Always for This Site", answer("always") },
        { tabs.size() > 1 ? "Unload Tabs" : "Unload Tab", answer("unload") } });
}

std::vector<std::string> ParseSiteList(const std::string& text, std::string* notASite)
{
    return energy::SiteList(text, notASite);
}

std::string SiteListText(const std::vector<std::string>& sites)
{
    std::string text;
    for (const auto& site : sites)
        text += (text.empty() ? "" : ", ") + site;
    return text;
}

Tab* Browser::findTab(uint64_t id) const
{
    for (const auto& window : fWindows)
        if (Tab* tab = window->find(id); tab && !tab->mirror())
            return tab;
    return nullptr;
}

void Browser::startEnergyChecks()
{
    if (fEnergySource)
        return;
    fEnergyTicks = 0;
    fEnergySource = g_timeout_add_seconds(10, +[](gpointer) -> gboolean {
        Browser::shared().energyTick();
        return G_SOURCE_CONTINUE;
    }, nullptr);
    // UPower's OnBattery, read from its proxy's cache (made without waiting:
    // a system without UPower or a system bus has no battery state).
    if (!fUPower && !fUPowerCancellable) {
        fUPowerCancellable = g_cancellable_new();
        g_dbus_proxy_new_for_bus(G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, nullptr, "org.freedesktop.UPower",
            "/org/freedesktop/UPower", "org.freedesktop.UPower", fUPowerCancellable,
            +[](GObject*, GAsyncResult* result, gpointer) {
                GError* error = nullptr;
                GDBusProxy* proxy = g_dbus_proxy_new_for_bus_finish(result, &error);
                if (!proxy) {
                    if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
                        g_message("Summit: Energy Saver has no battery state (UPower: %s)", log::Plain(error->message));
                    g_error_free(error);
                    return;
                }
                auto& browser = Browser::shared();
                browser.fUPower = proxy;
                g_signal_connect(proxy, "g-properties-changed", G_CALLBACK(+[](GDBusProxy*, GVariant*, GStrv, gpointer) {
                    Browser::shared().updateEnergySaver();
                }), nullptr);
                browser.updateEnergySaver();
            }, nullptr);
    }
#if GLIB_CHECK_VERSION(2, 70, 0)
    // The system's power saver (power-profiles-daemon's power-saver profile,
    // or the portal's).
    if (!fPowerProfileMonitor) {
        if (auto* monitor = g_power_profile_monitor_dup_default()) {
            fPowerProfileMonitor = G_OBJECT(monitor);
            g_signal_connect(monitor, "notify::power-saver-enabled", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer) {
                Browser::shared().updateEnergySaver();
            }), nullptr);
        }
    }
#endif
    updateEnergySaver();
}

void Browser::stopEnergyChecks()
{
    if (fEnergySource)
        g_source_remove(std::exchange(fEnergySource, 0));
    // Sampling starts over with the next window.
    fBusyTabs.Record(0, { });
    fEnergyFormCheck = 0;
}

void Browser::energySettingsChanged()
{
    updateEnergySaver();
}

void Browser::updateEnergySaver()
{
    const auto mode = energy::ParseMode(fProfile.energySaver);
    energy::PowerState power;
    power.known = HasBattery();
    if (fUPower) {
        if (GVariant* value = g_dbus_proxy_get_cached_property(fUPower, "OnBattery")) {
            if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)) {
                power.onBattery = g_variant_get_boolean(value);
                power.known = power.known || power.onBattery;
            }
            g_variant_unref(value);
        }
    }
#if GLIB_CHECK_VERSION(2, 70, 0)
    if (fPowerProfileMonitor)
        power.systemSaver = g_power_profile_monitor_get_power_saver_enabled(G_POWER_PROFILE_MONITOR(fPowerProfileMonitor));
#endif
    // SUMMIT_ON_BATTERY=1 pretends to run on battery, 0 on mains (tests).
    if (const char* value = std::getenv("SUMMIT_ON_BATTERY"); value && *value) {
        power.known = true;
        power.onBattery = *value == '1';
    }
    const bool saving = energy::Saving(mode, power);
    if (fEnergySaving == saving)
        return;
    fEnergySaving = saving;
    energy::SetSavingNow(saving);
    auto lowPowerMode = LowPowerModeFunction();
    if (lowPowerMode)
        lowPowerMode(saving);
    g_message("Summit: Energy Saver %s (%s%s%s)%s", saving ? "saves" : "does not save", log::Plain(energy::ModeName(mode)),
        power.known ? (power.onBattery ? ", on battery" : ", on mains") : ", no battery",
        power.systemSaver ? ", system power saver" : "", lowPowerMode ? "" : "; the engine has no low power mode");
}

void Browser::energyTick()
{
    if (fQuitting)
        return;
    const int64_t now = MonotonicMs();
    // The power state every 30 s (UPower's and the power profile's changes
    // come at once).
    if (fEnergyTicks++ % 3 == 0)
        updateEnergySaver();
    for (const auto& window : fWindows)
        for (const auto& tab : window->tabs())
            if (window->onScreenNow(*tab))
                tab->fLastOnScreen = now;
    checkBusyTabs(now);
    checkMemory(now);
    busyNoticesChanged();
    if (energySaving())
        unloadUnusedTabs(now);
}

// A web process that used at least 0.7 of a core over two minutes while all
// its tabs were hidden (#640): sampled only while some loaded tab is hidden.
void Browser::checkBusyTabs(int64_t now)
{
    std::vector<energy::BusyMonitor::TabInfo> tabs;
    for (const auto& window : fWindows) {
        for (const auto& tab : window->tabs()) {
            if (!tab->view() || tab->crashed())
                continue;
            energy::BusyMonitor::TabInfo info;
            info.id = tab->id();
            info.pid = taskmanager::WebProcessOf(*tab);
            if (info.pid <= 0)
                continue;
            info.url = tab->url();
            info.hidden = !window->onScreenNow(*tab);
            info.hiddenSince = tab->energyLastUsed();
            // Never private or off-the-record pages (nothing is said about
            // them), nor those playing sound, capturing, or kept awake.
            info.exempt = tab->unrecorded() || (tab->playingAudio() && !tab->muted()) || tab->capturing()
                || energy::KeepAwake(fProfile.keepAwakeSites, tab->url());
            tabs.push_back(std::move(info));
        }
    }
    if (!fProfile.busyTabWarnings || !energy::BusyMonitor::Wanted(tabs)) {
        // Sampling starts over when it is wanted again.
        fBusyTabs.Record(now, { });
        return;
    }
    std::set<int> processes;
    for (const auto& tab : tabs)
        processes.insert(tab.pid);
    std::vector<energy::BusyMonitor::Sample> samples;
    for (int pid : processes)
        if (const int64_t cpu = taskmanager::CpuMicros(pid); cpu >= 0)
            samples.push_back({ pid, cpu });
    fBusyTabs.Record(now, samples);
    for (const auto& warning : fBusyTabs.Warnings(now, tabs)) {
        if (warning.tabs.empty())
            continue;
        Tab* first = findTab(warning.tabs.front());
        if (!first || !first->window().delegate())
            continue;
        g_message("Summit: a background tab uses %.0f%% of a core (busy-tab notice)", warning.cores * 100);
        // In a window that can be seen, when the tab's own is minimised.
        Window* window = &first->window();
        for (const auto& other : fWindows)
            if (window->fCovered && !other->fCovered && !other->isPrivate() && other->webApp().empty() && other->delegate())
                window = other.get();
        fBusyNotices.push_back({ BusyText(warning.site, warning.cores), window->id(), warning.tabs });
        window->delegate()->busyTabWarning(warning.site, warning.tabs, warning.cores);
    }
}

void Browser::busyNoticesChanged()
{
    std::erase_if(fBusyNotices, [this](const BusyNotice& notice) {
        if (std::any_of(notice.tabs.begin(), notice.tabs.end(), [this](uint64_t id) {
                const Tab* tab = findTab(id);
                return tab && tab->view() && !tab->window().onScreenNow(*tab);
            }))
            return false;
        for (const auto& window : fWindows)
            if (window->id() == notice.window && window->delegate())
                window->delegate()->dismissNotice(notice.text);
        return true;
    });
}

void Browser::answerBusyTabs(const std::string& site, const std::vector<uint64_t>& tabs, const std::string& action)
{
    if (action == "always") {
        // The keep-awake list: never warned about or unloaded by Energy Saver.
        const std::string normalized = energy::NormalizeSite(site);
        auto& sites = fProfile.keepAwakeSites;
        if (!normalized.empty() && std::find(sites.begin(), sites.end(), normalized) == sites.end()) {
            sites.push_back(normalized);
            saveSoon();
        }
        return;
    }
    if (action == "unload") {
        const uint64_t first = tabs.empty() ? 0 : tabs.front();
        unloadByUser(tabs, [this, site, first](size_t unloaded) {
            Tab* tab = findTab(first);
            if (unloaded && tab && tab->window().delegate())
                tab->window().delegate()->notice("Unloaded " + std::to_string(unloaded) + (unloaded == 1 ? " tab" : " tabs") + " of " + site
                    + "; " + (unloaded == 1 ? "it loads" : "they load") + " again when selected.");
        });
        return;
    }
    // Keep Running: not asked about again for two hours.
    fBusyTabs.Quiet(site, MonotonicMs());
}

// Energy Saver (#626): while it saves, a background tab not used for the
// chosen time is unloaded, one a check, unless a veto keeps it. Its page is
// asked first whether a form has changes not sent.
void Browser::unloadUnusedTabs(int64_t now)
{
    const int minutes = fProfile.unloadUnusedMinutes;
    if (minutes <= 0)
        return;
    // One question at a time; an answer that never came is given up on.
    if (fEnergyFormCheck && now - fEnergyFormCheckAt < 30000)
        return;
    fEnergyFormCheck = 0;
    std::vector<energy::Tab> tabs;
    for (const auto& window : fWindows)
        for (const auto& tab : window->tabs())
            tabs.push_back(energyTab(*tab, now));
    const auto due = energy::TabsToUnload(tabs, now, int64_t(minutes) * 60000, fProfile.keepAwakeSites, 1);
    if (due.empty())
        return;
    Tab* tab = findTab(due.front());
    if (!tab || !tab->view())
        return;
    fEnergyFormCheck = tab->id();
    fEnergyFormCheckAt = now;
    unloadUnlessEdited(*tab, int64_t(minutes) * 60000, UnloadReason::Energy);
}

energy::Tab Browser::energyTab(const Tab& tab, int64_t now)
{
    auto state = EnergyTab(tab.window(), tab);
    state.postPage = tab.fPostPage;
    state.editedForm = tab.fEditedFormUntil > now;
    state.downloading = tab.view() && DownloadingViews(*fDownloads).contains(tab.view());
    return state;
}

void Browser::unloadUnlessEdited(Tab& tab, int64_t idle, UnloadReason reason)
{
    // In a world of its own: the page's scripts don't see the question.
    auto* query = new FormQuery { tab.id(), WEBKIT_WEB_VIEW(g_object_ref(tab.view())), idle, reason };
    webkit_web_view_evaluate_javascript(tab.view(), energy::kEditedFormScript, -1, HeldWorld("summit-energy-saver"), nullptr, nullptr,
        +[](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<FormQuery> query(static_cast<FormQuery*>(data));
            GError* error = nullptr;
            JSCValue* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, &error);
            std::optional<bool> edited;
            if (value && jsc_value_is_boolean(value))
                edited = jsc_value_to_boolean(value);
            g_clear_object(&value);
            g_clear_error(&error);
            Browser::shared().editedFormAnswer(query->tab, query->view, edited, query->idle, query->reason);
            g_object_unref(query->view);
        }, query);
}

void Browser::editedFormAnswer(uint64_t id, WebKitWebView* view, std::optional<bool> edited, int64_t idle, UnloadReason reason)
{
    if (fEnergyFormCheck == id)
        fEnergyFormCheck = 0;
    Tab* tab = findTab(id);
    if (!tab || tab->view() != view)
        return;
    const int64_t now = MonotonicMs();
    if (!edited) {
        // No answer (the page changed or was busy): asked again later.
        tab->fEditedFormUntil = now + 60000;
        return;
    }
    if (*edited) {
        // As Ardia, asked again after ten minutes.
        tab->fEditedFormUntil = now + 600000;
        g_message("Summit: %s kept a tab with a changed form", reason == UnloadReason::Energy ? "Energy Saver" : "Memory Saver");
        return;
    }
    // Still due: the tab may have been selected or started playing meanwhile.
    if (reason == UnloadReason::Energy && (!energySaving() || fProfile.unloadUnusedMinutes <= 0))
        return;
    if (energy::UnloadVeto(energyTab(*tab, now), now, idle, fProfile.keepAwakeSites) != energy::Veto::None)
        return;
    discard(*tab);
    if (!tab->view())
        g_message("Summit: %s unloaded a tab unused for %d minutes", reason == UnloadReason::Energy ? "Energy Saver" : "Memory Saver",
            int(idle / 60000));
}

void Browser::askUnloadLosses(Tab& tab, std::function<void(energy::Losses)> answer)
{
    auto state = energyTab(tab, MonotonicMs());
    // Asked now: what the automatic rules remember can be minutes old.
    state.editedForm = false;
    auto losses = energy::UnloadLosses(state);
    if (!tab.view() || tab.crashed())
        return answer(std::move(losses));
    struct Query {
        std::function<void(energy::Losses)> answer;
        energy::Losses losses;
        guint timeout = 0;
        void finish(std::optional<energy::Loss> loss)
        {
            if (timeout)
                g_source_remove(std::exchange(timeout, 0));
            if (loss)
                losses.insert(*loss);
            if (auto call = std::exchange(answer, nullptr))
                call(std::move(losses));
        }
    };
    using Held = std::shared_ptr<Query>;
    auto query = std::make_shared<Query>();
    query->answer = std::move(answer);
    query->losses = std::move(losses);
    // A page that hangs never answers.
    query->timeout = g_timeout_add_full(G_PRIORITY_DEFAULT, 2000, +[](gpointer data) -> gboolean {
        Held query = *static_cast<Held*>(data);
        query->timeout = 0;
        query->finish(energy::Loss::Unknown);
        return G_SOURCE_REMOVE;
    }, new Held(query), +[](gpointer data) { delete static_cast<Held*>(data); });
    // In a world of its own: the page's scripts don't see the question.
    webkit_web_view_evaluate_javascript(tab.view(), energy::kEditedFormScript, -1, HeldWorld("summit-energy-saver"), nullptr, nullptr,
        +[](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Held> query(static_cast<Held*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, &error);
            if (!value || !jsc_value_is_boolean(value))
                (*query)->finish(energy::Loss::Unknown);
            else
                (*query)->finish(jsc_value_to_boolean(value) ? std::optional(energy::Loss::Form) : std::nullopt);
        }, new Held(query));
}

struct Browser::UnloadWork {
    struct Item {
        uint64_t tab;
        WebKitWebView* view; // only compared
        energy::Losses losses;
    };
    std::vector<Item> items;
    size_t waiting = 1;
};

void Browser::askBeforeUnloading(const std::vector<uint64_t>& tabs, std::function<void(std::shared_ptr<UnloadWork>)> then)
{
    auto work = std::make_shared<UnloadWork>();
    for (uint64_t id : tabs)
        if (Tab* tab = findTab(id); tab && tab->view() && !tab->window().onScreen(*tab))
            work->items.push_back({ id, tab->view(), { } });
    auto answered = [work, then = std::move(then)] {
        if (!--work->waiting)
            then(work);
    };
    for (size_t i = 0; i < work->items.size(); ++i) {
        ++work->waiting;
        askUnloadLosses(*findTab(work->items[i].tab), [work, answered, i](energy::Losses losses) {
            work->items[i].losses = std::move(losses);
            answered();
        });
    }
    answered();
}

// The tab as it was asked about: it can be shown, unloaded or closed by the
// time of an answer.
Tab* Browser::stillUnloadable(uint64_t id, WebKitWebView* view)
{
    Tab* tab = findTab(id);
    return tab && tab->view() == view && !tab->window().onScreen(*tab) ? tab : nullptr;
}

void Browser::unloadByUser(const std::vector<uint64_t>& tabs, std::function<void(size_t unloaded)> done, AskUser ask)
{
    askBeforeUnloading(tabs, [this, done = std::move(done), ask = std::move(ask)](std::shared_ptr<UnloadWork> work) {
        auto unload = [this, work, done] {
            size_t unloaded = 0;
            for (const auto& item : work->items) {
                if (Tab* tab = stillUnloadable(item.tab, item.view)) {
                    discard(*tab, true);
                    ++unloaded;
                }
            }
            if (done)
                done(unloaded);
        };
        std::vector<std::string> titles;
        std::vector<energy::Losses> losses;
        WindowDelegate* delegate = nullptr;
        bool loses = false;
        for (const auto& item : work->items) {
            Tab* tab = stillUnloadable(item.tab, item.view);
            if (!tab)
                continue;
            titles.push_back(tab->title());
            losses.push_back(item.losses);
            loses = loses || !item.losses.empty();
            if (!delegate)
                delegate = tab->window().delegate();
        }
        if (!loses)
            return unload();
        const auto question = energy::UnloadQuestion(titles), warning = energy::UnloadWarning(losses);
        auto answer = [unload](bool anyway) {
            if (anyway)
                unload();
        };
        if (ask)
            ask(question, warning, energy::kUnloadAnyway, answer);
        else if (delegate)
            delegate->confirm(question, warning, energy::kUnloadAnyway, answer);
    });
}

void Browser::unloadTabs(Window& window, const std::vector<uint64_t>& tabs)
{
    askBeforeUnloading(tabs, [this, windowId = window.id()](std::shared_ptr<UnloadWork> work) {
        size_t unloaded = 0;
        std::vector<energy::Losses> kept;
        for (const auto& item : work->items) {
            Tab* tab = stillUnloadable(item.tab, item.view);
            if (!tab)
                continue;
            if (item.losses.empty())
                discard(*tab);
            if (!tab->view())
                ++unloaded;
            else
                kept.push_back(!item.losses.empty() ? item.losses : energy::Losses { energy::Loss::Sound });
        }
        for (const auto& window : fWindows)
            if (window->id() == windowId && window->delegate())
                window->delegate()->notice(energy::UnloadedText(unloaded, kept));
    });
}

void Browser::unresponsiveChanged(Tab& tab)
{
    auto* delegate = tab.window().delegate();
    if (!delegate || tab.window().selected() != &tab)
        return;
    if (tab.fUnresponsive && !tab.fWaitedForPage && tab.view()) {
        const uint64_t id = tab.id();
        delegate->actionNotice(kUnresponsiveText, {
            { "Wait", [id] { if (Tab* tab = Browser::shared().findTab(id)) Browser::shared().waitForPage(*tab); } },
            { "End This Page", [id] { if (Tab* tab = Browser::shared().findTab(id)) Browser::shared().endPage(*tab); } } });
    } else
        delegate->dismissNotice(kUnresponsiveText);
}

void Browser::waitForPage(Tab& tab)
{
    tab.fWaitedForPage = true;
}

void Browser::endPage(Tab& tab)
{
    if (!tab.view())
        return;
    g_message("Summit: ended the web process of tab %" G_GUINT64_FORMAT " (not responding)", tab.id());
    webkit_web_view_terminate_web_process(tab.view());
}

} // namespace summit::desktop
