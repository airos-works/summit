#if SUMMIT_MODERN_WEBKIT
// Fraudulent and malicious website warnings (#150): a page on one of the block
// lists (SafeBrowsingService.h) is replaced in its tab by a warning, as a page
// that could not be loaded is by its error page, with Go Back and Visit This
// Site Anyway (which allows the address until Summit quits).
#include "BrowserWindow.h"
#include "PageCover.h"
#include "PrivacyStatsService.h"
#include "core/LinkPrivacy.h"
#include "core/Address.h"
#include "SafeBrowsingService.h"
#include "core/ContentBlockerService.h"
#include "core/Profile.h"
#include "core/LoadError.h"
#include "core/Wording.h"
#include <Button.h>
#include <CardLayout.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <StringView.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

namespace summit {
namespace {
constexpr uint32 kSafetyGoBack = 'sbgb', kSafetyVisit = 'sbvs', kSafetySendForm = 'sbsf';
// The off-the-record prompt's buttons (#345, BrowserWindowOffTheRecord.cpp).
constexpr uint32 kOtrVisit = kOffTheRecordVisit, kOtrNormally = kOffTheRecordNormally;
// A warning red, with white text, whatever the system's colours: it must
// not look like an ordinary page.
constexpr rgb_color kWarningBackground = {162, 28, 28, 255};
constexpr rgb_color kWarningText = {255, 255, 255, 255};
constexpr size_t kLineLength = 72;

std::vector<std::string> Wrap(const std::string& text)
{
    std::vector<std::string> lines;
    std::string line;
    size_t start = 0;
    while (start < text.size()) {
        auto end = text.find(' ', start);
        if (end == std::string::npos) end = text.size();
        const std::string word = text.substr(start, end - start);
        if (!line.empty() && line.size() + 1 + word.size() > kLineLength) {
            lines.push_back(line);
            line.clear();
        }
        line += (line.empty() ? "" : " ") + word;
        start = end + 1;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

BStringView* Line(const char* name, const std::string& text, uint32 truncation, rgb_color color = kWarningText)
{
    auto* view = new BStringView(name, text.c_str());
    view->SetHighColor(color);
    view->SetTruncation(truncation);
    view->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    view->SetExplicitAlignment(BAlignment(B_ALIGN_HORIZONTAL_CENTER, B_ALIGN_MIDDLE));
    return view;
}

struct WarningText {
    std::string title, explanation;
    // The rest of the page: the advice under the explanation, the buttons
    // and the note at the bottom, and its colours.
    std::string advice = "Summit recommends that you go back.";
    std::string backLabel = "Go back", visitLabel = "Visit this site anyway";
    uint32 backWhat = kSafetyGoBack, visitWhat = kSafetyVisit;
    std::string note = "Checked against block lists kept on this computer (Settings › Security).";
    rgb_color background = kWarningBackground, text = kWarningText;
};

// A page the filter lists block whole (#636): "blocked-page:" and the list's name.
constexpr const char* kBlockedPage = "blocked-page:";

WarningText Describe(const std::string& reason, const std::string& url, bool unrecorded)
{
    const std::string host = LoadFailureHost(url);
    if (reason.starts_with(kBlockedPage)) {
        const auto block = ContentBlockerService::Shared().PageBlockOf(reason.substr(std::strlen(kBlockedPage)));
        WarningText text { block.dangerous ? "Dangerous website warning" : "Blocked page warning",
            ContentBlockerService::PageBlockExplanation(block, host) };
        text.advice = std::string("Summit recommends that you go back. If you visit it anyway, Summit will not stop this site's pages again")
            + (unrecorded ? " until your private windows close." : ".");
        text.note = "Checked against the filter lists of Settings › Privacy, kept on this computer.";
        return text;
    }
    if (reason.starts_with("request-otr")) {
        // Request-OTR (#345): a question, not a warning: in the system's
        // panel colours, as a Haiku alert, discreet on screen.
        WarningText text { "Visit off the record?", (reason == "request-otr-header" ? host + " asks"
            : host + " is on a list of sites that ask") + " to be visited off the record: people may need to keep a "
            "visit to it from someone with access to this computer." };
        text.advice = "Off the record, this tab keeps no history, icons or suggestions of the site, and its cookies "
            "and site data are forgotten when the tab leaves the site or closes. The rest of Summit is not affected.";
        text.visitLabel = "Visit off the record";
        text.visitWhat = kOtrVisit;
        text.backLabel = "Visit normally";
        text.backWhat = kOtrNormally;
        text.note = "Off the record is not invisible: your network, employer or internet provider can still see "
            "which sites you visit.";
        text.background = ui_color(B_PANEL_BACKGROUND_COLOR);
        text.text = ui_color(B_PANEL_TEXT_COLOR);
        return text;
    }
    if (reason == "form-not-sent") {
        // A tab that returned without its page (#912): nothing dangerous.
        const auto page = FormNotSent(url);
        WarningText text { page.title, page.text };
        text.advice.clear();
        text.note.clear();
        text.visitLabel = PlatformCase(page.confirm);
        text.visitWhat = kSafetySendForm;
        text.background = ui_color(B_PANEL_BACKGROUND_COLOR);
        text.text = ui_color(B_PANEL_TEXT_COLOR);
        return text;
    }
    if (reason == "malware")
        return {"Dangerous website warning", "This address on " + host + " is marked as dangerous. Visiting it "
            "may install programs that steal your information or damage your computer."};
    return {"Deceptive website warning", "This page on " + host + " may impersonate a trusted site to trick you "
        "into giving away your passwords, credit card numbers or other personal information."};
}

// What the page area of a tab shows instead of a listed page.
class SafetyWarningView : public BView, public PageCover {
public:
    SafetyWarningView(int64 tab, const WarningText& text, const std::string& address)
        : BView("safety-warning", B_WILL_DRAW)
    {
        SetViewColor(text.background);
        SetLowColor(text.background);
        auto* heading = Line("heading", text.title, B_TRUNCATE_END, text.text);
        BFont font(be_bold_font);
        font.SetSize(font.Size() * 1.8f);
        heading->SetFont(&font);
        auto* lines = new BGroupView(B_VERTICAL, 2);
        lines->SetViewColor(text.background);
        for (const auto& line : Wrap(text.explanation)) lines->AddChild(Line("explanation", line, B_TRUNCATE_END, text.text));
        for (const auto& line : Wrap(text.advice)) lines->AddChild(Line("advice", line, B_TRUNCATE_END, text.text));
        auto message = [tab](uint32 what) {
            auto* made = new BMessage(what);
            made->AddInt64("tab", tab);
            return made;
        };
        fBack = new BButton("go-back", text.backLabel.c_str(), message(text.backWhat));
        fVisit = new BButton("visit-anyway", text.visitLabel.c_str(), message(text.visitWhat));
        auto* note = Line("source", text.note, B_TRUNCATE_END, text.text);
        BLayoutBuilder::Group<>(this, B_VERTICAL, 12)
            .AddGlue(1)
            .Add(heading)
            .Add(lines)
            .Add(Line("address", address, B_TRUNCATE_MIDDLE, text.text))
            .AddGroup(B_HORIZONTAL, 12)
                .AddGlue()
                .Add(fBack)
                .Add(fVisit)
                .AddGlue()
            .End()
            .AddStrut(8)
            .Add(note)
            .AddGlue(2)
            .SetInsets(16);
        SetExplicitMinSize(BSize(160, 100));
        SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    }
    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        fBack->SetTarget(Window());
        fVisit->SetTarget(Window());
        // Whole pixels for each line, as on the error page: the layout
        // rounds a string view's width down and cuts its last letters. The
        // large bold heading's last letter reaches further than its width
        // says (the "g" of "Warning" lost its right side): room to spare.
        std::function<void(BView*)> measure = [&](BView* parent) {
            for (int32 i = 0; i < parent->CountChildren(); ++i) {
                BView* child = parent->ChildAt(i);
                if (auto* line = dynamic_cast<BStringView*>(child)) {
                    BFont font;
                    line->GetFont(&font);
                    const float width = std::ceil(line->StringWidth(line->Text()) + font.Size() * 0.25f) + 2;
                    line->SetExplicitPreferredSize(BSize(width, B_SIZE_UNSET));
                    line->SetExplicitMaxSize(BSize(width, B_SIZE_UNSET));
                }
                measure(child);
            }
        };
        measure(this);
    }
    void FocusButton() override { fBack->MakeFocus(); }
    bool HasFocus(BView* focus) const
    {
        for (; focus; focus = focus->Parent()) if (focus == this) return true;
        return false;
    }
private:
    BButton* fBack;
    BButton* fVisit;
};
}

ContactQuestion BrowserWindow::QuestionFor(const Tab& tab, const std::string& url) const
{
    ContactFacts facts;
    if (!Unrecorded(tab) && fWebApp.empty()) facts.asksForOffTheRecord = AsksForOffTheRecord;
    facts.dangerous = [&](const std::string& address) { return SafeBrowsingService::Shared().Check(address, KindOf(tab)) != safebrowsing::Threat::None; };
    facts.blockedPage = [&](const std::string& address) {
        const auto choices = ShieldChoicesFor(CrossSiteCookieSite(address), Unrecorded(tab));
        return !choices.shields.off && !choices.blockerOff
            && !ContentBlockerService::Shared().PageBlockedBy(address, KindOf(tab)).empty();
    };
    return QuestionBeforeContact(url, facts);
}

bool BrowserWindow::AskBeforeContact(Tab& tab, const std::string& url)
{
#ifdef B_WEBKIT_HAS_NAVIGATION_CHECK
    if (!url.starts_with("http:") && !url.starts_with("https:")) return false;
    // Not known in the first moments of a start.
    SafeBrowsingService::Shared().WaitForLists(std::chrono::milliseconds(500));
    const auto question = QuestionFor(tab, url);
    if (question == ContactQuestion::None) return false;
    // The page on its way would take the question's place when it comes.
    if (tab.loading) tab.view->Stop();
    // As the engine tells of a navigation that it stopped.
    const auto user = url.find("://") + 3;
    const auto end = url.find_first_of("/?#", user), at = url.substr(0, end).rfind('@');
    BMessage stopped(B_WEBKIT_NAVIGATION_BLOCKED);
    stopped.AddMessenger("view", BMessenger(tab.view));
    stopped.AddString("url", (at != std::string::npos && at > user ? url.substr(0, user) + url.substr(at + 1) : url).c_str());
    switch (question) {
    case ContactQuestion::OffTheRecord:
#ifdef B_WEBKIT_HAS_REQUEST_OFF_THE_RECORD
        stopped.what = B_WEBKIT_REQUEST_OFF_THE_RECORD;
        stopped.AddString("reason", "list");
        return OffTheRecordMessage(stopped);
#else
        return false;
#endif
    case ContactQuestion::Dangerous:
        stopped.AddString("reason", safebrowsing::ThreatName(SafeBrowsingService::Shared().Check(url, KindOf(tab))));
        break;
    default:
        stopped.AddString("reason", "blocked-page");
        break;
    }
    return SafeBrowsingMessage(stopped);
#else
    return false;
#endif
}

void BrowserWindow::LoadIn(Tab& tab, const std::string& url)
{
    if (!LeaveMissingContainer(tab, url)) return;
    if (!AskBeforeContact(tab, url)) tab.view->LoadURL(LoadableURL(url).c_str());
}

bool BrowserWindow::SafeBrowsingMessage(BMessage& message)
{
    switch (message.what) {
#ifdef B_WEBKIT_HAS_NAVIGATION_CHECK
    case B_WEBKIT_NAVIGATION_BLOCKED: {
        BMessenger sender;
        if (message.FindMessenger("view", &sender) != B_OK) return true;
        auto* tab = FindTab(sender);
        if (!tab) return true;
        std::string reason = message.GetString("reason", "phishing");
        const std::string url = message.GetString("url", "");
        const bool frame = message.GetBool("frame", false);
        if (reason == "blocked-page") {
            // The engine's check does not know the tab: the blocker may be
            // off for its session or site (#636). Such a page loads (its
            // site is let through for a while, PassPageBriefly).
            auto& blocker = ContentBlockerService::Shared();
            const auto choices = ShieldChoicesFor(CrossSiteCookieSite(url), Unrecorded(*tab));
            const auto block = choices.shields.off || choices.blockerOff ? ContentBlockerService::PageBlock()
                : blocker.PageBlockedBy(url, KindOf(*tab));
            if (block.empty()) {
                if (!frame) {
                    blocker.PassPageBriefly(url);
                    if (PrepareTabNavigation(*tab)) LoadForPage(*tab, url);
                }
                return true;
            }
            reason = kBlockedPage + block.list;
            // The shield counts it (#636), for the page the tab is on.
            tab->protections.Add("page", url, block.list, "");
            if (tab->id == fSelected) RefreshShield();
            if (frame) {
                tab->notice = "Summit stopped a frame of this page from loading " + DisplayText(linkprivacy::HostOf(url), 80)
                    + (block.dangerous ? ", a site the " + block.title + " list marks as dangerous."
                        : ", a page the " + block.title + " list blocks.");
                tab->noticeUntil = system_time() + 15 * 1000000LL;
                if (tab->id == fSelected) ShowTabStatus(*tab);
                return true;
            }
            if (!Unrecorded(*tab) && !tab->container && block.dangerous) PrivacyStatsService::Shared().RecordDangerousBlocked();
            ShowSafetyWarning(*tab, url, reason);
            return true;
        }
        // The engine's check does not know the tab: the page may have been let
        // through in windows of this kind.
        if (!frame && SafeBrowsingService::Shared().Check(url, KindOf(*tab)) == safebrowsing::Threat::None) {
            SafeBrowsingService::Shared().PassBriefly(url);
            if (PrepareTabNavigation(*tab)) LoadForPage(*tab, url);
            return true;
        }
        if (!Unrecorded(*tab) && !tab->container) PrivacyStatsService::Shared().RecordDangerousBlocked();
        if (frame) {
            // A frame of the page (#435): stopped, the page stays.
            tab->notice = "Summit stopped a frame of this page from loading " + DisplayText(linkprivacy::HostOf(url), 80)
                + (reason == "malware" ? ", a site known to spread malware." : ", a site known for phishing.");
            tab->noticeUntil = system_time() + 15 * 1000000LL;
            if (tab->id == fSelected) ShowTabStatus(*tab);
            return true;
        }
        ShowSafetyWarning(*tab, url, reason);
        return true;
    }
#endif
    case kSafetySendForm:
        if (auto* tab = FindTabByID(message.GetInt64("tab", 0)); tab && tab->safetyView && PrepareTabNavigation(*tab)) SendUnsentForm(*tab);
        return true;
    case kSafetyGoBack:
    case kSafetyVisit: {
        auto* tab = FindTabByID(message.GetInt64("tab", 0));
        if (!tab || !tab->safetyView) return true;
        if (message.what == kSafetyGoBack) {
            LeaveSafetyWarning(*tab);
            return true;
        }
        const std::string url = tab->safetyURL;
        std::fprintf(stderr, "Summit: visiting %s despite the %s warning\n", LogAddress(url, Unrecorded(*tab) || tab->container).c_str(),
            tab->safetyReason.c_str());
        if (tab->safetyReason.starts_with(kBlockedPage))
            // A page the filter lists block (#636): the site, kept with the
            // profile (a private window's until its session ends).
            ContentBlockerService::Shared().SetPageAllowed(url, KindOf(*tab));
        else {
            // Only this address, in windows of this kind.
            SafeBrowsingService::Shared().AllowURL(url, KindOf(*tab));
            SafeBrowsingService::Shared().PassBriefly(url);
        }
        RemoveSafetyWarning(*tab);
        if (PrepareTabNavigation(*tab)) LoadForPage(*tab, url);
        return true;
    }
    default:
        return false;
    }
}

void BrowserWindow::UpdateSafetyWarning(Tab& tab)
{
    // Engines without the navigation check: a listed page is stopped as soon
    // as the tab says it loads it, before it can show anything.
    if (!SafeBrowsingService::EngineChecks() && tab.loading && tab.url != tab.safetyURL) {
        const auto threat = SafeBrowsingService::Shared().Check(tab.url, KindOf(tab));
        if (threat != safebrowsing::Threat::None) {
            tab.view->Stop();
            ShowSafetyWarning(tab, tab.url, safebrowsing::ThreatName(threat));
            return;
        }
    }
    if (!tab.safetyView) return;
    // Another page took the tab's place: the warning goes once it shows. A
    // load that ends without a page (the blocked one) leaves the warning.
    const bool shows = tab.loadOutcome == "succeeded" || (tab.loading && tab.progress > 0.11f);
    if (tab.loadGeneration != tab.safetyGeneration && shows && tab.url != tab.safetyURL) {
        RemoveSafetyWarning(tab, false);
        return;
    }
    // So does the error page of another address.
    if (tab.errorView && tab.errorGeneration == tab.loadGeneration && tab.loadGeneration != tab.safetyGeneration) {
        RemoveSafetyWarning(tab, false);
        return;
    }
    if (!tab.loading) tab.safetyGeneration = tab.loadGeneration;
}

void BrowserWindow::ShowSafetyWarning(Tab& tab, const std::string& url, const std::string& reason)
{
    std::fprintf(stderr, "Summit: %s warning for %s\n", reason.c_str(), LogAddress(url, Unrecorded(tab) || tab.container).c_str());
    RemoveLoadErrorView(tab, false);
    const auto text = Describe(reason, url, Unrecorded(tab));
    auto* old = static_cast<SafetyWarningView*>(tab.safetyView);
    const bool hadFocus = old && old->HasFocus(CurrentFocus());
    auto* view = new SafetyWarningView(tab.id, text, DisplayURL(url));
    const int32 index = old ? fCards->IndexOfView(old) : -1;
    if (old) {
        old->RemoveSelf();
        delete old;
    }
    if (index >= 0) fCards->AddView(index, view);
    else fCards->AddView(view);
    tab.safetyView = view;
    tab.safetyURL = url;
    tab.safetyReason = reason;
    tab.safetyTitle = text.title;
    tab.safetyGeneration = tab.loadGeneration;
    // Whether the tab had a page before, to go back to.
    tab.safetyBack = tab.loadSuccessSequence > 0;
    // The status line says it too, instead of "Ready", while the warning is up.
    tab.notice = text.title;
    tab.noticeUntil = B_INFINITE_TIMEOUT;
    if (tab.id != fSelected && TabOnScreen(tab.id)) ShowCard(view);
    if (tab.id == fSelected) {
        ShowCard(view);
        // Go Back has the focus (Return), unless the user is elsewhere; the
        // address entered stays in the field, to correct.
        if (hadFocus || !CurrentFocus() || CurrentFocus() == tab.view || CurrentFocus() == fAddress->TextView())
            view->FocusButton();
        ShowPageAddress(url);
        ShowTabStatus(tab);
    }
    RefreshChrome();
}

void BrowserWindow::RemoveSafetyWarning(Tab& tab, bool focus)
{
    if (!tab.safetyView) return;
    auto* view = static_cast<SafetyWarningView*>(tab.safetyView);
    if (tab.id != fSelected && TabOnScreen(tab.id)) ShowCard(tab.crashView ? tab.crashView : tab.errorView ? tab.errorView
            : tab.unloadedView ? tab.unloadedView : tab.view);
    if (tab.id == fSelected) {
        ShowCard(tab.crashView ? tab.crashView : tab.errorView ? tab.errorView
            : tab.unloadedView ? tab.unloadedView : tab.view);
        if (focus || view->HasFocus(CurrentFocus())) FocusShown(tab);
    }
    tab.safetyView = nullptr;
    tab.safetyURL.clear();
    tab.safetyReason.clear();
    if (tab.notice == tab.safetyTitle) {
        tab.notice.clear();
        tab.noticeUntil = 0;
    }
    view->RemoveSelf();
    delete view;
    if (tab.id == fSelected) ShowPageAddress(tab.ShownURL());
    RefreshChrome();
}

void BrowserWindow::ShowSafetyWarningCard(Tab& tab)
{
    if (tab.safetyView && TabOnScreen(tab.id)) ShowCard(tab.safetyView);
}

void BrowserWindow::LeaveSafetyWarning(Tab& tab)
{
    // The listed page never loaded: the page before it is still there.
    const bool back = tab.safetyBack;
    RemoveSafetyWarning(tab);
    if (!tab.deferredURL.empty()) {
        // The page that waited in the tab: as when the tab is selected.
        if (!HoldPage(tab) && PrepareTabNavigation(tab)) {
            LoadDeferredTab(tab);
            fWebKitContext->SetBrowserTabDiscarded(tab.view, false);
        }
        ShowUnloadedPage(tab);
    } else if (!back && PrepareTabNavigation(tab)) tab.view->LoadURL(LoadableURL(HomeAddress()).c_str());
    if (tab.id == fSelected) ShowTabStatus(tab);
}
}
#endif
