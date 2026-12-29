// Summit for Linux: notices about a page (PageNotices.h).
#include "PageNotices.h"

#include "Browser.h"
#include "PictureInPicture.h"
#include "core/Address.h"
#include "core/LinkPrivacy.h"
#include "core/LogText.h"
#include "core/TestingSwitches.h"

#include <algorithm>
#include <cstdio>
#include <utility>

extern "C" {
typedef void (*WebKitSummitPageNoticeFunc)(WebKitWebView*, const char* kind, const char* page, const char* detail, const char* name, gpointer userData);
void webkit_summit_web_view_set_page_notice_handler(WebKitWebView*, gboolean pictures, WebKitSummitPageNoticeFunc, gpointer userData);
}

namespace summit::desktop {

namespace {

std::string OriginOf(const char* address)
{
    g_autoptr(GUri) uri = address ? g_uri_parse(address, G_URI_FLAGS_NONE, nullptr) : nullptr;
    if (!uri || !g_uri_get_host(uri))
        return {};
    return std::string(g_uri_get_scheme(uri)) + "://" + g_uri_get_host(uri) + ":" + std::to_string(g_uri_get_port(uri));
}

// Opened later as it is, never resolved like a typed address.
bool PopupAddress(const std::string& url)
{
    return (url.starts_with("https://") || url.starts_with("http://")) && url.size() < 8192 && !linkprivacy::HostOf(url).empty()
        && std::none_of(url.begin(), url.end(), [](char c) { return static_cast<unsigned char>(c) <= ' ' || c == 0x7f; });
}

std::string SystemName(const std::string& keySystem)
{
    if (keySystem.starts_with("com.widevine"))
        return "Widevine";
    if (keySystem.starts_with("com.apple.fps"))
        return "FairPlay";
    if (keySystem.starts_with("com.microsoft.playready") || keySystem.starts_with("com.youtube.playready"))
        return "PlayReady";
    return DisplayText(keySystem, 60);
}

} // namespace

PageNotices::PageNotices(Browser& browser)
    : fBrowser(browser)
{
}

void PageNotices::pageCreated(WebKitWebView* view)
{
    webkit_summit_web_view_set_page_notice_handler(view, summit::testing::PageScriptEnabled("pip"), &PageNotices::arrived, this);
}

void PageNotices::arrived(WebKitWebView* view, const char* kind, const char* page, const char* detail, const char* name, gpointer data)
{
    auto& self = *static_cast<PageNotices*>(data);
    Tab* tab = nullptr;
    for (auto& window : self.fBrowser.windows())
        for (auto& each : window->tabs())
            if (each->view() == view)
                tab = each.get();
    if (!g_strcmp0(kind, "picture-in-picture")) {
        self.fBrowser.pictureInPicture().requested(view, tab, detail ? detail : "");
        return;
    }
    if (!tab)
        return;
    if (!g_strcmp0(kind, "popup")) {
        // The page's own only: a frame of another site cannot offer a window
        // in its name.
        const auto origin = OriginOf(page);
        if (origin.empty() || origin != OriginOf(tab->url().c_str()))
            return;
        auto& notices = self.fTabs[tab->id()];
        notices.popup = detail && PopupAddress(detail) ? detail : "";
        ++notices.popups;
    } else if (!g_strcmp0(kind, "drm")) {
        self.protectedMedia(*tab, detail ? detail : "");
        return;
    } else
        return;
    if (tab->window().selected() == tab)
        self.show(*tab);
}

void PageNotices::protectedMedia(Tab& tab, const std::string& system)
{
    auto& notices = fTabs[tab.id()];
    if (system.empty() || system.size() >= 200 || !notices.keySystem.empty())
        return;
    notices.keySystem = system;
    if (g_getenv("SUMMIT_DRM_TRACE"))
        std::fprintf(stderr, "Summit: %s asked for DRM %s\n", log::Address(tab.url()), log::Private(system));
    if (tab.window().selected() == &tab)
        show(tab);
}

void PageNotices::show(Tab& tab)
{
    auto* delegate = tab.window().delegate();
    if (!delegate)
        return;
    const uint64_t id = tab.id();
    std::string text;
    std::vector<WindowDelegate::NoticeAction> actions;
    if (auto found = fTabs.find(id); found != fTabs.end()) {
        const auto& notices = found->second;
        const auto site = DisplayText(linkprivacy::HostOf(tab.url()), 80);
        if (notices.popups) {
            text = "Summit blocked " + (notices.popups > 1 ? std::to_string(notices.popups) + " pop-ups" : std::string("a pop-up")) + " from " + site
                + (notices.popup.empty() ? "." : " (to " + DisplayText(linkprivacy::HostOf(notices.popup), 80) + ").");
            if (!notices.popup.empty())
                actions.push_back({ "Open Pop-up", [this, id] { openPopup(id); } });
            actions.push_back({ "", [this, id] {
                auto& notices = fTabs[id];
                notices.popup.clear();
                notices.popups = 0;
                if (Tab* tab = fBrowser.findTab(id))
                    tabShown(*tab);
            } });
        } else if (!notices.keySystem.empty() && notices.keySystem != "-") {
            text = site + " wants to play protected video (" + SystemName(notices.keySystem)
                + " DRM). Summit can’t play DRM-protected video, so it won’t play here.";
            actions.push_back({ "", [this, id] { fTabs[id].keySystem = "-"; } });
        }
    }
    auto& shown = fShown[tab.window().id()];
    if (text.empty()) {
        if (!shown.empty())
            delegate->dismissNotice(shown);
        shown.clear();
        return;
    }
    shown = text;
    delegate->actionNotice(text, std::move(actions));
}

void PageNotices::openPopup(uint64_t id)
{
    Tab* tab = fBrowser.findTab(id);
    auto found = fTabs.find(id);
    if (!tab || found == fTabs.end())
        return;
    const auto url = std::exchange(found->second.popup, {});
    found->second.popups = 0;
    if (url.empty())
        return;
    // As a link of that page, without an opener: its rules, its container and
    // its visit.
    if (fBrowser.routeFollowed(*tab, url, true))
        return;
    Tab& created = tab->window().newTab(url, false, tab, 0, tab->container());
    fBrowser.setOpener(created, *tab);
    created.window().select(created);
}

void PageNotices::pageCommitted(Tab& tab)
{
    if (!fTabs.erase(tab.id()))
        return;
    if (tab.window().selected() == &tab)
        show(tab);
}

void PageNotices::tabShown(Tab& tab)
{
    const auto shown = fShown.find(tab.window().id());
    if (fTabs.contains(tab.id()) || (shown != fShown.end() && !shown->second.empty()))
        show(tab);
}

void PageNotices::tabRemoved(Tab& tab)
{
    fTabs.erase(tab.id());
}

} // namespace summit::desktop
