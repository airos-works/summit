#if SUMMIT_MODERN_WEBKIT
// Off-the-record visits (#345, Request-OTR; OffTheRecord.h,
// docs/off-the-record.md). A site that asks for it (the response header
// "Request-OTR: 1", or Brave's list in resources/request-otr) is not shown
// until the user chose: off the record, the tab moves to a session of its own
// (a private context the application makes) for that site; normally, the
// site is not asked about again until Summit quits. Reload Off the Record
// does the same for any site. The visit ends when its last tab leaves the
// site (the engine hands such a navigation back) or closes, or with End
// Off-the-Record Visit in the address field's mask menu.
#include "BrowserWindow.h"
#include "SharedProfile.h"
#include "Chrome.h"
#include "core/LinkPrivacy.h"
#include "core/RequestOtr.h"
#include <Application.h>
#include <MenuItem.h>
#include <StringView.h>
#include <TextControl.h>
#include <cstdio>
#include <map>
#include <mutex>

namespace summit {
namespace {
std::mutex sContextsLock;
std::map<uint64, std::shared_ptr<BWebKitContext>>& Contexts()
{
    static std::map<uint64, std::shared_ptr<BWebKitContext>> contexts;
    return contexts;
}
}

void AddOffTheRecordContext(uint64 token, std::shared_ptr<BWebKitContext> context)
{
    std::lock_guard guard(sContextsLock);
    Contexts()[token] = std::move(context);
}

std::shared_ptr<BWebKitContext> FindOffTheRecordContext(uint64 token)
{
    std::lock_guard guard(sContextsLock);
    const auto found = Contexts().find(token);
    return found == Contexts().end() ? nullptr : found->second;
}

void RemoveOffTheRecordContext(uint64 token)
{
    std::lock_guard guard(sContextsLock);
    Contexts().erase(token);
}

OffTheRecordVisit::OffTheRecordVisit(uint64 token, std::shared_ptr<BWebKitContext> context, std::string site)
    : token(token), context(std::move(context)), site(std::move(site))
{
}

OffTheRecordVisit::~OffTheRecordVisit()
{
    // The application drops the context: its cookies, storage and cache go.
    BMessage ended(kOffTheRecordEnded);
    ended.AddUInt64("token", token);
    if (be_app) be_app->PostMessage(&ended);
}

// What the engine's "request-otr" policy holds, for a question before the
// engine has the address.
static std::mutex sAskingLock;
static std::map<std::string, bool, std::less<>> sAsking;

void SetAsksForOffTheRecord(const std::vector<std::string>& hosts, bool asks)
{
    std::lock_guard guard(sAskingLock);
    for (const auto& host : hosts) sAsking[host] = asks;
}

bool AsksForOffTheRecord(const std::string& url)
{
    const std::string whole = linkprivacy::HostOf(url);
    std::lock_guard guard(sAskingLock);
    // The nearest entry: the host's, or a domain's above it.
    for (std::string_view host = whole; !host.empty();) {
        if (const auto found = sAsking.find(host); found != sAsking.end()) return found->second;
        const auto dot = host.find('.');
        if (dot == std::string_view::npos) break;
        host.remove_prefix(dot + 1);
    }
    return false;
}

std::shared_ptr<BWebKitContext> BrowserWindow::TabContext(const Tab& tab) const
{
    if (tab.offTheRecord) return tab.offTheRecord->context;
    return ContainerContext(tab.container);
}

bool BrowserWindow::LeavesNoRecord(const Tab& tab) const
{
    if (tab.offTheRecord || !tab.offTheRecordPending.empty()) return true;
    if (fPrivate) return false;
    // Before the question, while the page is asked for.
    if (!tab.loadSuccessSequence && tab.deferredURL.empty() && AsksForOffTheRecord(tab.url)) return true;
    // Over an earlier page the tab still has that one's address.
    return tab.safetyReason.starts_with("request-otr") && (!tab.safetyBack || tab.url == tab.safetyURL);
}

TabRecord BrowserWindow::MayRecord(const Tab& tab) const
{
    const bool asking = !tab.offTheRecordPending.empty() || tab.safetyReason.starts_with("request-otr");
    return RecordOf(Unrecorded(tab), asking || Unanswered(tab) || GoneContainer(tab.container), true, fShared->HasOwnHistory(tab.container), tab.url);
}

std::optional<PageRecord> BrowserWindow::ListedPage(const Tab& tab) const
{
    if (!LeavesNoRecord(tab) && (fPrivate || !tab.url.starts_with("https://") || tab.url == tab.answeredURL))
        return PageRecord { tab.url, tab.title };
    // The question takes nothing back: Visit Normally was the answer before.
    if (tab.answeredURL.empty() || tab.offTheRecord || !tab.offTheRecordPending.empty()) return std::nullopt;
    return PageRecord { tab.answeredURL, tab.answeredTitle };
}

bool BrowserWindow::OffTheRecordMessage(BMessage& message)
{
    switch (message.what) {
#ifdef B_WEBKIT_HAS_REQUEST_OFF_THE_RECORD
    case B_WEBKIT_REQUEST_OFF_THE_RECORD: {
        BMessenger view;
        if (message.FindMessenger("view", &view) != B_OK) return true;
        auto* tab = FindTab(view);
        if (!tab) return true;
        const std::string url = message.GetString("url", "");
        const std::string reason = message.GetString("reason", "");
        if (reason == "leave") {
            // The visit's page went to another site: it loads there in the
            // window's own session.
            if (tab->offTheRecord) {
                std::fprintf(stderr, "Summit: an off-the-record tab left its site\n");
                EndOffTheRecord(*tab, url);
            }
            return true;
        }
        // Private and Tor windows never ask (their contexts' "*" is 0).
        if (Unrecorded(*tab) || url.empty()) return true;
        std::fprintf(stderr, "Summit: asking to visit a site off the record (%s)\n", reason.c_str());
        ShowOffTheRecordPrompt(*tab, url, reason);
        return true;
    }
#endif
    case kOffTheRecordVisit:
    case kOffTheRecordNormally: {
        auto* tab = FindTabByID(message.GetInt64("tab", 0));
        if (!tab || !tab->safetyView || !tab->safetyReason.starts_with("request-otr")) return true;
        const std::string url = tab->safetyURL;
        RemoveSafetyWarning(*tab);
        if (message.what == kOffTheRecordVisit) {
            StartOffTheRecord(*tab, url);
            return true;
        }
        // Visited normally: not asked again for the host until Summit quits
        // (the engine keeps the choice in memory; containers share it).
        const std::string host = linkprivacy::HostOf(url);
        if (!host.empty()) {
            fWebKitContext->SetSitePermission("request-otr", host.c_str(), 0);
            SetAsksForOffTheRecord({ host }, false);
        }
        if (PrepareTabNavigation(*tab)) LoadForPage(*tab, url);
        return true;
    }
    case kReloadOffTheRecord: {
        // "tab" from the page's menu, "id" from the tab's.
        auto* tab = message.HasInt64("tab") ? FindTabByID(message.GetInt64("tab", 0))
            : message.HasInt64("id") ? FindTabByID(message.GetInt64("id", 0)) : ActiveTab();
        if (!tab || Unrecorded(*tab) || requestotr::VisitSite(tab->url).empty()) return true;
        StartOffTheRecord(*tab, tab->url);
        return true;
    }
    case kEndOffTheRecord: {
        auto* tab = message.HasInt64("tab") ? FindTabByID(message.GetInt64("tab", 0))
            : message.HasInt64("id") ? FindTabByID(message.GetInt64("id", 0)) : ActiveTab();
        if (!tab || !tab->offTheRecord) return true;
        // The tab starts afresh; nothing of the visit stays.
        EndOffTheRecord(*tab);
        return true;
    }
    case kOffTheRecordIndicator: {
        // The address field's mask (BrowserWindow.cpp's AddressControl).
        BView* button = fAddress ? fAddress->FindView("off-the-record") : nullptr;
        if (button && !button->IsHidden(button)) ShowOffTheRecordMenu(button->ConvertToScreen(button->Bounds().LeftBottom()) + BPoint(0, 2));
        return true;
    }
    case kOffTheRecordReady: {
        const uint64 token = message.GetUInt64("token", 0);
        auto* tab = FindTabByID(message.GetInt64("tab", 0));
        const std::string url = message.GetString("url", "");
        auto context = token ? FindOffTheRecordContext(token) : nullptr;
        // Made into a visit at once: without a tab it ends again.
        auto visit = context ? std::make_shared<OffTheRecordVisit>(token, context, message.GetString("site", "")) : nullptr;
        if (!tab || tab->offTheRecordPending != url) return true;
        tab->offTheRecordPending.clear();
        if (!visit || !MoveTabToSession(*tab, visit, url)) {
            tab->notice = "Could not open the page off the record.";
            tab->noticeUntil = system_time() + 10 * 1000000LL;
            if (tab->id == fSelected) ShowTabStatus(*tab);
        }
        return true;
    }
    default:
        return false;
    }
}

void BrowserWindow::ShowOffTheRecordPrompt(Tab& tab, const std::string& url, const std::string& reason)
{
    ShowSafetyWarning(tab, url, reason == "header" ? "request-otr-header" : "request-otr-list");
    SaveSession();
}

void BrowserWindow::StartOffTheRecord(Tab& tab, const std::string& url)
{
    const std::string site = requestotr::VisitSite(url);
    if (fPrivate || site.empty()) return;
    tab.offTheRecordPending = url;
    BMessage request(kOffTheRecordRequest);
    request.AddMessenger("window", BMessenger(this));
    request.AddInt64("tab", tab.id);
    request.AddString("url", url.c_str());
    request.AddString("site", site.c_str());
    be_app->PostMessage(&request);
}

void BrowserWindow::EndOffTheRecord(Tab& tab, const std::string& url)
{
    if (!tab.offTheRecord) return;
    if (!MoveTabToSession(tab, nullptr, url.empty() ? HomeAddress() : url)) {
        // Without a new page the tab cannot stay: closing it ends the visit.
        CloseTab(tab.id);
    }
}

void BrowserWindow::ShowOffTheRecordMenu(BPoint where)
{
    auto* tab = ActiveTab();
    if (!tab || !tab->offTheRecord) return;
    auto* menu = new CancellableMenu("off-the-record", fMenusCancelled);
    auto* heading = new BMenuItem(("Off the record: " + tab->offTheRecord->site).c_str(), nullptr);
    heading->SetEnabled(false);
    menu->AddItem(heading);
    auto* note = new BMenuItem("No history; cookies and site data are forgotten when the tab leaves the site", nullptr);
    note->SetEnabled(false);
    menu->AddItem(note);
    menu->AddSeparatorItem();
    auto* end = new BMessage(kEndOffTheRecord);
    end->AddInt64("tab", tab->id);
    auto* item = new BMenuItem("End off-the-record visit", end);
    item->SetTarget(this);
    menu->AddItem(item);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(where, true, false, true);
}
}
#endif
