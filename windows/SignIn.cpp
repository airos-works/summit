#include "SignIn.h"
#include "MainThread.h"
#include "Menu.h"
#include "core/Protocol.h"
#include <WebKit/WKAuthenticationDecisionListener.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKProtectionSpace.h>

// The question for a name and password (#800). Its rules and words are in
// core/HttpSignIn.h.
namespace summit::win {
namespace {
void refuse(WKAuthenticationChallengeRef challenge)
{
    // The server's own page shows.
    WKAuthenticationDecisionListenerRejectProtectionSpaceAndContinue(WKAuthenticationChallengeGetDecisionListener(challenge));
}

// As network::ProxyServer has it.
std::string proxyServer(const httpsignin::Request& request)
{
    auto host = request.host;
    std::ranges::transform(host, host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (host.find(':') != host.npos && !host.starts_with('[')) host = "[" + host + "]";
    return host + ":" + std::to_string(request.port);
}

std::optional<httpsignin::Request> requestOf(WKAuthenticationChallengeRef challenge)
{
    const auto space = WKAuthenticationChallengeGetProtectionSpace(challenge);
    const auto scheme = WKProtectionSpaceGetAuthenticationScheme(space);
    // Not certificates: the engine's own answer to those stands.
    if (scheme != kWKProtectionSpaceAuthenticationSchemeDefault && scheme != kWKProtectionSpaceAuthenticationSchemeHTTPBasic
        && scheme != kWKProtectionSpaceAuthenticationSchemeHTTPDigest && scheme != kWKProtectionSpaceAuthenticationSchemeNTLM
        && scheme != kWKProtectionSpaceAuthenticationSchemeNegotiate) return std::nullopt;
    const auto type = WKProtectionSpaceGetServerType(space);
    httpsignin::Request request;
    request.host = utf8(string(adopt(WKProtectionSpaceCopyHost(space)).get()));
    request.port = WKProtectionSpaceGetPort(space);
    request.realm = utf8(string(adopt(WKProtectionSpaceCopyRealm(space)).get()));
    request.proxy = WKProtectionSpaceGetIsProxy(space);
    request.secure = type == kWKProtectionSpaceServerTypeHTTPS || type == kWKProtectionSpaceProxyTypeHTTPS;
    request.basic = scheme == kWKProtectionSpaceAuthenticationSchemeDefault || scheme == kWKProtectionSpaceAuthenticationSchemeHTTPBasic;
    request.failed = WKAuthenticationChallengeGetPreviousFailureCount(challenge) > 0;
    return request;
}

std::string goingTo(const Tab& tab)
{
    return urlString(adopt(WKPageCopyProvisionalURL(tab.page)).get());
}

bool sameSession(const Window& a, const Window& b) { return a.privateMode == b.privateMode && a.tor == b.tor; }

void use(WKAuthenticationChallengeRef challenge, WKCredentialRef credential)
{
    WKAuthenticationDecisionListenerUseCredential(WKAuthenticationChallengeGetDecisionListener(challenge), credential);
}
}

void SignIns::asked(Tab& tab, WKAuthenticationChallengeRef challenge)
{
    auto request = requestOf(challenge);
    if (!request) return refuse(challenge);
    // The engine does not count a proxy's refusals.
    if (const auto tried = fTried.find(tab.id); tried != fTried.end() && SameSpace(tried->second.request, *request)) {
        request->failed = true;
        tried->second.credential = {};
    }
    if (request->proxy && request->failed && !tab.window.privateMode) tab.window.app.signedInAtProxy(proxyServer(*request), std::nullopt);
    const auto refused = std::ranges::any_of(fRefused, [&](const auto& item) { return item.tab == tab.id && SameSpace(item.request, *request); });
    const auto going = goingTo(tab);
    // A link preview has no place for a question.
    if (refused || !Application::shared->findTab(tab.id) || !(Asks(*request, going) || Asks(*request, tab.arrivedURL()))) return refuse(challenge);
    WKRetain(challenge);
    fWaiting.push_back({ tab.id, *request, ProtocolOrigin(going.empty() ? tab.arrivedURL() : going), adopt(challenge) });
    // Not from inside the engine's call.
    onMain([id = tab.id] {
        auto* tab = Application::shared->findTab(id);
        if (tab && Application::shared->signIns) Application::shared->signIns->show(tab->window);
    });
}

void SignIns::show(Window& window)
{
    if (fDialog || fShown || window.closing || IsIconic(window.hwnd) || !IsWindowEnabled(window.hwnd) || !window.tab()) return;
    const auto found = std::ranges::find(fWaiting, window.tab()->id, &Waiting::tab);
    if (found != fWaiting.end()) return ask(window, found->tab, found->request);
    if (const auto* other = holding(window)) ask(window, other->tab, other->request, window.tab()->id);
}

// The question of another tab whose answer the tab in front needs first.
const SignIns::Waiting* SignIns::holding(Window& window)
{
    const auto& tab = *window.tab();
    if (fWaiting.empty() || !tab.provisional) return nullptr;
    // It may get its own in a moment, or go on to another server.
    if (GetTickCount64() - std::max(tab.provisional, fFreed) < 1500) return look(), nullptr;
    const auto origin = ProtocolOrigin(goingTo(tab));
    const auto found = std::ranges::find_if(fWaiting, [&](const Waiting& item) {
        const auto* asking = Application::shared->findTab(item.tab);
        if (!asking || !sameSession(asking->window, window)) return false;
        const auto& request = item.request;
        const auto server = request.proxy ? item.origin : ProtocolOrigin((request.secure ? "https://" : "http://") + proxyServer(request));
        return !server.empty() && server == origin;
    });
    if (found == fWaiting.end()) return look(), nullptr;
    return &*found;
}

void SignIns::look()
{
    if (fTimer) return;
    fTimer = SetTimer(nullptr, 0, 1500, [](HWND, UINT, UINT_PTR timer, DWORD) {
        KillTimer(nullptr, timer);
        if (!Application::shared || !Application::shared->signIns) return;
        auto& self = *Application::shared->signIns;
        self.fTimer = 0;
        for (const auto& window : Application::shared->windows)
            if (window->hwnd == GetForegroundWindow()) return self.show(*window);
    });
}

std::vector<SignIns::Waiting> SignIns::take(const std::function<bool(const Waiting&)>& wanted)
{
    std::vector<Waiting> taken;
    std::erase_if(fWaiting, [&](auto& item) {
        if (!wanted(item)) return false;
        taken.push_back(std::move(item));
        return true;
    });
    return taken;
}

void SignIns::ask(Window& window, int64_t tab, httpsignin::Request request, int64_t behind)
{
    std::vector<FormField> fields { { L"&Name", L"", L"" }, { L"&Password", L"", L"" } };
    fields[1].secret = true;
    if (const auto known = fAddress.find(tab); known != fAddress.end() && Fills(known->second, request)) {
        fields[0].value = wide(known->second.user);
        fields[1].value = wide(known->second.password);
        fields[1].start = !known->second.user.empty();
    }
    if (const auto tried = fTried.find(tab); request.failed && tried != fTried.end() && SameSpace(tried->second.request, request)) {
        fields[0].value = tried->second.name;
        fields[1].start = !fields[0].value.empty();
    }
    auto text = wide(httpsignin::Heading(request));
    for (const auto& line : httpsignin::Lines(request)) text += L"\n\n" + wide(line);
    const bool ordinary = !window.privateMode && !window.tor;
    fShown = tab;
    fBehind = behind;
    fWithdrawn = fAgain = false;
    const auto answer = askForm(window.hwnd, L"Sign in", fields, L"Sign in", text, &fDialog);
    fShown = fBehind = 0;
    // The dialog ran the message loop: the tab may be gone, and its questions.
    const auto of = [&](int64_t id) {
        return [&, id](const Waiting& item) { return item.tab == id && SameSpace(item.request, request); };
    };
    // The tab in front has got its own in the meantime.
    if (behind && std::ranges::any_of(fWaiting, of(behind))) tab = behind;
    if (answer) {
        const auto credential = adopt(WKCredentialCreate(wkString((*answer)[0]).get(), wkString((*answer)[1]).get(), kWKCredentialPersistenceForSession));
        if (const auto same = take(of(tab)); !same.empty()) {
            WKRetain(credential.get());
            fTried[tab] = { request, (*answer)[0], adopt(credential.get()) };
            if (request.proxy && ordinary && Application::shared)
                Application::shared->signedInAtProxy(proxyServer(request), std::pair { utf8((*answer)[0]), utf8((*answer)[1]) });
            for (const auto& item : same) use(item.challenge.get(), credential.get());
            if (auto* front = fAgain && Application::shared ? Application::shared->findTab(behind) : nullptr; front && front->failed) front->reload(false, LoadStart::Summit);
        }
    } else if (!fWithdrawn) {
        const auto same = take(of(tab));
        if (!same.empty()) fRefused.push_back({ tab, request, GetTickCount64() });
        for (const auto& item : same) refuse(item.challenge.get());
        // The tab in front may ask itself now: a connection is free.
        if (behind) fFreed = GetTickCount64();
    }
    onMain([] {
        for (const auto& window : Application::shared->windows)
            if (Application::shared->signIns && GetForegroundWindow() == window->hwnd) return Application::shared->signIns->show(*window);
    });
}

void SignIns::started(const Tab& tab)
{
    std::erase_if(fRefused, [&](const auto& item) { return item.tab == tab.id && item.at < tab.window.lastInput; });
    if (const auto tried = fTried.find(tab.id); tried != fTried.end()) tried->second.credential = {};
    ended(tab.id);
    if (!fWaiting.empty()) look();
}

void SignIns::arrived(int64_t tab)
{
    // The server took the answer: the other tabs that wait for one need not ask.
    if (const auto tried = fTried.extract(tab); tried && tried.mapped().credential) {
        const auto* from = Application::shared->findTab(tab);
        for (const auto& item : take([&](const Waiting& item) {
                 const auto* asking = Application::shared->findTab(item.tab);
                 return from && asking && item.tab != tab && !item.request.failed && SameSpace(item.request, tried.mapped().request) && sameSession(asking->window, from->window);
             })) use(item.challenge.get(), tried.mapped().credential.get());
    }
    fAddress.erase(tab);
    ended(tab);
}

void SignIns::closed(int64_t tab)
{
    fTried.erase(tab);
    fAddress.erase(tab);
    std::erase_if(fRefused, [&](const auto& item) { return item.tab == tab; });
    ended(tab);
}

void SignIns::ended(int64_t tab, bool failed)
{
    for (const auto& item : take([&](const Waiting& item) { return item.tab == tab; })) refuse(item.challenge.get());
    // A tab without a connection gives up after a minute. The question stays
    // for whoever is typing, and the tab loads again with the answer.
    if (failed && fBehind == tab) fAgain = true;
    else if ((fShown == tab || fBehind == tab) && fDialog) {
        fWithdrawn = true;
        PostMessageW(fDialog, WM_COMMAND, IDCANCEL, 0);
    }
}

void SignIns::fill(const Tab& tab, httpsignin::AddressSignIn taken) { fAddress[tab.id] = std::move(taken); }
}
