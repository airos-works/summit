#if SUMMIT_MODERN_WEBKIT
// Sites that ask for a name and password (HTTP Basic, Digest and NTLM
// authentication, #87): the engine asks (B_WEBKIT_AUTHENTICATION_REQUESTED),
// a saved account answers by itself, and otherwise a sheet over the window
// asks the user (AuthenticationPrompt). Passkeys of Summit's own WebAuthn
// authenticator (#111) are asked about the same way (PasskeyPrompt).
#include "AppNetwork.h"
#include "AuthenticationPrompt.h"
#include "PasskeyPrompt.h"
#include "FingerprintReader.h"
#include "BrowserWindow.h"
#include "core/Address.h"
#include "FeatureMessages.h"
#include "PasswordStore.h"
#include "SecretVault.h"
#include "SharedProfile.h"
#include "core/ExtensionPrivacy.h"
#include "core/HttpSignIn.h"
#include "core/Profile.h"
#include <MessageRunner.h>
#include <Roster.h>
#include <TextControl.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <strings.h>
#include <thread>

namespace summit {
namespace {
// scheme://host[:port], lower case: where Remember saves the account.
std::string RequestOrigin(const std::string& url)
{
    const auto scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    std::string origin = url.substr(0, url.find_first_of("/?#", scheme + 3));
    for (auto& character : origin) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    if (const auto at = origin.find('@', scheme + 3); at != std::string::npos) origin.erase(scheme + 3, at + 1 - (scheme + 3));
    return origin.starts_with("https://") || origin.starts_with("http://") ? origin : std::string();
}

// One server and realm: a name and password given for one request also
// answers the others that wait for the same.
template<typename Request> std::string AuthenticationSpace(const Request& request)
{
    return std::string(request.proxy ? "proxy " : "") + request.host + ":" + std::to_string(request.port) + " "
        + request.scheme + " " + request.realm;
}

// A proxy's saved account goes out once, not with every picture of a page
// (#882, core/HttpSignIn.h): for all windows.
httpsignin::ProxySignIns gProxySignIns;
template<typename Request> std::string ProxySpace(const Request& request, bool unrecorded)
{
    return (unrecorded ? "private " : "") + AuthenticationSpace(request);
}

// How long the key store may take before the sheet is shown without it.
constexpr bigtime_t kKeyStoreWait = 2000000;
// How long a page in front waits before it shows another tab's question:
// usually its own comes in a moment.
constexpr bigtime_t kOwnQuestionWait = 2000000;
// How long a typed name and password may be refused before they are saved.
constexpr bigtime_t kSignInLook = 3000000;
constexpr int32 kSignInLooks = 10;
constexpr char kKeyStoreSignature[] = "application/x-vnd.Haiku-keystore_server";

// The key store is asking the user something (to allow Summit, or the
// keyring's password): a sheet that opened now would take what is typed.
bool KeyStoreAsksUser()
{
    app_info active;
    return be_roster->GetActiveAppInfo(&active) == B_OK
        && !strcasecmp(active.signature, kKeyStoreSignature);
}

// The port is shown when it is not the scheme's own.
template<typename Request> std::string DisplayHost(const Request& request)
{
    const int32 standard = request.secure ? 443 : 80;
    return request.port && request.port != standard ? request.host + ":" + std::to_string(request.port) : request.host;
}
}

void BrowserWindow::AuthenticationRequested(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if (!identifier) return;
    if (message.GetBool("withdrawn", false)) {
        // The page went on to another address, closed or crashed.
        std::erase_if(fAuthentications, [&](const AuthenticationRequest& request) { return request.identifier == identifier; });
        if (fAuthenticationShown == identifier && fAuthenticationPrompt.IsValid()) {
            BMessage close(B_QUIT_REQUESTED);
            fAuthenticationPrompt.SendMessage(&close);
        }
        return;
    }
    BMessenger view;
    auto* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    if (!tab) {
        BWebKitView::AnswerAuthentication(identifier, nullptr, nullptr);
        return;
    }
    if (!message.GetBool("proxy", false)) tab->askedToSignIn = true;
    AuthenticationRequest request;
    request.identifier = identifier;
    request.tab = tab->id;
    request.host = message.GetString("host", "");
    request.port = message.GetInt32("port", 0);
    request.realm = message.GetString("realm", "");
    request.scheme = message.GetString("scheme", "basic");
    request.secure = message.GetBool("secure", false);
    request.proxy = message.GetBool("proxy", false);
    request.failures = message.GetInt32("previous_failures", 0);
    // A proxy's account is saved for the proxy, not the site (#329).
    request.origin = request.proxy ? (request.host.empty() ? std::string() : "proxy://" + request.host + ":" + std::to_string(request.port))
                                   : RequestOrigin(message.GetString("url", ""));
    request.user = message.GetString("user", "");
    if (request.user.empty())
        if (auto known = fAuthenticationUsers.find(AuthenticationSpace(request)); known != fAuthenticationUsers.end())
            request.user = known->second;
    // Refused: it does not replace the saved one (#882).
    if (request.failures)
        std::erase_if(fSignInsToSave, [&](const SignInToSave& typed) { return typed.space == AuthenticationSpace(request); });
    std::fprintf(stderr, "Summit: %s asks for a name and password (%s, realm \"%s\", %d refused)\n",
        LogAddress(DisplayHost(request), Unrecorded(tab)).c_str(), request.scheme.c_str(), LogAddress(request.realm, Unrecorded(tab)).c_str(),
        static_cast<int>(request.failures));
    if (request.proxy) {
        const auto space = ProxySpace(request, Unrecorded(tab));
        if (gProxySignIns.Cancelled(space, SignInPage(tab->id))) {
            BWebKitView::AnswerAuthentication(identifier, nullptr, nullptr);
            return;
        }
        if (request.failures) gProxySignIns.Next(space, SignInPage(tab->id), request.failures, false, 0);
        // Typed a moment ago for another request: no need of the key store.
        if (gProxySignIns.TypedAccount(space)) {
            fAuthentications.push_back(std::move(request));
            ProxyAuthentication(identifier);
            return;
        }
        // Refused for a page: Summit's own requests do not try it either.
        if (request.failures) ForgetProxyAccount(request.host + ":" + std::to_string(request.port));
    }
    // Private windows neither fill in nor save passwords. The key store may
    // wait for the user (to allow Summit, or unlock the keyring): it is asked
    // on a thread of its own, never the window's.
    if (!Unrecorded(tab) && !request.origin.empty()) {
        request.lookingUp = true;
        std::thread([window = BMessenger(this), identifier, origin = request.origin] {
            BMessage accounts(kAuthenticationAccounts);
            accounts.AddUInt64("identifier", identifier);
            for (const auto& account : PasswordStore::Accounts(origin)) {
                accounts.AddString("user", account.username.c_str());
                accounts.AddString("password", account.password.c_str());
            }
            window.SendMessage(&accounts);
        }).detach();
        // One that does not answer must not keep the question away.
        BMessage late(kAuthenticationLate);
        late.AddUInt64("identifier", identifier);
        BMessageRunner::StartSending(BMessenger(this), &late, kKeyStoreWait, 1);
    }
    fAuthentications.push_back(std::move(request));
    PutAwaySheets();
    ShowAuthenticationPrompt();
}

void BrowserWindow::AuthenticationLate(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    auto found = std::find_if(fAuthentications.begin(), fAuthentications.end(),
        [&](const AuthenticationRequest& request) { return request.identifier == identifier; });
    if (found == fAuthentications.end() || !found->lookingUp) return;
    // Its question can open behind this window, where nobody sees it: it is
    // brought to the front once. One the user puts aside stays there.
    if (!KeyStoreAsksUser() && IsActive() && !std::exchange(found->keyStoreRaised, true)) {
        if (const team_id keyStore = be_roster->TeamFor(kKeyStoreSignature); keyStore >= 0 && be_roster->ActivateApp(keyStore) == B_OK)
            snooze(50000);
    }
    if (KeyStoreAsksUser()) {
        BMessageRunner::StartSending(BMessenger(this), &message, kKeyStoreWait, 1);
        return;
    }
    std::fprintf(stderr, "Summit: the key store does not answer; asking for the name and password without it\n");
    found->lookingUp = false;
    ShowAuthenticationPrompt();
}

void BrowserWindow::AuthenticationAccounts(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    auto found = std::find_if(fAuthentications.begin(), fAuthentications.end(),
        [&](const AuthenticationRequest& request) { return request.identifier == identifier; });
    if (found == fAuthentications.end()) return;
    found->lookingUp = false;
    // Shown without them already (AuthenticationLate).
    if (fAuthenticationShown == identifier && fAuthenticationPrompt.IsValid()) {
        BMessage accounts(message);
        fAuthenticationPrompt.SendMessage(&accounts);
        return;
    }
    const char* user = nullptr;
    const char* password = nullptr;
    for (int32 i = 0; message.FindString("user", i, &user) == B_OK && message.FindString("password", i, &password) == B_OK; ++i)
        found->accounts.emplace_back(user, password);
    if (found->proxy) {
        ProxyAuthentication(identifier);
        return;
    }
    // One saved account signs in by itself, the first time only: one the
    // server refused is asked about. Not while the sheet asks for the same
    // server: its answer is this one's too.
    const bool asking = fAuthenticationPrompt.IsValid() && std::any_of(fAuthentications.begin(), fAuthentications.end(),
        [&](const AuthenticationRequest& request) {
            return request.identifier == fAuthenticationShown && AuthenticationSpace(request) == AuthenticationSpace(*found);
        });
    if (found->accounts.size() == 1 && !found->failures && !asking) {
        const auto [savedUser, savedPassword] = found->accounts.front();
        const auto space = AuthenticationSpace(*found);
        fAuthenticationUsers[space] = savedUser;
        std::fprintf(stderr, "Summit: signing in to %s with the saved account\n", DisplayHost(*found).c_str());
        std::erase_if(fAuthentications, [&](const AuthenticationRequest& request) {
            if (AuthenticationSpace(request) != space || (request.lookingUp && request.identifier != identifier)) return false;
            BWebKitView::AnswerAuthentication(request.identifier, savedUser.c_str(), savedPassword.c_str(), B_WEBKIT_CREDENTIAL_FOR_SESSION);
            return true;
        });
        return;
    }
    if (found->user.empty() && !found->accounts.empty()) found->user = found->accounts.front().first;
    ShowAuthenticationPrompt();
}

// A proxy's request once its saved accounts are known (httpsignin::ProxySignIns).
void BrowserWindow::ProxyAuthentication(uint64 identifier)
{
    auto found = std::find_if(fAuthentications.begin(), fAuthentications.end(),
        [&](const AuthenticationRequest& request) { return request.identifier == identifier; });
    if (found == fAuthentications.end() || fAuthenticationShown == identifier) return;
    using Step = httpsignin::ProxySignIns::Step;
    const auto space = AuthenticationSpace(*found);
    const auto proxy = ProxySpace(*found, Unrecorded(FindTabByID(found->tab)));
    if (const auto typed = gProxySignIns.TypedAccount(proxy)) found->accounts = { { typed->user, typed->password } };
    const auto step = gProxySignIns.Next(proxy, SignInPage(found->tab),
        found->failures, found->accounts.size() == 1, system_time() / 1000);
    found->waiting = step == Step::Wait;
    if (step == Step::Wait) {
        BMessage look(kAuthenticationWaits);
        look.AddUInt64("identifier", identifier);
        BMessageRunner::StartSending(BMessenger(this), &look, httpsignin::ProxySignIns::kLook * 1000, 1);
        return;
    }
    if (step == Step::Try) {
        const auto [user, password] = found->accounts.front();
        fAuthenticationUsers[space] = user;
        std::fprintf(stderr, "Summit: signing in to the proxy with the saved account\n");
        BWebKitView::AnswerAuthentication(identifier, user.c_str(), password.c_str(), B_WEBKIT_CREDENTIAL_FOR_SESSION);
    } else if (step == Step::Leave)
        BWebKitView::AnswerAuthentication(identifier, nullptr, nullptr);
    if (step != Step::Ask) {
        fAuthentications.erase(found);
        return;
    }
    if (found->user.empty() && !found->accounts.empty()) found->user = found->accounts.front().first;
    ShowAuthenticationPrompt();
}

// Cancel holds until the tab loads anew.
void BrowserWindow::ForgetProxyCancel(int64 tab) { gProxySignIns.PageGone(SignInPage(tab)); }

std::string BrowserWindow::SignInPage(int64 tab) const
{
    return std::to_string(reinterpret_cast<uintptr_t>(this)) + "." + std::to_string(tab);
}

bool BrowserWindow::WaitsBehind(const AuthenticationRequest& request)
{
    // Only a page that comes from that very server, as the address field says
    // too, and has nothing yet; and only in the same session.
    const auto* front = FindTabByID(fSelected);
    const auto* asking = FindTabByID(request.tab);
    return front && asking && front != asking && !request.proxy && !request.origin.empty()
        && front->loading && front->progress <= 0.11f && !front->askedToSignIn
        && RequestOrigin(front->url) == request.origin && fAddress && DisplayURL(front->url) == fAddress->Text()
        && Unrecorded(front) == Unrecorded(asking) && front->container == asking->container;
}

void BrowserWindow::PutAwaySheets()
{
    const auto behind = [this](const auto& requests, uint64 shown) {
        return std::any_of(requests.begin(), requests.end(),
            [&](const auto& request) { return request.identifier == shown && request.tab != fSelected; });
    };
    if (fAuthenticationPrompt.IsValid() && behind(fAuthentications, fAuthenticationShown)
        && std::none_of(fAuthentications.begin(), fAuthentications.end(),
            [&](const auto& request) { return request.identifier == fAuthenticationShown && WaitsBehind(request); })) {
        fAuthenticationPrompt.SendMessage(kAuthenticationPutAway);
        fAuthenticationPrompt = BMessenger();
        fAuthenticationShown = 0;
    }
    if (fPasskeyPrompt.IsValid() && behind(fPasskeyRequests, fPasskeyShown)) {
        fPasskeyPrompt.SendMessage(kPasskeyReplaced);
        fPasskeyPrompt = BMessenger();
        fPasskeyShown = 0;
    }
}

void BrowserWindow::ShowAuthenticationPrompt()
{
    if (fAuthenticationPrompt.IsValid()) return;
    fAuthenticationShown = 0;
    auto found = std::find_if(fAuthentications.begin(), fAuthentications.end(),
        [&](const AuthenticationRequest& request) { return request.tab == fSelected && !request.lookingUp && !request.waiting; });
    const bool borrowed = found == fAuthentications.end();
    if (borrowed) {
        found = std::find_if(fAuthentications.begin(), fAuthentications.end(),
            [&](const AuthenticationRequest& request) { return !request.lookingUp && WaitsBehind(request); });
        if (found == fAuthentications.end()) return;
        if (const bigtime_t left = FindTabByID(fSelected)->waitsSince + kOwnQuestionWait - system_time(); left > 0) {
            if (!std::exchange(fAuthenticationLook, true)) {
                BMessage look(kAuthenticationBehind);
                BMessageRunner::StartSending(BMessenger(this), &look, left + 1000, 1);
            }
            return;
        }
    }
    AuthenticationPrompt::Fields fields;
    fields.identifier = found->identifier;
    fields.host = DisplayHost(*found);
    fields.realm = found->realm;
    fields.proxy = found->proxy;
    fields.secure = found->secure;
    fields.basic = found->scheme == "basic";
    fields.failed = found->failures > 0
        || (found->proxy && gProxySignIns.Refused(ProxySpace(*found, Unrecorded(FindTabByID(found->tab)))));
    fields.canRemember = !Unrecorded(FindTabByID(found->tab)) && !found->origin.empty();
    fields.remember = fields.canRemember && fShared->Read([&](const Profile& profile) {
        return SavePasswordsInForce(profile, Unrecorded(FindTabByID(found->tab))) && !profile.passwordNever.contains(found->origin);
    });
    fields.user = found->user;
    for (const auto& [user, password] : found->accounts)
        if (user == found->user && !fields.failed) fields.password = password;
    fields.accounts = found->accounts;
    auto* prompt = new AuthenticationPrompt(fields, BMessenger(this));
    if (prompt->AddToSubset(this) != B_OK) {
        prompt->Quit();
        return;
    }
    // Over the page, a little above its middle. Not CenterIn(): that moves a
    // window that is not shown yet to the screen the pointer is on.
    const BRect frame = Frame(), size = prompt->Frame();
    prompt->MoveTo(frame.left + (frame.Width() - size.Width()) / 2, frame.top + (frame.Height() - size.Height()) / 3);
    fAuthenticationShown = found->identifier;
    fAuthenticationBorrowed = borrowed;
    fAuthenticationPrompt = BMessenger(prompt);
    prompt->Show();
}

void BrowserWindow::AuthenticationAnswered(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if (identifier == fAuthenticationShown) {
        fAuthenticationShown = 0;
        fAuthenticationPrompt = BMessenger();
        // The page in front has a connection soon, and asks itself.
        if (auto* tab = FindTabByID(fSelected); tab && std::exchange(fAuthenticationBorrowed, false)) tab->waitsSince = system_time();
    }
    auto found = std::find_if(fAuthentications.begin(), fAuthentications.end(),
        [&](const AuthenticationRequest& request) { return request.identifier == identifier; });
    if (found == fAuthentications.end()) {
        ShowAuthenticationPrompt();
        return;
    }
    const AuthenticationRequest answered = *found;
    const auto space = AuthenticationSpace(answered);
    const bool cancel = message.GetBool("cancel", false);
    const std::string user = message.GetString("user", "");
    const std::string password = message.GetString("password", "");
    if (answered.proxy) {
        const bool unrecorded = Unrecorded(FindTabByID(answered.tab));
        const auto proxy = ProxySpace(answered, unrecorded);
        if (cancel) gProxySignIns.Cancel(proxy, SignInPage(answered.tab));
        else gProxySignIns.Typed(proxy, SignInPage(answered.tab),
            unrecorded ? std::nullopt : std::optional(httpsignin::ProxySignIns::Account { user, password }));
        if (!cancel && !unrecorded) SetProxyAccount(answered.host + ":" + std::to_string(answered.port), user, password);
    }
    // The others waiting for the same server and realm get the same answer;
    // Cancel shows the server's own page, as other browsers do.
    std::erase_if(fAuthentications, [&](const AuthenticationRequest& request) {
        if (AuthenticationSpace(request) != space || request.tab != answered.tab) return false;
        if (cancel) BWebKitView::AnswerAuthentication(request.identifier, nullptr, nullptr);
        else BWebKitView::AnswerAuthentication(request.identifier, user.c_str(), password.c_str(), B_WEBKIT_CREDENTIAL_FOR_SESSION);
        return true;
    });
    if (!cancel) {
        fAuthenticationUsers[space] = user;
        if (message.GetBool("remember", false) && !Unrecorded(FindTabByID(answered.tab)) && !answered.origin.empty() && !password.empty()) {
            // Saved once it has worked: a wrong one must not replace the saved one.
            std::erase_if(fSignInsToSave, [&](const SignInToSave& typed) { return typed.space == space; });
            fSignInsToSave.push_back({ space, answered.origin, user, password, answered.tab, 0 });
            BMessage look(kAuthenticationWorked);
            BMessageRunner::StartSending(BMessenger(this), &look, kSignInLook, 1);
        }
    }
    ShowAuthenticationPrompt();
}

// Typed names and passwords that the server has not refused since: saved when
// the page has loaded.
void BrowserWindow::SaveWorkingSignIns()
{
    bool waits = false;
    std::erase_if(fSignInsToSave, [&](SignInToSave& typed) {
        const auto* tab = FindTabByID(typed.tab);
        if (tab && tab->loading && ++typed.looks < kSignInLooks) {
            waits = true;
            return false;
        }
        std::thread([window = BMessenger(this), typed] {
            BMessage saved(kPasswordSaved);
            saved.AddString("error", PasswordStore::Save(typed.origin, typed.user, typed.password).c_str());
            window.SendMessage(&saved);
        }).detach();
        return true;
    });
    if (!waits) return;
    BMessage look(kAuthenticationWorked);
    BMessageRunner::StartSending(BMessenger(this), &look, kSignInLook, 1);
}

void BrowserWindow::DropTabAuthentications(int64 tab)
{
    ForgetProxyCancel(tab);
    std::erase_if(fAuthentications, [&](const AuthenticationRequest& request) {
        if (request.tab != tab) return false;
        if (request.identifier == fAuthenticationShown && fAuthenticationPrompt.IsValid()) {
            // Its answer, Cancel, finds nothing left to answer.
            BMessage close(B_QUIT_REQUESTED);
            fAuthenticationPrompt.SendMessage(&close);
        }
        BWebKitView::AnswerAuthentication(request.identifier, nullptr, nullptr);
        return true;
    });
    std::erase_if(fPasskeyRequests, [&](const PasskeyRequest& request) {
        if (request.tab != tab) return false;
        if (request.identifier == fPasskeyShown && fPasskeyPrompt.IsValid()) {
            BMessage close(B_QUIT_REQUESTED);
            fPasskeyPrompt.SendMessage(&close);
        }
        BWebKitView::AnswerPasskeyRequest(request.identifier, -1);
        return true;
    });
    std::erase_if(fConditionalPasskeys, [&](const ConditionalPasskeys& request) {
        if (request.tab != tab) return false;
        ClosePasskeyAutofill();
        CancelAutofillFingerprint(request.identifier);
        BWebKitView::AnswerPasskeyRequest(request.identifier, -1);
        return true;
    });
}

// A page's WebAuthn request reached Summit's own authenticator: create a
// passkey, or sign in with one (#111). The engine keeps the passkeys (the
// key store's "Summit passkeys" keyring) and makes the keys and signatures;
// the user's confirmation here is all it needs.
void BrowserWindow::PasskeyRequested(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if (!identifier) return;
    if (message.HasString("security_key_state")) {
        SecurityKeyChanged(message);
        return;
    }
    if (message.GetBool("withdrawn", false)) {
        // The page aborted the request, went to another document or closed,
        // or it timed out; or a security key answered it.
        std::fprintf(stderr, "Summit: passkey request %llu withdrawn%s%s\n", static_cast<unsigned long long>(identifier),
            message.GetBool("security_key", false) ? ", answered by a security key" : "",
            message.HasString("error") ? (std::string(": ") + message.GetString("error", "")).c_str() : "");
        // A key that refused the request (it already holds a passkey the
        // site excludes, for instance): the page got an error; say why.
        if (message.GetBool("security_key", false) && message.HasString("error")) {
            auto request = std::find_if(fPasskeyRequests.begin(), fPasskeyRequests.end(),
                [&](const PasskeyRequest& request) { return request.identifier == identifier; });
            Tab* tab = request != fPasskeyRequests.end() ? FindTabByID(request->tab) : nullptr;
            if (tab) {
                tab->notice = std::string("The security key could not be used for ") + request->request.GetString("rp_id", "the site") + ": "
                    + PromptDisplayText(message.GetString("error", ""), 160);
                tab->noticeUntil = system_time() + 15 * 1000000LL;
                if (tab->id == fSelected) ShowTabStatus(*tab);
            }
        }
        std::erase_if(fPasskeyRequests, [&](const PasskeyRequest& request) { return request.identifier == identifier; });
        std::erase_if(fConditionalPasskeys, [&](const ConditionalPasskeys& request) { return request.identifier == identifier; });
        ClosePasskeyAutofill();
        CancelAutofillFingerprint(identifier);
        if (fPasskeyShown == identifier && fPasskeyPrompt.IsValid()) {
            BMessage close(B_QUIT_REQUESTED);
            fPasskeyPrompt.SendMessage(&close);
        }
        return;
    }
    BMessenger view;
    auto* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    if (!tab) {
        BWebKitView::AnswerPasskeyRequest(identifier, -1);
        return;
    }
    const bool create = message.GetBool("create", false);
    if (message.GetBool("vault_cancelled", false)) {
        BWebKitView::AnswerPasskeyRequest(identifier, -1);
        return;
    }
    // Passkey secrets are sealed (#420): with the primary password not yet
    // given, it is asked for first, then the request goes on. A passkey
    // offered in the sign-in field asks when one is chosen; a silent create
    // is declined.
    if (vault::Locked() && !message.GetBool("vault_asked", false) && !message.GetBool("conditional", false)) {
        BMessage then(message), cancelled(message);
        then.AddBool("vault_asked", true);
        cancelled.AddBool("vault_cancelled", true);
        vault::RunWhenAllowed(BMessenger(this), then, cancelled, (create ? "create a passkey for " : "sign in with a passkey to ")
            + PromptDisplayText(message.GetString("rp_id", ""), 80), false);
        return;
    }
    if (create && message.GetBool("conditional", false) && vault::Locked()) {
        BWebKitView::AnswerPasskeyRequest(identifier, -1);
        return;
    }
    if (create && message.GetBool("conditional", false)) {
        ConditionalCreateRequested(*tab, identifier, message);
        return;
    }
    if (!create && message.GetBool("conditional", false)) {
        // Offered in the sign-in field's native menu, not a sheet; the page
        // keeps waiting until a passkey is chosen there.
        ConditionalPasskeys request;
        request.identifier = identifier;
        request.tab = tab->id;
        request.site = message.GetString("rp_id", "");
        request.origin = message.GetString("origin", "");
        const char* name = nullptr;
        for (int32 i = 0; message.FindString("account_name", i, &name) == B_OK; ++i)
            request.accounts.emplace_back(name, message.GetString("account_display_name", i, ""));
        std::fprintf(stderr, "Summit: %s offers %zu passkey%s for %s in its sign-in field (request %llu)\n",
            LogAddress(message.GetString("origin", ""), Unrecorded(tab)).c_str(), request.accounts.size(), request.accounts.size() == 1 ? "" : "s",
            LogAddress(request.site, Unrecorded(tab)).c_str(), static_cast<unsigned long long>(identifier));
        fConditionalPasskeys.push_back(std::move(request));
        return;
    }
    std::fprintf(stderr, "Summit: %s asks %s a passkey for %s (request %llu)\n", LogAddress(message.GetString("origin", ""), Unrecorded(tab)).c_str(),
        create ? "to create" : "for", LogAddress(message.GetString("rp_id", ""), Unrecorded(tab)).c_str(), static_cast<unsigned long long>(identifier));
    fPasskeyRequests.push_back({identifier, tab->id, message});
    ShowPasskeyPrompt();
}

// What a security key is doing, in the sheet (B_WEBKIT_PASSKEY_REQUESTED
// "security_key_state" and "status"); empty when there is nothing to say.
static std::string SecurityKeyNote(const std::string& state, const std::string& statusField, const std::string& error, const std::string& site)
{
    // A key that failed after its PIN was taken failed all the same.
    const std::string status = state == "failed" && statusField == "pin_accepted" ? std::string() : statusField;
    if (status == "no_credentials")
        return "This security key has no passkey for " + PromptDisplayText(site, 120) + ". Try another one.";
    if (status == "pin_blocked")
        return "This security key is locked after too many wrong PINs. It must be reset before it can be used again.";
    if (status == "pin_auth_blocked")
        return "Too many wrong PINs. Remove the security key and insert it again to try again.";
    if (status == "key_store_full")
        return "This security key has no room for another passkey.";
    if (status == "pin_accepted")
        return "PIN accepted. Touch your security key.";
    if (state == "touch")
        return "Security key found. Touch it to continue.";
    if (state == "failed")
        return "The security key could not be used" + (error.empty() ? std::string(".") : " (" + PromptDisplayText(error, 120) + ").")
            + " Remove it and insert it again to try again.";
    return {};
}

// A security key of a waiting request asks something or says what it is
// doing (#111). Questions (its PIN, a new PIN, which of its passkeys) get a
// sheet of their own; the rest is a line in the sheet showing.
void BrowserWindow::SecurityKeyChanged(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    auto found = std::find_if(fPasskeyRequests.begin(), fPasskeyRequests.end(),
        [&](const PasskeyRequest& request) { return request.identifier == identifier; });
    if (found == fPasskeyRequests.end()) return;
    BMessage& request = found->request;
    const std::string state = message.GetString("security_key_state", ""), status = message.GetString("status", "");
    const std::string error = message.GetString("error", "");
    std::fprintf(stderr, "Summit: security key for passkey request %llu: %s%s%s%s%s\n", static_cast<unsigned long long>(identifier),
        state.c_str(), status.empty() ? "" : ", ", status.c_str(), error.empty() ? "" : ": ", error.c_str());
    const std::string shownState = request.GetString("key_state", "");
    std::string nextState = shownState;
    if (state == "pin" || state == "new_pin" || state == "account") {
        nextState = state;
        request.RemoveName("key_retries");
        request.RemoveName("key_wrong_pin");
        request.RemoveName("key_min_length");
        request.RemoveName("key_pin_problem");
        request.RemoveName("key_account_name");
        request.RemoveName("key_account_display_name");
        request.AddInt32("key_retries", message.GetInt32("retries", -1));
        request.AddBool("key_wrong_pin", status == "pin_invalid");
        request.AddInt32("key_min_length", message.GetInt32("min_length", 4));
        if (status == "pin_too_short") request.AddString("key_pin_problem", "The key refused that PIN as too short.");
        if (status == "pin_too_long") request.AddString("key_pin_problem", "The key refused that PIN as too long.");
        const char* name = nullptr;
        for (int32 i = 0; message.FindString("account_name", i, &name) == B_OK; ++i) {
            request.AddString("key_account_name", name);
            request.AddString("key_account_display_name", message.GetString("account_display_name", i, ""));
        }
        request.RemoveName("key_note");
    } else {
        // A wrong PIN is said in the PIN sheet the key asks for next.
        if (status == "pin_invalid" || status == "pin_too_short" || status == "pin_too_long") return;
        const std::string note = SecurityKeyNote(state, status, error, request.GetString("rp_id", ""));
        if (note.empty()) return;
        request.RemoveName("key_note");
        request.AddString("key_note", note.c_str());
        // A key that failed or locked up asks nothing more: back to the
        // first sheet.
        if (state == "failed" || status == "pin_blocked" || status == "pin_auth_blocked") nextState.clear();
    }
    request.RemoveName("key_state");
    if (!nextState.empty()) request.AddString("key_state", nextState.c_str());
    if (fPasskeyShown != identifier || !fPasskeyPrompt.IsValid()) return;
    if (nextState == shownState) {
        BMessage note(kPasskeyKeyNote);
        note.AddString("note", request.GetString("key_note", ""));
        fPasskeyPrompt.SendMessage(&note);
        return;
    }
    // Another kind of sheet: it replaces the one showing.
    fPasskeyPrompt.SendMessage(kPasskeyReplaced);
    fPasskeyPrompt = BMessenger();
    fPasskeyShown = 0;
    ShowPasskeyPrompt();
}

void BrowserWindow::ShowPasskeyPrompt()
{
    if (fPasskeyPrompt.IsValid()) return;
    fPasskeyShown = 0;
    auto found = std::find_if(fPasskeyRequests.begin(), fPasskeyRequests.end(),
        [&](const PasskeyRequest& request) { return request.tab == fSelected; });
    if (found == fPasskeyRequests.end()) return;
    const BMessage& request = found->request;
    PasskeyPrompt::Fields fields;
    fields.identifier = found->identifier;
    fields.site = request.GetString("rp_id", "");
    const std::string origin = request.GetString("origin", "");
    if (const auto scheme = origin.find("://"); scheme != std::string::npos) fields.pageHost = origin.substr(scheme + 3);
    // A frame of another site than the page asks: the sheet names the page.
    const std::string topOrigin = request.GetString("top_origin", "");
    if (const auto scheme = topOrigin.find("://"); scheme != std::string::npos) fields.topHost = topOrigin.substr(scheme + 3);
    fields.privateWindow = Unrecorded(FindTabByID(found->tab));
    fields.create = request.GetBool("create", false);
    fields.backup = fShared->Sync() && fShared->Sync()->GetStatus().BacksUpPasskeys();
    fields.securityKey = request.GetBool("security_key", false);
    // Only a security key may answer (the site asks for one).
    const bool platform = request.GetBool("platform", true);
    if (fields.create) {
        fields.kind = !platform ? PasskeyPrompt::Kind::SecurityKey
            : request.GetBool("exists", false) ? PasskeyPrompt::Kind::AlreadySaved : PasskeyPrompt::Kind::Create;
        fields.userName = request.GetString("user_name", "");
        fields.displayName = request.GetString("user_display_name", "");
        fields.replaces = request.GetBool("replaces", false);
    } else {
        const char* name = nullptr;
        for (int32 i = 0; request.FindString("account_name", i, &name) == B_OK; ++i)
            fields.accounts.emplace_back(name, request.GetString("account_display_name", i, ""));
        // No passkey of Summit's suits the site, but a security key may.
        fields.kind = !fields.accounts.empty() ? PasskeyPrompt::Kind::SignIn
            : fields.securityKey ? PasskeyPrompt::Kind::SecurityKey : PasskeyPrompt::Kind::NoPasskey;
    }
    // A security key's question, until it is answered.
    const std::string keyState = request.GetString("key_state", "");
    if (keyState == "pin") {
        fields.kind = PasskeyPrompt::Kind::SecurityKeyPin;
        fields.retries = request.GetInt32("key_retries", -1);
        fields.wrongPin = request.GetBool("key_wrong_pin", false);
    } else if (keyState == "new_pin") {
        fields.kind = PasskeyPrompt::Kind::SecurityKeyNewPin;
        fields.minimumPinLength = std::max<int32>(1, request.GetInt32("key_min_length", 4));
        fields.pinProblem = request.GetString("key_pin_problem", "");
    } else if (keyState == "account") {
        fields.kind = PasskeyPrompt::Kind::SecurityKeyAccount;
        fields.accounts.clear();
        const char* name = nullptr;
        for (int32 i = 0; request.FindString("key_account_name", i, &name) == B_OK; ++i)
            fields.accounts.emplace_back(name, request.GetString("key_account_display_name", i, ""));
    } else if (keyState == "sent") {
        // The key has its answer and works on it.
        fields.kind = PasskeyPrompt::Kind::SecurityKey;
    }
    fields.keyNote = request.GetString("key_note", "");
    auto* prompt = new PasskeyPrompt(fields, BMessenger(this));
    if (prompt->AddToSubset(this) != B_OK) {
        prompt->Quit();
        return;
    }
    // Over the page, a little above its middle, as the sign-in sheet.
    const BRect frame = Frame(), size = prompt->Frame();
    prompt->MoveTo(frame.left + (frame.Width() - size.Width()) / 2, frame.top + (frame.Height() - size.Height()) / 3);
    fPasskeyShown = found->identifier;
    fPasskeyPrompt = BMessenger(prompt);
    prompt->Show();
}

void BrowserWindow::PasskeyAnswered(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if (identifier == fPasskeyShown) {
        fPasskeyShown = 0;
        fPasskeyPrompt = BMessenger();
    }
    const auto found = std::find_if(fPasskeyRequests.begin(), fPasskeyRequests.end(),
        [&](const PasskeyRequest& request) { return request.identifier == identifier; });
    // A security key's question answered: the request goes on, and the
    // sheet says the key is at work until it answers or asks again.
    if (found != fPasskeyRequests.end() && (message.HasString("pin") || message.HasInt32("key_account"))) {
        BMessage& request = found->request;
        request.RemoveName("key_state");
        request.AddString("key_state", "sent");
        request.RemoveName("key_note");
        if (message.HasString("pin")) {
            std::fprintf(stderr, "Summit: security key PIN given for passkey request %llu\n", static_cast<unsigned long long>(identifier));
            request.AddString("key_note", "Checking the PIN…");
            BWebKitView::AnswerSecurityKey(identifier, message.GetString("pin", ""));
        } else {
            const int32 account = message.GetInt32("key_account", -1);
            std::fprintf(stderr, "Summit: security key account %d chosen for passkey request %llu\n", static_cast<int>(account),
                static_cast<unsigned long long>(identifier));
            request.AddString("key_note", "Signing in with the security key…");
            BWebKitView::AnswerSecurityKey(identifier, nullptr, account);
        }
        ShowPasskeyPrompt();
        return;
    }
    if (found != fPasskeyRequests.end()) {
        const int32 account = message.GetInt32("account", -1);
        // Verified only by a finger, as the sheet in this team reports it (#422).
        const bool verified = message.GetBool("verified", false) && !message.IsSourceRemote();
        std::fprintf(stderr, "Summit: passkey request %llu %s\n", static_cast<unsigned long long>(identifier),
            account < 0 ? "declined" : verified ? "confirmed by fingerprint" : "confirmed");
        BWebKitView::AnswerPasskeyRequest(identifier, account, verified);
        fPasskeyRequests.erase(found);
    }
    ShowPasskeyPrompt();
}

// The user went into a sign-in field marked for passkeys (autocomplete
// "webauthn") on a page whose conditional get() waits: its passkeys open in a
// native menu under the field. The page only says where the field is; the
// choice is made in the menu, which a page cannot reach.
void BrowserWindow::PasskeyFieldEntered(Tab& tab, BRect field, double pageWidth, const std::string& origin)
{
    if (tab.id != fSelected || !tab.view || !field.IsValid() || pageWidth <= 0) return;
    // Not while the passkey sheet asks (the field gets focus back under it,
    // for instance when a password manager handed a request to Summit).
    if (fPasskeyPrompt.IsValid()) return;
    // The request of the frame whose field it is (by origin): a sign-in
    // frame of another site offers that site's passkeys, the page its own.
    auto found = std::find_if(fConditionalPasskeys.rbegin(), fConditionalPasskeys.rend(),
        [&](const ConditionalPasskeys& request) { return request.tab == tab.id && request.origin == origin; });
    if (found == fConditionalPasskeys.rend() || found->accounts.empty()) return;
    // CSS pixels to the view's: page zoom and the display's scale both.
    const float scale = tab.view->Bounds().Width() / pageWidth;
    BPoint where(field.left * scale, field.bottom * scale + 2);
    where.x = std::clamp(where.x, 0.0f, tab.view->Bounds().right);
    where.y = std::clamp(where.y, 0.0f, tab.view->Bounds().bottom);
    where = tab.view->ConvertToScreen(where);
    ClosePasskeyAutofill();
    auto* list = new PasskeyAutofill(where, found->identifier, found->accounts, BMessenger(this));
    if (list->AddToSubset(this) != B_OK) {
        list->Quit();
        return;
    }
    fPasskeyAutofill = BMessenger(list);
    std::fprintf(stderr, "Summit: passkey autofill for %s with %zu passkey%s (request %llu)\n", LogAddress(found->site, Unrecorded(tab)).c_str(),
        found->accounts.size(), found->accounts.size() == 1 ? "" : "s", static_cast<unsigned long long>(found->identifier));
    list->Show();
}

// How long after a password sign-in a site may add a passkey without asking.
constexpr bigtime_t kPasswordSignInWindow = 5 * 60 * 1000000LL;

void BrowserWindow::NotePasswordSignIn(const std::string& origin, const std::string& username)
{
    if (fPrivate || origin.empty() || username.empty()) return;
    const bigtime_t now = system_time();
    std::erase_if(fPasswordSignIns, [&](const PasswordSignIn& signIn) {
        return now - signIn.when > kPasswordSignInWindow || (signIn.origin == origin && signIn.username == username);
    });
    fPasswordSignIns.push_back({origin, username, now});
    if (fPasswordSignIns.size() > 32) fPasswordSignIns.erase(fPasswordSignIns.begin());
}

// A recent sign-in with a saved password on the site the passkey is for
// (its host is the RP ID or under it), for the account the site names, or
// for the page that asks; it is used up.
bool BrowserWindow::TakePasswordSignIn(const std::string& rpID, const std::string& origin, const std::string& username)
{
    auto lower = [](std::string text) {
        for (auto& character : text) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        return text;
    };
    const bigtime_t now = system_time();
    const std::string site = lower(rpID), account = lower(username);
    auto found = std::find_if(fPasswordSignIns.begin(), fPasswordSignIns.end(), [&](const PasswordSignIn& signIn) {
        if (now - signIn.when > kPasswordSignInWindow || lower(signIn.username) != account) return false;
        std::string host = lower(RequestOrigin(signIn.origin));
        const auto scheme = host.find("://");
        if (scheme == std::string::npos) return false;
        host = host.substr(scheme + 3);
        if (const auto port = host.rfind(':'); port != std::string::npos && host.find(']') == std::string::npos) host.erase(port);
        return host == site || host.ends_with("." + site) || signIn.origin == origin;
    });
    if (found == fPasswordSignIns.end()) return false;
    fPasswordSignIns.erase(found);
    return true;
}

// A page asked to add a passkey without a prompt (create() with mediation
// "conditional", #111), as sites do right after a password sign-in. It is
// made only when the user just signed in there with a password saved in
// Summit, for the same account; otherwise it is declined quietly
// (NotAllowedError), as other browsers do. The window says when one was made.
void BrowserWindow::ConditionalCreateRequested(Tab& tab, uint64 identifier, const BMessage& message)
{
    const std::string site = message.GetString("rp_id", ""), origin = message.GetString("origin", "");
    const std::string userName = message.GetString("user_name", "");
    const bool allowed = !Unrecorded(tab) && !message.GetBool("exists", false) && !userName.empty()
        && TakePasswordSignIn(site, origin, userName);
    std::fprintf(stderr, "Summit: %s asks to add a passkey for %s without a prompt (request %llu): %s\n", LogAddress(origin, Unrecorded(tab)).c_str(),
        LogAddress(site, Unrecorded(tab)).c_str(), static_cast<unsigned long long>(identifier), allowed ? "made, after a password sign-in" : "declined, no recent password sign-in");
    BWebKitView::AnswerPasskeyRequest(identifier, allowed ? 0 : -1);
    if (!allowed) return;
    tab.notice = "Summit saved a passkey for " + site + " (" + PasskeyAccountLabel(userName, message.GetString("user_display_name", ""))
        + ") after your password sign-in. Settings › Browsing › Passwords lists it.";
    tab.noticeUntil = system_time() + 15 * 1000000LL;
    if (tab.id == fSelected) ShowTabStatus(tab);
}

void BrowserWindow::ClosePasskeyAutofill()
{
    if (fPasskeyAutofill.IsValid()) fPasskeyAutofill.SendMessage(B_QUIT_REQUESTED);
    fPasskeyAutofill = BMessenger();
}

void BrowserWindow::ConditionalPasskeyChosen(const BMessage& message)
{
    uint64 identifier = message.GetUInt64("identifier", 0);
    if (!identifier) identifier = static_cast<uint64>(message.GetInt64("identifier", 0));
    const int32 account = message.GetInt32("account", -1);
    auto found = std::find_if(fConditionalPasskeys.begin(), fConditionalPasskeys.end(),
        [&](const ConditionalPasskeys& request) { return request.identifier == identifier; });
    if (found == fConditionalPasskeys.end() || account < 0 || account >= static_cast<int32>(found->accounts.size())) return;
    std::fprintf(stderr, "Summit: passkey %d chosen in the sign-in field (request %llu)\n", static_cast<int>(account),
        static_cast<unsigned long long>(identifier));
    ClosePasskeyAutofill();
    // Sealed passkey secrets (#420): the primary password first, then the
    // choice again.
    if (vault::Locked() && !message.GetBool("vault_asked", false)) {
        BMessage then(message);
        then.AddBool("vault_asked", true);
        vault::RunWhenAllowed(BMessenger(this), then, BMessage(), "sign in to " + PromptDisplayText(found->site, 80) + " with a passkey", false);
        return;
    }
    // A finger the reader knows confirms the choice, in the system's
    // fingerprint window (there is no sheet here); the page waits on. Without
    // a reader, or when it cannot be asked, the choice is the confirmation.
    if (fingerprint::Available()) {
        CancelAutofillFingerprint(fAutofillFingerprint.identifier);
        const std::string reason = "sign in to " + PromptDisplayText(found->site, 120) + " with a passkey";
        const int32 request = fingerprint::Verify(BMessenger(this), reason.c_str(), true, 2 * 60 * 1000000LL);
        if (request >= 0) {
            fAutofillFingerprint = {request, identifier, account};
            return;
        }
        std::fprintf(stderr, "Summit: the fingerprint reader cannot confirm the passkey: %s\n", strerror(request));
    }
    BWebKitView::AnswerPasskeyRequest(identifier, account);
    fConditionalPasskeys.erase(found);
}

void BrowserWindow::CancelAutofillFingerprint(uint64 identifier)
{
    if (fAutofillFingerprint.request < 0 || fAutofillFingerprint.identifier != identifier) return;
    fingerprint::Cancel(fAutofillFingerprint.request);
    fAutofillFingerprint = {};
}

// The fingerprint reader's answer for a passkey chosen in the autofill: it
// signs in when the finger was known; otherwise the page waits on, and the
// passkey may be chosen again.
void BrowserWindow::AutofillFingerprintEvent(const BMessage& message)
{
    if (message.GetInt32("event", 0) != fingerprint::kDone || fAutofillFingerprint.request < 0
        || message.GetInt32("request", -1) != fAutofillFingerprint.request || !fingerprint::FromServer(message))
        return;
    const AutofillFingerprint chosen = fAutofillFingerprint;
    fAutofillFingerprint = {};
    const status_t status = message.GetInt32("status", B_ERROR);
    auto found = std::find_if(fConditionalPasskeys.begin(), fConditionalPasskeys.end(),
        [&](const ConditionalPasskeys& request) { return request.identifier == chosen.identifier; });
    std::fprintf(stderr, "Summit: fingerprint for passkey request %llu: %s\n", static_cast<unsigned long long>(chosen.identifier),
        status == B_OK ? "recognized" : strerror(status));
    if (found == fConditionalPasskeys.end()) return;
    if (status == B_OK) {
        BWebKitView::AnswerPasskeyRequest(chosen.identifier, chosen.account, true);
        fConditionalPasskeys.erase(found);
        return;
    }
    if (status == B_CANCELED) return;
    if (Tab* tab = FindTabByID(found->tab)) {
        tab->notice = status == fingerprint::kNoMatch ? "Your fingerprint was not recognized, so the passkey was not used."
                                                      : "The fingerprint reader did not confirm the passkey, so it was not used.";
        tab->noticeUntil = system_time() + 10 * 1000000LL;
        if (tab->id == fSelected) ShowTabStatus(*tab);
    }
}

void BrowserWindow::PasskeysChanged(const BMessage& message)
{
    BMessenger view;
    auto* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    const std::string site = message.GetString("rp_id", "");
    std::vector<std::string> parts;
    auto count = [&](const char* field, const char* verb) {
        const int32 number = message.GetInt32(field, 0);
        if (number > 0) parts.push_back(std::string(verb) + " " + std::to_string(number) + (number == 1 ? " passkey" : " passkeys"));
    };
    // Hidden: the site no longer accepts them; they come back if it lists
    // them again.
    count("removed", "removed");
    count("hidden", "hid");
    count("restored", "showed again");
    count("renamed", "renamed the account of");
    if (parts.empty()) return;
    std::string notice = "The site " + site;
    for (size_t i = 0; i < parts.size(); ++i) notice += (i ? ", " : " ") + parts[i];
    notice += " (Settings › Browsing › Passwords).";
    if (!fPrivate) std::fprintf(stderr, "Summit: %s\n", notice.c_str());
    if (!tab) return;
    tab->notice = notice;
    tab->noticeUntil = system_time() + 15 * 1000000LL;
    if (tab->id == fSelected) ShowTabStatus(*tab);
}
}
#endif
