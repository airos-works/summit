// Summit for Linux: a site's pages end before its data is removed (Forget This
// Site, #328). docs/linux.md, "Forgetting sites".
#include "Browser.h"
#include "WorldScripts.h"

#include <memory>
#include <set>

extern "C" int webkit_summit_web_view_get_web_process_id(WebKitWebView*);

namespace summit::desktop {

namespace {

// Longer than this nothing is waited for: a page that has not gone by then
// loses its process.
constexpr guint kStopTime = 1000;

constexpr const char* kStopWorld = "summit-site-stop";

// Frames of the site in another site's page: its own ones and those in frames
// it can read. What lies deeper, in another site's frame, is out of reach.
// replace() leaves the page's history as it is.
constexpr const char* kStopFrames = R"JS(
const ofSite = address => {
    try { const host = new URL(address).hostname; return host === site || host.endsWith('.' + site); } catch { return false; }
};
const found = [];
const look = page => {
    for (const frame of page.querySelectorAll('iframe, frame')) {
        if (ofSite(frame.src))
            found.push([frame, frame.src]);
        else {
            let inner = null;
            try { inner = frame.contentDocument; } catch { }
            if (inner)
                look(inner);
        }
    }
};
look(document);
globalThis.summitStopped = found;
await Promise.all(found.map(([frame]) => new Promise(gone => {
    frame.addEventListener('load', gone, { once: true });
    if (frame.contentWindow)
        frame.contentWindow.location.replace('about:blank');
    else
        gone();
})));
)JS";

constexpr const char* kLoadFrames = R"JS(
for (const [frame, address] of globalThis.summitStopped ?? []) {
    // Set again it loads, without a step in the page's history.
    if (frame.src === address)
        frame.src = address;
}
delete globalThis.summitStopped;
)JS";

struct Stopping {
    std::function<void()> done;
    std::set<uint64_t> emptying; // tabs that load an empty page
    std::set<uint64_t> asked; // tabs of other sites whose frames are looked at
    guint timer = 0;
    bool over = false;
};

void Finish(const std::shared_ptr<Stopping>& stopping)
{
    if (std::exchange(stopping->over, true))
        return;
    if (stopping->timer)
        g_source_remove(std::exchange(stopping->timer, 0));
    // What else knows of it may live on with a tab.
    std::exchange(stopping->done, nullptr)();
}

void FinishIfDone(const std::shared_ptr<Stopping>& stopping)
{
    if (stopping->emptying.empty() && stopping->asked.empty())
        Finish(stopping);
}

} // namespace

void Browser::endPageOf(Tab& tab)
{
    tab.fEndedForSite = true;
    webkit_web_view_terminate_web_process(tab.fView);
}

// Its tabs' processes end. One that also shows another site's tab (a pop-up
// and its opener) stays: there the tab gets an empty page instead.
void Browser::stopSite(const std::string& site, std::function<void(std::vector<uint64_t> frames)> done)
{
    auto stopping = std::make_shared<Stopping>();
    std::vector<Tab*> ofSite;
    std::set<int> others;
    for (auto& window : fWindows) {
        for (auto& tab : window->tabs()) {
            // Those that are still to load too.
            if (!tab->fPrivate && siteToForget(*tab) == site)
                tab->fByForgetting.Begin();
            if (!tab->fView)
                continue;
            if (!tab->fPrivate && siteToForget(*tab) == site) {
                ofSite.push_back(tab.get());
                continue;
            }
            others.insert(webkit_summit_web_view_get_web_process_id(tab->fView));
            if (!tab->fPrivate && !tab->fCrashed && !tab->fUrl.empty())
                stopping->asked.insert(tab->fId);
        }
    }
    // Their frames are loaded again whether or not they answer in time: a
    // page runs what it is told in order.
    stopping->done = [done = std::move(done), frames = std::vector<uint64_t>(stopping->asked.begin(), stopping->asked.end())] { done(frames); };
    std::vector<Tab*> ending;
    for (Tab* tab : ofSite) {
        if (tab->fCrashed)
            continue;
        const int process = webkit_summit_web_view_get_web_process_id(tab->fView);
        if (process > 0 && others.contains(process))
            stopping->emptying.insert(tab->fId);
        else
            ending.push_back(tab);
    }
    // All are marked before the first goes: tabs of one process end together.
    for (Tab* tab : ending)
        tab->fEndedForSite = true;
    for (Tab* tab : ending)
        endPageOf(*tab);

    for (uint64_t id : std::set<uint64_t>(stopping->emptying)) {
        Tab* tab = findTab(id);
        struct Watch {
            std::shared_ptr<Stopping> stopping;
            uint64_t tab;
        };
        // A question of the page about leaving it is answered (script-dialog).
        tab->fEmptiedForSite = true;
        g_signal_connect_data(tab->fView, "load-changed", G_CALLBACK(+[](WebKitWebView* view, WebKitLoadEvent event, Watch* watch) {
            if (event != WEBKIT_LOAD_COMMITTED)
                return;
            auto stopping = watch->stopping;
            const uint64_t id = watch->tab;
            Tab* tab = Browser::shared().findTab(id);
            if (tab && !tab->fErrorPage && stopping->emptying.contains(id))
                return; // The page before, still.
            g_signal_handlers_disconnect_by_data(view, watch);
            if (stopping->emptying.erase(id))
                FinishIfDone(stopping);
        }), new Watch { stopping, id }, [](gpointer data, GClosure*) { delete static_cast<Watch*>(data); }, GConnectFlags(0));
        const std::string address = tab->fUrl;
        loadErrorPage(*tab, "<!DOCTYPE html>", address.c_str());
    }

    for (uint64_t id : std::set<uint64_t>(stopping->asked)) {
        struct Asked {
            std::shared_ptr<Stopping> stopping;
            uint64_t tab;
        };
        GVariantBuilder arguments;
        g_variant_builder_init(&arguments, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&arguments, "{sv}", "site", g_variant_new_string(site.c_str()));
        webkit_web_view_call_async_javascript_function(findTab(id)->fView, kStopFrames, -1, g_variant_builder_end(&arguments), HeldWorld(kStopWorld), nullptr, nullptr,
            [](GObject* object, GAsyncResult* result, gpointer data) {
                std::unique_ptr<Asked> asked(static_cast<Asked*>(data));
                g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
                (void)value;
                auto& stopping = asked->stopping;
                stopping->asked.erase(asked->tab);
                FinishIfDone(stopping);
            }, new Asked { stopping, id });
    }
    if (stopping->emptying.empty() && stopping->asked.empty()) {
        Finish(stopping);
        return;
    }
    stopping->timer = g_timeout_add_full(G_PRIORITY_DEFAULT, kStopTime, [](gpointer data) -> gboolean {
        auto stopping = *static_cast<std::shared_ptr<Stopping>*>(data);
        stopping->timer = 0;
        for (uint64_t id : std::exchange(stopping->emptying, {})) {
            if (Tab* tab = Browser::shared().findTab(id); tab && tab->fView)
                Browser::shared().endPageOf(*tab);
        }
        // A page of another site that does not answer keeps its process.
        stopping->asked.clear();
        Finish(stopping);
        return G_SOURCE_REMOVE;
    }, new std::shared_ptr<Stopping>(stopping), [](gpointer data) { delete static_cast<std::shared_ptr<Stopping>*>(data); });
}

void Browser::startSite(const std::string& site, const std::vector<uint64_t>& frames)
{
    if (fQuitting)
        return;
    for (auto& window : fWindows) {
        for (auto& tab : window->tabs()) {
            const bool ended = std::exchange(tab->fEndedForSite, false);
            tab->fEmptiedForSite = false;
            if (!tab->fView)
                continue;
            if (ended || (!tab->fPrivate && siteToForget(*tab) == site))
                reload(*tab, false, summit::LoadStart::Summit);
            else
                continue;
            // After it: it may go the way of an address the person entered.
            tab->fByForgetting.Begin();
        }
    }
    for (uint64_t id : frames) {
        if (Tab* tab = findTab(id); tab && tab->fView && !tab->fCrashed)
            EvaluateText(tab->fView, kLoadFrames, kStopWorld);
    }
}

// In this order: the site's pages, what is kept of them for Back and its
// workers, its data. Then its tabs load again.
void Browser::forgetSitePages(const std::string& site, std::shared_ptr<Clearing> held)
{
    stopSite(site, [this, site, held = std::move(held)](std::vector<uint64_t> frames) {
        const auto sessions = sessionsForClearing();
        auto remaining = std::make_shared<size_t>(sessions.size() + 1);
        auto next = [this, site, frames = std::move(frames), remaining, held] {
            if (--*remaining == 0)
                clearWebsiteData(WEBKIT_WEBSITE_DATA_ALL, { }, { site }, [this, site, frames, held] { startSite(site, frames); });
        };
        // Pages kept for Back go for all sites: the engine drops them only as a whole.
        for (auto* each : sessions)
            clearWebsiteDataOf(each, WEBKIT_WEBSITE_DATA_MEMORY_CACHE, { }, { }, next);
        clearWebsiteData(WEBKIT_WEBSITE_DATA_SERVICE_WORKER_REGISTRATIONS, { }, { site }, next);
    });
}

} // namespace summit::desktop
