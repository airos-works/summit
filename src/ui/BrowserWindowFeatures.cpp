#if SUMMIT_MODERN_WEBKIT
// The browser window's October 2026 features: tabs that are pinned, muted and
// dragged between windows (#68, #70), crashed and hung pages (#71), blocked
// pop-ups (#73), app links from redirects (#64), Picture in Picture (#74),
// spelling (#66), saved passwords (#67) and printing (#65).
#include "BrowserWindow.h"
#include "core/SpaceLock.h"
#include "core/SharedTabs.h"
#include <Bitmap.h>
#include "PageCover.h"
#include "CloseQuestionWindow.h"
#include "core/SiteDefaults.h"
#include "core/ContentBlockerService.h"
#include "core/ExtensionPrivacy.h"
#include "core/LinkPrivacy.h"
#include "core/PageAddress.h"
#include "core/PasswordHealth.h"
#include "core/PrivacyStats.h"
#include "core/RequestOtr.h"
#include "core/SinceLastVisit.h"
#include "core/TestingSwitches.h"
#include "core/Tor.h"
#include "CaptureIndicator.h"
#include "Chrome.h"
#include "DownloadList.h"
#include "ExtensionInstaller.h"
#include "FaviconCache.h"
#include "FeatureMessages.h"
#include "Messages.h"
#include "LinkRouter.h"
#include "NoticeBar.h"
#include "PageScripts.h"
#include "core/SyncVault.h"
#include "PasswordStore.h"
#include "PictureInPictureWindow.h"
#include "PrintJob.h"
#include "core/PrintPaper.h"
#include "ProtocolHandlers.h"
#include "SharedProfile.h"
#include "WebApps.h"
#include "core/ExtensionBrowserData.h"
#include "core/WebAppManifest.h"
#include "core/Address.h"
#include "core/Bookmarks.h"
#include "core/HistoryVisits.h"
#include "core/InternalPages.h"
#include "core/Protocol.h"
#include "CrashReporter.h"
#include <Alert.h>
#include <Application.h>
#include <Button.h>
#include <CardLayout.h>
#include <Clipboard.h>
#include <File.h>
#include <Entry.h>
#include <FilePanel.h>
#include <LayoutBuilder.h>
#include <MenuBar.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <PopUpMenu.h>
#include <NodeInfo.h>
#include <Path.h>
#include <Roster.h>
#include <Screen.h>
#include <StringView.h>
#include <TextControl.h>
#include <UnicodeChar.h>
#include <WebKit/WebKitEmbedding.h>
#include <WebKit/WebKitInfo.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <tuple>
#include <thread>

namespace summit {
namespace {
using nlohmann::json;

std::string OriginOf(const std::string& url)
{
    const auto scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    const auto end = url.find_first_of("/?#", scheme + 3);
    std::string origin = url.substr(0, end);
    for (auto& character : origin) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return origin;
}

std::string HostOf(const std::string& url)
{
    const auto origin = OriginOf(url);
    const auto scheme = origin.find("://");
    return scheme == std::string::npos ? origin : origin.substr(scheme + 3);
}

// What a crashed tab says, by the engine's reason.
const char* CrashTitle(const std::string& reason)
{
    if (reason == "memory") return "This page used too much memory";
    if (reason == "stopped") return "This page was stopped";
    if (reason == "unresponsive") return "This page stopped responding";
    if (reason == "crash") return "This page crashed";
    return "This page closed unexpectedly";
}

// The page area of a tab whose web process ended.
class CrashView : public BView, public PageCover {
public:
    // With a saved report (reportPath), the page asks whether to send it.
    CrashView(int64 tab, const std::string& title, const std::string& url, const std::string& reason, const std::string& reportPath)
        : BView("crashed-page", B_WILL_DRAW)
    {
        SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        auto* heading = new BStringView("heading", title.c_str());
        BFont font(be_bold_font);
        font.SetSize(font.Size() * 1.6f);
        heading->SetFont(&font);
        heading->SetHighUIColor(B_DOCUMENT_TEXT_COLOR);
        const std::string detail = reason == "stopped"
            ? "Summit ended the page because it was not responding."
            : reason == "memory" ? "Its process went over its memory limit and was ended. Other tabs were not affected."
            : "Its process ended. Other tabs were not affected.";
        auto* text = new BStringView("detail", detail.c_str());
        text->SetHighUIColor(B_DOCUMENT_TEXT_COLOR);
        auto* address = new BStringView("address", url.c_str());
        address->SetHighUIColor(B_DOCUMENT_TEXT_COLOR);
        address->SetTruncation(B_TRUNCATE_MIDDLE);
        address->SetExplicitMaxSize(BSize(600, B_SIZE_UNSET));
        BMessage* reload = new BMessage(kReloadTab);
        reload->AddInt64("id", tab);
        auto* reloadButton = new BButton("reload", "Reload", reload);
        reloadButton->MakeDefault(true);
        BMessage* report = new BMessage(kOpenLinkInNewTab);
        report->AddString("url", ReportURL(title, url, reason).c_str());
        auto* reportButton = new BButton("report", "Report a problem…", report);
        auto layout = BLayoutBuilder::Group<>(this, B_VERTICAL, 12)
            .AddGlue(1)
            .AddGroup(B_HORIZONTAL).AddGlue().Add(heading).AddGlue().End()
            .AddGroup(B_HORIZONTAL).AddGlue().Add(text).AddGlue().End()
            .AddGroup(B_HORIZONTAL).AddGlue().Add(address).AddGlue().End();
        if (reportPath.empty()) {
            layout.AddGroup(B_HORIZONTAL, 8).AddGlue().Add(reportButton).Add(reloadButton).AddGlue().End();
        } else {
            // The crash was caught with its stacks (CrashReporter.h): ask.
            delete reportButton;
            auto answer = [&](bool send) {
                auto* message = new BMessage(kCrashReportAnswer);
                message->AddInt64("id", tab);
                message->AddString("path", reportPath.c_str());
                message->AddBool("send", send);
                return message;
            };
            auto* show = new BMessage(kShowCrashReport);
            show->AddString("path", reportPath.c_str());
            auto* question = new BStringView("question", "Summit saved a report of this crash. Send it to Summit's developers?");
            question->SetHighUIColor(B_DOCUMENT_TEXT_COLOR);
            auto* explanation = new BStringView("explanation",
                "Sending opens a new GitHub issue with the report filled in, for you to check and submit.");
            explanation->SetHighUIColor(B_DOCUMENT_TEXT_COLOR);
            layout.AddStrut(8)
                .AddGroup(B_HORIZONTAL).AddGlue().Add(question).AddGlue().End()
                .AddGroup(B_HORIZONTAL).AddGlue().Add(explanation).AddGlue().End()
                .AddGroup(B_HORIZONTAL, 8).AddGlue()
                    .Add(new BButton("show-report", "Show report", show))
                    .Add(new BButton("dont-send", "Don't send", answer(false)))
                    .Add(new BButton("send-report", "Send report…", answer(true)))
                    .AddGlue().End()
                .AddStrut(8)
                .AddGroup(B_HORIZONTAL).AddGlue().Add(reloadButton).AddGlue().End();
        }
        layout.AddGlue(2).SetInsets(20);
        SetExplicitMinSize(BSize(320, 200));
        SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    }
    void AttachedToWindow() override
    {
        BView::AttachedToWindow();
        // The buttons talk to the browser window, not to this view.
        for (const char* name : { "reload", "report", "show-report", "dont-send", "send-report" })
            if (auto* button = dynamic_cast<BButton*>(FindView(name))) button->SetTarget(Window());
    }
    void FocusButton() override
    {
        if (auto* button = dynamic_cast<BButton*>(FindView("reload"))) button->MakeFocus();
    }
private:
    // A new GitHub issue with the versions filled in; the site only as its
    // origin, so a private address does not end up in a public report.
    static std::string ReportURL(const std::string& title, const std::string& url, const std::string& reason)
    {
        auto encode = [](const std::string& text) {
            static constexpr char digits[] = "0123456789ABCDEF";
            std::string encoded;
            for (unsigned char character : text) {
                if (std::isalnum(character) || character == '-' || character == '_' || character == '.' || character == '~') encoded += character;
                else { encoded += '%'; encoded += digits[character >> 4]; encoded += digits[character & 15]; }
            }
            return encoded;
        };
        const std::string body = "**What happened:** " + title + " (engine reason: " + (reason.empty() ? "unknown" : reason) + ").\n\n"
            "**Site:** " + OriginOf(url) + "\n\n**Summit:** WebKit " + BWebKitVersion() + ", Haiku port " + BWebKitPortVersion()
            + "\n\n**What I was doing:** \n";
        return "https://github.com/airos-works/summit/issues/new?title=" + encode(title + " on " + HostOf(url)) + "&body=" + encode(body);
    }
};

// Opened later as it is, never resolved like a typed address.
bool PopupAddress(const std::string& url)
{
    return (url.starts_with("https://") || url.starts_with("http://")) && url.size() < 8192 && !HostOf(url).empty()
        && std::none_of(url.begin(), url.end(), [](char c) { return static_cast<unsigned char>(c) <= ' ' || c == 0x7f; });
}
}

std::string BrowserWindow::AddPageScripts(BWebKitView* view, bool unrecorded)
{
    // SUMMIT_PAGE_SCRIPTS (a testing switch) leaves some out, to measure
    // what each costs (#614).
    using summit::testing::PageScriptEnabled;
    // Nothing of these shows in the page (#789): their handlers are in the
    // browser's world, and the page's half reaches it by a random name.
    const bool popups = PageScriptEnabled("popups"), drm = PageScriptEnabled("drm"), pip = PageScriptEnabled("pip");
    std::string channel = "c" + sync::Hex(sync::RandomBytes(16));
#if B_WEBKIT_HAS_PAGE_NOTICES
    // The engine tells of blocked pop-ups and DRM and has the Picture in
    // Picture API itself (PageNotice), so nothing stands in for them.
    const auto standIns = StandInsForPages(false, false, pip, channel);
    if (pip) {
        view->SetPictureInPictureForPages(true);
        view->AddScriptMessageHandler("summitPip", BMessenger(this), true);
        view->AddUserScript(kVideoMarks, true, true, true);
    }
    view->AddUserScript(standIns.browser.c_str(), true, true, true);
#else
    const auto standIns = StandInsForPages(popups, drm, pip, channel);
    for (const auto& [name, wanted] : { std::pair { "summitPopups", popups }, { "summitDrm", drm }, { "summitPip", pip } })
        if (wanted) view->AddScriptMessageHandler(name, BMessenger(this), true);
    view->AddUserScript(standIns.browser.c_str(), true, true, true);
    if (!standIns.page.empty()) view->AddUserScript(standIns.page.c_str(), true, true);
#endif
    // The helpers that handle the user's saved data run in the browser's
    // own script world: the page's scripts cannot post to their handlers,
    // read the replies or change the built-ins they use.
    if (PageScriptEnabled("history")) {
        view->AddScriptMessageHandler("summitHistory", BMessenger(this), true);
        view->AddUserScript(kHistoryPageScript, false, false, true);
    }
    // The helpers for the user's saved data start together, with the user
    // (WhenUserStarts, #614). Private windows neither save nor fill
    // passwords.
    const char* passwords = "";
    if (PageScriptEnabled("passwords") && !unrecorded
        && fShared->Read([](const Profile& profile) { return SavePasswordsInForce(profile, false); })) {
        view->AddScriptMessageHandler("summitPasswords", BMessenger(this), true);
        passwords = kPasswordScript;
    }
    // Passkey autofill (#111), in private windows too: passkeys are used
    // there, only never made without the user's say. In frames as well: a
    // sign-in frame of another site may offer its passkeys (when the page
    // allows it publickey-credentials-get).
    const char* passkeys = "";
    if (PageScriptEnabled("passkeys")) {
        view->AddScriptMessageHandler("summitPasskeys", BMessenger(this), true);
        passkeys = kPasskeyFieldScript;
    }
    // An https page's form sent to http asks first (#415).
    if (PageScriptEnabled("forms")) {
        view->AddScriptMessageHandler("summitForms", BMessenger(this), true);
        view->AddUserScript(kInsecureFormScript, true, false, true);
    }
    // Click to load embedded players and posts (#469).
    if (PageScriptEnabled("embeds")) {
        view->AddScriptMessageHandler("summitEmbeds", BMessenger(this), true);
        view->AddUserScript(kEmbedsScript, true, false, true);
    }
    // AutoFill (#149): private windows fill from what was saved, but never
    // save (BrowserWindowAutoFill.cpp). The same script remembers and offers
    // form history; each is turned off on its own there.
    const char* autoFill = "";
    if (PageScriptEnabled("autofill")
        && fShared->Read([unrecorded](const Profile& profile) { return AutoFillInForce(profile, unrecorded) || profile.formHistory; })) {
        view->AddScriptMessageHandler("summitAutoFill", BMessenger(this), true);
        autoFill = kAutoFillScript;
    }
    const std::string savedDetails = WhenUserStarts({ passwords, passkeys, autoFill });
    if (!savedDetails.empty())
        view->AddUserScript(savedDetails.c_str(), true, true, true);
    // What changed since the last visit (docs/since-last-visit.md).
    AddSinceLastVisitScript(view, unrecorded);
    return channel;
}

void BrowserWindow::PageScriptMessage(BMessage& message)
{
    const uint64 token = message.GetUInt64("reply_token", 0);
    std::string reply;
    BMessenger messenger;
    auto* tab = message.FindMessenger("view", &messenger) == B_OK ? FindTab(messenger) : nullptr;
    const std::string name = message.GetString("name", "");
    if (name == "summitHistory") {
        if (token && tab && message.GetBool("main_frame", false)
            && InternalPageLocation(kHistoryPage) == message.GetString("frame_url", "")) {
            if (auto query = ParseHistoryPageQuery(message.GetString("body", ""))) {
                const auto page = fShared->ReadHistories([&](const auto& sources) {
                    return SelectHistoryOf(sources, *query, [](const std::string& text) {
                        std::string folded;
                        folded.reserve(text.size());
                        for (const char* at = text.c_str(); *at;) {
                            char bytes[4];
                            char* end = bytes;
                            BUnicodeChar::ToUTF8(BUnicodeChar::ToLower(BUnicodeChar::FromUTF8(&at)), &end);
                            folded.append(bytes, end);
                        }
                        return folded;
                    });
                });
                reply = RenderHistoryResults(page, std::time(nullptr),
                    [this](const std::string& url) { return fFavicons->DataURL(url); });
            }
        }
        if (token) BWebKitView::ReplyToScriptMessage(token, reply.c_str());
        return;
    }
    if (PageToolMessage(tab, name, message)) return;
    if (name == sincelastvisit::kHandlerName) {
        SinceLastVisitMessage(tab, message, token);
        return;
    }
    // Follower mode (#336): a link clicked in the first tile.
    if (name == "summitFollow") {
        if (tab) FollowerLink(*tab, message.GetString("body", ""));
        if (token) BWebKitView::ReplyToScriptMessage(token, "");
        return;
    }
    if (name == "summitAutoFill") {
        // It answers the page itself, perhaps only when the user chooses.
        if (tab) AutoFillScriptMessage(*tab, message);
        else if (token) BWebKitView::ReplyToScriptMessage(token, "");
        return;
    }
    const std::string origin = message.GetString("origin", "");
    const bool mainFrame = message.GetBool("main_frame", false);
    json body = json::object();
    try {
        body = json::parse(message.GetString("body", "{}"));
    } catch (const std::exception&) { }
    if (!body.is_object()) body = json::object();
    auto text = [&](const char* key) { return body.contains(key) && body[key].is_string() ? body[key].get<std::string>() : std::string(); };
    if (tab && name == "summitPasskeys") {
        // From any frame: the list offers the passkeys of the request that
        // frame's origin made.
        auto number = [&](const char* key) { return body.contains(key) && body[key].is_number() ? body[key].get<double>() : 0.0; };
        if (text("type") == "field")
            PasskeyFieldEntered(*tab, BRect(number("left"), number("top"), number("right"), number("bottom")), number("width"), origin);
        else if (text("type") == "leave" && tab->id == fSelected)
            ClosePasskeyAutofill();
    } else if (tab && name == "summitForms") {
        // Held until the user answers the notice (kInsecureFormAnswer).
        const auto action = text("action");
        if (text("type") == "insecureForm" && mainFrame && token && OriginOf(tab->url) == origin && action.starts_with("http://")) {
            if (tab->insecureFormToken) BWebKitView::ReplyToScriptMessage(tab->insecureFormToken, "");
            tab->insecureFormToken = token;
            tab->insecureFormHost = HostOf(action);
            RefreshNoticeBar();
            return;
        }
    } else if (tab && name == "summitEmbeds") {
        // Click to load (#469): whether the blocker stops this page's
        // embeds; a placeholder's Load (that frame address, until quit) and
        // "Always for this site" (saved; in a private window it acts as
        // Load for the page's embeds). The page goes ahead once the engine
        // has the exceptions.
        const std::string site = ShieldSite(*tab);
        auto& blocker = ContentBlockerService::Shared();
        const std::string type = text("type");
        if ((type == "load" || type == "always") && mainFrame && OriginOf(tab->url) == origin && !site.empty()) {
            bool changed = false;
            if (type == "always" && !Unrecorded(*tab)) {
                blocker.SetEmbedsAllowed(site, true);
                std::fprintf(stderr, "Summit: embeds always load on %s\n", site.c_str());
                changed = true;
            }
            if (body.contains("frames") && body["frames"].is_array()) {
                size_t count = 0;
                for (const auto& frame : body["frames"])
                    if (frame.is_string() && count++ < 50) changed = blocker.AllowEmbedFrame(site, frame.get<std::string>()) || changed;
            }
            if (token) {
                std::thread([token, changed] {
                    const bool applied = changed && ContentBlockerService::Shared().WaitForEmbedRules(std::chrono::seconds(15));
                    BWebKitView::ReplyToScriptMessage(token, applied ? "ok" : "no");
                }).detach();
            }
            return;
        }
        // Private and Tor tabs block also at Off (#559).
        const bool on = mainFrame && !site.empty() && (blocker.CurrentLevel() != contentblocker::Level::Off || Unrecorded(*tab)) && blocker.SwitchOn("embeds")
            && !blocker.EmbedsAllowed(site) && !ShieldChoicesFor(site, Unrecorded(*tab)).shields.off;
        reply = on ? "on" : "off";
    } else if (tab && name == "summitPopups") {
        // The page can make this say anything, so it is taken as a request only:
        // from the tab's top document, for a web address, and opened later
        // as one (never resolved like a typed address).
        const auto url = text("url");
        if (mainFrame && OriginOf(tab->url) == origin && PopupAddress(url)) PopupBlocked(*tab, url);
    } else if (tab && name == "summitDrm") {
        DrmMissing(*tab, text("keySystem"));
    } else if (tab && name == "summitPip") {
        const auto type = text("type");
        if (type == "context") tab->pipToken = text("token");
        else if (type == "enter" && tab->id == fSelected) StartPictureInPicture(text("token"));
        else if (type == "exit" && fPictureInPictureTab == tab->id && fPictureInPicture.IsValid())
            EndPictureInPicture();
    } else if (tab && name == "summitPasswords" && !Unrecorded(*tab)) {
        const auto type = text("type");
        // Saved accounts are offered in the native list (AutoFill's), and
        // only the one the user picks there goes back to the helper, which
        // fills it in. Nothing answers a page with saved passwords.
        if (type == "field") {
            PasswordFieldEntered(*tab, message);
            return;
        }
        if (type == "leave" || type == "filter") {
            AutoFillScriptMessage(*tab, message);
            return;
        }
        // Passwords are neither saved nor filled on plain http (#415).
        if (type == "submit" && origin.starts_with("http") && SecureOrigin(origin)) {
            const auto password = text("password");
            const auto username = text("username");
            const bool never = fShared->Read([&](const Profile& profile) { return profile.passwordNever.contains(origin); });
            if (!password.empty() && password.size() < 4096 && username.size() < 1024 && !never) {
                std::thread([window = BMessenger(this), id = tab->id, origin, username, password] {
                    bool known = false, same = false;
                    for (const auto& account : PasswordStore::Accounts(origin)) {
                        if (account.username != username) continue;
                        known = true;
                        // Sealed and locked (#420): not asked about again.
                        same = account.locked || account.password == password;
                    }
                    // A password saved for another site, typed on one whose
                    // name looks like that site's (#423): the user was
                    // probably fooled, and should change it there.
                    std::string reusedFor;
                    if (!known) {
                        const std::string here = RegistrableDomain(origin);
                        std::vector<std::string> sites;
                        auto accounts = PasswordStore::Accounts();
                        bool anyLocked = false;
                        for (auto& account : accounts) {
                            anyLocked |= account.locked;
                            if (!account.locked && account.password == password) {
                                const std::string site = RegistrableDomain(account.origin);
                                if (!site.empty() && site != here) sites.push_back(site);
                            }
                        }
                        // A locked vault (#420): the accounts' reuse hints
                        // say which may have this password (#423).
                        if (anyLocked) {
                            for (const auto& candidate : PasswordStore::ReuseCandidates(password))
                                if (const std::string site = RegistrableDomain(candidate); !site.empty() && site != here) sites.push_back(site);
                        } else
                            PasswordStore::NoteReuseHints(accounts);
                        for (auto& account : accounts) std::fill(account.password.begin(), account.password.end(), '\0');
                        if (!sites.empty()) reusedFor = LookAlikeOf(linkprivacy::HostOf(origin), sites);
                    }
                    BMessage checked(kPasswordChecked);
                    if (!reusedFor.empty()) checked.AddString("reusedFor", reusedFor.c_str());
                    checked.AddInt64("tab", id);
                    checked.AddString("origin", origin.c_str());
                    checked.AddString("username", username.c_str());
                    checked.AddString("password", password.c_str());
                    checked.AddBool("update", known);
                    checked.AddBool("same", same);
                    window.SendMessage(&checked);
                }).detach();
            }
        }
    }
    if (token) BWebKitView::ReplyToScriptMessage(token, reply.c_str());
}

void BrowserWindow::MoveTabTo(int64 id, size_t index, std::optional<int64> group)
{
    auto moving = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& candidate) { return candidate.id == id; });
    if (moving == fTabs.end()) return;
    // Pins are in the profile's order (#1030); dragging changes it later.
    if (!moving->pinID.empty() && PinsOn()) return;
    NoteTabChange("Move tab");
    Tab moved = std::move(*moving);
    fTabs.erase(moving);
    // Pinned tabs stay before the others.
    size_t pinned = 0;
    while (pinned < fTabs.size() && fTabs[pinned].pinned) ++pinned;
    index = moved.pinned ? std::min(index, pinned) : std::clamp(index, pinned, fTabs.size());
    // Dragged into or out of a group along the strip.
    if (group && !moved.pinned && (!*group || FindTabGroup(*group))) moved.group = *group;
    fTabs.insert(fTabs.begin() + index, std::move(moved));
    if (!group) GroupMovedTab(id);
    SyncBrowserWindow({ id });
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::SetTabPinned(int64 id, bool pinned)
{
    auto* tab = FindTabByID(id);
    if (!tab || tab->pinned == pinned) return;
    // Beside the profile's pins it would look like one that stays.
    if (pinned && PinsOn() && tab->offTheRecord) {
        fStatus->SetText("A tab off the record cannot be pinned.");
        return;
    }
    TabChange change(*this, pinned ? "Pin tab" : "Unpin tab");
    if (PinsOn() && !tab->offTheRecord) { PinTab(id, pinned); return; }
    tab->pinned = pinned;
    tab->pinTarget = pinned && !tab->offTheRecord ? WebActionURL(tab->url) : "";
    // Its own name goes with the pin (#632).
    tab->pinTitle.clear();
    tab->pinID.clear();
    // A pinned tab is in no group; unpinned, it is in the window's space (#629).
    if (pinned) tab->group = 0;
    else tab->space = ActiveSpace().id;
#if SUMMIT_MODERN_WEBKIT
    // Extensions see it as Tab.pinned.
    fWebKitContext->SetBrowserTabPinned(tab->view, pinned);
#endif
    size_t count = 0;
    for (const auto& candidate : fTabs) if (candidate.pinned && candidate.id != id) ++count;
    // A newly pinned tab goes after the pinned ones; an unpinned one first
    // among the others.
    MoveTabTo(id, count);
    // Pinned, it stays awake.
    UpdateTabFreezing();
}

void BrowserWindow::ToggleTabMute(int64 id)
{
    auto* tab = FindTabByID(id);
    if (!tab) return;
    tab->audioMuted = !tab->audioMuted;
    tab->mutedByAll.reset();
    tab->view->SetAudioMuted(tab->audioMuted);
    RefreshChrome();
}

void BrowserWindow::ToggleSiteMute(int64 id)
{
    auto* tab = FindTabByID(id);
    if (!tab) return;
    const std::string site = MuteSiteName(tab->url);
    if (site.empty() || Unrecorded(*tab)) {
        fStatus->SetText(site.empty() ? "Only a website can be muted." : "Private tabs remember no muted sites; mute the tab instead.");
        return;
    }
    const std::string url = tab->url;
    bool muted = false;
    fShared->Change([&](Profile& profile) -> uint32 {
        muted = !SiteMuted(profile.mutedSites, url);
        return SetSiteMuted(profile.mutedSites, url, muted) ? SharedProfile::kSettingsChanged : 0;
    });
    fStatus->SetText((muted ? "Muted " + site + " in all tabs, now and later." : "Unmuted " + site + ".").c_str());
}

// A muted site's tabs are silent from the page's address on; unmuting the
// tab itself holds until it goes to another site.
void BrowserWindow::ApplySiteMute(Tab& tab, bool changed)
{
    if (!changed && tab.siteMuteView == tab.view && tab.siteMuteURL == tab.url) return;
    const bool before = tab.siteMuted && tab.siteMuteView == tab.view;
    tab.siteMuteView = tab.view;
    tab.siteMuteURL = tab.url;
    tab.siteMuted = fShared->Read([&](const Profile& profile) { return SiteMuted(profile.mutedSites, tab.url); });
    if (tab.siteMuted == before || !tab.view) return;
    tab.audioMuted = tab.siteMuted;
    tab.view->SetAudioMuted(tab.audioMuted);
}

void BrowserWindow::TabDraggedOut(int64 id, BPoint where)
{
    auto* tab = FindTabByID(id);
    if (!tab || fClosingWindow || fFullScreenTab == id) return;
    // An off-the-record visit's tab stays in its window, unbookmarked (#345).
    if (tab->offTheRecord && !Frame().Contains(where)) return;
    // Dropped on the bookmarks bar: the page becomes a bookmark there.
    if (fBookmarksBar && !fBookmarksRow->IsHidden(fBookmarksRow) && fBookmarksBar->Bounds().Contains(fBookmarksBar->ConvertFromScreen(where))) {
        if (IsBookmarkableURL(tab->url) && !tab->offTheRecord) {
            BMessage drop(kDropBookmark);
            drop.AddString("url", tab->url.c_str());
            drop.AddString("title", tab->title.c_str());
            drop.AddInt64("folder", kBookmarksBarFolder);
            PostMessage(&drop);
        }
        return;
    }
    // Dropped on the page: tiled there (#336).
    if (TabDroppedOnPage(id, where)) return;
    // Dropped back on this window: nothing to do (along the strip it was
    // already moved).
    if (Frame().Contains(where)) return;
    BMessage transfer(kTransferTab);
    transfer.AddMessenger("window", BMessenger(this));
    transfer.AddInt64("id", id);
    transfer.AddPoint("where", where);
    transfer.AddBool("private", fPrivate);
    transfer.AddBool("tor", fTor);
    transfer.AddBool("last", fTabs.size() == 1);
    be_app->PostMessage(&transfer);
}

// The application looper serialises changes to a shared strip. It holds the
// ordinary windows only after non-blocking locks on all of them succeed.
// Never send a synchronous request to another looper during a handover.
namespace {
class SharedPicture final : public BView {
public:
    SharedPicture(BRect frame, std::shared_ptr<const BBitmap> picture)
        : BView(frame, "shared-page", B_FOLLOW_ALL, B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE), fPicture(std::move(picture)) { }
    void Draw(BRect) override
    {
        if (fPicture) DrawBitmap(fPicture.get(), fPicture->Bounds(), Bounds());
        else DrawString("Click to show this page", BPoint(24, 40));
    }
    void MouseDown(BPoint) override
    {
        if (Window()) Window()->PostMessage(kSelectTab);
    }
private:
    std::shared_ptr<const BBitmap> fPicture;
};
}

void BrowserWindow::PublishSharedTabs()
{
    if (!fShareReady || fSharing || fSharePending || fClosingWindow
        || (!fShareJoined && !fTabPrefs.shareAcrossWindows)) return;
    BMessage change(kShareTabs);
    change.AddUInt64("source", fKey);
    fSharePending = be_app->PostMessage(&change) == B_OK;
}

void BrowserWindow::RemoveSharedPicture(Tab& tab)
{
    if (auto* picture = std::exchange(tab.sharedPicture, nullptr)) {
        picture->RemoveSelf();
        delete picture;
    }
}

// Only a mirror or the untouched home page of a new window.
void BrowserWindow::EraseSharedTab(size_t i)
{
    auto& tab = fTabs[i];
    RemoveSharedPicture(tab);
    if (tab.id == fSelected) fSelected = 0;
    tab.view->RemoveSelf();
    delete tab.view;
    fTabs.erase(fTabs.begin() + i);
}

void BrowserWindow::ShareTabs(SharedTabs& strip, const std::vector<BrowserWindow*>& windows, uint64 source, uint64 closing)
{
    static int64 next = 1; // The application looper alone allocates these.
    const auto at = [&](uint64 key) -> BrowserWindow* {
        for (auto* window : windows)
            if (window->fKey == key) return window;
        return nullptr;
    };
    auto* editor = at(source);
    if (editor) editor->fSharePending = false;
    if (editor && !editor->fTabPrefs.shareAcrossWindows) {
        for (auto* window : windows) {
            if (!window->fShareJoined) continue;
            window->fShareJoined = window->fSaveShared = false;
            for (size_t i = window->fTabs.size(); i--;) {
                auto& tab = window->fTabs[i];
                if (tab.mirror) window->EraseSharedTab(i);
                else tab.sharedID = 0;
            }
            window->fSharedClosed.clear();
            window->fTakeShared = window->fCloseShared = 0;
            if (window->fTabs.empty()) window->CreateTab(window->HomeAddress());
            else if (!window->fSelected) window->SelectTab(window->fTabs.front().id);
            window->RefreshChrome();
            window->SaveSession();
        }
        strip = {};
        return;
    }
    if (!closing && (!editor || !editor->fShareReady || editor->fClosingWindow)) return;
    const auto find = [](BrowserWindow* window, int64 key) -> Tab* {
        if (window && key)
            for (auto& tab : window->fTabs)
                if (tab.sharedID == key) return &tab;
        return nullptr;
    };
    auto rowOf = [](Tab& tab) {
        if (!tab.sharedID) tab.sharedID = next++;
        return TabStrip::Tab { tab.sharedID, tab.pinned, tab.group, tab.pinFolder };
    };
    if (editor) {
        // A peer can receive the profile's pin change before it has seen
        // the shared strip. Only the owner supplies a row's pin state.
        for (auto& tab : editor->fTabs) {
            if (!tab.mirror) continue;
            auto* owner = at(strip.Owner(tab.sharedID));
            if (auto* live = find(owner, tab.sharedID)) {
                tab.pinned = live->pinned;
                tab.pinID = live->pinID;
                tab.pinTarget = live->pinTarget;
                tab.pinTitle = live->pinTitle;
            }
        }
        std::stable_partition(editor->fTabs.begin(), editor->fTabs.end(), [](const auto& tab) { return tab.pinned; });
        TabStrip local;
        int64 selected = 0;
        if (!editor->fShareJoined) {
            if (editor->fSharePlaceholder && editor->fTabs.size() == 1 && !strip.Strip().tabs.empty()
                && editor->fTabs.front().url == editor->HomeAddress() && !editor->fTabs.front().pinned) {
                editor->EraseSharedTab(0);
                for (auto* peer : windows) {
                    if (!strip.Contains(peer->fKey)) continue;
                    selected = strip.Selected(peer->fKey);
                    editor->fSpace = peer->fSpace;
                    break;
                }
                editor->fTakeShared = selected;
            }
            editor->fSharePlaceholder = false;
        }
        for (auto& tab : editor->fTabs) {
            local.tabs.push_back(rowOf(tab));
            if (tab.id == editor->fSelected) selected = tab.sharedID;
        }
        if (!editor->fShareJoined) {
            if (!strip.Join(editor->fKey, BrowsingKind::Ordinary, local, selected)) return;
            editor->fShareJoined = true;
        } else {
            for (auto id : editor->fSharedClosed) strip.Close(editor->fKey, id);
            editor->fSharedClosed.clear();
            strip.Publish(editor->fKey, strip.Revision(), std::move(local));
            if (selected) strip.Select(editor->fKey, selected);
        }
    }
    for (auto* window : windows)
        if (window->fShareJoined) window->fSharing = true;
    for (auto* window : windows) {
        if (!window->fShareJoined) continue;
        for (size_t i = window->fTabs.size(); i--;)
            if (window->fTabs[i].mirror && !strip.Owner(window->fTabs[i].sharedID)) window->EraseSharedTab(i);
        size_t index = 0;
        for (auto& row : strip.Strip().tabs) {
            auto* owner = at(strip.Owner(row.id));
            auto* live = find(owner, row.id);
            if (!live) continue;
            auto* tab = find(window, row.id);
            if (!tab) {
                auto* view = new BWebKitView(window->PageCardFrame(), "shared-tab", BMessenger(window),
                    B_FOLLOW_ALL, window->fWebKitContext);
                if (view->InitCheck() != B_OK) { delete view; continue; }
                window->fCards->AddView(view);
                Tab picture {};
                picture.id = window->fNextID++;
                picture.sharedID = row.id;
                picture.mirror = true;
                picture.view = view;
                picture.messenger = BMessenger(view);
                window->fTabs.push_back(std::move(picture));
                tab = &window->fTabs.back();
            }
            if (tab->mirror) {
                tab->url = live->offTheRecord ? std::string() : live->url;
                tab->title = live->offTheRecord ? std::string() : live->title;
                tab->answeredURL = live->answeredURL;
                tab->answeredTitle = live->answeredTitle;
                tab->space = live->space;
                tab->pinned = live->pinned;
                tab->pinID = live->pinID;
                tab->pinTitle = live->pinTitle;
                tab->pinTarget = live->pinTarget;
                tab->sessionState = live->offTheRecord ? std::string() : live->sessionState;
            }
            auto here = tab - window->fTabs.data();
            if (size_t(here) > index)
                std::rotate(window->fTabs.begin() + index, window->fTabs.begin() + here, window->fTabs.begin() + here + 1);
            ++index;
        }
    }
    const auto take = [&](SharedTabs::Transfer move) {
        auto* from = at(move.from);
        auto* to = at(move.to);
        auto* live = find(from, move.tab);
        auto* picture = find(to, move.tab);
        if (!live || !picture || live->mirror || !picture->mirror || live->closeRequested || live->offTheRecord) return false;
        if (!strip.Adopt(move)) return false;
        if (from->fSwipeOwner == live->id) from->FinishSwipe(false);
        if (from->fFullScreenTab == live->id) from->ExitPageFullScreen();
        if (from->fPictureInPictureTab == live->id) from->EndPictureInPicture();
        from->DropTabAuthentications(live->id);
        from->CloseDeveloperTools(*live, true);
        from->RemoveUnloadedPage(*live);
        from->RemoveCrashView(*live);
        from->RemoveLoadErrorView(*live, false);
        to->RemoveSharedPicture(*picture);
        const BMessenger before(live->view);
        live->view->RemoveSelf();
        picture->view->RemoveSelf();
        std::swap(*live, *picture);
        std::swap(live->id, picture->id); // local IDs name strip positions
        const auto attach = [](BrowserWindow* window, Tab& tab) {
            window->fCards->AddView(tab.view);
            tab.messenger = BMessenger(tab.view);
            tab.view->SetNotificationTarget(BMessenger(window));
            tab.card = tab.view;
        };
        attach(from, *live);
        attach(to, *picture);
        BMessage moved(kPageMoved);
        moved.AddMessenger("view", before);
        moved.AddMessenger("to", picture->messenger);
        be_app->PostMessage(&moved);
        return true;
    };
    if (closing) {
        auto* leaving = at(closing);
        for (auto move : strip.BeforeClose(closing)) take(move);
        if (leaving && strip.Leave(closing)) {
            leaving->fShareRetired = true;
            leaving->fShareReady = leaving->fShareJoined = leaving->fSharing = false;
            leaving->fShared->RemoveWindowSession(closing);
        }
    } else if (editor && editor->fTakeShared) {
        const int64 key = std::exchange(editor->fTakeShared, 0);
        const auto owner = strip.Owner(key);
        if (owner == int64(editor->fKey) || take({ key, owner, int64(editor->fKey) })) {
            if (auto* live = find(editor, key)) {
                strip.Select(editor->fKey, key);
                BMessage select(editor->fCloseShared == key ? kCloseTab : editor->fPinShared ? kPinTab : kSelectTab);
                if (editor->fPinShared) select.AddBool("pinned", *editor->fPinShared);
                select.AddInt64("id", live->id);
                editor->PostMessage(&select);
            }
        }
        editor->fPinShared.reset();
        editor->fCloseShared = 0;
    }
    bool saved = false;
    for (auto* window : windows) {
        if (!window->fShareJoined) continue;
        window->fSaveShared = !std::exchange(saved, true);
        if (!window->fSaveShared) window->fShared->RemoveWindowSession(window->fKey);
        if (!window->fSelected) {
            if (auto* tab = find(window, strip.Selected(window->fKey))) window->fSelected = tab->id;
        }
        if (auto* tab = window->FindTabByID(window->fSelected)) {
            if (tab->mirror) {
                auto* owner = at(strip.Owner(tab->sharedID));
                if (auto* live = find(owner, tab->sharedID)) {
                    window->RemoveSharedPicture(*tab);
                    tab->sharedPicture = new SharedPicture(window->PageCardFrame(), owner->TabPicture(*live));
                    window->fCards->AddView(tab->sharedPicture);
                }
            }
            window->ApplyTiling();
        }
        window->ListUnusedPins();
        window->RefreshChrome();
        window->SaveSession();
        window->fSharing = false;
    }
}

void BrowserWindow::DetachTab(int64 id, const BMessenger& target, int32 index, uint64 command, const std::string& space)
{
    if (id == fPreview.source) FinishLinkPreview(fPreview.page, false);
    auto found = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == id; });
    if (found == fTabs.end() || fClosingWindow || found->closeQueued || found->closeRequested || found->closeApproved) {
        if (command) RespondToCommand(command, B_BUSY, { }, "The tab is closing.");
        return;
    }
    // An off-the-record visit's session is this window's tab's (#345).
    if (found->offTheRecord) {
        if (command) RespondToCommand(command, B_NOT_ALLOWED, { }, "The tab is off the record.");
        return;
    }
    if (fFullScreenTab == id) ExitPageFullScreen();
    if (fPictureInPictureTab == id) EndPictureInPicture();
    DropTabAuthentications(id);
    CancelTranslation(*found, false);
    found->translation.probed = 0;
    CloseDeveloperTools(*found, true);
    RemoveCrashView(*found);
    RemoveUnloadedPage(*found);
    RemoveLoadErrorView(*found, false);
    const bool wasSelected = found->id == fSelected;
    int64 next = 0;
    // A tile dragged out of the window leaves its tiling (#336); a tile
    // beside it takes the focus.
    const int64 nextTile = UntileTab(id, false);
    UpdateFollowerScript(*found);
    if (wasSelected && nextTile) next = nextTile;
    else if (wasSelected) {
        const auto index = found - fTabs.begin();
        if (index + 1 < static_cast<long>(fTabs.size())) next = fTabs[index + 1].id;
        else if (index > 0) next = fTabs[index - 1].id;
        // Not one that goes with it (tabGroups.move), if there is another.
        if (fMovingTabGroup) {
            const auto stays = [&](const Tab& tab) { return !fMovingTabGroup->tabs.contains(tab.id); };
            if (const auto after = std::find_if(found, fTabs.end(), stays); after != fTabs.end()) next = after->id;
            else if (const auto before = std::find_if(std::make_reverse_iterator(found), fTabs.rend(), stays); before != fTabs.rend()) next = before->id;
        }
    }
    // The page view moves with its state; its notifications follow it.
    auto* moved = new Tab(std::move(*found));
    fTabs.erase(found);
    BMessage adopt(kAdoptTab);
    adopt.AddMessenger("view", BMessenger(moved->view));
    moved->view->RemoveSelf();
    moved->messenger = BMessenger();
    adopt.AddPointer("tab", moved);
    adopt.AddInt32("index", index);
    if (!space.empty()) adopt.AddString("space", space.c_str());
    if (fMovingTabGroup && fMovingTabGroup->tabs.contains(id)) AddGroupsTo(adopt, fMovingTabGroup->groups, fMovingTabGroup->tabs[id]);
    else if (fMergingAway && moved->group) AddGroupsTo(adopt, fTabGroups, moved->group);
    if (const auto* folder = fMergingAway && moved->pinned ? FindPinFolder(moved->pinFolder) : nullptr) {
        adopt.AddInt64("folder", folder->id);
        adopt.AddString("folder_title", folder->title.c_str());
        adopt.AddString("folder_icon", folder->icon.c_str());
        adopt.AddString("folder_color", folder->color.c_str());
    }
    // The rest of a group an extension moves comes as quietly as its last tab,
    // which has the command.
    if (fMergingAway || fMovingTabGroup) adopt.AddBool("quiet", true);
    adopt.AddMessenger("from", BMessenger(this));
    if (command) adopt.AddUInt64("command", command);
    if (target.SendMessage(&adopt) != B_OK) {
        // The other window went away: keep the tab here.
        fCards->AddView(moved->view);
        moved->messenger = BMessenger(moved->view);
        fTabs.push_back(std::move(*moved));
        delete moved;
        RefreshChrome();
        if (command) RespondToCommand(command, B_BAD_VALUE, { }, "The window is gone.");
        return;
    }
    ++fTabsLeaving;
    BMessage late(kTabTaken);
    late.AddBool("late", true);
    BMessageRunner::StartSending(BMessenger(this), &late, 3000000, 1);
    if (fTabs.empty()) {
        // Enter the normal close handshake even with no documents left.
        // Setting fClosingWindow before that handshake makes BeginWindowClose
        // return early, leaving a hidden window that prevents quitting.
        // It starts when the other window has the tabs (TabTaken).
        Hide();
        return;
    }
    // The others follow at once (MoveAllTabs).
    if (fMergingAway) return;
    if (wasSelected && next) SelectAfterRemoval(next);
    SyncBrowserWindow();
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::AdoptTab(BMessage& message)
{
    Tab* adopted = nullptr;
    if (message.FindPointer("tab", reinterpret_cast<void**>(&adopted)) != B_OK || !adopted) return;
    std::unique_ptr<Tab> tab(adopted);
    // However this ends, the window it came from hears of it.
    struct Answer {
        BMessenger from;
        ~Answer()
        {
            BMessage taken(kTabTaken);
            from.SendMessage(&taken, static_cast<BHandler*>(nullptr), 0);
        }
    } answer;
    message.FindMessenger("from", &answer.from);
    const uint64 command = message.GetUInt64("command", 0);
    if (fClosingWindow) {
        // Too late for this window: the page closes with it.
        delete tab->view;
        if (command) RespondToCommand(command, B_BUSY, { }, "The window is closing.");
        return;
    }
    tab->id = fNextID++;
    tab->highlighted = false;
    // A tab of a group moved here with its group (tabGroups.move) stays in
    // it; any other leaves its group behind.
    tab->selectionOrder = 0;
    tab->group = TakeGroupsFrom(message);
    tab->pinFolder = message.GetInt64("folder", 0);
    if (tab->pinFolder && !FindPinFolder(tab->pinFolder))
        fPinFolders.push_back({tab->pinFolder, message.GetString("folder_title", ""), message.GetString("folder_icon", ""),
            message.GetString("folder_color", "")});
    fCards->AddView(tab->view);
    tab->messenger = BMessenger(tab->view);
    // What the page asks comes along (#1236).
    if (BMessenger before; message.FindMessenger("view", &before) == B_OK) {
        BMessage moved(kPageMoved);
        moved.AddMessenger("view", before);
        moved.AddMessenger("to", tab->messenger);
        be_app->PostMessage(&moved);
    }
    tab->view->SetNotificationTarget(BMessenger(this));
    // From a pop-up or a small window, whose pages may be smaller.
    tab->view->SetExplicitMinSize(fPopup ? BSize(160, 100) : BSize(320, 200));
    tab->devTools = BMessenger();
    // From another window: into this one's space (#629).
    tab->space = ActiveSpace().id;
    // Or the one chosen for it (#1371).
    if (const std::string space = message.GetString("space", ""); !space.empty() && SpacesOn()) tab->space = ResolveSpace(fSpaceList, space).id;
    if (tab->pinned && !tab->offTheRecord && PinsOn()) {
        // The same pin's tab here (#1030), if it has none.
        const bool taken = std::any_of(fTabs.begin(), fTabs.end(), [&](const Tab& other) { return other.pinID == tab->pinID; });
        if (tab->pinID.empty() || taken || !fPins.contains(tab->pinID)) LeavePin(*tab);
    }
    size_t pinned = 0;
    while (pinned < fTabs.size() && fTabs[pinned].pinned) ++pinned;
    const int64 id = tab->id;
    // An extension's move puts it where asked, pinned tabs staying first.
    const int32 index = message.GetInt32("index", -1);
    size_t position = tab->pinned ? pinned : fTabs.size();
    if (index >= 0) position = tab->pinned ? std::min<size_t>(index, pinned) : std::clamp<size_t>(index, pinned, fTabs.size());
    if (tab->group) {
        // Its group's tabs come one after another; the first not into the
        // middle of another group.
        const int64 root = groups::Path(CoreGroups(), tab->group).front();
        size_t after = 0;
        for (size_t i = 0; i < fTabs.size(); ++i) if (InGroup(fTabs[i], root)) after = i + 1;
        if (after) position = after;
        else while (position > pinned && position < fTabs.size() && CommonGroup(fTabs[position - 1].group, fTabs[position].group)) ++position;
    }
    fTabs.insert(fTabs.begin() + position, std::move(*tab));
    if (command) {
        // The extension moved it: this window is not brought forward.
        if (IsHidden()) Show();
        SyncBrowserWindow();
        RefreshChrome();
        SaveSession();
        RespondToCommand(command, B_OK);
        return;
    }
    // Merge All Windows (#733): the tab shown here stays.
    if (message.GetBool("quiet", false)) {
        SyncBrowserWindow();
        RefreshChrome();
        SaveSession();
        return;
    }
    SelectTab(id);
    if (IsHidden()) Show();
    Activate();
    SaveSession();
}

void BrowserWindow::TabTaken(bool late)
{
    if (!fTabsLeaving) return;
    fTabsLeaving = late ? 0 : fTabsLeaving - 1;
    if (fTabsLeaving) return;
    if (!fTabs.empty()) SyncBrowserWindow(std::exchange(fMovedWhileLeaving, { }));
    else if (!fClosingWindow) BeginWindowClose();
}

void BrowserWindow::ShowCrashView(Tab& tab)
{
    if (tab.crashView) return;
    tab.crashView = new CrashView(tab.id, CrashTitle(tab.exitReason), DisplayURL(tab.url), tab.exitReason, tab.crashReport.path);
    fCards->AddView(tab.crashView);
    if (TabOnScreen(tab.id)) ShowCard(tab.crashView);
    // The keys that went to the page go to what is shown now.
    if (tab.id == fSelected && (!CurrentFocus() || CurrentFocus() == tab.view)) FocusShown(tab);
}

void BrowserWindow::RemoveCrashView(Tab& tab)
{
    if (!tab.crashView) return;
    bool focused = false;
    for (auto* focus = CurrentFocus(); focus && !focused; focus = focus->Parent()) focused = focus == tab.crashView;
    if (TabOnScreen(tab.id)) ShowCard(tab.view);
    if (focused && tab.id == fSelected) FocusShown(tab);
    tab.crashView->RemoveSelf();
    delete std::exchange(tab.crashView, nullptr);
}

void BrowserWindow::ReloadCrashedTab(Tab& tab, LoadStart start)
{
    RemoveCrashView(tab);
    // Reloading passes over the report's question (the report stays saved).
    tab.crashReport = {};
    tab.exitReason.clear();
    tab.exitedInBackground = false;
    tab.unresponsive = tab.waitedForPage = false;
    if (!PrepareTabNavigation(tab)) return;
    ReloadPage(tab, start);
    RefreshNoticeBar();
}

void BrowserWindow::ReloadPage(Tab& tab, LoadStart start, bool fromOrigin)
{
    if (start == LoadStart::Person && SendUnsentForm(tab)) return;
    LoadStarts(tab, start);
    // A tab without a page has nothing the engine could reload, and while an
    // address the user entered is under way they mean that one (#812, #821).
    if (const auto address = AddressToLoad(tab.askedURL, !tab.hasPage, tab.url); !address.empty()) LoadIn(tab, address);
    else if (fromOrigin) tab.view->ReloadFromOrigin();
    else tab.view->Reload();
}

void BrowserWindow::CrashReportReady(const BMessage& message)
{
    const int32 team = message.GetInt32("team", -1);
    Tab::CrashReport report;
    report.path = message.GetString("path", "");
    report.title = message.GetString("title", "");
    report.heading = message.GetString("heading", "");
    for (int32 i = 0; const char* frame = message.GetString("frame", i, nullptr); ++i) report.frames.push_back(frame);
    if (team < 0 || report.path.empty()) return;
    for (auto& tab : fTabs) {
        if (tab.processID != team) continue;
        tab.crashReport = report;
        // The report came after the crash page: the page asks now.
        if (tab.crashView) {
            RemoveCrashView(tab);
            ShowCrashView(tab);
        }
    }
}

void BrowserWindow::AnswerCrashReport(const BMessage& message)
{
    const std::string path = message.GetString("path", "");
    if (path.empty()) return;
    if (message.GetBool("send", false)) {
        // The issue is filed from the tab whose page crashed: its site, as
        // an origin only (the issue is public).
        const Tab* from = FindTabByID(message.GetInt64("id", 0));
        for (const auto& tab : fTabs)
            if (!from && tab.crashReport.path == path) from = &tab;
        if (from) {
            const auto& report = from->crashReport;
            BMessage open(kOpenLinkInNewTab);
            // None from a private or Tor window (#429): the address of the
            // new-issue form already reaches GitHub.
            const std::string origin = Unrecorded(*from) || fTor ? std::string() : OriginOf(from->url);
            open.AddString("url", CrashIssueURL(report.title, report.heading, report.frames, origin, path).c_str());
            PostMessage(&open);
        }
    }
    // Every window's tabs of that process stop asking.
    BMessage answered(kCrashReportAnswered);
    answered.AddString("path", path.c_str());
    be_app_messenger.SendMessage(&answered);
}

void BrowserWindow::CrashReportAnswered(const std::string& path)
{
    for (auto& tab : fTabs) {
        if (path.empty() || tab.crashReport.path != path) continue;
        tab.crashReport = {};
        if (tab.crashView) {
            RemoveCrashView(tab);
            ShowCrashView(tab);
        }
    }
}

void BrowserWindow::ProcessExitReason(Tab& tab, const std::string& reason)
{
    tab.unresponsive = false;
    if (tab.endedForSite) return;
    tab.exitReason = reason;
    // A tab in the background reloads when it is selected again; the one in
    // front says what happened.
    if (!TabOnScreen(tab.id)) tab.exitedInBackground = true;
    else ShowCrashView(tab);
    RefreshNoticeBar();
}

void BrowserWindow::ResponsivenessChanged(const BMessage& message)
{
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK) return;
    auto* tab = FindTab(view);
    if (!tab) return;
    tab->unresponsive = !message.GetBool("responsive", true);
    if (!tab->unresponsive) tab->waitedForPage = false;
    RefreshNoticeBar();
}

void BrowserWindow::RefreshNoticeBar()
{
#if SUMMIT_MODERN_WEBKIT
    // The translate button follows the same state as the notice.
    if (fAddress) RefreshTranslateButton();
#endif
    if (!fNoticeBar) return;
    auto* tab = ActiveTab();
#if SUMMIT_MODERN_WEBKIT
    // After closing several tabs at once (#633): Undo, for 20 seconds.
    if ((!fUndoTabs.empty() || fUndoIsChange) && !fUndoText.empty()) {
        auto* undo = new BMessage(kTabHygiene);
        undo->AddString("action", "undo");
        auto* dismiss = new BMessage(kTabHygiene);
        dismiss->AddString("action", "undo-expired");
        dismiss->AddUInt64("generation", fUndoGeneration);
        fNoticeBar->SetNotice(fUndoText, {{"Undo", undo}, {"OK", dismiss}});
        return;
    }
#endif
    auto with = [](uint32 what, int64 id) {
        auto* message = new BMessage(what);
        message->AddInt64("tab", id);
        return message;
    };
    auto showSoftwareRenderingNotice = [&] {
        fNoticeBar->SetNotice("Summit is rendering pages in software because graphics acceleration is unavailable.",
            {{"OK", new BMessage(kDismissSoftwareRenderingNotice)}});
    };
    if (!tab) {
        fNoticeBar->Clear();
        return;
    }
    if (!fWebApp.empty() && !tab->unresponsive) {
        // A web app's page that left the app (#75).
        const bool web = tab->url.rfind("https://", 0) == 0 || tab->url.rfind("http://", 0) == 0;
        if (web && !InWebAppScope(fWebAppScope, tab->url))
            fNoticeBar->SetNotice(HostOf(tab->url) + " is not part of " + fWebAppName + ".",
                {{"Open in Summit", new BMessage(kOpenInBrowser)}});
        else if (TranslationNotice(*tab)) return;
        else if (!fBlockingNotice.empty()) fNoticeBar->SetNotice(fBlockingNotice, {});
        else if (fSoftwareRenderingNoticePending)
            showSoftwareRenderingNotice();
        else fNoticeBar->Clear();
        return;
    }
    if (tab->unresponsive && !tab->waitedForPage && !tab->processExited) {
        fNoticeBar->SetNotice("This page isn't responding. You can wait, or stop it (its process ends).",
            {{"Wait", with(kWaitForPage, tab->id)}, {"Stop page", with(kStopPage, tab->id)}});
        return;
    }
#if SUMMIT_MODERN_WEBKIT
    // A background tab that keeps using a lot of CPU (#640).
    if (BusyNotice()) return;
#endif
    if (!tab->debuggers.empty()) {
        // chrome.debugger (#444): shown while attached; only Stop ends it.
        std::string names;
        for (const auto& [extension, name] : tab->debuggers)
            names += (names.empty() ? "" : ", ") + ExtensionDisplayText(name);
        fNoticeBar->SetNotice(names + (tab->debuggers.size() == 1 ? " is" : " are") + " debugging this tab and can read and change everything on it.",
            {{"Stop", with(kStopExtensionDebugger, tab->id)}});
        return;
    }
    if (tab->pendingPassword) {
        const auto& pending = *tab->pendingPassword;
        // The user name is the page's text (#440).
        const std::string who = pending.username.empty() ? std::string() : " for " + DisplayText(pending.username, 60);
        const std::string text = (pending.update ? "Update the saved password" + who + " on " : "Save the password" + who + " on ")
            + HostOf(pending.origin) + "? Summit keeps it in the " SUMMIT_KEY_STORE ".";
        auto answer = [&](int32 which) {
            auto* message = with(kPasswordBarAnswer, tab->id);
            message->AddInt32("which", which);
            return message;
        };
        fNoticeBar->SetNotice(text, {{pending.update ? "Update" : "Save", answer(0)}, {"Never for this site", answer(1)}, {"Not now", answer(2)}});
        return;
    }
    // A sent address or card to save (#149).
    if (AutoFillNotice(*tab)) return;
    // #415: an https page's form to http, an http download it started.
    if (tab->insecureFormToken) {
        auto answer = [&](bool send) {
            auto* message = with(kInsecureFormAnswer, tab->id);
            message->AddBool("send", send);
            return message;
        };
        fNoticeBar->SetNotice("This form would be sent to " + DisplayText(tab->insecureFormHost, 80)
            + " without encryption (http): others on the network could read what you entered.",
            {{"Send anyway", answer(true)}, {"Don't send", answer(false)}});
        return;
    }
    if (!tab->insecureDownloadURL.empty()) {
        auto answer = [&](bool download) {
            auto* message = with(kInsecureDownloadAnswer, tab->id);
            message->AddBool("download", download);
            return message;
        };
        fNoticeBar->SetNotice("Summit stopped the insecure download of " + DisplayText(tab->insecureDownloadName, 80)
            + " from " + DisplayText(HostOf(tab->insecureDownloadURL), 80)
            + ": this secure page started it over http, where it can be read or changed on the way.",
            {{"Download anyway", answer(true)}, {"Close", answer(false)}});
        return;
    }
    if (!tab->lookAlike.empty()) {
        auto answer = [&](bool go) {
            auto* message = with(kLookAlikeAnswer, tab->id);
            message->AddBool("go", go);
            return message;
        };
        fNoticeBar->SetNotice("Check the address: " + DisplayText(RegistrableDomain(tab->url), 60) + " is not "
            + DisplayText(tab->lookAlike, 60) + ", a site you visit often. Sites like this one copy a real site to steal passwords.",
            {{"Go to " + DisplayText(tab->lookAlike, 40), answer(true)}, {"Dismiss", answer(false)}});
        return;
    }
    if (!tab->heldDownloads.empty()) {
        auto answer = [&](bool allow) {
            auto* message = with(kAutomaticDownloadsAnswer, tab->id);
            message->AddBool("allow", allow);
            return message;
        };
        const size_t count = tab->heldDownloads.size();
        fNoticeBar->SetNotice(DisplayText(HostOf(tab->url), 80) + " wants to download multiple files (" + std::to_string(count)
            + " more " + (count == 1 ? "file" : "files") + " waiting).", {{"Allow", answer(true)}, {"Block", answer(false)}});
        return;
    }
    if (tab->blockedPopups) {
        // Where the last one would go, and the site that asked.
        const std::string text = "Summit blocked " + std::string(tab->blockedPopups > 1
            ? std::to_string(tab->blockedPopups) + " pop-ups" : "a pop-up") + " from " + HostOf(tab->blockedPopupOrigin)
            + (tab->blockedPopup.empty() ? "." : " (to " + DisplayText(HostOf(tab->blockedPopup), 80) + ").");
        auto* dismiss = with(kOpenBlockedPopup, tab->id);
        dismiss->AddBool("dismiss", true);
        // One without a web address of its own has nothing to open now.
        if (tab->blockedPopup.empty()) fNoticeBar->SetNotice(text, {{"Always allow", with(kAllowSitePopups, tab->id)}, {"Close", dismiss}});
        else fNoticeBar->SetNotice(text, {{"Open pop-up", with(kOpenBlockedPopup, tab->id)},
            {"Always allow", with(kAllowSitePopups, tab->id)}, {"Close", dismiss}});
        return;
    }
    // Camera, microphone or screen in use, here or in another tab (#439).
    if (CaptureNotice(*tab)) return;
    // Protected video (#194): Summit has no DRM system a streaming service
    // accepts (Widevine, FairPlay, PlayReady), so say so instead of leaving
    // the site's "format not supported".
    if (!tab->drmKeySystem.empty() && tab->drmKeySystem != "-") {
        const auto& key = tab->drmKeySystem;
        const std::string system = key.rfind("com.widevine", 0) == 0 ? "Widevine"
            : key.rfind("com.apple.fps", 0) == 0 ? "FairPlay"
            : key.rfind("com.microsoft.playready", 0) == 0 || key.rfind("com.youtube.playready", 0) == 0 ? "PlayReady" : key;
        fNoticeBar->SetNotice(HostOf(tab->url) + " wants to play protected video (" + system
            + " DRM). Summit can't play DRM-protected video, so it won't play here.",
            {{"Close", with(kDismissDrmNotice, tab->id)}});
        return;
    }
    // An offline copy from the Reading List (#156).
    if (ReadingListNotice(*tab)) return;
    // A notice for the whole window (#93), when its tab has none.
    if (TranslationNotice(*tab)) return;
    // The VPN came up or went down (#333).
    if (VpnNotice()) return;
    // A tab another device sent (#725).
    if (SentTabNotice()) return;
    if (!fWindowNotice.empty()) {
        std::vector<std::pair<std::string, BMessage*>> buttons;
        for (const auto& [label, reply] : fWindowNoticeButtons) {
            auto* dismiss = new BMessage(kDismissWindowNotice);
            dismiss->AddMessage("reply", &reply);
            buttons.emplace_back(label, dismiss);
        }
        if (buttons.empty()) buttons.emplace_back("OK", new BMessage(kDismissWindowNotice));
        fNoticeBar->SetNotice(fWindowNotice, std::move(buttons));
        return;
    }
    // It goes by itself when the rules work.
    if (!fBlockingNotice.empty()) {
        fNoticeBar->SetNotice(fBlockingNotice, {});
        return;
    }
    if (fSoftwareRenderingNoticePending) {
        showSoftwareRenderingNotice();
        return;
    }
    fNoticeBar->Clear();
}

// What a tab captures, with buttons to pause and stop it (#439): the
// selected tab's, or else another tab's of this window, which Show selects.
bool BrowserWindow::CaptureNotice(const Tab& selected)
{
    auto captures = [](const Tab& tab) { return tab.capturingCamera || tab.capturingMicrophone || tab.capturingScreen; };
    const Tab* tab = captures(selected) ? &selected : nullptr;
    if (!tab)
        for (const auto& other : fTabs)
            if (captures(other)) { tab = &other; break; }
    if (!tab) return false;
    std::vector<std::string> what;
    auto add = [&](bool on, bool muted, const char* name) { if (on) what.push_back(std::string(name) + (muted ? " (paused)" : "")); };
    add(tab->capturingCamera, tab->cameraMuted, "camera");
    add(tab->capturingMicrophone, tab->microphoneMuted, "microphone");
    add(tab->capturingScreen, tab->screenMuted, "screen");
    std::string list;
    for (size_t i = 0; i < what.size(); ++i) list += (i ? (i + 1 == what.size() ? " and " : ", ") : "") + what[i];
    const bool here = tab == &selected;
    const std::string site = DisplayText(HostOf(tab->url), 80);
    const std::string text = here ? site + " is using your " + list + "."
        : !MayShow(*tab) ? "A page in a locked space is using your " + list + "."
        : "Another tab (" + DisplayText(tab->ShownTitle(), 40) + ", " + site + ") is using your " + list + ".";
    auto action = [&](const char* name) {
        auto* message = new BMessage(kCaptureControl);
        message->AddInt64("tab", tab->id);
        message->AddString("action", name);
        return message;
    };
    const bool paused = (!tab->capturingCamera || tab->cameraMuted) && (!tab->capturingMicrophone || tab->microphoneMuted)
        && (!tab->capturingScreen || tab->screenMuted);
    std::vector<std::pair<std::string, BMessage*>> buttons;
    if (!here && MayShow(*tab)) buttons.emplace_back("Show tab", action("show"));
    buttons.emplace_back(paused ? "Resume" : "Pause", action(paused ? "resume" : "pause"));
    buttons.emplace_back(tab->capturingScreen && !tab->capturingCamera && !tab->capturingMicrophone ? "Stop sharing" : "Stop", action("stop"));
    fNoticeBar->SetNotice(text, std::move(buttons));
    return true;
}

// This window's capturing tabs, to the application's Deskbar indicator
// (#439): sent when they change.
void BrowserWindow::ReportCaptureTabs()
{
    BMessage report(kCaptureTabsChanged);
    report.AddMessenger("window", BMessenger(this));
    std::string key;
    auto include = [&](const Tab& tab) {
        if (!tab.capturingCamera && !tab.capturingMicrophone && !tab.capturingScreen) return;
        const bool paused = (!tab.capturingCamera || tab.cameraMuted) && (!tab.capturingMicrophone || tab.microphoneMuted)
            && (!tab.capturingScreen || tab.screenMuted);
        const bool shown = MayShow(tab);
        const std::string title = shown ? DisplayText(tab.ShownTitle(), 60) : "A page in a locked space", site = shown ? DisplayText(HostOf(tab.url), 60) : "";
        BMessage entry;
        entry.AddInt64("id", tab.id);
        entry.AddString("title", title.c_str());
        entry.AddString("site", site.c_str());
        entry.AddBool("camera", tab.capturingCamera);
        entry.AddBool("microphone", tab.capturingMicrophone);
        entry.AddBool("screen", tab.capturingScreen);
        entry.AddBool("paused", paused);
        report.AddMessage("tab", &entry);
        key += std::to_string(tab.id) + '\x1f' + title + '\x1f' + site + '\x1f' + char('0' + tab.capturingCamera)
            + char('0' + tab.capturingMicrophone) + char('0' + tab.capturingScreen) + char('0' + paused) + '\x1e';
    };
    for (const auto& tab : fTabs) include(tab);
    if (fPreviewPage) include(*fPreviewPage);
    if (key == fCaptureReport) return;
    fCaptureReport = std::move(key);
    be_app->PostMessage(&report);
}

void BrowserWindow::CaptureControl(const BMessage& message)
{
    Tab* tab = FindTabByID(message.GetInt64("tab", 0));
    if (!tab || !tab->view) return;
    // From the Deskbar indicator's menu (#439): this window comes forward
    // too, from another workspace or minimized.
    if (message.GetBool("activate", false)) {
        if (IsMinimized()) Minimize(false);
        Activate(true);
    }
    const std::string action = message.GetString("action", "");
    uint32 kinds = 0;
    if (tab->capturingCamera) kinds |= BWebKitView::CAPTURE_CAMERA;
    if (tab->capturingMicrophone) kinds |= BWebKitView::CAPTURE_MICROPHONE;
    if (tab->capturingScreen) kinds |= BWebKitView::CAPTURE_SCREEN;
    // The address field's menu acts on one kind (#439).
    if (uint32 only = 0; message.FindUInt32("kinds", &only) == B_OK) kinds &= only;
    if (action == "show") SelectTab(tab->id);
    else if (action == "stop") tab->view->StopCapture(kinds);
    else if (action == "pause" || action == "resume") {
        const bool pause = action == "pause";
        tab->view->SetCaptureMuted(kinds, pause);
        // The bar says so now; the engine's state confirms it.
        if (kinds & BWebKitView::CAPTURE_CAMERA) tab->cameraMuted = pause;
        if (kinds & BWebKitView::CAPTURE_MICROPHONE) tab->microphoneMuted = pause;
        if (kinds & BWebKitView::CAPTURE_SCREEN) tab->screenMuted = pause;
        RefreshNoticeBar();
        if (tab->id == fSelected) RefreshChrome();
    } else if (action == "forget" && !Unrecorded(*tab)) {
        // Ask again next time: the site's remembered camera or microphone
        // answer is forgotten (a shared screen is asked for every time).
        const std::string& url = tab->url;
        const size_t scheme = url.find("://");
        const std::string origin = scheme == std::string::npos ? std::string()
            : url.substr(0, url.find_first_of("/?#", scheme + 3));
        for (const auto& [kind, name] : { std::pair { BWebKitView::CAPTURE_CAMERA, "camera" },
                 std::pair { BWebKitView::CAPTURE_MICROPHONE, "microphone" } }) {
            if (!(kinds & kind) || origin.empty()) continue;
            BMessage change(kSitePermissionChange);
            change.AddString("permission", name);
            change.AddString("origin", origin.c_str());
            change.AddInt32("state", -1);
            be_app->PostMessage(&change);
        }
    }
    std::fprintf(stderr, "Summit: capture %s (kinds %u)\n", action.c_str(), static_cast<unsigned>(kinds));
}

// An address field capture icon's menu (#439).
void BrowserWindow::CaptureIconMenu(const BMessage& message)
{
    Tab* tab = ActiveTab();
    const uint32 kind = message.GetUInt32("kind", 0);
    auto* button = static_cast<ToolButton*>(nullptr);
    if (BView* view = nullptr; message.FindPointer("source", reinterpret_cast<void**>(&view)) == B_OK)
        button = dynamic_cast<ToolButton*>(view);
    if (!tab || !button) return;
    const bool on = kind == BWebKitView::CAPTURE_CAMERA ? tab->capturingCamera
        : kind == BWebKitView::CAPTURE_MICROPHONE ? tab->capturingMicrophone : tab->capturingScreen;
    if (!on) return;
    const bool paused = kind == BWebKitView::CAPTURE_CAMERA ? tab->cameraMuted
        : kind == BWebKitView::CAPTURE_MICROPHONE ? tab->microphoneMuted : tab->screenMuted;
    const char* name = kind == BWebKitView::CAPTURE_CAMERA ? "camera" : kind == BWebKitView::CAPTURE_MICROPHONE ? "microphone" : "screen";
    auto action = [&](const char* what) {
        auto* item = new BMessage(kCaptureControl);
        item->AddInt64("tab", tab->id);
        item->AddString("action", what);
        item->AddUInt32("kinds", kind);
        return item;
    };
    auto* menu = new BPopUpMenu("capture", false, false);
    auto* title = new BMenuItem((DisplayText(HostOf(tab->url), 60) + " is using your " + name + (paused ? " (paused)" : "")).c_str(), nullptr);
    title->SetEnabled(false);
    menu->AddItem(title);
    menu->AddSeparatorItem();
    menu->AddItem(new BMenuItem(paused ? "Resume" : "Pause", action(paused ? "resume" : "pause")));
    menu->AddItem(new BMenuItem(kind == BWebKitView::CAPTURE_SCREEN ? "Stop sharing" : "Stop", action("stop")));
    if (kind != BWebKitView::CAPTURE_SCREEN && !Unrecorded(*tab)) {
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Always ask on this site", action("forget")));
    }
    menu->SetTargetForItems(this);
    const BRect frame = button->ConvertToScreen(button->Bounds());
    menu->SetAsyncAutoDestruct(true);
    menu->Go(frame.LeftBottom() + BPoint(0, 2), true, false, frame, true);
}

void BrowserWindow::SchemeOpenRequested(const BMessage& message, Tab& tab)
{
    const std::string url = message.GetString("url", "");
    const bool trusted = message.GetBool("trusted", message.GetBool("user_gesture", true));
    const bool mainFrame = message.GetBool("main_frame", true);
    if (StoreOfferChosen(tab, url)) return;
    const std::string source = message.GetString("source_url", "");
    const std::string committed = message.GetString("committed_url", "");
    // The page (or its redirect) must be the tab's: a page left behind
    // cannot launch anything.
    const std::string checked = source == tab.url ? source : committed == tab.url ? committed : std::string();
    if (checked.empty() && !(trusted && message.GetBool("redirect", false))) return;
    const std::string scheme = URLScheme(url);
    if (!trusted && !mainFrame) {
        tab.notice = "A frame of this page tried to open a " + scheme + ": link without a click; Summit did not open it.";
        tab.noticeUntil = system_time() + 15000000;
        if (tab.id == fSelected) ShowTabStatus(tab);
        return;
    }
    // A script's own navigation asks every time, even for a remembered app.
    fProtocolHandlers->Open(url, tab.id, checked.empty() ? tab.url : checked, !trusted);
}

void BrowserWindow::PopupBlocked(Tab& tab, const std::string& url)
{
    tab.blockedPopup = url;
    tab.blockedPopupOrigin = OriginOf(tab.url);
    ++tab.blockedPopups;
    RefreshNoticeBar();
}

void BrowserWindow::OpenBlockedPopup(Tab& tab, const std::string& url)
{
    // As a link of that page, without an opener: its rules, its container and
    // its visit.
    if (!fPrivate && !tab.offTheRecord && RegistrableDomain(url) != RegistrableDomain(tab.url) && RoutesPageLink(url.c_str(), tab.url.c_str())) {
        BMessage route(kRouteLink);
        route.AddString("url", url.c_str());
        be_app->PostMessage(&route);
        return;
    }
    if (tab.offTheRecord && requestotr::OnSite(url, tab.offTheRecord->site)) fNewTabVisit = tab.offTheRecord;
    int32 index = -1;
    for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == tab.id) index = int32(i) + 1;
    const int64 openerID = tab.id, before = fNextID;
    CreateTab(url, true, nullptr, index, 0, 0, 0, tab.container);
    NoteOpener(before, openerID);
}

void BrowserWindow::DrmMissing(Tab& tab, const std::string& keySystem)
{
    if (keySystem.empty() || keySystem.size() >= 200 || !tab.drmKeySystem.empty()) return;
    tab.drmKeySystem = keySystem;
    if (std::getenv("SUMMIT_DRM_TRACE")) std::fprintf(stderr, "Summit: %s asked for DRM %s\n", tab.url.c_str(), keySystem.c_str());
    RefreshNoticeBar();
}

#if B_WEBKIT_HAS_PAGE_NOTICES
void BrowserWindow::PageNotice(const BMessage& message)
{
    BMessenger sender;
    if (message.FindMessenger("view", &sender) != B_OK) return;
    auto* tab = FindTab(sender);
    if (!tab) return;
    const std::string kind = message.GetString("kind", ""), detail = message.GetString("detail", "");
    if (kind == "popup") {
        // Of the page itself, as "Always Allow" is for its site.
        if (OriginOf(message.GetString("page_url", "")) == OriginOf(tab->url)) PopupBlocked(*tab, PopupAddress(detail) ? detail : "");
    } else if (kind == "drm") DrmMissing(*tab, detail);
    else if (kind == "picture-in-picture") {
        if (tab->id == fSelected && !fClosingWindow) StartPictureInPicture(detail);
        else tab->view->RefusePictureInPicture(detail.c_str());
    }
}
#endif

void BrowserWindow::StartPictureInPicture(const std::string& token)
{
    auto* tab = ActiveTab();
    if (!tab || token.empty() || token.size() > 20) return;
    fAutoPipControl.OpenedByHand(uint64_t(tab->id));
    StartPictureInPicture(*tab, token);
}

void BrowserWindow::EndPictureInPicture()
{
    if (!fPictureInPicture.IsValid()) return;
    fPictureInPictureEnding = true;
    fPictureInPicture.SendMessage(B_QUIT_REQUESTED);
}

void BrowserWindow::StartPictureInPicture(Tab& page, const std::string& token, bool byItself)
{
    auto* tab = &page;
    if (token.empty() || token.size() > 20) return;
    // One video at a time: the window of another one closes.
    if (fPictureInPicture.IsValid()) fPictureInPicture.SendMessage(B_QUIT_REQUESTED);
    fPictureInPictureEnding = false;
    auto* window = new PictureInPictureWindow(BMessenger(this), tab->id, ++fPictureInPictureSession, tab->title, Frame());
    const BSize size = window->PictureSize();
    fPictureInPicture = BMessenger(window);
    fPictureInPictureTab = tab->id;
    // Nobody asked for the window: the keyboard stays with the tab chosen.
    if (byItself) window->ShowWithoutFocus();
    else window->Show();
    tab->view->EnterPictureInPicture(token.c_str(), fPictureInPicture, size);
}

void BrowserWindow::PictureInPictureCommand(const BMessage& message)
{
    const int64 id = message.GetInt64("tab", 0);
    const std::string command = message.GetString("command", "");
    auto* tab = FindTabByID(id);
    // A window that was replaced has nothing more to say.
    if (message.GetUInt64("session", 0) != fPictureInPictureSession) return;
    if (command == "closed") {
        if (tab && !message.GetBool("ended", false)) tab->view->ExitPictureInPicture();
        fPictureInPicture = BMessenger();
        fPictureInPictureTab = 0;
        // Closed by the person: not opened by itself again on this page.
        fAutoPipControl.Closed(!std::exchange(fPictureInPictureEnding, false) && !message.GetBool("ended", false));
        return;
    }
    if (!tab) return;
    // The controller's commands go to the engine, which checks their numbers.
    const bool media = command == "toggle" || command == "play" || command == "pause" || command == "mute" || command == "unmute"
        || (command.size() < 40 && (command.starts_with("seek:") || command.starts_with("skip:") || command.starts_with("volume:")));
    if (media) tab->view->PictureInPictureCommand(command.c_str());
    else if (command == "size") {
        BSize size;
        if (message.FindSize("size", &size) == B_OK) tab->view->SetPictureInPictureSize(size);
    } else if (command == "back") {
        SelectTab(id);
        Activate();
        EndPictureInPicture();
    }
}

void BrowserWindow::SpellingCommand(const BMessage& message)
{
    auto* tab = ActiveTab();
    if (!tab) return;
    tab->view->PerformSpellingCommand(message.GetUInt32("command", B_WEBKIT_SPELLING_REPLACE), message.GetString("word", nullptr));
}

void BrowserWindow::PasswordBarAnswer(const BMessage& message)
{
    auto* tab = FindTabByID(message.GetInt64("tab", 0));
    if (!tab || !tab->pendingPassword) return;
    const auto pending = *std::exchange(tab->pendingPassword, std::nullopt);
    switch (message.GetInt32("which", 2)) {
    case 0:
        NotePasswordSignIn(pending.origin, pending.username);
        std::thread([window = BMessenger(this), pending] {
            BMessage saved(kPasswordSaved);
            saved.AddString("error", PasswordStore::Save(pending.origin, pending.username, pending.password).c_str());
            window.SendMessage(&saved);
        }).detach();
        break;
    case 1:
        fShared->Change([&](Profile& profile) -> uint32 {
            return profile.passwordNever.insert(pending.origin).second ? SharedProfile::kSettingsChanged : 0;
        });
        break;
    default:
        break;
    }
    RefreshNoticeBar();
}

void BrowserWindow::PrintPage(uint64 frameIdentifier, uint64 expectedGeneration)
{
    auto* tab = ActiveTab();
    if (!tab || tab->processExited || tab->loading || (expectedGeneration && expectedGeneration != tab->loadGeneration)) return;
    // The print job runs on its own thread: the printer's dialogs wait for
    // the user, the pages come from the engine one at a time.
    PrintJob::Start(tab->id, tab->title, DisplayURL(tab->url), BMessenger(this), frameIdentifier, tab->loadGeneration);
}

void BrowserWindow::SaveAsPDF()
{
    auto* tab = ActiveTab();
    if (!tab || tab->processExited) return;
#if SUMMIT_MODERN_WEBKIT
    // The user's own Save as PDF takes the panel of an extension's tabs.saveAsPDF().
    if (fPDFCommand && !fPDFCommandChosen)
        fWebKitContext->RespondToBrowserCommandWithData(std::exchange(fPDFCommand, 0), B_OK, "{\"status\":\"canceled\"}");
#endif
    BMessenger target(this);
    BMessage chosen(kSaveAsPDFChosen);
    chosen.AddInt64("tab", tab->id);
    fPDFPanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, &chosen);
    std::string name = tab->title.empty() ? "page" : tab->title;
    for (auto& character : name) if (character == '/' || character == ':') character = '-';
    if (name.size() > 120) name.resize(120);
    fPDFPanel->SetSaveText((name + ".pdf").c_str());
    fPDFPanel->Window()->SetTitle("Save as PDF — Summit");
    fPDFPanel->Show();
}

void BrowserWindow::SaveAsPDFChosen(const BMessage& message)
{
    auto* tab = FindTabByID(message.GetInt64("tab", 0));
    entry_ref directory;
    const char* name = nullptr;
    if (!tab || message.FindRef("directory", &directory) != B_OK || message.FindString("name", &name) != B_OK || !name) return;
    BPath path(&directory);
    if (path.InitCheck() != B_OK || path.Append(name) != B_OK) return;
    const uint64 request = ++fPrintRequest | (uint64(1) << 62);
    fPDFTargets[request] = { path.Path(), tab->id, tab->loadGeneration, false };
#if SUMMIT_MODERN_WEBKIT
    // An extension's tabs.saveAsPDF(): its page settings, and the answer once saved.
    if (fPDFCommand && message.GetBool("command", false)) {
        const auto paper = PrintJob::DefaultPaper();
        fPDFCommandChosen = true;
        fPDFCommandRequest = request;
        fPDFCommandReplaces = BEntry(path.Path()).Exists();
        tab->view->DrawPagesForPrinting(BMessenger(this), request, fPDFPaperWidth > 0 ? fPDFPaperWidth : paper.Width(),
            fPDFPaperHeight > 0 ? fPDFPaperHeight : paper.Height(), fPDFMargins, fPDFScale, 0, 100000, 0, false);
        fStatus->SetText("Saving as PDF…");
        return;
    }
#endif
    fStatus->SetText("Saving as PDF…");
    fPDFTargets.at(request).waitingForPaper = true;
    BMessage timeout(kPDFPaperTimeout);
    timeout.AddUInt64("identifier", request);
#if SUMMIT_MODERN_WEBKIT
    if (BMessageRunner::StartSending(BMessenger(this), &timeout, 1500000, 1) == B_OK) {
        tab->view->EvaluateJavaScriptIsolated(printing::kPaperScript, BMessenger(this), request, tab->loadGeneration);
        return;
    }
#endif
    PDFPaperResult(timeout);
}

bool BrowserWindow::PDFPaperResult(const BMessage& message)
{
    const uint64 request = message.GetUInt64("identifier", 0);
    auto target = fPDFTargets.find(request);
    if (target == fPDFTargets.end() || !target->second.waitingForPaper) return false;
    auto& file = target->second;
    auto* tab = FindTabByID(file.tab);
    if (!tab || tab->processExited || tab->loadGeneration != file.generation) {
        fPDFTargets.erase(target);
        fStatus->SetText("Page changed before it could be saved.");
        return true;
    }
    file.waitingForPaper = false;
    const auto paper = PrintJob::DefaultPaper(message.GetString("result", ""));
    tab->view->DrawPagesForPrinting(BMessenger(this), request, paper.Width(), paper.Height(), BRect(36, 36, 36, 36),
        1, 0, 100000, 0, false);
    return true;
}

void BrowserWindow::PrintPagesReceived(BMessage& message)
{
    const uint64 request = message.GetUInt64("identifier", 0);
    auto target = fPDFTargets.find(request);
    if (target == fPDFTargets.end()) return;
    const std::string path = target->second.path;
    fPDFTargets.erase(target);
    // The answer to an extension's tabs.saveAsPDF().
    auto answer = [&](bool saved) {
#if SUMMIT_MODERN_WEBKIT
        if (!fPDFCommand || request != fPDFCommandRequest) return;
        const char* status = saved ? (fPDFCommandReplaces ? "replaced" : "saved") : (fPDFCommandReplaces ? "not_replaced" : "not_saved");
        fWebKitContext->RespondToBrowserCommandWithData(std::exchange(fPDFCommand, 0), B_OK,
            (std::string("{\"status\":\"") + status + "\"}").c_str());
#else
        (void)saved;
#endif
    };
    const void* data = nullptr;
    ssize_t size = 0;
    if (message.FindData("pdf", B_RAW_TYPE, &data, &size) != B_OK || size <= 0) {
        answer(false);
        ShowError(std::string("Could not save as PDF: ") + message.GetString("error", "the page has nothing to print."));
        return;
    }
    BFile file(path.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
    if (file.InitCheck() != B_OK || file.Write(data, size) != size) {
        answer(false);
        ShowError("Could not write " + path + ".");
        return;
    }
    answer(true);
    BNodeInfo(&file).SetType("application/pdf");
    const int32 pages = message.GetInt32("pageCount", 0);
    fStatus->SetText(("Saved " + std::to_string(pages) + (pages == 1 ? " page" : " pages") + " as " + path).c_str());
}

namespace {
// Save Page As's formats, as the engine numbers them (B_WEBKIT_PAGE_*).
struct SavePageFormat { uint32 format; const char* label; const char* extension; };
constexpr SavePageFormat kSavePageFormats[] = {
    { B_WEBKIT_PAGE_ARCHIVE, "Web Archive (one file)", ".mhtml" },
    { B_WEBKIT_PAGE_SOURCE, "Page source", ".html" },
    { B_WEBKIT_PAGE_TEXT, "Text", ".txt" },
};
const SavePageFormat& SavePageFormatOf(uint32 format)
{
    for (const auto& known : kSavePageFormats) if (known.format == format) return known;
    return kSavePageFormats[0];
}
// The file name without an extension the formats give it.
std::string WithoutSaveExtension(std::string name)
{
    for (const char* extension : { ".mhtml", ".mht", ".html", ".htm", ".txt" }) {
        const size_t length = std::strlen(extension);
        if (name.size() > length && strcasecmp(name.c_str() + name.size() - length, extension) == 0)
            return name.substr(0, name.size() - length);
    }
    return name;
}
}

void BrowserWindow::SavePageAs()
{
    auto* tab = ActiveTab();
    if (!tab || tab->processExited || tab->errorView) return;
    BMessenger target(this);
    BMessage chosen(kSavePageChosen);
    chosen.AddInt64("tab", tab->id);
    fSavePagePanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, &chosen);
    // The format, in the panel's menu bar as StyledEdit offers encodings;
    // choosing one changes the name's extension.
    if (fSavePagePanel->Window()->Lock()) {
        if (auto* bar = dynamic_cast<BMenuBar*>(fSavePagePanel->Window()->FindView("MenuBar"))) {
            auto* formats = new BMenu("Format");
            formats->SetRadioMode(true);
            for (const auto& format : kSavePageFormats) {
                auto* choose = new BMessage(kSavePageFormat);
                choose->AddUInt32("format", format.format);
                auto* item = new BMenuItem(format.label, choose);
                item->SetTarget(this);
                item->SetMarked(format.format == fSavePageFormat);
                formats->AddItem(item);
            }
            bar->AddItem(formats);
        }
        fSavePagePanel->Window()->SetTitle("Save page as — Summit");
        fSavePagePanel->Window()->Unlock();
    }
    std::string name = tab->title.empty() ? "page" : tab->title;
    for (auto& character : name) if (character == '/' || character == ':') character = '-';
    if (name.size() > 120) name.resize(120);
    fSavePagePanel->SetSaveText((name + SavePageFormatOf(fSavePageFormat).extension).c_str());
    fSavePagePanel->Show();
}

void BrowserWindow::SavePageFormatChosen(uint32 format)
{
    fSavePageFormat = SavePageFormatOf(format).format;
    if (!fSavePagePanel || !fSavePagePanel->Window()->Lock()) return;
    if (auto* field = dynamic_cast<BTextControl*>(fSavePagePanel->Window()->FindView("text view"))) {
        const std::string name = WithoutSaveExtension(field->Text());
        fSavePagePanel->SetSaveText((name + SavePageFormatOf(fSavePageFormat).extension).c_str());
    }
    fSavePagePanel->Window()->Unlock();
}

void BrowserWindow::SavePageChosen(const BMessage& message)
{
    auto* tab = FindTabByID(message.GetInt64("tab", 0));
    entry_ref directory;
    const char* name = nullptr;
    if (!tab || message.FindRef("directory", &directory) != B_OK || message.FindString("name", &name) != B_OK || !name) return;
    BPath path(&directory);
    if (path.InitCheck() != B_OK || path.Append(name) != B_OK) return;
    const uint64 request = ++fPrintRequest | (uint64(1) << 61);
    fSavePageTargets[request] = { path.Path(), fSavePageFormat };
    tab->view->GetPageContents(fSavePageFormat, BMessenger(this), request);
    fStatus->SetText("Saving the page…");
}

void BrowserWindow::PageContentsReceived(const BMessage& message)
{
    auto target = fSavePageTargets.find(message.GetUInt64("identifier", 0));
    if (target == fSavePageTargets.end()) return;
    const auto [path, format] = target->second;
    fSavePageTargets.erase(target);
    const void* data = nullptr;
    ssize_t size = 0;
    if (message.HasString("error") || message.FindData("data", B_RAW_TYPE, &data, &size) != B_OK) {
        const std::string error = message.GetString("error", "");
        ShowError("Could not save the page: " + (error.empty() ? std::string("the page gave nothing to save.") : error + "."));
        return;
    }
    BFile file(path.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
    if (file.InitCheck() != B_OK || (size > 0 && file.Write(data, size) != size)) {
        ShowError("Could not write " + path + ".");
        return;
    }
    // Text as UTF-8 and source as the server's type; archives as MHTML,
    // which Summit opens (Resources: file_types).
    std::string type = message.GetString("mime_type", "");
    if (format == B_WEBKIT_PAGE_TEXT) type = "text/plain";
    else if (format == B_WEBKIT_PAGE_ARCHIVE) type = "multipart/related";
    else if (type.empty()) type = "text/html";
    BNodeInfo(&file).SetType(type.c_str());
    fStatus->SetText(("Saved the page as " + path).c_str());
}

void BrowserWindow::InstallWebAppResult(const BMessage& message)
{
    const char* result = nullptr;
    const auto plan = message.FindString("result", &result) == B_OK && result ? PlanWebApp(result) : WebAppPlan();
    if (plan.name.empty()) {
        ShowError(std::string("This page cannot be installed as an app") + (message.HasString("error")
            ? std::string(": ") + message.GetString("error", "") : std::string(".")));
        return;
    }
    const std::string text = "Install “" + plan.name + "” as an app?\n\nIt opens in a window of its own, "
        "with its own icon in the Deskbar's Applications menu, and keeps your sign-ins.\n\n" + plan.startURL;
    // The question and the download that follows run on a thread of their
    // own (an alert belongs to the thread that makes it).
    std::thread([text, plan, window = BMessenger(this), directory = fShared->Path().parent_path()] {
        auto* alert = new BAlert("Install as app — Summit", text.c_str(), "Cancel", "Install", nullptr,
            B_WIDTH_AS_USUAL, B_INFO_ALERT);
        alert->SetShortcut(0, B_ESCAPE);
        if (alert->Go() != 1) return;
        WebApp app;
        const auto error = InstallWebApp(plan, directory, app);
        BMessage installed(kWebAppInstalled);
        if (!error.empty()) installed.AddString("error", error.c_str());
        installed.AddString("id", app.id.c_str());
        installed.AddString("name", app.name.c_str());
        installed.AddString("start_url", app.startURL.c_str());
        installed.AddString("scope", app.scope.c_str());
        installed.AddString("launcher", app.launcher.c_str());
        window.SendMessage(&installed);
    }).detach();
}

void BrowserWindow::WebAppInstalled(const BMessage& message)
{
    if (message.HasString("error")) {
        ShowError(message.GetString("error", ""));
        return;
    }
    WebApp app { message.GetString("id", ""), message.GetString("name", ""), message.GetString("start_url", ""),
        message.GetString("scope", ""), message.GetString("launcher", "") };
    if (app.id.empty()) return;
    const std::string name = app.name;
    fShared->Change([&](Profile& profile) -> uint32 {
        profile.webApps.push_back(app);
        return SharedProfile::kSettingsChanged;
    });
    fShared->SaveSoon();
    fStatus->SetText(("Installed " + name + ": it is in the Deskbar's Applications menu.").c_str());
    BMessage open(kOpenWebApp);
    open.AddString("id", app.id.c_str());
    be_app->PostMessage(&open);
}

// chrome.history (#106). Times are milliseconds since the epoch, as in Chrome.
int64 BrowserWindow::RecordVisit(const Tab& tab, const PageRecord& visit, uint32 transition, int64 referrer)
{
    // Onion sites (#331) never go into history, whatever window.
    if (tor::IsOnionURL(visit.url)) return 0;
#if SUMMIT_MODERN_WEBKIT
    if (tab.byForgetting.Quiet()) return 0;
#endif
    std::optional<PageRecord> recorded;
    std::optional<std::string> oldTitle;
    const std::string stored = WithoutUserInfo(visit.url);
    fShared->ChangeHistory(HistoryContainer(tab), [&](Profile& records) {
        for (const auto& page : records.history) {
            if (page.url == stored) { oldTitle = page.title; break; }
        }
        if (!(transition ? records.VisitWithTransition(visit, transition, referrer) : records.Visit(visit))) return false;
        for (const auto& page : records.history) {
            if (page.url == stored) { recorded = page; break; }
        }
        return true;
    }, BMessenger(this));
#if SUMMIT_MODERN_WEBKIT
    // Extensions know the profile's history only.
    if (recorded && !fPrivate && !fShared->HasOwnHistory(tab.container)) {
        fWebKitContext->NotifyHistoryChanged("visited", HistoryItemJSON(*recorded).dump().c_str());
        // history.onTitleChanged (#386): a page of the history got another title.
        if (oldTitle && !recorded->title.empty() && *oldTitle != recorded->title) {
            const auto item = HistoryItemJSON(*recorded);
            fWebKitContext->NotifyHistoryChanged("titleChanged",
                nlohmann::json({{"id", item["id"]}, {"url", recorded->url}, {"title", recorded->title}}).dump().c_str());
        }
    }
#endif
    return recorded && !recorded->visitTimes.empty() ? *std::max_element(recorded->visitTimes.begin(), recorded->visitTimes.end()) : 0;
}

// The extension APIs' view of the shared profile (core/ExtensionBrowserData,
// which Android's Summit uses too). History changes are saved with the next
// session save, as visits are; bookmark changes at once.
class SharedProfileStore final : public ProfileStore {
public:
    SharedProfileStore(SharedProfile& shared, BMessenger sender) : fShared(shared), fSender(sender) {}
    void Read(const std::function<void(const Profile&)>& function) const override
    {
        fShared.Read([&](const Profile& profile) { function(profile); });
    }
    void Change(Kind kind, const std::function<bool(Profile&)>& function) override
    {
        const bool history = kind == Kind::History;
        fShared.Change([&](Profile& profile) -> uint32 {
            const uint32 changed = history ? SharedProfile::kHistoryChanged
                : kind == Kind::ReadingList ? SharedProfile::kReadingListChanged : SharedProfile::kBookmarksChanged;
            return function(profile) ? changed : 0;
        }, fSender, !history);
    }
    void ClearHistory() override { fShared.ClearHistory(fSender, false); }

private:
    SharedProfile& fShared;
    BMessenger fSender;
};

void BrowserWindow::RespondWithBrowserData(uint64 identifier, const BrowserDataAnswer& answer)
{
    const status_t status = answer.status == BrowserDataAnswer::Status::Ok ? B_OK
        : answer.status == BrowserDataAnswer::Status::BadValue ? B_BAD_VALUE : B_NOT_SUPPORTED;
    if (status == B_OK)
        fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, answer.data.c_str());
    else if (!answer.error.empty())
        fWebKitContext->RespondToBrowserCommandWithData(identifier, status, "null", answer.error.c_str());
    else
        RespondToCommand(identifier, status);
}

// chrome.history (#106).
void BrowserWindow::HistoryCommand(const BMessage& message, uint64 identifier)
{
#if SUMMIT_MODERN_WEBKIT
    SharedProfileStore store(*fShared, BMessenger(this));
    const auto answer = ExtensionHistoryCommand(store, message.GetString("method", ""), message.GetString("arguments", "{}"));
    for (const auto& [kind, info] : answer.historyEvents)
        fWebKitContext->NotifyHistoryChanged(kind.c_str(), info.c_str());
    RespondWithBrowserData(identifier, answer);
#else
    (void)message;
    RespondToCommand(identifier, B_NOT_SUPPORTED);
#endif
}

// chrome.bookmarks (#106). The root "0" holds the bookmarks bar ("1") and
// Other Bookmarks ("2"), as in Chrome; separators are reported with
// Firefox's type "separator" so indexes match Summit's folders.
static std::string LowerText(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

// chrome.bookmarks (#106).
void BrowserWindow::BookmarksCommand(const BMessage& message, uint64 identifier)
{
    SharedProfileStore store(*fShared, BMessenger(this));
    const auto answer = ExtensionBookmarksCommand(store, message.GetString("method", ""), message.GetString("arguments", "{}"));
    // Extensions hear of the change before the answer arrives, as in Chrome.
    if (answer.bookmarksChanged)
        ReportBookmarkChanges();
    RespondWithBrowserData(identifier, answer);
}

void BrowserWindow::SearchCommand(const BMessage& message, uint64 identifier, Tab* tab)
{
    // The answer and the address are core/ExtensionBrowserData's, as on Android.
    const auto search = ExtensionSearchCommand(message.GetString("method", ""), message.GetString("arguments", "{}"));
    if (search.url.empty()) { RespondWithBrowserData(identifier, search.answer); return; }
    const std::string& url = search.url;
    const std::string& disposition = search.disposition;
    if (disposition == "NEW_WINDOW")
        RequestNewWindow({url}, false);
    else if (disposition == "NEW_TAB" || !(tab = tab ? tab : ActiveTab()))
        CreateTab(url, true);
    else if (summit::IsExtensionPageURL(tab->url))
        ReplaceTabView(*tab, url);
    else {
        if (!PrepareTabNavigation(*tab)) { RespondToCommand(identifier, B_BUSY, { }, "The tab is closing."); return; }
        if (tab->id == fSelected) fAddress->SetText(DisplayURL(url).c_str());
        LoadIn(*tab, url);
        tab->pageRevision = fPagesRevision;
    }
    fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, "null");
}

// chrome.browsingData (#106), removed as Preferences › History and Data does.
// Site filters work on whole sites (registrable domains), as Summit's data list
// names them.
void BrowserWindow::BrowsingDataCommand(const BMessage& message, uint64 identifier)
{
    const std::string method = message.GetString("method", "");
    const auto arguments = nlohmann::json::parse(message.GetString("arguments", "{}"), nullptr, false);
    if (arguments.is_discarded() || !arguments.is_object()) { RespondToCommand(identifier, B_BAD_VALUE); return; }
    auto fail = [&](const char* error) {
        fWebKitContext->RespondToBrowserCommandWithData(identifier, B_BAD_VALUE, "null", error);
    };
    static const std::map<std::string, uint32> kSiteData {
        {"cookies", B_WEBKIT_DATA_COOKIES}, {"cache", B_WEBKIT_DATA_CACHE}, {"appcache", B_WEBKIT_DATA_CACHE},
        {"localStorage", B_WEBKIT_DATA_LOCAL_STORAGE}, {"indexedDB", B_WEBKIT_DATA_INDEXED_DB},
        {"serviceWorkers", B_WEBKIT_DATA_SERVICE_WORKERS}, {"cacheStorage", B_WEBKIT_DATA_SERVICE_WORKERS},
    };
    if (method == "settings") {
        // Form data is the form history (#149); passwords are removed in
        // Passwords only.
        nlohmann::json removable = nlohmann::json::object(), none = nlohmann::json::object();
        for (const char* type : {"appcache", "cache", "cacheStorage", "cookies", "downloads", "fileSystems", "formData", "history",
                 "indexedDB", "localStorage", "passwords", "pluginData", "serviceWorkers", "webSQL"}) {
            removable[type] = std::strcmp(type, "passwords") != 0;
            none[type] = false;
        }
        fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, nlohmann::json({{"options", {{"since", 0}}},
            {"dataToRemove", none}, {"dataRemovalPermitted", removable}}).dump().c_str());
        return;
    }
    if (method != "remove") { RespondToCommand(identifier, B_NOT_SUPPORTED); return; }
    BrowsingDataRequest request { identifier };
    bool history = false, downloads = false, formData = false;
    for (const auto& type : arguments.value("types", nlohmann::json::array())) {
        const std::string name = type.is_string() ? type.get<std::string>() : std::string();
        if (name == "passwords") { fail("Removing passwords is not supported; use Summit's Passwords."); return; }
        if (auto found = kSiteData.find(name); found != kSiteData.end()) request.types |= found->second;
        history |= name == "history";
        downloads |= name == "downloads";
        formData |= name == "formData";
    }
    for (const auto& host : arguments.value("hosts", nlohmann::json::array()))
        if (host.is_string()) request.hosts.push_back(host);
    for (const auto& host : arguments.value("excludeHosts", nlohmann::json::array()))
        if (host.is_string()) request.excludeHosts.push_back(host);
    const bool filtered = !request.hosts.empty() || !request.excludeHosts.empty();
    // Form history is kept by field, not by site.
    if (filtered && formData) { fail("Origin filters do not apply to form data."); return; }
    // Chrome's originTypes: no web site's data without unprotectedWeb.
    if (auto originTypes = arguments.find("originTypes"); originTypes != arguments.end() && originTypes->is_object()
        && !originTypes->value("unprotectedWeb", false))
        request.types = 0;
    const int64 since = static_cast<int64>(arguments.value("since", 0.0) / 1000);
    // Whole sites, as for the site data: a host given names its site.
    auto selectedSite = [hosts = request.hosts, excluded = request.excludeHosts](const std::string& url) {
        const std::string site = RegistrableDomain(url);
        if (site.empty()) return false;
        auto matches = [&](const std::vector<std::string>& list) {
            return std::any_of(list.begin(), list.end(), [&](const std::string& host) {
                return host == site || (host.size() > site.size() && host.ends_with("." + site));
            });
        };
        return hosts.empty() ? !matches(excluded) : matches(hosts);
    };
    // Storage keeps no times: what changed since then is that of the sites
    // visited since, so read them before the history goes.
    std::set<std::string> visited;
    if (since > 0 && request.types && !filtered) visited = fShared->HostsVisitedSince(since);
    if (history) {
        if (filtered) fShared->ForgetHistoryOf(selectedSite, since, BMessenger());
        else if (since > 0) fShared->ForgetHistorySince(since, BMessenger());
        else fShared->ClearHistory(BMessenger());
    }
    if (downloads) {
        if (filtered || since > 0)
            DownloadList::Default().ClearFinished(false, false, [&](const DownloadList::Entry& entry) {
                return (since <= 0 || entry.started >= since) && (!filtered || selectedSite(entry.url));
            });
        else DownloadList::Default().ClearFinished(false);
    }
    if (formData) fShared->ClearForms(since);
    // Since Last Visit's pages are the sites' data as their cookies are.
    if (request.types & B_WEBKIT_DATA_COOKIES)
        fShared->SinceLastVisit().ForgetSiteData(request.hosts, filtered ? 0 : since * 1000,
            request.hosts.empty() ? request.excludeHosts : std::vector<std::string>());
    if (!request.types) { fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, "null"); return; }
    const uint64 id = ++fNextBrowsingDataRequest;
    const uint32 types = request.types;
    fBrowsingDataRequests[id] = std::move(request);
    // Without a cookieStoreId (the engine handles one) Firefox removes from
    // every store: the profile's and each container's.
    const std::vector<std::string> hosts(visited.begin(), visited.end());
    fStoreRequests.Issue(id, fWebKitContext, [&](BWebKitContext& context, uint64 identifier) {
        if (filtered)
            context.FetchWebsiteDataSizes(types, BMessenger(this), identifier);
        else if (since > 0)
            context.RemoveWebsiteDataSince(types, since, hosts, BMessenger(this), identifier);
        else
            context.RemoveWebsiteData(types, BMessenger(this), identifier);
    });
}

void BrowserWindow::BrowsingDataReply(const BMessage& message)
{
    // Every store's answer is in (summit::StoreRequests).
    auto answered = fStoreRequests.Reply(message);
    if (!answered) return;
    auto found = fBrowsingDataRequests.find(answered->key);
    if (found == fBrowsingDataRequests.end()) return;
    const uint64 id = found->first;
    auto request = found->second;
    fBrowsingDataRequests.erase(found);
    if (!answered->error.empty()) {
        fWebKitContext->RespondToBrowserCommandWithData(request.command, B_ERROR, "null", answered->error.c_str());
        return;
    }
    if (message.what == B_WEBKIT_WEBSITE_DATA_REMOVED) {
        fWebKitContext->RespondToBrowserCommandWithData(request.command, B_OK, "null");
        return;
    }
    // The sizes: the sites the filter names (a host is in a site when it is
    // the site or under it).
    auto inSite = [](const std::string& host, const std::string& site) {
        return host == site || (host.size() > site.size() && host.compare(host.size() - site.size(), site.size(), site) == 0
            && host[host.size() - site.size() - 1] == '.');
    };
    std::vector<std::string> sites;
    for (const auto& [site, size] : answered->sizes) {
        auto named = [&](const std::vector<std::string>& hosts) {
            return std::any_of(hosts.begin(), hosts.end(), [&](const std::string& host) { return inSite(host, site); });
        };
        if (request.hosts.empty() ? !named(request.excludeHosts) : named(request.hosts)) sites.push_back(site);
    }
    if (sites.empty()) {
        fWebKitContext->RespondToBrowserCommandWithData(request.command, B_OK, "null");
        return;
    }
    const uint32 types = request.types;
    fBrowsingDataRequests[id] = std::move(request);
    fStoreRequests.Issue(id, fWebKitContext, [&](BWebKitContext& context, uint64 identifier) {
        context.RemoveWebsiteDataOfSites(types, sites, BMessenger(this), identifier);
    });
}

void BrowserWindow::RecordClosedSession(const std::vector<PageRecord>& tabs, bool window, size_t index, uint64_t* batch)
{
    if (fPrivate || fPopup) return;
    std::vector<PageRecord> kept;
    for (const auto& page : tabs)
        if (!page.url.empty() && page.url != "about:blank") kept.push_back(page);
    if (kept.empty()) return;
    window = window && kept.size() > 1;
    fShared->Change([&](Profile& profile) {
        profile.RecordClosedSession(std::move(kept), window, index, batch);
        return SharedProfile::kClosedSessionsChanged;
    });
    fWebKitContext->NotifySessionsChanged();
}

// The window's own closed tabs come first. Then those of the profile: of a
// window that closed with its last tab, or from before Summit was started.
// The last one that may show.
std::vector<BrowserWindow::ClosedTab>::reverse_iterator BrowserWindow::LastClosedTab()
{
    return fShared->Read([&](const Profile& profile) {
        return std::find_if(fClosedTabs.rbegin(), fClosedTabs.rend(), [&](const ClosedTab& closed) { return fPrivate || spacelock::MayShow(profile, closed.page); });
    });
}

bool BrowserWindow::HasClosedTab()
{
    if (LastClosedTab() != fClosedTabs.rend()) return true;
    return !fPrivate && !fPopup && fShared->Read([](const Profile& profile) {
        return std::any_of(profile.closedSessions.begin(), profile.closedSessions.end(), [&](const auto& closed) { return !closed.window && spacelock::MayShow(profile, closed); });
    });
}

void BrowserWindow::ReopenProfileTab()
{
    if (fPrivate || fPopup) return;
    std::optional<PageRecord> page;
    size_t index = 0;
    fShared->Change([&](Profile& profile) -> uint32 {
        auto& closed = profile.closedSessions;
        const auto last = std::find_if(closed.rbegin(), closed.rend(), [&](const auto& session) {
            return !session.window && !session.tabs.empty() && spacelock::MayShow(profile, session);
        });
        if (last == closed.rend()) return 0;
        page = std::move(last->tabs.front());
        index = last->index;
        closed.erase(std::next(last).base());
        return SharedProfile::kClosedSessionsChanged;
    });
    if (!page || GoneContainer(ContainerOf(*page))) return;
    fRestoringState = page->sessionState;
    const int64 before = fNextID;
    // In its container again.
    CreateTab(page->url, true, nullptr, -1, 0, 0, 0, ContainerOf(*page));
    RestoreCreatedTab(before, *page, index);
    if (!fSelected && fNextID != before) SelectTab(fNextID - 1);
    fWebKitContext->NotifySessionsChanged();
}

void BrowserWindow::ForgetClosedSessionTab(const std::string& url, uint32 container)
{
    bool removed = false;
    fShared->Change([&](Profile& profile) -> uint32 {
        auto& sessions = profile.closedSessions;
        auto found = std::find_if(sessions.rbegin(), sessions.rend(), [&](const ClosedSession& session) {
            return !session.window && session.tabs.front().url == url && ContainerOf(session.tabs.front()) == container;
        });
        if (found == sessions.rend()) return 0;
        sessions.erase(std::next(found).base());
        removed = true;
        return SharedProfile::kClosedSessionsChanged;
    });
    if (removed) fWebKitContext->NotifySessionsChanged();
}

void BrowserWindow::SessionsCommand(const BMessage& message, uint64 identifier)
{
    const std::string method = message.GetString("method", "");
    const auto arguments = nlohmann::json::parse(message.GetString("arguments", "{}"), nullptr, false);
    if (arguments.is_discarded() || !arguments.is_object()) { RespondToCommand(identifier, B_BAD_VALUE); return; }
    auto respond = [&](const nlohmann::json& data) {
        fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, data.dump().c_str());
    };
    const std::string wanted = arguments.value("sessionId", std::string());
    if (method == "getRecentlyClosed") {
        const size_t limit = static_cast<size_t>(std::clamp(arguments.value("maxResults", 25.0), 0.0, 25.0));
        auto sessions = fShared->Read([&](const Profile& profile) {
            auto result = nlohmann::json::array();
            for (auto it = profile.closedSessions.rbegin(); it != profile.closedSessions.rend() && result.size() < limit; ++it)
                result.push_back(ClosedSessionJSON(*it));
            return result;
        });
        respond(sessions);
        return;
    }
    if (method != "restore" && method != "forget") { RespondToCommand(identifier, B_NOT_SUPPORTED); return; }
    std::optional<ClosedSession> taken;
    fShared->Change([&](Profile& profile) -> uint32 {
        taken = profile.TakeClosedSession(wanted);
        return taken ? SharedProfile::kClosedSessionsChanged : 0;
    });
    if (!taken) {
        fWebKitContext->RespondToBrowserCommandWithData(identifier, B_BAD_VALUE, "null",
            wanted.empty() ? "There are no recently closed sessions." : "Could not find a session with that id.");
        return;
    }
    fWebKitContext->NotifySessionsChanged();
    if (method == "forget") { respond(nullptr); return; }
    DropOfGoneContainers(taken->tabs);
    if (taken->tabs.empty()) { RespondToCommand(identifier, B_ERROR); return; }
    taken->time = static_cast<int64>(std::time(nullptr));
    BMessage open(B_WEBKIT_BROWSER_COMMAND);
    open.AddUInt64("identifier", identifier);
    open.AddUInt32("command", taken->window ? B_WEBKIT_BROWSER_OPEN_WINDOW : B_WEBKIT_BROWSER_OPEN_TAB);
    open.AddString("restored_session", ClosedSessionJSON(*taken).dump().c_str());
    for (const auto& page : taken->tabs) open.AddString("url", page.url.c_str());
    if (taken->window) {
        if (be_app->PostMessage(&open) != B_OK) RespondToCommand(identifier, B_ERROR);
        return;
    }
    const auto& front = taken->tabs.front();
    auto reopen = std::find_if(fClosedTabs.rbegin(), fClosedTabs.rend(), [&](const ClosedTab& closed) {
        return closed.page.url == front.url && closed.container == ContainerOf(front);
    });
    if (reopen != fClosedTabs.rend()) fClosedTabs.erase(std::next(reopen).base());
    const auto& page = taken->tabs.front();
    if (ContainerOf(page)) open.AddUInt32("container", ContainerOf(page));
    fRestoringState = page.sessionState;
    const int64 before = fNextID;
    OpenTabsForCommand(open, identifier, false);
    RestoreCreatedTab(before, page, taken->index);
}

// The changes are worked out once for all windows (core/ExtensionBrowserData).
static std::mutex sBookmarkReportLock;
static BookmarkChangeReporter sBookmarkReporter;
static const SharedProfile* sReportedProfile = nullptr;

void BrowserWindow::ReportBookmarkChanges()
{
    // Private windows can use a context of their own; the main one reports.
    if (fPrivate) return;
    ReportBookmarkChangesFor(*fShared, *fWebKitContext);
}

void BrowserWindow::ReportBookmarkChangesFor(const SharedProfile& shared, BWebKitContext& context)
{
    std::vector<BookmarkChangeReporter::Event> events;
    {
        std::lock_guard lock(sBookmarkReportLock);
        if (sReportedProfile != &shared) {
            sBookmarkReporter.Reset();
            sReportedProfile = &shared;
        }
        events = shared.Read([](const Profile& profile) { return sBookmarkReporter.Changes(profile.bookmarks); });
    }
    for (const auto& [event, id, info] : events)
        context.NotifyBookmarksChanged(event, std::to_string(id).c_str(), info.dump().c_str());
}


// Tab groups (#106). Chrome's nine colours, in the order it gives them to new groups.
namespace {
struct GroupColor {
    const char* name;
    const char* label;
    rgb_color rgb;
};
constexpr GroupColor kGroupColors[] = {
    {"grey", "Gray", {95, 99, 104, 255}}, {"blue", "Blue", {26, 115, 232, 255}}, {"red", "Red", {217, 48, 37, 255}},
    {"yellow", "Yellow", {249, 171, 0, 255}}, {"green", "Green", {30, 142, 62, 255}}, {"pink", "Pink", {208, 24, 132, 255}},
    {"purple", "Purple", {161, 66, 244, 255}}, {"cyan", "Cyan", {0, 123, 131, 255}}, {"orange", "Orange", {250, 144, 62, 255}},
};
bool IsGroupColor(const std::string& name)
{
    return std::any_of(std::begin(kGroupColors), std::end(kGroupColors), [&](const GroupColor& color) { return name == color.name; });
}
// Unique among the windows: extensions name groups by it.
std::atomic<int64> sNextTabGroup { 1 };

// Asks for the name of a group or a folder of pinned tabs; the answer goes
// to the browser window with it as "title".
class TabGroupNameWindow final : public BWindow {
public:
    TabGroupNameWindow(BWindow* owner, const char* window, const std::string& title, const BMessage& answer)
        : BWindow(BRect(0, 0, 320, 80), window, B_MODAL_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
            B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fOwner(owner), fAnswer(answer)
    {
        AddToSubset(owner);
        fTitle = new BTextControl("title", "Name:", title.c_str(), nullptr);
        auto* done = new BButton("done", "Done", new BMessage('done'));
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(fTitle)
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(done)
            .End();
        SetDefaultButton(done);
        fTitle->MakeFocus();
        fTitle->TextView()->SelectAll();
        CenterIn(owner->Frame());
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what != 'done') { BWindow::MessageReceived(message); return; }
        fAnswer.AddString("title", fTitle->Text());
        fOwner.SendMessage(&fAnswer);
        Quit();
    }
private:
    BMessenger fOwner;
    BMessage fAnswer;
    BTextControl* fTitle;
};
}

void BrowserWindow::AskForName(const char* window, const std::string& name, BMessage answer)
{
    (new TabGroupNameWindow(this, window, name, answer))->Show();
}

rgb_color BrowserWindow::TabGroupColor(const std::string& name)
{
    for (const auto& color : kGroupColors) if (name == color.name) return color.rgb;
    return kGroupColors[0].rgb;
}

int64 BrowserWindow::NewTabGroupID() { return sNextTabGroup++; }

BrowserWindow::TabGroup* BrowserWindow::FindTabGroup(int64 id)
{
    if (!id) return nullptr;
    for (auto& group : fTabGroups) if (group.id == id) return &group;
    return nullptr;
}

bool BrowserWindow::NormalizeTabGroups()
{
    // A session being restored assigns the groups once its tabs are there.
    if (fRestoringSession) return false;
    bool changed = false;
    auto clear = [&](Tab& tab) { if (tab.group) { tab.group = 0; changed = true; } };
    changed = NormalizePinFolders();
    for (auto& tab : fTabs) if (tab.pinned || (tab.group && !FindTabGroup(tab.group))) clear(tab);
    if (fTabGroups.empty()) return changed;
    // Groups in groups (#736): a damaged session, or a group that is gone.
    auto nested = CoreGroups();
    if (groups::Repair(nested)) {
        for (size_t i = 0; i < nested.size(); ++i) fTabGroups[i].parent = nested[i].parent;
        changed = true;
    }
    // A tab put between two tabs of a group (a link opened there) joins it,
    // also from the group around that one.
    auto join = [&] {
        for (size_t i = 1; i + 1 < fTabs.size(); ++i)
            if (!fTabs[i].pinned && fTabs[i - 1].group && fTabs[i + 1].group)
                if (const int64 common = CommonGroup(fTabs[i - 1].group, fTabs[i + 1].group);
                    common && common != fTabs[i].group && CommonGroup(common, fTabs[i].group) == fTabs[i].group) {
                    fTabs[i].group = common;
                    changed = true;
                }
    };
    join();
    // A group's tabs, those of the groups inside it among them, stay
    // together: its longest run keeps it. The outer groups first.
    std::vector<std::pair<size_t, int64>> byDepth;
    for (const auto& group : fTabGroups) byDepth.push_back({groups::Path(nested, group.id).size(), group.id});
    std::stable_sort(byDepth.begin(), byDepth.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [depth, id] : byDepth) {
        size_t bestStart = 0, bestLength = 0;
        for (size_t i = 0; i < fTabs.size();) {
            if (!InGroup(fTabs[i], id)) { ++i; continue; }
            size_t end = i;
            while (end < fTabs.size() && InGroup(fTabs[end], id)) ++end;
            if (end - i > bestLength) bestStart = i, bestLength = end - i;
            i = end;
        }
        // One that falls out of it is still in the group around it.
        const int64 around = FindTabGroup(id)->parent;
        for (size_t i = 0; i < fTabs.size(); ++i)
            if ((i < bestStart || i >= bestStart + bestLength) && InGroup(fTabs[i], id)) {
                fTabs[i].group = around;
                changed = true;
            }
    }
    join();
    const size_t before = fTabGroups.size();
    // A group goes with the last tab in it or in the groups inside it.
    std::set<int64> used;
    auto use = [&](int64 id) { for (const auto step : groups::Path(nested, id)) used.insert(step); };
    for (const auto& tab : fTabs) if (tab.group && !used.contains(tab.group)) use(tab.group);
    for (const auto& pending : fRestoredTabGroups) use(pending.second);
    std::erase_if(fTabGroups, [&](const TabGroup& group) { return !used.contains(group.id); });
    return changed || before != fTabGroups.size();
}

void BrowserWindow::ReportTabGroups()
{
    std::vector<BWebKitTabGroup> groups;
    for (const auto& group : fTabGroups) {
        BWebKitTabGroup reported;
        reported.identifier = int32(group.id);
        reported.title = group.title;
        reported.color = group.color;
        reported.collapsed = group.collapsed;
        for (const auto& tab : fTabs) if (tab.group == group.id) reported.views.push_back(tab.view);
        // Extensions know no groups in groups: one that only holds others
        // has no tab to them.
        if (!reported.views.empty()) groups.push_back(std::move(reported));
    }
    // In the order of their tabs.
    std::sort(groups.begin(), groups.end(), [&](const BWebKitTabGroup& a, const BWebKitTabGroup& b) {
        auto first = [&](const BWebKitTabGroup& group) {
            for (size_t i = 0; i < fTabs.size(); ++i) if (!group.views.empty() && fTabs[i].view == group.views.front()) return i;
            return fTabs.size();
        };
        return first(a) < first(b);
    });
    fWebKitContext->SetBrowserWindowTabGroups(BMessenger(this), groups);
}

void BrowserWindow::TabGroupsChanged(const std::vector<int64>& moved)
{
    NormalizeTabGroups();
    SyncBrowserWindow(moved);
    RefreshChrome();
    SaveSession();
}

int64 BrowserWindow::GroupTabs(const std::vector<int64>& tabs, int64 group, const std::string& title, const std::string& color, int64 inside)
{
    std::vector<int64> ids;
    for (const int64 id : tabs) if (FindTabByID(id) && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    if (ids.empty() || (group && !FindTabGroup(group)) || (inside && !FindTabGroup(inside))) return 0;
    TabChange change(*this, "Group tabs");
    // Pinned tabs are unpinned first, as in Chrome.
    for (const int64 id : ids) {
        if (auto* tab = FindTabByID(id); tab && tab->pinned && !tab->pinID.empty() && PinsOn()) {
            // The pin stays, without this tab.
            LeavePin(*tab);
            RefreshPins(true);
        } else if (tab && tab->pinned) {
            tab->pinned = false;
            tab->pinTarget.clear();
            fWebKitContext->SetBrowserTabPinned(tab->view, false);
        }
    }
    size_t pinned = 0;
    while (pinned < fTabs.size() && fTabs[pinned].pinned) ++pinned;
    auto indexOf = [&](int64 id) {
        for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == id) return i;
        return fTabs.size();
    };
    size_t position;
    bool placed = false; // beside the group's own tabs
    if (!group) {
        // A new group, in the first colour no group of the window has.
        group = NewTabGroupID();
        std::string chosen = IsGroupColor(color) ? color : std::string();
        for (size_t i = 0; chosen.empty() && i < std::size(kGroupColors); ++i)
            if (std::none_of(fTabGroups.begin(), fTabGroups.end(), [&](const TabGroup& existing) { return existing.color == kGroupColors[i].name; }))
                chosen = kGroupColors[i].name;
        if (chosen.empty()) chosen = kGroupColors[fTabGroups.size() % std::size(kGroupColors)].name;
        fTabGroups.push_back({group, title, chosen, false, inside});
        // Where the first of the tabs is.
        position = indexOf(ids.front());
    } else {
        // After the group's last tab.
        position = 0;
        for (size_t i = 0; i < fTabs.size(); ++i) if (InGroup(fTabs[i], group)) position = i + 1;
        placed = position > 0;
    }
    // The tabs go there one after another, in the order given.
    std::vector<Tab> moving;
    for (const int64 id : ids) {
        const size_t index = indexOf(id);
        if (index < position) --position;
        moving.push_back(std::move(fTabs[index]));
        fTabs.erase(fTabs.begin() + index);
    }
    position = std::clamp(position, std::min(pinned, fTabs.size()), fTabs.size());
    // A new group goes after a group it was in the middle of, unless it is
    // made inside that one. (A tab that joins a group inside another is in the
    // middle of the outer one, where it belongs.)
    if (!placed)
        while (position > pinned && position < fTabs.size()) {
            const int64 common = CommonGroup(fTabs[position - 1].group, fTabs[position].group);
            if (!common || (inside && GroupInside(inside, common))) break;
            ++position;
        }
    for (auto& tab : moving) {
        tab.group = group;
        fTabs.insert(fTabs.begin() + position++, std::move(tab));
    }
    TabGroupsChanged(ids);
    return group;
}

void BrowserWindow::UngroupTabs(const std::vector<int64>& tabs)
{
    if (std::none_of(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.group && std::find(tabs.begin(), tabs.end(), tab.id) != tabs.end(); }))
        return;
    TabChange change(*this, "Remove from group");
    bool changed = false;
    for (const int64 id : tabs) {
        auto* tab = FindTabByID(id);
        if (!tab || !tab->group) continue;
        // To the place after its group (the outermost one it is in), so that
        // the group stays together.
        const auto path = groups::Path(CoreGroups(), tab->group);
        const int64 group = path.empty() ? tab->group : path.front();
        size_t last = 0;
        for (size_t i = 0; i < fTabs.size(); ++i) if (InGroup(fTabs[i], group)) last = i;
        auto found = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& candidate) { return candidate.id == id; });
        Tab moved = std::move(*found);
        fTabs.erase(found);
        moved.group = 0;
        // The group's last tab is now just before last (or this tab was it).
        fTabs.insert(fTabs.begin() + std::min(last, fTabs.size()), std::move(moved));
        changed = true;
    }
    if (changed) TabGroupsChanged(tabs);
}

void BrowserWindow::UngroupTabGroup(int64 group)
{
    NoteTabChange("Ungroup");
    // What is directly in it goes to the group around it (#736).
    const auto* found = FindTabGroup(group);
    const int64 around = found ? found->parent : 0;
    for (auto& tab : fTabs) if (tab.group == group) tab.group = around;
    for (auto& other : fTabGroups) if (other.parent == group) other.parent = around;
    std::erase_if(fTabGroups, [&](const TabGroup& candidate) { return candidate.id == group; });
    TabGroupsChanged();
}

void BrowserWindow::CloseTabGroup(int64 group, bool ask)
{
    const auto closing = TabsInGroup(group);
    if (ask) {
        if (fCloseQuestion.IsValid()) return;
        ClosingState state;
        state.tabs = closing.size();
        state.privateWindow = fPrivate;
        if (const auto* found = FindTabGroup(group)) state.group = found->title;
        // The changes go with the window, which closes when these are all its
        // tabs and another window is open.
        state.undoesTabs = closing.size() < fTabs.size() || CountOpenWindows() < 2;
        const auto question = fShared->Read([&](const Profile& profile) { return AskBeforeClosing(Closing::Group, state, profile); });
        if (question) {
            BMessage answer(kCloseGroupAnswer);
            answer.AddInt64("group", group);
            fCloseQuestion = AskCloseQuestion(*question, BMessenger(this), answer, this);
            return;
        }
    }
    CloseTabsWithUndo(closing, "", false);
}

void BrowserWindow::NewTabInGroup(int64 group)
{
    if (!FindTabGroup(group)) return;
    int32 position = 0;
    for (size_t i = 0; i < fTabs.size(); ++i) if (InGroup(fTabs[i], group)) position = int32(i) + 1;
    const int64 id = fNextID;
    CreateTab(NewTabAddress(), true, nullptr, position);
    if (auto* tab = FindTabByID(id)) {
        tab->group = group;
        ExpandGroupsOf(*tab);
    }
    TabGroupsChanged();
    fAddress->MakeFocus();
    fAddress->TextView()->SelectAll();
}

void BrowserWindow::MoveTabGroup(int64 group, int32 index)
{
    NoteTabChange("Move group");
    std::vector<Tab> moving;
    for (size_t i = 0; i < fTabs.size();) {
        if (InGroup(fTabs[i], group)) { moving.push_back(std::move(fTabs[i])); fTabs.erase(fTabs.begin() + i); }
        else ++i;
    }
    if (moving.empty()) return;
    size_t pinned = 0;
    while (pinned < fTabs.size() && fTabs[pinned].pinned) ++pinned;
    size_t position = index < 0 ? fTabs.size() : std::clamp<size_t>(size_t(index), pinned, fTabs.size());
    // Not into the middle of another group: after it. One in a group stays
    // in it there, and is on its own elsewhere.
    auto* moved = FindTabGroup(group);
    auto common = [&] { return position > pinned && position < fTabs.size() ? CommonGroup(fTabs[position - 1].group, fTabs[position].group) : 0; };
    while (common() && !GroupInside(moved->parent, common())) ++position;
    const bool beside = moved->parent && ((position > pinned && InGroup(fTabs[position - 1], moved->parent))
        || (position < fTabs.size() && InGroup(fTabs[position], moved->parent)));
    if (!beside) moved->parent = 0;
    std::vector<int64> ids;
    for (auto& tab : moving) {
        ids.push_back(tab.id);
        fTabs.insert(fTabs.begin() + position++, std::move(tab));
    }
    TabGroupsChanged(ids);
}

void BrowserWindow::ShowTabGroupMenu(const BMessage& message)
{
    const int64 id = message.GetInt64("group", 0);
    BPoint where;
    const auto* group = FindTabGroup(id);
    if (!group || message.FindPoint("where", &where) != B_OK || IsClosing()) return;
    CloseGroupPanel();
    auto* menu = new CancellableMenu("tab-group", fMenusCancelled);
    FillTabGroupMenu(menu, id);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(where, true, false, true);
}

void BrowserWindow::FillTabGroupMenu(BMenu* menu, int64 id)
{
    const auto* group = FindTabGroup(id);
    if (!group) return;
    auto action = [id](const char* label, const char* name) {
        auto* invocation = new BMessage(kTabGroupAction);
        invocation->AddInt64("group", id);
        invocation->AddString("action", name);
        return new BMenuItem(label, invocation);
    };
    menu->AddItem(action("Name group…", "rename"));
    auto* colors = new BMenu("Color");
    for (const auto& color : kGroupColors) {
        auto* invocation = new BMessage(kTabGroupAction);
        invocation->AddInt64("group", id);
        invocation->AddString("action", "color");
        invocation->AddString("color", color.name);
        auto* item = NewColorMenuItem(color.label, invocation, color.rgb);
        item->SetMarked(group->color == color.name);
        colors->AddItem(item);
    }
    colors->SetTargetForItems(this);
    menu->AddItem(colors);
    menu->AddItem(action(group->collapsed ? "Expand group" : "Collapse group", "collapse"));
    menu->AddItem(action("Show tabs…", "list"));
    menu->AddSeparatorItem();
    menu->AddItem(action("New tab in group", "newtab"));
    auto* sort = new BMenu("Sort tabs");
    sort->AddItem(action("By site", "sort-site"));
    sort->AddItem(action("By title", "sort-title"));
    sort->SetTargetForItems(this);
    auto* sortItem = new BMenuItem(sort);
    sortItem->SetEnabled(std::count_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.group == id; }) > 1);
    menu->AddItem(sortItem);
    // Groups in groups (#736).
    const auto nested = CoreGroups();
    auto* into = new BMenu("Move group into");
    for (const auto& other : fTabGroups) {
        if (other.id == group->parent || !groups::CanMove(nested, id, other.id)) continue;
        auto* invocation = new BMessage(kTabGroupAction);
        invocation->AddInt64("group", id);
        invocation->AddString("action", "put");
        invocation->AddInt64("into", other.id);
        into->AddItem(NewColorMenuItem(TabGroupTitle(other.id).c_str(), invocation, TabGroupColor(other.color)));
    }
    into->SetTargetForItems(this);
    auto* intoItem = new BMenuItem(into);
    intoItem->SetEnabled(into->CountItems() > 0);
    menu->AddItem(intoItem);
    if (const auto* around = FindTabGroup(group->parent)) {
        BString name(around->title.c_str());
        be_plain_font->TruncateString(&name, B_TRUNCATE_END, 20 * be_plain_font->Size());
        const std::string label = around->title.empty() ? std::string("Move out of its group") : std::string("Move out of “") + name.String() + "”";
        auto* out = action(label.c_str(), "put");
        out->Message()->AddInt64("into", around->parent);
        menu->AddItem(out);
    }
    menu->AddItem(action("Unload tabs", "unload"));
    menu->AddItem(action("Copy links", "copy-links"));
    menu->AddSeparatorItem();
    menu->AddItem(action("Ungroup", "ungroup"));
    menu->AddItem(action("Close group", "close"));
    menu->SetTargetForItems(this);
}

void BrowserWindow::TabGroupMessage(const BMessage& message)
{
    if (IsClosing()) return;
    if (message.what == kAddTabToGroup) {
        // A new group is named after what its tabs share (#723).
        const std::vector<int64> tabs { message.GetInt64("id", 0) };
        const int64 group = message.GetInt64("group", 0);
        GroupTabs(tabs, group, group ? std::string() : SuggestedGroupName(tabs), {}, message.GetInt64("inside", 0));
        return;
    }
    if (message.what == kRemoveTabFromGroup) {
        UngroupTabs({message.GetInt64("id", 0)});
        return;
    }
    const int64 id = message.GetInt64("group", 0);
    auto* group = FindTabGroup(id);
    if (!group) return;
    if (message.what == kToggleTabGroup) {
        group->collapsed = !group->collapsed;
        TabGroupsChanged();
        return;
    }
    const std::string action = message.GetString("action", "");
    if (action == "rename") {
        // One without a name: what its tabs share (#723).
        const auto tabs = TabsInGroup(id);
        BMessage answer(kTabGroupAction);
        answer.AddInt64("group", id);
        answer.AddString("action", "title");
        AskForName("Name group", group->title.empty() ? SuggestedGroupName(tabs) : group->title, answer);
    }
    else if (action == "title") { NoteTabChange("Name group"); group->title = message.GetString("title", ""); TabGroupsChanged(); }
    else if (action == "color") {
        const std::string color = message.GetString("color", "");
        if (IsGroupColor(color)) { NoteTabChange("Color group"); group->color = color; TabGroupsChanged(); }
    } else if (action == "collapse") { group->collapsed = !group->collapsed; TabGroupsChanged(); }
    else if (action == "newtab") NewTabInGroup(id);
    else if (action == "unload") UnloadTabGroup(id);
    else if (action == "copy-links") CopyGroupLinks(id);
    else if (action == "ungroup") UngroupTabGroup(id);
    else if (action == "close") CloseTabGroup(id, true);
    else if (action == "put") PutTabGroup(id, message.GetInt64("into", 0));
    else if (action == "sort-site" || action == "sort-title") SortTabGroup(id, action == "sort-site" ? TabSort::Site : TabSort::Title);
    else if (action == "list") ShowGroupPanel(id, 0, true);
}

void BrowserWindow::TabGroupsCommand(const BMessage& message, uint64 identifier)
{
    auto fail = [&](status_t status, const char* error) { RespondToCommand(identifier, status, { }, error); };
    if (fClosingWindow) { fail(B_BUSY, "The window is closing."); return; }
    const std::string method = message.GetString("method", "");
    const auto arguments = json::parse(message.GetString("arguments", "{}"), nullptr, false);
    if (!arguments.is_object()) { fail(B_BAD_VALUE, "The arguments are not an object."); return; }
    std::vector<int64> tabs;
    BMessenger view;
    for (int32 i = 0; message.FindMessenger("view", i, &view) == B_OK; ++i) {
        auto* tab = FindTab(view);
        if (!tab) { fail(B_ENTRY_NOT_FOUND, "The tab is not open in this window."); return; }
        tabs.push_back(tab->id);
    }
    const int64 groupId = arguments.value("groupId", int64(0));
    auto* group = FindTabGroup(groupId);
    if (groupId && !group) {
        const std::string error = "No group with id: " + std::to_string(groupId) + ".";
        fail(B_ENTRY_NOT_FOUND, error.c_str());
        return;
    }
    auto answer = [&](const json& value) { fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, value.dump().c_str()); };
    if (method == "group") {
        if (tabs.empty()) { fail(B_BAD_VALUE, "You must specify at least one tab."); return; }
        const int64 result = GroupTabs(tabs, groupId);
        if (!result) { fail(B_ERROR, "The tabs could not be grouped."); return; }
        answer({{"groupId", result}});
        return;
    }
    if (method == "ungroup") {
        UngroupTabs(tabs);
        answer(nullptr);
        return;
    }
    if (!group) { fail(B_BAD_VALUE, "A group is needed."); return; }
    if (method == "update") {
        if (auto title = arguments.find("title"); title != arguments.end() && title->is_string()) group->title = title->get<std::string>();
        if (auto color = arguments.find("color"); color != arguments.end() && color->is_string() && IsGroupColor(color->get<std::string>()))
            group->color = color->get<std::string>();
        if (auto collapsed = arguments.find("collapsed"); collapsed != arguments.end() && collapsed->is_boolean()) group->collapsed = collapsed->get<bool>();
        TabGroupsChanged();
        answer(nullptr);
        return;
    }
    if (method == "move") {
        const int32 index = arguments.value("index", int32(-1));
        BMessenger target;
        if (message.FindMessenger("target_window", &target) == B_OK && target.IsValid() && target != BMessenger(this)) {
            // To another window: its tabs go there one by one, in order; the
            // last one's adoption answers.
            // The group leaves this window at once (extensions see it removed
            // here and created there, as in Chrome), its tabs one by one.
            const auto moving = TabsInGroup(groupId);
            MovingTabGroup with;
            for (const auto& candidate : fTabGroups) if (GroupInside(candidate.id, groupId)) with.groups.push_back(candidate);
            for (auto& candidate : with.groups) if (candidate.id == groupId) candidate.parent = 0;
            for (const int64 id : moving) with.tabs[id] = std::exchange(FindTabByID(id)->group, 0);
            std::erase_if(fTabGroups, [&](const TabGroup& candidate) {
                return std::any_of(with.groups.begin(), with.groups.end(), [&](const TabGroup& gone) { return gone.id == candidate.id; }); });
            fMovingTabGroup = std::move(with);
            for (size_t i = 0; i < moving.size(); ++i)
                DetachTab(moving[i], target, index < 0 ? -1 : index + int32(i), i + 1 == moving.size() ? identifier : 0);
            fMovingTabGroup.reset();
            return;
        }
        MoveTabGroup(groupId, index);
        answer(nullptr);
        return;
    }
    fail(B_NOT_SUPPORTED, "Unknown tab group request.");
}

}
#endif
