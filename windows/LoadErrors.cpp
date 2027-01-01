#include "Browser.h"
#include "SiteWarnings.h"
#include "Paint.h"
#include "core/LoadError.h"
#include <curl/curl.h>
#include <iphlpapi.h>

// What a tab shows when its page could not be loaded: the texts are those of
// every Summit (src/core/LoadError.h).
namespace summit::win {
namespace {
// Whether a network with an address is there; asks nothing outside.
bool networkIsUp()
{
    ULONG size = 16 * 1024;
    std::vector<BYTE> buffer;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; result == ERROR_BUFFER_OVERFLOW && tries < 4; ++tries) {
        buffer.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME,
            nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    }
    if (result == ERROR_NO_DATA) return false;
    if (result != NO_ERROR) return true; // not known: the failure says it
    for (auto* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* own = adapter->FirstUnicastAddress; own; own = own->Next) {
            const auto* address = own->Address.lpSockaddr;
            // Not those that a computer gives itself.
            if (address->sa_family == AF_INET) {
                const auto number = ntohl(reinterpret_cast<const sockaddr_in*>(address)->sin_addr.s_addr);
                if (number >> 16 != 0xA9FE) return true;
            } else if (address->sa_family == AF_INET6 && !IN6_IS_ADDR_LINKLOCAL(&reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr))
                return true;
        }
    }
    return false;
}

bool thisComputer(const std::string& host)
{
    return host == "localhost" || host.ends_with(".localhost") || host.starts_with("127.") || host == "::1";
}

UINT_PTR networkTimer = 0;
bool networkWasUp = false;

// While a tab waits for the network. Up for two looks in a row: an adapter
// has its address a moment before the name server answers.
void CALLBACK lookAtNetwork(HWND, UINT, UINT_PTR, DWORD)
{
    std::vector<Tab*> waiting;
    if (auto* app = Application::shared)
        for (auto& window : app->windows)
            for (auto& tab : window->tabs)
                if (!window->closing && tab->failed && tab->offline) waiting.push_back(tab.get());
    const bool up = !waiting.empty() && networkIsUp();
    if (waiting.empty() || (up && networkWasUp)) {
        KillTimer(nullptr, std::exchange(networkTimer, 0));
        for (auto* tab : waiting) {
            tab->offline = false;
            tab->reload(false, LoadStart::Summit);
        }
    }
    networkWasUp = up;
}
}

void Tab::explainFailure(const std::string& domain, int code, const std::string& url, const std::wstring& description)
{
    const auto host = LoadFailureHost(url);
    auto failure = ClassifyLoadFailure(domain, code);
    httpOffer.clear();
    // Not over its certificate: that page has no way on.
    if (url == httpsSent && !(domain == "CurlErrorDomain" && code == CURLE_PEER_FAILED_VERIFICATION)) return explainHttpsOnly(url);
    httpsSent.clear();
    const bool local = thisComputer(host);
    offline = domain == "CurlErrorDomain" && failure != LoadFailure::Secure && !window.tor && !local && !networkIsUp();
    if (offline) {
        failure = LoadFailure::Offline;
        networkWasUp = false;
        if (!networkTimer) networkTimer = SetTimer(nullptr, 0, 1500, lookAtNetwork);
    } else if (window.tor) {
        // Not a proxy the person set.
        if (failure == LoadFailure::ByProxy) failure = LoadFailure::Refused;
    } else {
        const auto& proxy = window.privateMode && window.app.profile.OwnPrivateProxy() ? window.app.profile.privateProxy : window.app.proxyApplied;
        failure = LoadFailureThrough(network::ProxyFor(proxy, url).value_or(""), failure);
    }
    const auto text = DescribeLoadFailure(failure, url, {});
    errorTitle = wide(text.title);
    error = wide(text.explanation);
    unverified = domain == "CurlErrorDomain" && code == CURLE_PEER_FAILED_VERIFICATION;
    if (unverified) explainCertificate(url);
    else if (failure == LoadFailure::Secure || failure == LoadFailure::Other) errorDetail = description;
    else errorDetail.clear();
    // Typed without a scheme, and https because the host has had it (#1016).
    if (auto http = std::exchange(typedHttp, {}); !http.empty() && !unverified && AddressToTryAgain(http, url) == http
        && (failure == LoadFailure::Refused || failure == LoadFailure::Reset || failure == LoadFailure::TimedOut || failure == LoadFailure::Secure || failure == LoadFailure::Other)) {
        error += L" " + wide(KnownSecureText(host));
        httpOffer = std::move(http);
    }
}

std::wstring Tab::failureText() const
{
    auto text = errorTitle + L". " + error;
    if (!errorDetail.empty()) text += L" " + errorDetail;
    return text;
}

std::wstring tryAgainWith(const wchar_t* words)
{
    const auto keys = shortcutFor("reload");
    return keys.empty() ? L"Press Reload " + std::wstring(words) : L"Press " + keys + L" " + words;
}

// From x 0 to width, in the middle of the page. Returns what it takes.
RECT Window::paintFailure(HDC buffer, const Colors& given, const Tab& shown, int top, int bottom, int width)
{
    const int side = std::min(px(22), width / 10), room = std::max(1, std::min(width - 2 * side, px(640)));
    // Off the record (#902), a form that is not sent again (#912) or a missing container (#1382): no danger.
    const bool question = shown.warning && shown.warning->question(), danger = shown.warning && !question;
    // A warning (#901) is red, unless the person chose the colours of Windows.
    const bool red = danger && !highContrast;
    auto color = given;
    if (red) {
        color.ink = color.soft = color.accent = RGB(255, 255, 255);
        Painter { buffer }.fill({ 0, top, width, bottom }, RGB(162, 28, 28));
    }
    const auto detail = shown.errorDetail.empty() ? std::wstring() : L"(" + shown.errorDetail + L")";
    const struct { HFONT face; COLORREF ink; const std::wstring text; int after; } parts[] {
        { largeFont, color.ink, shown.errorTitle, px(14) }, { font, color.soft, shown.error, px(10) }, { smallFont, color.soft, detail, px(10) },
        { smallFont, color.accent, question ? std::wstring() : danger ? std::wstring(L"Checked against lists kept on this computer (Settings → Privacy)")
            : tryAgainWith(L"to try again"), 0 } };
    constexpr UINT format = DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL;
    auto each = [&](int y, bool paint) {
        for (const auto& part : parts) {
            if (part.text.empty()) continue;
            SelectObject(buffer, part.face);
            RECT place { 0, 0, room, 0 };
            DrawTextW(buffer, part.text.c_str(), int(part.text.size()), &place, format | DT_CALCRECT);
            if (paint) {
                SetTextColor(buffer, part.ink);
                RECT at { (width - room) / 2, y, (width + room) / 2, y + place.bottom };
                DrawTextW(buffer, part.text.c_str(), int(part.text.size()), &at, format);
            }
            y += place.bottom + part.after;
        }
        return y;
    };
    const int height = each(0, false), start = std::max(top + px(12), top + (bottom - top - height) * 2 / 5);
    SetBkMode(buffer, TRANSPARENT);
    each(start, true);
    return { (width - room) / 2, start, (width + room) / 2, std::min(bottom, start + height) };
}
}
