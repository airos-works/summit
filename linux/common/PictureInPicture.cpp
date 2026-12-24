// Summit for Linux: Picture in Picture (PictureInPicture.h).
#include "common/PictureInPicture.h"
#include "core/AutoPictureInPicture.h"
#include "core/SyncVault.h"
#include "core/TestingSwitches.h"

#include "common/Browser.h"
#include "WorldScripts.h"
#include "ui/PageScripts.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>

extern "C" {
typedef void (*WebKitSummitPictureInPictureFunc)(WebKitWebView*, int width, int height, const guint8* pixels, gboolean paused,
    double time, double duration, double volume, gboolean muted, gpointer userData);
void webkit_summit_web_view_set_picture_in_picture_handler(WebKitWebView*, WebKitSummitPictureInPictureFunc, gpointer userData);
void webkit_summit_web_view_enter_picture_in_picture(WebKitWebView*, const char* token, int width, int height);
void webkit_summit_web_view_set_picture_in_picture_size(WebKitWebView*, int width, int height);
void webkit_summit_web_view_picture_in_picture_command(WebKitWebView*, const char* command);
void webkit_summit_web_view_exit_picture_in_picture(WebKitWebView*);
void webkit_summit_web_view_refuse_picture_in_picture(WebKitWebView*, const char* token);
}

namespace summit::desktop {

namespace {
constexpr const char* kHandler = "summitPip";
constexpr const char* kProtectedHandler = "summitDrm";
constexpr const char* kMarker = "summit-pip";
// That of Automatic Picture in Picture: the two share a video's mark.
constexpr const char* kWorld = summit::autopip::kWorldName;

bool ValidToken(const std::string& token)
{
    if (token.empty() || token.size() > 20)
        return false;
    for (char c : token) {
        if (c < '0' || c > '9')
            return false;
    }
    return true;
}
} // namespace

void PictureInPictureView::minimized(bool minimized)
{
    fMinimized = minimized;
    tell();
}

void PictureInPictureView::given()
{
    // About a second of them.
    if (++fUnpainted < 30)
        return;
    fUnseen = true;
    tell();
}

void PictureInPictureView::painted()
{
    fUnpainted = 0;
    if (!fUnseen)
        return;
    fUnseen = false;
    tell();
}

void PictureInPictureView::tell()
{
    const bool hidden = fMinimized || fUnseen;
    if (hidden == fHidden)
        return;
    fHidden = hidden;
    Browser::shared().pictureInPicture().command(hidden ? "hidden" : "shown");
}

PictureInPicture::PictureInPicture(Browser& browser)
    : fBrowser(browser)
{
}

PictureInPicture::~PictureInPicture()
{
    if (fWebView)
        webkit_summit_web_view_set_picture_in_picture_handler(fWebView, nullptr, nullptr);
}

void PictureInPicture::pageCreated(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    // A page opened by another shares its manager.
    if (!manager || g_object_get_data(G_OBJECT(manager), kMarker))
        return;
    g_object_set_data(G_OBJECT(manager), kMarker, GINT_TO_POINTER(1));
    if (!summit::testing::PageScriptEnabled("pip"))
        return;
    // Pages have the engine's own API (requested()). What Summit adds, and the
    // handler, is in its own world: one handler in the page's would show it
    // window.webkit (#789). The marks come first: the other scripts of this
    // world, Automatic Picture in Picture's too, look for them as they start.
    const auto channel = "c" + summit::sync::Hex(summit::sync::RandomBytes(16));
    const auto scripts = summit::StandInsForPages(false, false, true, channel);
    if (!webkit_user_content_manager_register_script_message_handler(manager, kHandler, kWorld))
        return;
    g_signal_connect(manager, "script-message-received::summitPip", G_CALLBACK(message), this);
    for (const char* source : { summit::kVideoMarks, scripts.browser.c_str() }) {
        auto* script = webkit_user_script_new_for_world(source, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
            WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, kWorld, nullptr, nullptr);
        webkit_user_content_manager_add_script(manager, script);
        webkit_user_script_unref(script);
    }
    // The engine is built without protected media, so a page that asks for it
    // gets the answer of a browser without the key system, and the person a
    // notice (PageNotices).
    if (!webkit_user_content_manager_register_script_message_handler(manager, kProtectedHandler, kWorld))
        return;
    g_signal_connect(manager, "script-message-received::summitDrm", G_CALLBACK(protectedMedia), this);
    auto* script = webkit_user_script_new(summit::StandInsForPages(false, true, false, channel).page.c_str(), WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, nullptr, nullptr);
    webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
}

void PictureInPicture::protectedMedia(WebKitUserContentManager* manager, JSCValue* value, PictureInPicture* self)
{
    if (!jsc_value_is_string(value))
        return;
    g_autofree char* text = jsc_value_to_string(value);
    const auto json = nlohmann::json::parse(text ? text : "", nullptr, false);
    if (!json.is_object() || !json.contains("keySystem") || !json["keySystem"].is_string())
        return;
    if (Tab* tab = self->tabFor(manager))
        self->fBrowser.pageNotices().protectedMedia(*tab, json["keySystem"].get<std::string>());
}

Tab* PictureInPicture::tabFor(WebKitUserContentManager* manager) const
{
    // Of a page and those it opened (which share the manager), the one shown.
    Tab* any = nullptr;
    for (auto& window : fBrowser.windows()) {
        for (auto& tab : window->tabs()) {
            if (!tab->view() || webkit_web_view_get_user_content_manager(tab->view()) != manager)
                continue;
            if (window->selected() == tab.get())
                return tab.get();
            if (!any)
                any = tab.get();
        }
    }
    return any;
}

Tab* PictureInPicture::current() const
{
    if (!fTab)
        return nullptr;
    for (auto& window : fBrowser.windows()) {
        if (Tab* tab = window->find(fTab))
            return tab;
    }
    return nullptr;
}

void PictureInPicture::message(WebKitUserContentManager* manager, JSCValue* value, PictureInPicture* self)
{
    if (!jsc_value_is_string(value))
        return;
    g_autofree char* text = jsc_value_to_string(value);
    const auto json = nlohmann::json::parse(text ? text : "", nullptr, false);
    if (!json.is_object() || !json.contains("type") || !json["type"].is_string())
        return;
    const std::string type = json["type"].get<std::string>();
    const std::string token = json.contains("token") && json["token"].is_string() ? json["token"].get<std::string>() : std::string();
    Tab* tab = self->tabFor(manager);
    if (!tab)
        return;
    if (type == "context" && ValidToken(token))
        self->fContext[tab->id()] = { token, g_get_monotonic_time() };
    // Only the tab the person sees starts one (air/OS's rule).
    else if (type == "enter" && tab->window().selected() == tab)
        self->start(*tab, token);
    else if (type == "exit" && self->fTab == tab->id())
        self->stop();
}

void PictureInPicture::requested(WebKitWebView* view, Tab* tab, const std::string& token)
{
    // Only the tab the person sees starts one (air/OS's rule).
    if (tab && tab->window().selected() == tab)
        start(*tab, token);
    if (!tab || !showing(*tab))
        webkit_summit_web_view_refuse_picture_in_picture(view, token.c_str());
}

void PictureInPicture::start(Tab& tab, const std::string& token, bool automatic)
{
    if (!ValidToken(token) || !tab.view() || !viewFactory)
        return;
    // One video at a time: the window of another one closes.
    if (fView)
        end(true);
    fView = viewFactory(tab.title());
    if (!fView)
        return;
    fTab = tab.id();
    fWebView = tab.view();
    if (!automatic)
        Browser::shared().pageTools().openedByHand(tab);
    // Its media card goes while the window shows the video (#646).
    Browser::shared().look().pictureInPictureChanged();
    webkit_summit_web_view_set_picture_in_picture_handler(fWebView, &PictureInPicture::frameArrived, this);
    int width = 0, height = 0;
    fView->pictureSize(width, height);
    webkit_summit_web_view_enter_picture_in_picture(fWebView, token.c_str(), width, height);
}

void PictureInPicture::startLargest(Tab& tab)
{
    if (!tab.view())
        return;
    const uint64_t id = tab.id();
    webkit_web_view_evaluate_javascript(tab.view(), summit::kLargestVideoScript, -1, HeldWorld(kWorld), nullptr, nullptr,
        +[](GObject* object, GAsyncResult* result, gpointer data) {
            auto id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(data));
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
            if (!value || !jsc_value_is_string(value))
                return;
            g_autofree char* token = jsc_value_to_string(value);
            auto& self = Browser::shared().pictureInPicture();
            for (auto& window : Browser::shared().windows()) {
                if (Tab* tab = window->find(id); tab && tab->view() == WEBKIT_WEB_VIEW(object))
                    self.start(*tab, token ? token : "");
            }
        }, reinterpret_cast<gpointer>(static_cast<uintptr_t>(id)));
}

std::string PictureInPicture::contextToken(Tab& tab)
{
    auto found = fContext.find(tab.id());
    if (found == fContext.end())
        return { };
    auto [token, when] = found->second;
    fContext.erase(found);
    return g_get_monotonic_time() - when < 2 * G_USEC_PER_SEC ? token : std::string();
}

bool PictureInPicture::showing(const Tab& tab) const
{
    return fView && fTab == tab.id();
}

void PictureInPicture::frameArrived(WebKitWebView* view, int width, int height, const guint8* pixels, gboolean paused, double time,
    double duration, double volume, gboolean muted, gpointer data)
{
    auto* self = static_cast<PictureInPicture*>(data);
    // SUMMIT_PIP_TRACE=1: the frames as they arrive.
    static const bool trace = g_getenv("SUMMIT_PIP_TRACE") && !g_strcmp0(g_getenv("SUMMIT_PIP_TRACE"), "1");
    if (trace)
        std::fprintf(stderr, "Summit PiP: frame %dx%d time %.2f paused %d\n", width, height, time, int(paused));
    if (view != self->fWebView || !self->fView)
        return;
    // The engine ended it: the video went away or the page left it.
    if (!width || !pixels) {
        self->end(false);
        Browser::shared().pageTools().windowClosed(false);
        return;
    }
    PictureInPictureState state;
    state.paused = paused;
    state.time = time;
    state.duration = duration;
    state.volume = volume;
    state.muted = muted;
    self->fView->frame(width, height, pixels, state);
}

void PictureInPicture::command(const std::string& command)
{
    if (!fWebView || command.size() > 40)
        return;
    webkit_summit_web_view_picture_in_picture_command(fWebView, command.c_str());
}

void PictureInPicture::resized(int width, int height)
{
    if (fWebView && width > 0 && height > 0)
        webkit_summit_web_view_set_picture_in_picture_size(fWebView, width, height);
}

void PictureInPicture::back()
{
    if (Tab* tab = current()) {
        tab->window().select(*tab);
        if (auto* delegate = tab->window().delegate())
            delegate->presentWindow();
    }
    end(true);
    Browser::shared().pageTools().windowClosed(false);
}

void PictureInPicture::closed()
{
    end(true);
    Browser::shared().pageTools().windowClosed(true);
}

void PictureInPicture::stop()
{
    end(true);
    Browser::shared().pageTools().windowClosed(false);
}

void PictureInPicture::end(bool tellPage)
{
    auto view = std::move(fView);
    if (fWebView) {
        webkit_summit_web_view_set_picture_in_picture_handler(fWebView, nullptr, nullptr);
        if (tellPage)
            webkit_summit_web_view_exit_picture_in_picture(fWebView);
    }
    fWebView = nullptr;
    const bool shown = fTab != 0;
    fTab = 0;
    view.reset();
    // The tab's media card comes back (#646).
    if (shown)
        Browser::shared().look().pictureInPictureChanged();
}

void PictureInPicture::tabRemoved(Tab& tab)
{
    fContext.erase(tab.id());
    if (fTab == tab.id())
        end(false);
}

void PictureInPicture::pageDestroyed(Tab& tab)
{
    if (fTab == tab.id() && fWebView == tab.view())
        end(false);
}

} // namespace summit::desktop
