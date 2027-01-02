// What a click on the address field's lock opens (#937): the connection of the
// page and its certificate, what was blocked, this site's own choices and
// permissions, and Forget This Site. It offers the choices that Windows
// follows; src/core/Profile.h (SiteShieldChoices) has what each one means.
// docs/windows.md.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "Browser.h"
#include "Certificates.h"
#include "Clearing.h"
#include "Containers.h"
#include "DialogLook.h"
#include "Downloads.h"
#include "MainThread.h"
#include "OwnPages.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "Script.h"
#include "SinceLastVisit.h"
#include "Sync.h"
#include "core/Address.h"
#include "core/Connection.h"
#include "core/ContentBlockerService.h"
#include "core/ExtensionPrivacy.h"
#include "core/LiveFolders.h"
#include "core/PrivacyStats.h"
#include "core/Protocol.h"
#include <commctrl.h>
#include <wincrypt.h>
#include <windowsx.h>
#include <nlohmann/json.hpp>
#include <WebKit/WKArray.h>
#include <WebKit/WKData.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKString.h>

// engine/windows/site-panel.patch.
extern "C" {
__declspec(dllimport) WKArrayRef WKSummitCopyCertificateChain(WKPageRef);
__declspec(dllimport) uint64_t WKSummitPageIdentifier(WKPageRef);
__declspec(dllimport) void WKSummitSetExtensionsOffForSite(WKStringRef, bool off);
__declspec(dllimport) void WKSummitForgetSite(WKWebsiteDataStoreRef, WKStringRef site, void* context, void (*done)(void*));
__declspec(dllimport) void webkit_summit_content_blocker_set_site_policy(const char*, const char*, int32_t);
__declspec(dllimport) void webkit_summit_content_blocker_set_event_handler(void (*)(uint64_t page, const char* kind, const char* url, const char* list,
    const char* type, const char* cname, const char* pageURL, void*), void*);
}

namespace summit::win {
namespace {
// The site a page's choices are kept for: its host, of web pages only.
std::string siteOf(const Tab& tab)
{
    const auto& url = tab.record.url;
    return url.starts_with("https://") || url.starts_with("http://") ? CrossSiteCookieSite(url) : std::string();
}

// Frames of the site in another site's page go too, and come back afterwards;
// what lies in a frame of a third site is out of reach. Linux's scripts
// (linux/common/SiteStopping.cpp) in a form that answers at once.
constexpr const wchar_t* kFrameWorld = L"summit-site-stop";
constexpr std::string_view kStopFrames = R"JS((site => {
  const ofSite = address => {
    try { const host = new URL(address).hostname; return host === site || host.endsWith('.' + site); } catch { return false; }
  };
  const found = [];
  const look = page => {
    for (const frame of page.querySelectorAll('iframe, frame')) {
      if (ofSite(frame.src)) found.push([frame, frame.src]);
      else {
        let inner = null;
        try { inner = frame.contentDocument; } catch { }
        if (inner) look(inner);
      }
    }
  };
  look(document);
  globalThis.summitStopped = found;
  for (const [frame] of found) if (frame.contentWindow) frame.contentWindow.location.replace('about:blank');
  return String(found.length);
}))JS";
constexpr std::string_view kLoadFrames = R"JS((() => {
  for (const [frame, address] of globalThis.summitStopped ?? []) if (frame.src === address) frame.src = address;
  delete globalThis.summitStopped;
  return '';
})())JS";

void inOtherPages(Application& app, const std::string& script)
{
    for (const auto& window : app.windows) {
        if (window->privateMode || window->tor) continue;
        for (const auto& tab : window->tabs) if (tab->page && !tab->apart() && !siteOf(*tab).empty()) askWorld(*tab, kFrameWorld, script, [](Tab&, std::optional<std::string>) { });
    }
}

bool blockingOff(const Application& app, bool privateMode)
{
    return ContentBlockingInForce(app.profile, privateMode) == "off";
}

std::string blockedText(const Tab& tab, const std::string& site)
{
    const auto& profile = tab.window.app.profile;
    const bool ordinary = !tab.unrecorded();
    const auto choices = ordinary ? profile.ShieldChoices(site) : SiteShieldChoices {};
    if (choices.shields.compatibility) return "Compatibility mode: nothing is blocked and no extension runs on this site.";
    if (choices.shields.off) return "Shields are down: nothing is blocked on this site.";
    if (choices.blockerOff) return "Trackers and ads are not blocked on this site.";
    if (blockingOff(tab.window.app, !ordinary)) return "Blocking trackers and ads is off in Settings.";
    const auto& seen = tab.protections;
    const auto count = seen.Stopped();
    std::string text = !count ? "Nothing was blocked on this page."
        : std::to_string(count) + (count == 1 ? " tracker or ad blocked on this page." : " trackers and ads blocked on this page.");
    if (seen.cookieNoticeHidden) text += " A cookie notice was hidden.";
    return text;
}

std::wstring nameOf(CERT_NAME_BLOB& name)
{
    const auto size = CertNameToStrW(X509_ASN_ENCODING, &name, CERT_X500_NAME_STR | CERT_NAME_STR_REVERSE_FLAG, nullptr, 0);
    std::wstring text(size, L'\0');
    CertNameToStrW(X509_ASN_ENCODING, &name, CERT_X500_NAME_STR | CERT_NAME_STR_REVERSE_FLAG, text.data(), size);
    text.resize(size ? size - 1 : 0);
    return text.empty() ? L"Unknown" : text;
}

std::wstring dateOf(const FILETIME& time)
{
    SYSTEMTIME utc;
    wchar_t day[64] {}, clock[32] {};
    if (!FileTimeToSystemTime(&time, &utc)) return L"Unknown";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &utc, nullptr, day, int(std::size(day)), nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &utc, nullptr, clock, int(std::size(clock)));
    return std::wstring(day) + L", " + clock + L" UTC";
}

// The names a certificate is for, as far as they are hosts or IP addresses.
std::wstring hostsOf(const CERT_INFO& info)
{
    const auto* extension = CertFindExtension(szOID_SUBJECT_ALT_NAME2, info.cExtension, info.rgExtension);
    if (!extension) return {};
    CERT_ALT_NAME_INFO* names = nullptr;
    DWORD size = 0;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, szOID_SUBJECT_ALT_NAME2, extension->Value.pbData, extension->Value.cbData,
            CRYPT_DECODE_ALLOC_FLAG, nullptr, &names, &size)) return {};
    std::wstring text;
    for (DWORD i = 0; i < names->cAltEntry; ++i) {
        const auto& name = names->rgAltEntry[i];
        std::wstring one;
        if (name.dwAltNameChoice == CERT_ALT_NAME_DNS_NAME) one = wide(DisplayText(utf8(name.pwszDNSName), 300));
        else if (name.dwAltNameChoice == CERT_ALT_NAME_IP_ADDRESS && (name.IPAddress.cbData == 4 || name.IPAddress.cbData == 16)) {
            wchar_t address[INET6_ADDRSTRLEN] {};
            InetNtopW(name.IPAddress.cbData == 4 ? AF_INET : AF_INET6, name.IPAddress.pbData, address, std::size(address));
            one = address;
        }
        if (!one.empty()) text += (text.empty() ? L"" : L", ") + one;
    }
    LocalFree(names);
    return text;
}

std::wstring fingerprintOf(const CERT_CONTEXT& certificate)
{
    BYTE hash[32];
    DWORD size = sizeof(hash);
    if (!CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, nullptr, certificate.pbCertEncoded, certificate.cbCertEncoded, hash, &size)) return L"Unknown";
    std::wstring text;
    for (DWORD i = 0; i < size; ++i) {
        wchar_t two[4];
        swprintf_s(two, L"%02X", hash[i]);
        if (i) text += i % 16 ? L":" : L"\r\n";
        text += two;
    }
    return text;
}

CertificateChain chainOf(const Tab& tab)
{
    return tab.page && !tab.failed ? certificateChain(adopt(WKSummitCopyCertificateChain(tab.page)).get()) : CertificateChain {};
}

std::wstring certificateText(const std::string& url, const CertificateChain& chain)
{
    std::wstring text = L"Page: " + wide(DisplayText(url, 2000)) + L"\r\n\r\n";
    for (size_t i = 0; i < chain.size(); ++i) {
        const auto* certificate = CertCreateCertificateContext(X509_ASN_ENCODING, chain[i].data(), DWORD(chain[i].size()));
        if (!certificate) continue;
        auto& info = *certificate->pCertInfo;
        if (i) text += L"\r\n\r\n" + std::wstring(i + 1 == chain.size() ? L"Signed by the authority:" : L"Signed by:") + L"\r\n\r\n";
        text += L"Issued to: " + nameOf(info.Subject) + L"\r\n\r\nIssued by: " + nameOf(info.Issuer) + L"\r\n\r\n";
        if (const auto hosts = i ? std::wstring() : hostsOf(info); !hosts.empty()) text += L"Valid for: " + hosts + L"\r\n\r\n";
        text += L"Valid from: " + dateOf(info.NotBefore) + L"\r\nValid until: " + dateOf(info.NotAfter) + L"\r\n\r\nSHA-256 fingerprint:\r\n" + fingerprintOf(*certificate);
        CertFreeCertificateContext(certificate);
    }
    return text;
}

class CertificateDialog final : public PanelDialog {
public:
    CertificateDialog(std::wstring heading, std::wstring text) : heading(std::move(heading)), text(std::move(text)) { }

private:
    enum { Heading = 10, Details };
    HWND create() override
    {
        SendMessageW(add(L"STATIC", heading, SS_NOPREFIX, Heading), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"EDIT", text, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY, Details, WS_EX_CLIENTEDGE);
        add(L"BUTTON", L"Close", WS_TABSTOP | BS_DEFPUSHBUTTON, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDCANCEL, 0);
        return item(IDCANCEL);
    }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, bottom = height - margin - px(30), close = buttonWidth(IDCANCEL);
        place(Heading, margin, margin, inside, px(20));
        place(Details, margin, margin + px(28), inside, bottom - px(12) - margin - px(28));
        place(IDCANCEL, width - margin - close, bottom, close, px(30));
    }
    void command(int, int) override { }
    std::wstring heading, text;
};

class SiteDialog final : public PanelDialog {
public:
    SiteDialog(Tab& tab, Connection connection) : app(tab.window.app), id(tab.id), connection(connection), site(siteOf(tab)),
        host(DisplayText(AddressHost(tab.record.url), 200)), editable(!site.empty() && !tab.unrecorded()) { }
    // What to do once the dialog is gone.
    bool forget = false;

private:
    enum { Site = 10, Text, Certificate, Blocked, Compatibility, Shields, Level, Cookies, Notices, Https, Hardened, Media, Reader, SignedIn, Answers, Remove, Note, Forget };
    Tab* tab() const { return tabWithID(id); }
    SiteShieldChoices choices() const { return app.profile.ShieldChoices(site); }

    void check(int control, const wchar_t* text, bool on)
    {
        Button_SetCheck(add(L"BUTTON", text, WS_TABSTOP | BS_AUTOCHECKBOX, control), on ? BST_CHECKED : BST_UNCHECKED);
    }
    void choose(int control, const wchar_t* text, std::initializer_list<std::wstring> items, int chosen)
    {
        add(L"STATIC", text, 0, control + 100);
        const auto list = add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, control);
        for (const auto& one : items) ComboBox_AddString(list, one.c_str());
        ComboBox_SetCurSel(list, chosen);
    }

    HWND create() override
    {
        const auto words = WordsFor(connection);
        SendMessageW(add(L"STATIC", wide(host), SS_NOPREFIX | SS_ENDELLIPSIS, Site), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        add(L"STATIC", wide(words.text), SS_NOPREFIX, Text);
        const auto* shown = tab();
        chain = shown ? chainOf(*shown) : decltype(chain) {};
        if (!chain.empty()) add(L"BUTTON", L"&Certificate", WS_TABSTOP, Certificate);
        if (!site.empty() && shown) add(L"STATIC", wide(blockedText(*shown, site)), SS_NOPREFIX, Blocked);
        if (editable) {
            const auto now = choices();
            const auto& profile = app.profile;
            const auto blocking = ContentBlockingInForce(profile, false);
            const std::wstring level = blocking == "aggressive" ? L"Aggressive" : blocking == "off" ? L"Off" : L"Standard";
            const std::wstring media = profile.autoplay == "allow" ? L"Allow" : profile.autoplay == "block" ? L"Block" : L"Only without sound";
            check(Compatibility, L"Co&mpatibility mode: no blocking and no extensions", now.shields.compatibility);
            check(Shields, L"&Shields for this site", !now.shields.off && !now.shields.compatibility);
            choose(Level, L"&Trackers and ads", { L"Default (" + level + L")", L"Standard", L"Aggressive", L"Off" },
                now.blockerOff ? 3 : now.shields.blocking == "standard" ? 1 : now.shields.blocking == "aggressive" ? 2 : 0);
            choose(Cookies, L"C&ross-site cookies", { L"Block", L"Allow" }, now.crossSiteCookies);
            const auto play = shown ? app.siteAutoplay(shown->record.url) : std::nullopt;
            choose(Media, L"Media that &play by themselves", { L"Default (" + media + L")", L"Allow", L"Block" }, !play ? 0 : *play ? 1 : 2);
            check(Notices, L"&Hide cookie notices", !now.shields.cookieNoticesShown);
            check(Https, L"Onl&y HTTPS: ask before a page comes over http", app.siteHttpsOnly("http://" + site));
            // It protects the computer, not privacy: shields down leave it.
            const auto hardening = shown ? app.hardeningFor(*shown) : Profile::Hardening {};
            check(Hardened, hardening.unfamiliar ? L"Har&dened for an unfamiliar site (uncheck to trust)" : L"Har&dened mode: no JIT, WebAssembly, WebGL or WebRTC", hardening.enabled);
            check(Reader, L"&Always use Reader on this site", now.shields.readerAlways);
            check(SignedIn, L"Stay signed &in when Summit clears data as it quits", now.shields.keepSignedIn);
            add(L"STATIC", L"P&ermissions", 0, Answers + 100);
            add(WC_LISTBOXW, L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, Answers, WS_EX_CLIENTEDGE);
            add(L"BUTTON", L"Remo&ve", WS_TABSTOP, Remove);
            add(L"BUTTON", L"&Forget this site…", WS_TABSTOP, Forget);
            fillAnswers();
            enable();
        } else if (!site.empty()) add(L"STATIC", L"The site’s choices are made in a normal window.", SS_NOPREFIX, Note);
        add(L"BUTTON", L"Close", WS_TABSTOP | BS_DEFPUSHBUTTON, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDCANCEL, 0);
        // The count goes on while the page loads.
        SetTimer(hwnd, 1, 500, nullptr);
        return item(IDCANCEL);
    }

    void fillAnswers()
    {
        const auto* shown = tab();
        const auto origin = shown ? ProtocolOrigin(shown->record.url) : std::string();
        const auto list = item(Answers);
        const int chosen = ListBox_GetCurSel(list);
        ListBox_ResetContent(list);
        answers.clear();
        for (const auto& [permission, origins] : app.profile.sitePermissions)
            for (const auto& [asker, allowed] : origins) {
                // Storage access is for a site inside another: "top embedded".
                const bool cookies = permission == "storage-access";
                // The media row above has that one.
                if (permission == "autoplay" || (cookies ? !asker.starts_with(origin + " ") : asker != origin) || origin.empty()) continue;
                answers.push_back({ permission, asker });
                const auto inner = cookies ? L" (" + wide(DisplayText(asker.substr(origin.size() + 1), 200)) + L")" : std::wstring();
                ListBox_AddString(list, (sitePermissionLabel(permission) + inner + (allowed ? L": allowed" : L": blocked")).c_str());
            }
        if (answers.empty()) ListBox_AddString(list, L"None saved: the site asks.");
        ListBox_SetCurSel(list, std::clamp(chosen, 0, ListBox_GetCount(list) - 1));
        EnableWindow(item(Remove), !answers.empty());
    }

    void enable()
    {
        const auto now = choices();
        const bool up = !now.shields.off && !now.shields.compatibility;
        EnableWindow(item(Shields), !now.shields.compatibility);
        Button_SetCheck(item(Shields), up ? BST_CHECKED : BST_UNCHECKED);
        for (int control : { Level, Cookies, Notices }) EnableWindow(item(control), up);
    }

    void say()
    {
        const auto* shown = tab();
        if (!shown || !item(Blocked)) return;
        const auto text = wide(blockedText(*shown, site));
        if (text != windowText(item(Blocked))) SetWindowTextW(item(Blocked), text.c_str());
    }
    void timer(UINT_PTR) override
    {
        // The tab went (a page can close its own).
        if (!tab()) return finish(IDCANCEL);
        say();
    }

    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, bottom = height - margin - px(30);
        int y = margin;
        place(Site, margin, y, inside, px(20));
        y += px(24);
        const int lines = textHeight(font, windowText(item(Text)), inside);
        place(Text, margin, y, inside, lines);
        y += lines + px(10);
        if (item(Certificate)) {
            place(Certificate, margin, y, buttonWidth(Certificate), px(28));
            y += px(36);
        }
        if (item(Blocked)) {
            place(Blocked, margin, y, inside, px(34));
            y += px(38);
        }
        if (item(Note)) place(Note, margin, y, inside, px(34));
        const auto box = [&](int control) {
            place(control, margin, y, inside, px(22));
            y += px(25);
        };
        const auto pick = [&](int control) {
            const int label = px(200);
            place(control + 100, margin, y + px(4), label, px(20));
            place(control, margin + label, y, inside - label, px(200));
            y += px(30);
        };
        if (editable) {
            box(Compatibility);
            box(Shields);
            pick(Level);
            pick(Cookies);
            pick(Media);
            box(Notices);
            box(Https);
            box(Hardened);
            box(Reader);
            box(SignedIn);
            y += px(4);
            const int remove = buttonWidth(Remove);
            place(Answers + 100, margin, y, inside, px(18));
            y += px(20);
            place(Answers, margin, y, inside - remove - px(8), std::max(px(40), bottom - px(14) - y));
            place(Remove, width - margin - remove, y, remove, px(28));
            place(Forget, margin, bottom, buttonWidth(Forget), px(30));
        }
        const int close = buttonWidth(IDCANCEL);
        place(IDCANCEL, width - margin - close, bottom, close, px(30));
    }

    void change(const char* permission, int32_t state)
    {
        app.changeShield(site, permission, state);
        enable();
        say();
    }

    void command(int control, int code) override
    {
        auto* shown = tab();
        if (!shown) return finish(IDCANCEL);
        const bool on = Button_GetCheck(item(control)) == BST_CHECKED;
        switch (control) {
        case Certificate:
            showCertificates(hwnd, shown->arrivedURL(), chain, connection == Connection::Secure);
            break;
        case Compatibility: return change("compatibility", on ? 1 : -1);
        case Shields: return change("shields", on ? -1 : 0);
        case Notices: return change("cookie-notices", on ? -1 : 0);
        // Back to Preferences' answer where that is what was asked for.
        case Https: return change("https-only", on == app.profile.httpsOnly ? -1 : on);
        case Hardened: {
            const auto before = app.hardeningFor(*shown);
            return change("hardened", on == before.defaultOn ? -1 : on);
        }
        case Reader: return change("reader", on ? 1 : -1);
        case SignedIn: return change("forget-on-close", on ? 0 : -1);
        case Level: {
            static constexpr int32_t states[] { -1, 1, 2, 0 };
            if (code == CBN_SELCHANGE) change("content-blocker", states[std::clamp(ComboBox_GetCurSel(item(Level)), 0, 3)]);
            break;
        }
        case Cookies:
            if (code == CBN_SELCHANGE) change("cross-site-cookies", ComboBox_GetCurSel(item(Cookies)) == 1 ? 1 : -1);
            break;
        case Media:
            if (const int index = ComboBox_GetCurSel(item(Media)); code == CBN_SELCHANGE)
                app.setSiteAutoplay(shown->record.url, index > 0 ? std::optional(index == 1) : std::nullopt);
            break;
        case Remove:
            if (const int index = ListBox_GetCurSel(item(Answers)); index >= 0 && size_t(index) < answers.size()) {
                if (app.profile.SetSitePermission(answers[index].first, answers[index].second, std::nullopt)) app.schedule();
                fillAnswers();
                if (answers.empty()) SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(IDCANCEL)), TRUE);
            }
            break;
        case Forget:
            forget = true;
            finish(IDCANCEL);
            break;
        }
    }

    Application& app;
    const int64_t id;
    const Connection connection;
    const std::string site, host;
    const bool editable;
    std::vector<std::vector<BYTE>> chain;
    std::vector<std::pair<std::string, std::string>> answers; // permission, origin
};

// What the blocker did, on the main thread: to the tab whose page it was.
void protectionEvent(uint64_t page, const char* kind, const char* url, const char* list, const char*, const char* cname, const char*, void*)
{
    if (!Application::shared || !page) return;
    for (const auto& window : Application::shared->windows)
        for (const auto& tab : window->tabs)
            if (tab->page && WKSummitPageIdentifier(tab->page) == page) {
                tab->protections.Add(kind ? kind : "", url ? url : "", list ? list : "", cname ? cname : "");
                return;
            }
}
}

std::wstring sitePermissionLabel(const std::string& permission)
{
    if (permission == "camera") return L"Camera";
    if (permission == "microphone") return L"Microphone";
    if (permission == "geolocation") return L"Location";
    if (permission == "notifications") return L"Notifications";
    if (permission == "storage-access") return L"Cross-site cookies";
    if (permission == "local-network") return L"Local network devices";
    if (permission == "loopback-network") return L"Programs on this computer";
    if (permission == "protected-media") return L"Protected video and audio";
    if (permission == "autoplay") return L"Media that play by themselves";
    if (permission.starts_with("opens:")) return L"Open " + wide(permission.substr(6)) + L": links in other applications";
    auto text = wide(permission);
    for (auto& c : text) if (c == L'-') c = L' ';
    if (!text.empty()) text[0] = wchar_t(towupper(text[0]));
    return text;
}

void Application::startSiteChoices()
{
    webkit_summit_content_blocker_set_event_handler(protectionEvent, nullptr);
    for (const auto& site : profile.ShieldSites()) applySiteChoices(site);
}

// Tells the engine a site's choices; they count from its next load on.
void Application::applySiteChoices(const std::string& site)
{
    for (const auto& [policy, value] : ShieldSitePolicies(profile.ShieldChoices(site))) {
        if (policy == "extensions") WKSummitSetExtensionsOffForSite(wkString(wide(site)).get(), value == 0);
        else if (policy == "content-blocker" || policy == "cookie-notices" || policy == "annoyances")
            webkit_summit_content_blocker_set_site_policy(policy.c_str(), site.c_str(), value);
    }
}

void Application::changeShield(const std::string& site, const std::string& permission, int32_t state)
{
    auto choices = profile.ShieldChoices(site);
    if (!ApplyShieldChange(choices, permission, state) || !profile.SetShieldChoices(site, choices)) return;
    // Only HTTPS chosen again takes back the page's Continue.
    if (permission == "https-only") httpsOnly.Forget(site);
    applySiteChoices(site);
    applyTracking();
    schedule();
    // These two say what happens later, not how the page is now.
    if (permission == "reader" || permission == "forget-on-close") return;
    reloadSite([&](const Tab& tab) { return siteOf(tab) == site; });
}

void Application::reloadSite(const std::function<bool(const Tab&)>& which)
{
    for (const auto& window : windows) {
        if (window->privateMode || window->tor) continue;
        for (const auto& tab : window->tabs)
            // A page that answers a form would ask to send it again.
            if (tab->page && !tab->apart() && !tab->failed && !tab->postPage && which(*tab)) WKPageReload(tab->page);
    }
}

void Application::forgetSite(const std::string& site)
{
    if (site.empty()) return;
    // Before anything else: a quit or a crash right after this loses nothing.
    const auto note = noteClear({ .forget = true, .sites = { site } });
    // Its pages stop first: one that runs on would write its data again. They
    // load again, from the address and history of the tab, once it is gone.
    const auto its = [site](const Tab& tab) { return RegistrableDomain(siteOf(tab)) == site; };
    for (const auto& window : windows) {
        if (window->privateMode || window->tor) continue;
        for (const auto& tab : window->tabs)
            if (!tab->apart() && its(*tab)) {
                if (tab->page && !tab->failed) tab->unload();
                tab->quiet.Begin(); // those that are still to load too
            }
        window->invalidate();
    }
    if (ownWorlds()) inOtherPages(*this, std::string(kStopFrames) + "(" + nlohmann::json(site).dump() + ")");
    forgetSiteData(site, [note] {
        shared->clearDone(note);
        // The others load when they are selected.
        for (const auto& window : shared->windows)
            for (const auto& tab : window->tabs)
                if (!tab->page && window->onScreen(*tab)) tab->load();
        if (ownWorlds()) inOtherPages(*shared, std::string(kLoadFrames));
    });
    forgetSiteRecords(site);
}

void Application::forgetSiteData(const std::string& site, std::function<void()> done)
{
    using Then = std::function<void()>;
    // In its containers as well, also those without a tab since Summit started.
    static constexpr auto ask = [](const std::string& site, Then then) {
        const auto stores = shared->storesForClearing();
        auto left = std::make_shared<size_t>(stores.size());
        const auto one = [left, then = std::move(then)] { if (!--*left) then(); };
        for (auto* store : stores)
            WKSummitForgetSite(store, wkString(wide(site)).get(), new Then(one), [](void* context) {
                const std::unique_ptr<Then> then(static_cast<Then*>(context));
                // Not from inside the engine's answer.
                onMain([then = std::move(*then)] { if (shared) then(); });
            });
    };
    // Twice: what a page had sent before it stopped can arrive behind the
    // first request, and is there by the time of the second.
    clearBegins();
    ask(site, [site, done = std::move(done)] {
        ask(site, [done] {
            shared->clearEnds();
            done();
        });
    });
}

// What Summit itself keeps about the site.
void Application::forgetSiteRecords(const std::string& site)
{
    // Choices are kept by host: those of all its hosts go.
    const auto ofSite = [site](const std::string& host) { return RegistrableDomain(host) == site; };
    std::set<std::string> hosts;
    for (const auto& host : profile.ShieldSites()) if (ofSite(host)) hosts.insert(host);
    const auto forget = [site, ofSite](Profile& copy) {
        copy.ForgetSiteHistory(site);
        std::erase_if(copy.siteShields, [&](const auto& entry) { return ofSite(entry.first); });
        std::erase_if(copy.crossSiteCookieSites, ofSite);
        std::erase_if(copy.contentBlockingOff, ofSite);
        std::erase_if(copy.fingerprintingOff, ofSite);
        copy.ForgetSite(site);
        std::erase_if(copy.trustedCertificates, [&](const auto& certificate) { return ofSite(certificate.host); });
    };
    forget(profile);
    clearTabLists(site);
    // At a start, before the tabs are there (clearUnfinished).
    if (windows.empty())
        for (auto& session : profile.windows)
            for (auto& tab : session.tabs)
                if (tab.sessionState.find(site) != std::string::npos) tab.sessionState.clear();
    for (const auto& host : hosts) applySiteChoices(host);
    applyTracking();
    applyPageTools();
    ContentBlockerService::Shared().ForgetSite(site);
    if (sync) {
        sync->forms().ForgetSites({ site });
        sync->forms().Flush();
    }
    if (ownHistories) {
        ownHistories->ForgetSite(site);
        ownHistories->Flush();
    }
    if (sinceLastVisit) sinceLastVisit->forgetSite(site);
    if (privacyReport) privacyReport->forgetSite(site);
    if (cleanedPage) cleanedPage->changed();
    std::vector<uint64_t> gone;
    for (const auto& one : downloads->items())
        if (!one->active() && !one->isPrivate && (ofSite(CrossSiteCookieSite(one->record.url)) || ofSite(CrossSiteCookieSite(one->record.requestURL)))) gone.push_back(one->id);
    for (const auto id : gone) downloads->remove(id);
    forgetIcons();
    refreshPreferences();
    // Also out of the file and its backup copies.
    if (!writable) return;
    if (windows.empty()) writer.Schedule(profile, path);
    else save();
    if (!writer.Flush().empty()) scrubWhenSaved.push_back(forget);
    Profile::ScrubBackups(path, forget);
}

void Window::showSiteInfo()
{
    auto* shown = tab();
    if (!shown || connectionShown == Connection::None) return;
    const auto site = RegistrableDomain(siteOf(*shown));
    const bool ordinary = !siteOf(*shown).empty() && !shown->unrecorded();
    SiteDialog dialog(*shown, connectionShown);
    dialog.run(hwnd, connectionName, 440, ordinary ? 580 : 230);
    if (!dialog.forget) return;
    const auto& folders = app.profile.liveFolders;
    const bool live = std::ranges::any_of(folders, [&](const auto& folder) { return RegistrableDomain(summit::live::PageURL(folder)) == site; });
    const auto title = L"Forget " + wide(DisplayText(site, 200)) + L"?";
    const auto text = std::wstring(L"Its cookies, stored data and cache, its pages in History, what you typed into its forms, its downloads in the list")
        + (live ? L", its live folders" : L"") + L" and its permissions and protection choices are removed. Saved passwords stay."
        + (formsSyncedText().empty() ? L"" : L" " + formsSyncedText());
    const TASKDIALOG_BUTTON button { IDYES, L"Forget" };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = hwnd;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.pszWindowTitle = L"Summit";
    config.pszMainInstruction = title.c_str();
    config.pszContent = text.c_str();
    config.cButtons = 1;
    config.pButtons = &button;
    config.nDefaultButton = IDCANCEL;
    int answer = 0;
    if (SUCCEEDED(showTaskDialog(&config, &answer, nullptr, nullptr)) && answer == IDYES) app.forgetSite(site);
}

void showCertificates(HWND owner, const std::string& url, const CertificateChain& chain, bool verified)
{
    CertificateDialog(verified ? L"The connection is encrypted and the certificate was verified" : L"Summit could not verify this certificate",
        certificateText(url, chain)).run(owner, L"Certificate", 520, 420, true);
}
}
