#include "PageWatches.h"

#include "Browser.h"
#include "SinceLastVisit.h"
#include "WorldScripts.h"
#include "core/LogText.h"
#include "core/OwnConnections.h"
#include "core/SpaceLock.h"

#include <wpe/wpe-platform.h>

#include <algorithm>
#include <ctime>

namespace summit::desktop {

namespace {

constexpr const char* kWorld = "summit-since-last-visit"; // where Track Changes runs
constexpr guint kSettle = 3000, kGiveUp = 60000;          // milliseconds
constexpr int kFirst = 30;                                // seconds after the start

std::string Ago(int64_t since)
{
    const int64_t minutes = std::max<int64_t>(0, std::time(nullptr) - since) / 60;
    const auto text = [](int64_t count, const char* one) { return std::to_string(count) + " " + one + (count == 1 ? "" : "s") + " ago"; };
    return minutes < 1 ? "just now" : minutes < 60 ? text(minutes, "minute") : minutes < 48 * 60 ? text(minutes / 60, "hour") : text(minutes / (24 * 60), "day");
}

} // namespace

PageWatches::PageWatches(Browser& browser)
    : fBrowser(browser)
    , fWatches(browser.sinceLastVisit().store())
{
    fTimer = g_timeout_add_seconds(kFirst, [](gpointer data) -> gboolean {
        auto* self = static_cast<PageWatches*>(data);
        self->fTimer = 0;
        self->next();
        return G_SOURCE_REMOVE;
    }, this);
}

PageWatches::~PageWatches()
{
    interrupted();
    if (fTimer)
        g_source_remove(fTimer);
}

bool PageWatches::canWatch(const Tab& tab) const
{
    return tab.showsPage() && OwnConnectionAllowed(pagewatch::kConnection) && pagewatch::CanWatch(fBrowser.profile().sinceLastVisit, tab.url(), tab.unrecorded());
}

std::optional<pagewatch::Watch> PageWatches::watched(const Tab& tab) const
{
    return tab.unrecorded() ? std::nullopt : fWatches.Find(tab.url(), tab.container());
}

void PageWatches::start(Tab& tab, int hours, const pagewatch::Condition& condition)
{
    if (!canWatch(tab) || !tab.view())
        return;
    EvaluateText(tab.view(), pagewatch::WatchScript(condition), kWorld,
        [this, alive = std::weak_ptr<bool>(fAlive), id = tab.id(), url = tab.url(), hours, condition](std::optional<std::string> value) {
            Tab* tab = alive.expired() ? nullptr : fBrowser.findTab(id);
            if (!tab || !tab->window().delegate())
                return;
            auto& delegate = *tab->window().delegate();
            // Another page since: not the one that was chosen.
            if (!value || tab->url() != url)
                return delegate.notice("Summit could not read this page.");
            const auto began = fWatches.Start(fBrowser.profile().sinceLastVisit, url, tab->container(), tab->window().spacesOn() ? tab->window().spaceOf(*tab).id : std::string(),
                hours, condition, *value, std::time(nullptr), tab->unrecorded());
            using pagewatch::Started;
            const bool on = began == Started::Yes || began == Started::AlreadySo;
            delegate.notice(!on ? (began == Started::NoPrice ? "Summit found no price on this page." : "Summit could not watch this page.")
                : began == Started::AlreadySo ? "It is so now. You hear of it when it was not and is so again."
                : "While it runs, Summit tells you w" + pagewatch::ConditionLabel(condition).substr(1) + ".");
            if (on)
                changed();
        });
}

void PageWatches::stop(const std::string& key)
{
    if (fWatch && fWatch->key == key)
        interrupted();
    if (fWatches.Stop(key))
        changed();
}

std::vector<pagewatch::Watch> PageWatches::list() const
{
    auto watches = fWatches.List();
    std::erase_if(watches, [this](const auto& watch) { return !pagewatch::MayShow(fBrowser.profile(), watch); });
    return watches;
}

std::string PageWatches::title(const pagewatch::Watch& watch) { return SinceLastVisit::label(watch.key); }

std::string PageWatches::detail(const pagewatch::Watch& watch)
{
    return pagewatch::HoursLabel(watch.hours) + " · " + pagewatch::ConditionLabel(watch.condition) + " · " + pagewatch::ResultText(watch)
        + (watch.checked ? ", " + Ago(watch.checked) : "");
}

void PageWatches::onChange(std::weak_ptr<void> owner, std::function<void()> changed) { fListeners.emplace_back(std::move(owner), std::move(changed)); }

void PageWatches::changed()
{
    std::erase_if(fListeners, [](const auto& each) { return each.first.expired(); });
    for (const auto& [owner, tell] : std::vector(fListeners))
        tell();
    schedule();
}

// ---------------------------------------------------------------- the checks

void PageWatches::schedule()
{
    if (fTimer)
        g_source_remove(std::exchange(fTimer, 0));
    const int64_t due = fWatch ? 0 : fWatches.NextDue();
    if (!due)
        return;
    // Late after a sleep, so at most an hour ahead.
    fTimer = g_timeout_add_seconds(static_cast<guint>(std::clamp<int64_t>(due - std::time(nullptr), 5, 3600)), [](gpointer data) -> gboolean {
        auto* self = static_cast<PageWatches*>(data);
        self->fTimer = 0;
        self->next();
        return G_SOURCE_REMOVE;
    }, this);
}

void PageWatches::next()
{
    if (fWatch)
        return;
    auto* network = g_network_monitor_get_default();
    if (OwnConnectionAllowed(pagewatch::kConnection) && g_network_monitor_get_network_available(network)) {
        const pagewatch::Around around { fBrowser.profile().sinceLastVisit, bool(g_network_monitor_get_network_metered(network)), fBrowser.energySaving(),
            [this](uint32_t container) { return !container || fBrowser.findContainer(container); } };
        if (auto watch = fWatches.Take(std::time(nullptr), around))
            return load(*watch);
        // Held back, by a metered connection for one: asked again in a while.
        if (const int64_t due = fWatches.NextDue(); due && due <= std::time(nullptr)) {
            fTimer = g_timeout_add_seconds(600, [](gpointer data) -> gboolean {
                auto* self = static_cast<PageWatches*>(data);
                self->fTimer = 0;
                self->next();
                return G_SOURCE_REMOVE;
            }, this);
            return;
        }
    } else if (fWatches.NextDue()) {
        fTimer = g_timeout_add_seconds(600, [](gpointer data) -> gboolean {
            auto* self = static_cast<PageWatches*>(data);
            self->fTimer = 0;
            self->next();
            return G_SOURCE_REMOVE;
        }, this);
        return;
    }
    schedule();
}

void PageWatches::load(const pagewatch::Watch& watch)
{
    fWatch = watch;
    fLoaded = fOnce = false;
    fView = fBrowser.makeHiddenView(watch.container, watch.Address());
    webkit_web_view_set_is_muted(fView, TRUE);
    // As wide as a window: a page may leave parts out of a small one.
    if (auto* view = webkit_web_view_get_wpe_view(fView))
        wpe_view_resized(view, 1280, 900);
    const auto connect = [this](const char* signal, GCallback callback) { g_signal_connect(fView, signal, callback, this); };
    connect("permission-request", G_CALLBACK(+[](WebKitWebView*, WebKitPermissionRequest* request, PageWatches*) -> gboolean {
        webkit_permission_request_deny(request);
        return TRUE;
    }));
    connect("authenticate", G_CALLBACK(+[](WebKitWebView*, WebKitAuthenticationRequest* request, PageWatches*) -> gboolean {
        webkit_authentication_request_cancel(request);
        return TRUE;
    }));
    connect("script-dialog", G_CALLBACK(+[](WebKitWebView*, WebKitScriptDialog* dialog, PageWatches*) -> gboolean {
        if (webkit_script_dialog_get_dialog_type(dialog) == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM)
            webkit_script_dialog_confirm_set_confirmed(dialog, TRUE);
        return TRUE;
    }));
    connect("run-file-chooser", G_CALLBACK(+[](WebKitWebView*, WebKitFileChooserRequest* request, PageWatches*) -> gboolean {
        webkit_file_chooser_request_cancel(request);
        return TRUE;
    }));
    connect("show-notification", G_CALLBACK(+[](WebKitWebView*, WebKitNotification*, PageWatches*) -> gboolean { return TRUE; }));
    connect("create", G_CALLBACK(+[](WebKitWebView*, WebKitNavigationAction*, PageWatches*) -> WebKitWebView* { return nullptr; }));
    connect("decide-policy", G_CALLBACK(+[](WebKitWebView*, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, PageWatches* self) -> gboolean {
        if (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
            webkit_policy_decision_ignore(decision);
            return TRUE;
        }
        if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
            auto* response = WEBKIT_RESPONSE_POLICY_DECISION(decision);
            if (webkit_response_policy_decision_is_mime_type_supported(response))
                return FALSE;
            // A download: none.
            webkit_policy_decision_ignore(decision);
            return TRUE;
        }
        auto* action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
        const char* uri = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
        const bool page = webkit_navigation_action_get_navigation_type(action) != WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED;
        // No other program's address, and the page doesn't send forms.
        if (!page || !uri || !(g_str_has_prefix(uri, "http://") || g_str_has_prefix(uri, "https://") || g_str_has_prefix(uri, "about:") || g_str_has_prefix(uri, "data:") || g_str_has_prefix(uri, "blob:"))) {
            webkit_policy_decision_ignore(decision);
            return TRUE;
        }
        return FALSE;
    }));
    connect("load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event, PageWatches* self) {
        if (event == WEBKIT_LOAD_STARTED || event == WEBKIT_LOAD_COMMITTED)
            self->fLoaded = false;
        if (event != WEBKIT_LOAD_FINISHED || self->fOnce)
            return;
        // A page that goes on to another by itself starts this again.
        self->fLoaded = true;
        if (self->fTimer)
            g_source_remove(self->fTimer);
        self->fTimer = g_timeout_add(kSettle, [](gpointer data) -> gboolean {
            auto* self = static_cast<PageWatches*>(data);
            self->fTimer = 0;
            if (self->fLoaded)
                self->settled();
            return G_SOURCE_REMOVE;
        }, self);
    }));
    connect("load-failed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent, const char*, GError* error, PageWatches* self) -> gboolean {
        // (Cancelled: it went on to another address.)
        if (g_error_matches(error, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED) || g_error_matches(error, WEBKIT_POLICY_ERROR, WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE))
            return TRUE;
        if (!g_network_monitor_get_network_available(g_network_monitor_get_default()))
            self->interrupted();
        else
            self->finish({});
        return TRUE;
    }));
    connect("load-failed-with-tls-errors", G_CALLBACK(+[](WebKitWebView*, const char*, GTlsCertificate*, GTlsCertificateFlags, PageWatches* self) -> gboolean {
        self->finish({});
        return TRUE;
    }));
    connect("web-process-terminated", G_CALLBACK(+[](WebKitWebView*, WebKitWebProcessTerminationReason, PageWatches* self) { self->finish({}); }));
    fWait = g_timeout_add(kGiveUp, [](gpointer data) -> gboolean {
        auto* self = static_cast<PageWatches*>(data);
        self->fWait = 0;
        // Still loading something, but the page is there.
        if (const char* uri = self->fView && !self->fOnce ? webkit_web_view_get_uri(self->fView) : nullptr; uri && webkit_web_view_get_estimated_load_progress(self->fView) > 0.5)
            self->settled();
        else
            self->finish({});
        return G_SOURCE_REMOVE;
    }, this);
    if (log::Names())
        g_message("Summit: looking at a watched page");
    webkit_web_view_load_uri(fView, watch.Address().c_str());
}

void PageWatches::settled()
{
    if (!fView || std::exchange(fOnce, true))
        return;
    int status = 0;
    if (auto* resource = webkit_web_view_get_main_resource(fView))
        if (auto* response = webkit_web_resource_get_response(resource))
            status = static_cast<int>(webkit_uri_response_get_status_code(response));
    EvaluateText(fView, pagewatch::WatchScript(fWatch->condition), kWorld,
        [this, alive = std::weak_ptr<bool>(fAlive), claim = fWatch->claim, status](std::optional<std::string> value) {
            if (!alive.expired() && fWatch && fWatch->claim == claim)
                finish({ value.has_value(), status, value.value_or("") });
        });
}

void PageWatches::finish(pagewatch::Answer answer)
{
    if (!fWatch)
        return;
    const auto watch = *std::exchange(fWatch, std::nullopt);
    close();
    if (const auto news = fWatches.Finish(watch, answer, std::time(nullptr)))
        tell(*news);
    changed();
}

void PageWatches::interrupted()
{
    if (!fWatch)
        return;
    fWatches.Interrupted(*fWatch);
    fWatch.reset();
    close();
    schedule();
}

// Not inside a signal of the view's own.
void PageWatches::close()
{
    for (guint* source : { &fTimer, &fWait })
        if (*source)
            g_source_remove(std::exchange(*source, 0));
    if (!fView)
        return;
    auto* view = std::exchange(fView, nullptr);
    g_signal_handlers_disconnect_by_data(view, this);
    g_idle_add_once([](gpointer view) {
        webkit_web_view_try_close(WEBKIT_WEB_VIEW(view));
        g_object_unref(view);
    }, view);
}

void PageWatches::tell(const pagewatch::News& news)
{
    const auto text = pagewatch::Notice(fBrowser.profile(), news);
    fBrowser.desktopNotification(text.title, text.body, text.locked ? "Unlock and Open" : "Open",
        [this, alive = std::weak_ptr<bool>(fAlive), watch = news.watch] {
            if (!alive.expired())
                open(watch);
        });
}

// The page with its changes marked: loaded anew, if a tab has it.
void PageWatches::open(const pagewatch::Watch& watch)
{
    Window* window = fBrowser.windowForImport(0);
    if (!window)
        window = fBrowser.newNormalWindow();
    if (!window)
        return;
    if (window->delegate())
        window->delegate()->presentWindow();
    fBrowser.withSpaceOpen(*window, watch.space, [this, watch](Window& window) {
        for (const auto& each : fBrowser.windows())
            for (const auto& tab : each->tabs())
                if (each->spacesOn() && tab->container() == watch.container && summit::sincelastvisit::PageKey(tab->url()) == watch.Address() && fBrowser.mayShow(*tab)) {
                    const bool loaded = tab->view();
                    each->select(*tab);
                    if (loaded)
                        fBrowser.reload(*tab);
                    if (each->delegate())
                        each->delegate()->presentWindow();
                    return;
                }
        if (!watch.space.empty() && summit::HasSpace(fBrowser.spaces(), watch.space))
            window.selectSpace(watch.space);
        window.newTab(watch.Address(), true, nullptr, 0, watch.container);
    });
}

} // namespace summit::desktop
