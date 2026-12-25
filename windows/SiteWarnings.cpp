// The warning before a dangerous page, and before one that the filter lists
// block (#901; docs/safe-browsing.md, docs/content-blocker.md). The lists and
// the lookup are src/core/SafeBrowsingUpdater. A tab asks where it loads an
// address (Tab::navigate, Tab::load), because the engine connects to an address
// it is given before it asks about the navigation, and again for each
// navigation of a page, so also for links, redirects and frames.
#include "SiteWarnings.h"
#include "OwnPages.h"
#include "MainThread.h"
#include "Preferences.h"
#include "SignIn.h"
#include "core/Address.h"
#include "core/BeforeContact.h"
#include "core/ExtensionPrivacy.h"
#include "core/LoadError.h"
#include "core/PrivacyStats.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKURLRequest.h>

namespace summit::win {
// Blocker.cpp: a list or patch, as Summit's own request.
ContentBlockerPlatform::Download fetchList(const std::string& url, const std::string& etag, const std::string& modified, bool plainHTTP,
    const std::atomic<bool>& stopping, std::string& error);

namespace {
constexpr auto kBack = "warning-back", kVisit = "warning-visit";
using safebrowsing::Threat;
}

void Application::startSiteWarnings()
{
    siteWarnings = std::make_unique<safebrowsing::Updater>();
    // Addresses or hosts treated as listed ("malware:" or "phishing:", the
    // default, first; between spaces or commas), for tests.
    if (const char* tests = std::getenv("SUMMIT_SAFE_BROWSING_TEST_URLS")) {
        std::string text(tests);
        std::ranges::replace(text, ',', ' ');
        std::istringstream words(text);
        for (std::string word; words >> word;) {
            auto threat = Threat::Phishing;
            const auto colon = word.find(':');
            if (const auto named = colon == word.npos ? std::nullopt : safebrowsing::ParseThreat(std::string_view(word).substr(0, colon))) {
                threat = *named;
                word.erase(0, colon + 1);
            }
            siteWarnings->AddTestEntry(threat, word);
        }
    }
    siteWarnings->Start(path.parent_path() / L"SafeBrowsing", fetchList, [] { onMain([] { refreshPreferences(); }); });
}

// What has to be asked before the window's tabs may load the address.
SiteWarning Application::warningFor(const Window& window, const std::string& url) const
{
    SiteWarning found;
    const auto kind = BrowsingKindOf(window.privateMode, window.tor);
    ContactFacts facts;
    facts.dangerous = [&](const std::string& address) {
        found.threat = siteWarnings ? siteWarnings->Check(address, kind) : Threat::None;
        return found.threat != Threat::None;
    };
    facts.blockedPage = [&](const std::string& address) {
        const auto choices = profile.ShieldChoices(CrossSiteCookieSite(address));
        if (choices.shields.off || choices.shields.compatibility || choices.blockerOff) return false;
        found.block = ContentBlockerService::Shared().PageBlockedBy(address, kind);
        return !found.block.empty();
    };
    if (QuestionBeforeContact(url, facts) != ContactQuestion::None) found.url = url;
    return found;
}

// The navigation is not made when its page needs a warning. One that opens a
// window (it has no frame yet) is asked about in the new window's tab.
bool Tab::warned(WKNavigationActionRef action, WKFramePolicyListenerRef listener)
{
    const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    if (!frame) return false;
    const auto found = window.app.warningFor(window, urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get()));
    if (found.url.empty()) return false;
    refuse(action, listener);
    if (!WKFrameInfoGetIsMainFrame(frame.get())) return true; // the page stays
    // Not from inside the engine's call.
    onMain([id = id, found] {
        if (auto* tab = tabWithID(id); tab && !tab->window.closing) tab->warn(found);
    });
    return true;
}

// For the navigations that waited for the blocker's lists.
bool Application::warned(WKPageRef page, WKNavigationActionRef action, WKFramePolicyListenerRef listener)
{
    for (auto& window : windows)
        for (auto& tab : window->tabs)
            if (tab->page == page) return tab->warned(action, listener);
    return false;
}

void Tab::warn(const SiteWarning& found)
{
    warning = std::make_shared<SiteWarning>(found);
    if (!window.privateMode && window.app.privacyReport) window.app.privacyReport->dangerousBlocked();
    waitingForExtensions = false;
    if (page) WKPageStopLoading(page);
    if (window.app.signIns) window.app.signIns->ended(id);
    provisional = 0;
    loading = false;
    unverified = offline = false;
    httpOffer.clear();
    record.url = found.url;
    record.sessionState.clear();
    const auto host = DisplayText(LoadFailureHost(found.url), 200);
    auto text = safebrowsing::TextFor(found.threat, host);
    if (found.threat == Threat::None) {
        text.title = found.block.dangerous ? "Dangerous Website Warning" : "Blocked Page Warning";
        text.explanation = ContentBlockerService::PageBlockExplanation(found.block, host);
        text.advice += std::string(" If you visit it anyway, Summit will not stop this site's pages again")
            + (window.privateMode || window.tor ? " until your private windows close." : ".");
    }
    errorTitle = wide(text.title);
    error = wide(text.explanation) + L"\n\n" + wide(text.advice) + L"\n\n" + wide(DisplayText(found.url, 300));
    errorDetail.clear();
    showFailure();
    changed();
}

// Back to the page that is there, or to a new tab's.
void Tab::leaveWarning()
{
    warning.reset();
    if (!page || arrivedURL().empty()) {
        navigate("summit:home");
        window.noticeChanged(*this);
        return changed();
    }
    failed = false;
    error.clear();
    addressChanged();
    record.title = DisplayText(utf8(string(adopt(WKPageCopyTitle(page)).get())), 512);
    show(window.onScreen(*this) && !window.minimized);
    window.noticeChanged(*this);
    window.invalidate();
    changed();
}

std::optional<TranslationNotice> Window::warningNotice() const
{
    const auto* current = tab();
    if (!current || !current->failed || !current->warning) return std::nullopt;
    return TranslationNotice { "Summit stopped this page before it loaded.", { { "Go Back", kBack }, { "Visit This Site Anyway", kVisit } } };
}

bool Window::warningCommand(const std::string& command)
{
    if ((command != kBack && command != kVisit) || !warningNotice()) return false;
    auto& current = *tab();
    if (command == kBack) {
        current.leaveWarning();
        return true;
    }
    const auto found = current.warning;
    const auto kind = BrowsingKindOf(privateMode, tor);
    if (found->threat != Threat::None) {
        app.siteWarnings->AllowURL(found->url, kind);
        // The site may send the same address on to https.
        if (found->url.starts_with("http://")) app.siteWarnings->AllowURL("https" + found->url.substr(4), kind);
    } else ContentBlockerService::Shared().SetPageAllowed(found->url, kind);
    current.warning.reset();
    current.navigate(found->url, true);
    return true;
}
}
