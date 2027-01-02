#include "Browser.h"
#include "Downloads.h"
#include "MainThread.h"
#include "core/LoadError.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKURLRequest.h>

// HTTPS-Only (#343): always in Tor windows, in the others when Preferences or
// the site's own choice ask for it (#949). Which address loads instead is
// decided in src/core/HttpsOnly.h; docs/tor-windows.md. And names typed without a scheme.
namespace summit::win {
namespace {
constexpr auto kContinue = "http-continue";
}

bool Application::siteHttpsOnly(const std::string& url) const
{
    const auto site = url.starts_with("http://") || url.starts_with("https://") ? CrossSiteCookieSite(url) : std::string();
    if (site.empty()) return false;
    const auto shields = profile.ShieldChoices(site).shields;
    return shields.httpsOnly || (profile.httpsOnly && !shields.httpsOnlyOff);
}

// A name typed without a scheme goes the way of an http link: the engine tries
// https first and http when that fails (#1016). A host that has had https stays
// on it; its failure page offers http. HTTPS-Only asks before http anyway.
std::string Window::typedAddress(const summit::Address& address, std::string& offer) const
{
    const auto http = AddressToLoad(address, true);
    if (http == address.url || tor || app.siteHttpsOnly(http)) return http;
    const auto host = wide(AddressHost(http));
    wchar_t ascii[256];
    const int length = IdnToAscii(0, host.c_str(), int(host.size()), ascii, int(std::size(ascii)));
    if (!app.profile.OpenedOverHttps(length > 0 ? "https://" + utf8({ ascii, size_t(length) }) : address.url)) return http;
    offer = http;
    return address.url;
}

BrowsingKind Tab::kind() const { return BrowsingKindOf(apart(), window.tor); }

// The https address to load in place of url; empty to load url as it is.
std::string Tab::overHttps(const std::string& url) const
{
    return window.app.httpsOnly.AddressInstead(url, kind(), window.tor || window.app.siteHttpsOnly(url)).value_or("");
}

void Tab::startFile(const std::string& url)
{
    window.app.downloads->startSecure(std::make_shared<SecureFile>(url, kind(), true), record.url, offTheRecord, container);
}

// A link, a script or a redirect to an http address: its https one comes, or
// the page that asks first.
bool Tab::sentOverHttps(WKNavigationActionRef action)
{
    const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    if (frame && !WKFrameInfoGetIsMainFrame(frame.get())) return false;
    const auto request = adopt(WKNavigationActionCopyRequest(action));
    const auto url = urlString(adopt(WKURLRequestCopyURL(request.get())).get());
    // A link, a form, Back or Reload starts anew; the engine's own step back
    // to the http address does not, and comes without anything pressed.
    if (window.lastInput > httpsSentAt) httpsRounds.Reset();
    const auto secure = overHttps(url);
    if (secure.empty()) return false;
    const auto method = adopt(WKURLRequestCopyHTTPMethod(request.get()));
    const bool added = !frame, behind = added && window.backgroundClick(action);
    // A form is not sent, and not made a plain request.
    const bool ask = (method && string(method.get()) != L"GET") || (!added && !httpsRounds.Another(secure));
    if (behind) window.lastClick = {};
    onMain([id = id, url, secure, ask, added, behind] {
        auto* tab = tabWithID(id);
        if (!tab || tab->window.closing) return;
        if (ask) tab->offerHttp(url);
        else if (added) tab->window.open({ url }, !behind, nullptr, tab); // navigate() sends it over https
        else {
            // navigate() is for another load; this one goes on.
            const auto rounds = tab->httpsRounds;
            tab->navigate(secure, true);
            tab->httpsRounds = rounds;
            tab->httpsSent = secure;
            tab->httpsSentAt = GetTickCount64();
        }
    });
    return true;
}

// The page in place of an http address, with a way on to it in the notice bar.
void Tab::offerHttp(const std::string& url)
{
    if (page) WKPageStopLoading(page);
    record.url = url;
    explainHttpsOnly(url);
    showFailure();
}

void Tab::explainHttpsOnly(const std::string& url)
{
    httpsSent.clear();
    httpOffer = url.starts_with("https:") ? "http:" + url.substr(6) : url;
    const auto text = DescribeLoadFailure(LoadFailure::HttpsOnly, url, {});
    errorTitle = wide(text.title);
    error = wide(text.explanation);
    errorDetail.clear();
    unverified = offline = false;
}

std::optional<TranslationNotice> Window::httpNotice() const
{
    const auto* current = tab();
    if (!current || !current->failed || current->httpOffer.empty()) return std::nullopt;
    if (!tor && !app.siteHttpsOnly(current->httpOffer)) return TranslationNotice { "This page can be opened over http, without a secure connection.", { { "Continue to the http Page", kContinue } } };
    return TranslationNotice { "This page can be opened without a secure connection. Summit then allows http on " + LoadFailureHost(current->httpOffer)
            + (tor ? " until the last Tor window closes." : current->apart() ? " until the last private window closes." : " until Summit is closed."),
        { { "Continue to the http Page", kContinue } } };
}

bool Window::httpCommand(const std::string& command)
{
    auto* current = tab();
    if (command != kContinue || !current || !current->failed || current->httpOffer.empty()) return false;
    const auto url = std::exchange(current->httpOffer, {});
    if (tor || app.siteHttpsOnly(url)) app.httpsOnly.Allow(url, current->kind());
    current->navigate(url);
    noticeChanged(*current);
    return true;
}
}
