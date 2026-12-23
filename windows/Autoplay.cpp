// A site's own answer to media that play by themselves (#730). It goes before
// Preferences' default and with each navigation, so it holds from the first
// script of the page on.
#include "Browser.h"
#include "core/Protocol.h"
#include "core/SiteDefaults.h"

#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKURLRequest.h>
#include <WebKit/WKWebsitePolicies.h>

#include <ctime>

namespace summit::win {
namespace {
std::string requested(WKNavigationActionRef action)
{
    auto request = adopt(WKNavigationActionCopyRequest(action));
    return urlString(adopt(WKURLRequestCopyURL(request.get())).get());
}
}

std::optional<bool> Application::siteAutoplay(const std::string& url) const
{
    const auto value = AutoplayFor(profile.sitePermissions, url, {}, SavedAnswers::All);
    return value.empty() ? std::nullopt : std::optional(value == "allow");
}

void Application::setSiteAutoplay(const std::string& url, std::optional<bool> allowed)
{
    const auto origin = ProtocolOrigin(url);
    if (origin.empty() || !profile.SetSitePermission("autoplay", origin, allowed)) return;
    schedule();
    for (const auto& window : windows) {
        if (window->privateMode) continue;
        for (const auto& tab : window->tabs)
            if (tab->page && ProtocolOrigin(tab->record.url) == origin) WKPageReload(tab->page);
    }
}

void Application::letNavigationGo(WKPageRef page, WKNavigationActionRef action, WKFramePolicyListenerRef listener)
{
    const Window* holder = nullptr;
    const Tab* shown = nullptr;
    for (const auto& window : windows)
        for (const auto& tab : window->tabs)
            if (tab->page == page) {
                holder = window.get();
                shown = tab.get();
            }
    if (!shown || holder->tor) return WKSummitUsePolicy(page, action, listener);
    if (!profile.DropExpiredSitePermissions(static_cast<int64_t>(std::time(nullptr))).empty()) schedule();
    // A frame follows the page it is in.
    auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    const bool main = !frame || WKFrameInfoGetIsMainFrame(frame.get());
    const auto answer = AutoplayFor(profile.sitePermissions, main ? requested(action) : shown->record.url, {},
        holder->privateMode ? SavedAnswers::Refusals : SavedAnswers::All);
    if (answer.empty()) return WKSummitUsePolicy(page, action, listener);
    auto policies = adopt(WKWebsitePoliciesCreate());
    WKWebsitePoliciesSetAutoplayPolicy(policies.get(), answer == "allow" ? kWKWebsiteAutoplayPolicyAllow : kWKWebsiteAutoplayPolicyDeny);
    WKSummitUsePolicyWith(page, action, listener, policies.get());
}
}
