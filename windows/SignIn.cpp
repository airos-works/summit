#include "SignIn.h"
#include "MainThread.h"
#include "Menu.h"
#include <WebKit/WKAuthenticationDecisionListener.h>
#include <WebKit/WKCredential.h>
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
}

void SignIns::asked(Tab& tab, WKAuthenticationChallengeRef challenge)
{
    auto request = requestOf(challenge);
    if (!request) return refuse(challenge);
    // The engine does not count a proxy's refusals.
    if (const auto tried = fTried.find(tab.id); tried != fTried.end() && SameSpace(tried->second.first, *request)) request->failed = true;
    if (request->proxy && request->failed && !tab.window.privateMode) tab.window.app.signedInAtProxy(proxyServer(*request), std::nullopt);
    const auto refused = std::ranges::any_of(fRefused, [&](const auto& item) { return item.tab == tab.id && SameSpace(item.request, *request); });
    const auto going = urlString(adopt(WKPageCopyProvisionalURL(tab.page)).get());
    // A link preview has no place for a question.
    if (refused || !Application::shared->findTab(tab.id) || !(Asks(*request, going) || Asks(*request, tab.arrivedURL()))) return refuse(challenge);
    WKRetain(challenge);
    fWaiting.push_back({ tab.id, *request, adopt(challenge) });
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
    if (found != fWaiting.end()) ask(window, found->tab, found->request);
}

void SignIns::ask(Window& window, int64_t tab, httpsignin::Request request)
{
    std::vector<FormField> fields { { L"&Name", L"", L"" }, { L"&Password", L"", L"" } };
    fields[1].secret = true;
    if (const auto known = fAddress.find(tab); known != fAddress.end() && Fills(known->second, request)) {
        fields[0].value = wide(known->second.user);
        fields[1].value = wide(known->second.password);
        fields[1].start = !known->second.user.empty();
    }
    if (const auto tried = fTried.find(tab); request.failed && tried != fTried.end() && SameSpace(tried->second.first, request)) {
        fields[0].value = tried->second.second;
        fields[1].start = !fields[0].value.empty();
    }
    auto text = wide(httpsignin::Heading(request));
    for (const auto& line : httpsignin::Lines(request)) text += L"\n\n" + wide(line);
    const bool ordinary = !window.privateMode && !window.tor;
    fShown = tab;
    const auto answer = askForm(window.hwnd, L"Sign in", fields, L"Sign in", text, &fDialog);
    fShown = 0;
    // The dialog ran the message loop: the tab may be gone, and its questions.
    std::vector<Waiting> same;
    std::erase_if(fWaiting, [&](auto& item) {
        if (item.tab != tab || !SameSpace(item.request, request)) return false;
        same.push_back(std::move(item));
        return true;
    });
    if (!answer && !same.empty()) fRefused.push_back({ tab, request, GetTickCount64() });
    if (answer && !same.empty()) fTried[tab] = { request, (*answer)[0] };
    if (answer && !same.empty() && request.proxy && ordinary && Application::shared)
        Application::shared->signedInAtProxy(proxyServer(request), std::pair { utf8((*answer)[0]), utf8((*answer)[1]) });
    for (const auto& item : same) {
        if (!answer) {
            refuse(item.challenge.get());
            continue;
        }
        auto credential = adopt(WKCredentialCreate(wkString((*answer)[0]).get(), wkString((*answer)[1]).get(), kWKCredentialPersistenceForSession));
        WKAuthenticationDecisionListenerUseCredential(WKAuthenticationChallengeGetDecisionListener(item.challenge.get()), credential.get());
    }
    onMain([] {
        for (const auto& window : Application::shared->windows)
            if (Application::shared->signIns && GetForegroundWindow() == window->hwnd) return Application::shared->signIns->show(*window);
    });
}

void SignIns::started(const Tab& tab)
{
    std::erase_if(fRefused, [&](const auto& item) { return item.tab == tab.id && item.at < tab.window.lastInput; });
    ended(tab.id);
}

void SignIns::arrived(int64_t tab)
{
    fTried.erase(tab);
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

void SignIns::ended(int64_t tab)
{
    std::vector<Waiting> gone;
    std::erase_if(fWaiting, [&](auto& item) {
        if (item.tab != tab) return false;
        gone.push_back(std::move(item));
        return true;
    });
    for (const auto& item : gone) refuse(item.challenge.get());
    if (fShown == tab && fDialog) PostMessageW(fDialog, WM_COMMAND, IDCANCEL, 0);
}

void SignIns::fill(const Tab& tab, httpsignin::AddressSignIn taken) { fAddress[tab.id] = std::move(taken); }
}
