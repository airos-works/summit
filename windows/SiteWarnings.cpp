// The warning before a dangerous page, and before one that the filter lists
// block (#901; docs/safe-browsing.md, docs/content-blocker.md). The lists and
// the lookup are src/core/SafeBrowsingUpdater. A tab asks where it loads an
// address (Tab::navigate, Tab::load), because the engine connects to an address
// it is given before it asks about the navigation, and again for each
// navigation of a page, so also for links, redirects and frames.
#include "SiteWarnings.h"
#include "Containers.h"
#include "OwnPages.h"
#include "MainThread.h"
#include "Preferences.h"
#include "SignIn.h"
#include "core/Address.h"
#include "core/BeforeContact.h"
#include "core/ContainerHistory.h"
#include "core/ExtensionPrivacy.h"
#include "core/FormResend.h"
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
constexpr auto kBack = "warning-back", kSendForm = "send-form", kVisit = "warning-visit", kOffTheRecord = "visit-off-the-record", kNormally = "visit-normally",
    kWithoutContainer = "open-without-container", kCloseTab = "close-container-tab";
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

// What has to be asked before the tab may load the address.
SiteWarning Application::warningFor(const Tab& tab, const std::string& url) const
{
    SiteWarning found;
    const auto kind = BrowsingKindOf(tab.apart(), tab.window.tor);
    ContactFacts facts;
    if (!tab.apart() && tab.window.webApp.empty())
        facts.asksForOffTheRecord = [&](const std::string& address) { return found.offTheRecord = asksForOffTheRecord(address); };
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
    const auto found = window.app.warningFor(*this, urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get()));
    if (found.url.empty()) return false;
    refuse(action, listener);
    if (!WKFrameInfoGetIsMainFrame(frame.get())) {
        // The page stays, and its panel counts the frame.
        protections.Add("page", found.url, found.threat != Threat::None ? "safe-browsing" : found.block.list, "");
        return true;
    }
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
    // The list with the form, for when the person wants it sent.
    const auto state = found.form || found.missingContainer ? record.sessionState : std::string();
    if (!found.question() && !unrecorded() && window.app.privacyReport) window.app.privacyReport->dangerousBlocked();
    waitingForExtensions = false;
    if (page) WKPageStopLoading(page);
    if (window.app.signIns) window.app.signIns->ended(id);
    provisional = 0;
    loading = false;
    unverified = offline = false;
    httpOffer.clear();
    refusedCertificate.reset();
    record.url = found.url;
    record.sessionState = state;
    loadStart = LoadStart::Page;
    const auto host = DisplayText(LoadFailureHost(found.url), 200);
    auto text = safebrowsing::TextFor(found.threat, host);
    if (found.threat == Threat::None) {
        text.title = found.block.dangerous ? "Dangerous Website Warning" : "Blocked Page Warning";
        text.explanation = ContentBlockerService::PageBlockExplanation(found.block, host);
        text.advice += std::string(" If you visit it anyway, Summit will not stop this site's pages again")
            + (apart() ? " until your private windows close." : ".");
    }
    if (found.offTheRecord) {
        text.title = "Visit Off the Record?";
        text.explanation = host + " asks to be visited off the record: people may need to keep a visit to it from someone with access to this computer.";
        text.advice = "Off the record, this tab keeps no history, icons or suggestions of the site, and its cookies and site data are forgotten when the tab leaves the site or closes. "
            "The rest of Summit is not affected.\n\nOff the record is not invisible: your network, employer or internet provider can still see which sites you visit.";
    }
    if (found.form) {
        const auto words = FormNotSent(found.url);
        text.title = words.title;
        text.explanation = words.text;
        text.advice.clear();
    }
    if (found.missingContainer) {
        text.title = record.title.empty() ? host : record.title;
        const auto pin = window.app.profile.pins.find(this->pin);
        text.explanation = MissingContainerText(pin == window.app.profile.pins.end() ? std::string() : pin->second.container);
        text.advice.clear();
    }
    errorTitle = wide(text.title);
    error = wide(text.explanation) + (text.advice.empty() ? L"" : L"\n\n" + wide(text.advice)) + L"\n\n" + wide(DisplayText(found.url, 300));
    errorDetail.clear();
    showFailure();
    changed();
}

bool Tab::containerMissing() const
{
    return container && !apart() && (record.url.starts_with("https://") || record.url.starts_with("http://")) && window.app.containers && !window.app.containers->find(container);
}

// In place of the page, which is never loaded with the profile's cookies unasked.
void Tab::askAboutContainer()
{
    SiteWarning found;
    found.url = record.url;
    found.missingContainer = true;
    warn(found);
}

bool Tab::containerAgain()
{
    const auto now = window.app.containers ? window.app.containers->ofPinTab(*this) : container;
    if (now == container || (now && !window.app.containers->find(now))) return false;
    container = now;
    return true;
}

// The person's answer. For a pin it is kept, on this device alone.
void Tab::openWithoutContainer()
{
    if (!pin.empty() && window.mayPin(*this)) OpenPinWithoutContainer(window.app.profile, pin);
    container = 0;
    leaveQuestion();
    if (window.app.containers) window.app.containers->findAgain();
}

// The page with its back list, as of a restored tab.
void Tab::leaveQuestion()
{
    warning.reset();
    failed = false;
    error.clear();
    loadStart = LoadStart::Person;
    load();
    window.noticeChanged(*this);
    window.layout();
    window.invalidate();
    window.app.schedule();
    changed();
}

// Back to the page that is there, or to a new tab's.
void Tab::leaveWarning()
{
    const bool form = warning && warning->form;
    warning.reset();
    if (form && page && WKPageCanGoBack(page)) {
        failed = false;
        error.clear();
        loadStart = LoadStart::Person;
        show(window.onScreen(*this) && !window.minimized);
        WKPageGoBack(page);
        window.noticeChanged(*this);
        return changed();
    }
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
    if (current->warning->form) return TranslationNotice { "Summit does not send a form again by itself.", { { FormNotSent({}).confirm, kSendForm } } };
    if (current->warning->missingContainer) return TranslationNotice { "Summit did not load this page.", { { kCloseContainerTab, kCloseTab }, { kOpenWithoutContainer, kWithoutContainer } } };
    if (current->warning->offTheRecord)
        return TranslationNotice { "This site asks to be visited off the record.", { { "Visit Off the Record", kOffTheRecord }, { "Visit Normally", kNormally }, { "Go Back", kBack } } };
    return TranslationNotice { "Summit stopped this page before it loaded.", { { "Go Back", kBack }, { "Visit This Site Anyway", kVisit } } };
}

bool Window::warningCommand(const std::string& command)
{
    if (command == kSendForm && warningNotice() && tab()->warning->form) {
        tab()->resendForm();
        return true;
    }
    if (command == kWithoutContainer || command == kCloseTab) {
        if (!warningNotice() || !tab()->warning->missingContainer) return false;
        if (command == kCloseTab) closeByUser(tab());
        else tab()->openWithoutContainer();
        return true;
    }
    if ((command != kBack && command != kVisit && command != kOffTheRecord && command != kNormally) || !warningNotice() || tab()->warning->form || tab()->warning->missingContainer) return false;
    auto& current = *tab();
    if (current.warning->offTheRecord != (command == kOffTheRecord || command == kNormally) && command != kBack) return false;
    if (command == kBack) {
        current.leaveWarning();
        return true;
    }
    const auto found = current.warning;
    if (command == kOffTheRecord) {
        current.visitOffTheRecord(std::string(found->url));
        return true;
    }
    if (command == kNormally) {
        // Not asked again until Summit ends; written down nowhere.
        app.offTheRecordNormally.insert(LoadFailureHost(found->url));
        current.warning.reset();
        current.navigate(found->url, true);
        return true;
    }
    const auto kind = BrowsingKindOf(current.apart(), tor);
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
