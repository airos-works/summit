// Summit for Linux: Since Last Visit (SinceLastVisit.h).
#include "SinceLastVisit.h"

#include "Browser.h"
#include "core/Profile.h"
#include "core/Protocol.h"
#include "core/TestingSwitches.h"

#include <nlohmann/json.hpp>

#include <limits>
#include <memory>

namespace summit::desktop {

namespace {
constexpr const char* kWorld = sincelastvisit::kWorldName;

// Runs function on the main thread (from the worker).
void OnMain(std::function<void()> function)
{
    auto* boxed = new std::function<void()>(std::move(function));
    g_main_context_invoke_full(nullptr, G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        (*static_cast<std::function<void()>*>(data))();
        return G_SOURCE_REMOVE;
    }, boxed, [](gpointer data) { delete static_cast<std::function<void()>*>(data); });
}
} // namespace

SinceLastVisit::SinceLastVisit(Browser& browser)
    : fBrowser(browser)
    , fStore(browser.dataDirectory() / "since-last-visit")
{
    fWorker = std::thread([this] {
        std::unique_lock lock(fLock);
        while (true) {
            fWake.wait(lock, [this] { return fStopping || !fJobs.empty(); });
            if (fStopping)
                return;
            auto job = std::move(fJobs.front());
            fJobs.pop_front();
            lock.unlock();
            job();
            lock.lock();
        }
    });
    // Pages not visited for longer than the setting go a while after start.
    fPruneSource = g_timeout_add_seconds(20, [](gpointer data) -> gboolean {
        auto* self = static_cast<SinceLastVisit*>(data);
        self->fPruneSource = 0;
        const auto preferences = self->fBrowser.profile().sinceLastVisit;
        self->post([self, preferences] {
            if (preferences.enabled)
                self->fStore.Prune(sincelastvisit::Now(), preferences.keepDays);
            else
                self->fStore.ForgetAll();
        });
        return G_SOURCE_REMOVE;
    }, this);
}

SinceLastVisit::~SinceLastVisit()
{
    *fAlive = false;
    if (fPruneSource)
        g_source_remove(fPruneSource);
    {
        std::lock_guard lock(fLock);
        fStopping = true;
    }
    fWake.notify_all();
    if (fWorker.joinable())
        fWorker.join();
}

void SinceLastVisit::post(std::function<void()> job)
{
    {
        std::lock_guard lock(fLock);
        fJobs.push_back(std::move(job));
    }
    fWake.notify_one();
}

void SinceLastVisit::pageCreated(Tab& tab)
{
    // Not in private, Tor or off-the-record tabs: nothing of them is kept.
    // Installed while the feature is off too: the script asks first and
    // does nothing more then.
    auto* manager = tab.view() ? webkit_web_view_get_user_content_manager(tab.view()) : nullptr;
    if (tab.unrecorded() || !manager || g_object_get_data(G_OBJECT(manager), kWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kWorld, GINT_TO_POINTER(1));
    if (!webkit_user_content_manager_register_script_message_handler_with_reply(manager, sincelastvisit::kHandlerName, kWorld))
        return;
    g_signal_connect(manager, "script-message-with-reply-received::summitSinceLastVisit", G_CALLBACK(message), this);
    auto* script = webkit_user_script_new_for_world(sincelastvisit::kSinceLastVisitScript, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END, kWorld, nullptr, nullptr);
    if (summit::testing::PageScriptEnabled("sincelastvisit"))
        webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
}

Tab* SinceLastVisit::tabFor(WebKitUserContentManager* manager, const std::string& url) const
{
    // Pages opened by another share its manager: the tab showing the page
    // the message is about.
    const auto origin = ProtocolOrigin(url);
    Tab* found = nullptr;
    for (auto& window : fBrowser.windows()) {
        for (auto& tab : window->tabs()) {
            if (!tab->view() || webkit_web_view_get_user_content_manager(tab->view()) != manager)
                continue;
            const char* uri = webkit_web_view_get_uri(tab->view());
            if (uri && ProtocolOrigin(uri) == origin && !origin.empty())
                return tab.get();
            if (!found)
                found = tab.get();
        }
    }
    return found;
}

gboolean SinceLastVisit::message(WebKitUserContentManager* manager, JSCValue* value, WebKitScriptMessageReply* reply, gpointer data)
{
    auto* self = static_cast<SinceLastVisit*>(data);
    g_autofree char* text = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
    const auto body = nlohmann::json::parse(text ? text : "", nullptr, false);
    const std::string url = body.is_object() && body.contains("url") && body["url"].is_string() ? body["url"].get<std::string>() : "";
    Tab* tab = text ? self->tabFor(manager, url) : nullptr;
    const char* uri = tab && tab->view() ? webkit_web_view_get_uri(tab->view()) : nullptr;
    if (!tab || !uri) {
        JSCValue* result = jsc_value_new_string(jsc_value_get_context(value), "{}");
        webkit_script_message_reply_return_value(reply, result);
        g_object_unref(result);
        return TRUE;
    }
    // Owns one reference to each; never copied (a copy would release
    // them twice).
    struct Pending {
        Pending(WebKitScriptMessageReply* reply, JSCValue* value)
            : reply(reply)
            , value(value)
        {
        }
        Pending(const Pending&) = delete;
        Pending& operator=(const Pending&) = delete;
        WebKitScriptMessageReply* reply;
        JSCValue* value;
        ~Pending()
        {
            webkit_script_message_reply_unref(reply);
            g_object_unref(value);
        }
    };
    auto pending = std::make_shared<Pending>(webkit_script_message_reply_ref(reply), JSC_VALUE(g_object_ref(value)));
    const auto preferences = self->fBrowser.profile().sinceLastVisit;
    // The reply is let go on the main thread: moved along, never copied.
    self->post([self, pending = std::move(pending), preferences, page = std::string(uri), message = std::string(text),
                   unrecorded = tab->unrecorded(), partition = sincelastvisit::ContainerPartition(tab->container())]() mutable {
        // A container's tabs remember pages apart (their cookies are apart).
        auto outcome = sincelastvisit::Handle(self->fStore, preferences, page, message, sincelastvisit::Now(), unrecorded, partition);
        OnMain([self, alive = std::weak_ptr<bool>(self->fAlive), pending = std::move(pending), outcome = std::move(outcome)] {
            if (alive.expired())
                return;
            JSCValue* result = jsc_value_new_string(jsc_value_get_context(pending->value), outcome.reply.c_str());
            webkit_script_message_reply_return_value(pending->reply, result);
            g_object_unref(result);
            // Turn Off for <site>, from the counter's menu.
            if (!outcome.turnOff.empty() && self->fBrowser.profile().sinceLastVisit.offSites.insert(outcome.turnOff).second)
                self->fBrowser.saveProfile();
        });
    });
    return TRUE;
}

void SinceLastVisit::forgetAll()
{
    post([this] { fStore.ForgetAll(); });
}

void SinceLastVisit::forgetSince(int64_t since)
{
    if (since <= 0)
        return forgetAll();
    post([this, since] { fStore.ForgetVisitedBetween(since * 1000, std::numeric_limits<int64_t>::max()); });
}

void SinceLastVisit::forgetSite(const std::string& site)
{
    post([this, site] { fStore.ForgetSite(site); });
}

void SinceLastVisit::forgetSiteData(std::vector<std::string> sites, int64_t since, std::vector<std::string> kept)
{
    post([this, sites = std::move(sites), since, kept = std::move(kept)] {
        fStore.ForgetSiteData(sites, since > 0 ? since * 1000 : 0, kept);
    });
}

void SinceLastVisit::count(std::function<void(size_t)> done)
{
    post([this, done = std::move(done)] {
        const size_t pages = fStore.Count();
        OnMain([alive = std::weak_ptr<bool>(fAlive), done, pages] {
            if (!alive.expired())
                done(pages);
        });
    });
}

} // namespace summit::desktop
