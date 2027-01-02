// Summit for Linux: the browser both desktop interfaces share (Browser.h).
#include "Browser.h"
#include "core/PrintPaper.h"
#include "OtherPrograms.h"
#include "DesktopScript.h"
#include "FileWork.h"
#include "UpdateCheck.h"
#include "LiveFolders.h"
#include "LocalAuthorities.h"
#include "SiteForgetting.h"
#include "PageDrops.h"
#include "StartGuard.h"
#include "PagePinch.h"
#include "PageWatches.h"
#include "PlayerPicture.h"
#include "DesktopProxy.h"
#include "core/ContainerHistory.h"
#include "core/HttpSignIn.h"
#include "ScriptCache.h"
#include "Secrets.h"
#include "ShowInFolder.h"
#include "SiteIconStore.h"
#include "SyncStores.h"
#include "TabCards.h"
#include "VideoDrivers.h"
#include "WorldScripts.h"

#include "core/BlockingRules.h"
#include "core/BookmarkIO.h"
#include "core/BrowserImport.h"
#include "core/BookmarkQueries.h"
#include "core/CertificateRevocations.h"
#include "core/LogText.h"
#include "core/OwnConnections.h"
#include "core/ReaderLook.h"
#include "core/SiteDefaults.h"
#include "core/SpaceLock.h"
#include "core/Address.h"
#include "core/BeforeContact.h"
#include "core/Bangs.h"
#include "core/Commands.h"
#include "core/PageLinks.h"
#include "core/ContentBlockerService.h"
#include "core/CrashReport.h"
#include "core/LoadError.h"
#include "core/PrivacyTest.h"
#include "core/ExtensionPrivacy.h"
#include "core/NetworkSettings.h"
#include "core/DownloadText.h"
#include "core/RequestOtr.h"
#include "core/LinkPreview.h"
#include "core/PrivacyStats.h"
#include "core/Protocol.h"
#include "core/WebAppManifest.h"
#include "core/Suggest.h"
#include "core/TestingSwitches.h"
#include "core/UpdateCheck.h"
#include "core/UserAgent.h"
#include "core/Zoom.h"
#include "core/YouTubeSeek.h"

#include <glib/gi18n.h>
#include <libsoup/soup.h>
#include <dlfcn.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <fcntl.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <random>
#include <thread>
#include <tuple>
#include <cmath>
#include <cstring>
#include <ctime>
#include <fstream>
#include <langinfo.h>
#include <iterator>
#include <sstream>

// The engine's hardened mode (#456, Platform/summit/SummitFingerprintingWPE.cpp).
extern "C" void webkit_summit_inspector_set_window_handler(void (*)(WPEView*, guint event, gpointer), gpointer);
extern "C" void webkit_summit_web_view_show_inspector(WebKitWebView*);
extern "C" void webkit_summit_hardened_set_site_policy(WebKitNetworkSession*, const char* site, gint32 value);
// A session's network settings, its secure DNS (#484, NetworkProcess/soup/SummitSecureDNSSoup.cpp).
extern "C" void webkit_summit_network_session_set_network_settings(WebKitNetworkSession*, const char* settingsJSON);
extern "C" void webkit_summit_web_view_print_to_pdf(WebKitWebView*, guint64 frame, double width, double height, double top, double right,
    double bottom, double left, gboolean backgrounds, void (*callback)(GBytes* pdf, guint pageCount, gpointer), gpointer userData);
extern "C" void webkit_summit_set_print_handler(void (*handler)(WebKitWebView*, guint64 frame, gpointer), gpointer userData);
// Tor windows (#556): the session's every request through tor's SOCKS port
// (core tor::EngineSettingsJSON), and its fingerprinting protection.
// The address to load for one the download is redirected to: null for that one,
// empty for none (the caller ends it then).
extern "C" void webkit_summit_download_set_redirect_handler(WebKitDownload*, char* (*)(const char* uri, gpointer), gpointer userData);
extern "C" void webkit_summit_network_session_set_tor(WebKitNetworkSession*, const char* settingsJSON);
// A network process of the session's own (#515): the Tor session's.
extern "C" gboolean webkit_summit_network_session_use_own_network_process(WebKitNetworkSession*);
extern "C" WebKitNetworkSession* webkit_summit_network_session_new_for_container(const char* dataDirectory, const char* cacheDirectory, guint32 container);
extern "C" void webkit_summit_extensions_attach_container_session(WebKitNetworkSession*, gboolean attach);
extern "C" void webkit_summit_fingerprinting_set_site_policy(WebKitNetworkSession*, const char* site, gint32 value);
// What a page of a site gets in the session, for its service worker when that starts without one.
extern "C" void webkit_summit_set_website_policies_function(WebKitNetworkSession*, WebKitWebsitePolicies* (*)(const char* uri, void*), void*);
// The sites whose third parties keep their cookies (#483, UIProcess/API/glib/WebKitNetworkSession.cpp).
extern "C" void webkit_summit_network_session_set_cross_site_cookie_sites(WebKitNetworkSession*, const char* const* sites);
// Empties a page's back/forward list; the page that shows stays (#915, UIProcess/API/glib/WebKitWebView.cpp).
extern "C" void webkit_summit_web_view_clear_back_forward_list(WebKitWebView*);
extern "C" void webkit_summit_network_session_forget_site_sign_ins(WebKitNetworkSession*, const char* site);
extern "C" void webkit_summit_settings_set_network_prediction(WebKitSettings*, gboolean);
extern "C" void webkit_summit_settings_set_webrtc_ip_policy(WebKitSettings*, guint);
extern "C" void webkit_summit_settings_set_web_share(WebKitSettings*, gboolean);
extern "C" void webkit_summit_web_context_notification_permission_changed(WebKitWebContext*, const char* origin, gint32 state);
extern "C" void webkit_summit_network_session_set_open_window_handler(WebKitNetworkSession*,
    WebKitWebView* (*)(WebKitNetworkSession*, const char* url, gpointer), gpointer userData);

namespace summit::desktop {

namespace {

constexpr char kSeekNotice[] = "YouTube is still waiting for video at this position.";
constexpr int64_t kNewPageGraceMs = 30'000;

int64_t NowSeconds()
{
    return static_cast<int64_t>(std::time(nullptr));
}

int64_t NowMs()
{
    return g_get_monotonic_time() / 1000;
}

// The engine's types for clearing (Clear History and Website Data, clear on quit).
unsigned DataTypes(bool cookies, bool cache)
{
    unsigned types = 0;
    if (cookies)
        types |= WEBKIT_WEBSITE_DATA_COOKIES | WEBKIT_WEBSITE_DATA_LOCAL_STORAGE | WEBKIT_WEBSITE_DATA_SESSION_STORAGE
            | WEBKIT_WEBSITE_DATA_INDEXEDDB_DATABASES | WEBKIT_WEBSITE_DATA_SERVICE_WORKER_REGISTRATIONS | WEBKIT_WEBSITE_DATA_DOM_CACHE
            | WEBKIT_WEBSITE_DATA_HSTS_CACHE | WEBKIT_WEBSITE_DATA_ITP | WEBKIT_WEBSITE_DATA_DEVICE_ID_HASH_SALT;
    if (cache)
        types |= WEBKIT_WEBSITE_DATA_MEMORY_CACHE | WEBKIT_WEBSITE_DATA_DISK_CACHE | WEBKIT_WEBSITE_DATA_OFFLINE_APPLICATION_CACHE;
    return types;
}

// A downloaded file's name (#436): no bidi controls (which can make
// "exe.fdp" read as "pdf.exe"), no folder separators, no leading dots
// (hidden files) and no trailing dots or spaces.
std::string SafeFileName(const std::string& suggested)
{
    std::string name;
    for (size_t i = 0; i < suggested.size(); ++i) {
        const auto c = static_cast<unsigned char>(suggested[i]);
        if (c == 0xE2 && i + 2 < suggested.size()) {
            const auto b = static_cast<unsigned char>(suggested[i + 1]), d = static_cast<unsigned char>(suggested[i + 2]);
            // U+200E, U+200F, U+202A-U+202E, U+2066-U+2069.
            if ((b == 0x80 && (d == 0x8E || d == 0x8F || (d >= 0xAA && d <= 0xAE))) || (b == 0x81 && d >= 0xA6 && d <= 0xA9)) {
                i += 2;
                continue;
            }
        }
        if (c == 0xD8 && i + 1 < suggested.size() && static_cast<unsigned char>(suggested[i + 1]) == 0x9C) { // U+061C
            ++i;
            continue;
        }
        name += (c == '/' || c < 0x20) ? '_' : static_cast<char>(c);
    }
    const size_t start = name.find_first_not_of(". ");
    const size_t end = name.find_last_not_of(". ");
    name = start == std::string::npos ? std::string() : name.substr(start, end - start + 1);
    return name.empty() ? std::string("download") : name;
}

// On a WebKitDownload: a part of a page, and that its place was asked for.
constexpr const char* kPagePart = "summit-page-part";
constexpr const char* kAskedWhere = "summit-asked-where";
constexpr const char* kFile = "summit-file"; // Browser::FileDownload
constexpr const char* kSessionKind = "summit-kind"; // of a session: Browser::SessionKind + 1
constexpr const char* kSessionContainer = "summit-container"; // of a session: its container, 0 for none
constexpr const char* kAskWhere = "summit-ask-where"; // its session, not in the list yet

// A file that is part of a page (a data: or blob: address) has no name of its
// own: one from its type, "image.png".
bool PartOfPage(const std::string& url)
{
    return url.starts_with("data:") || url.starts_with("blob:");
}

std::string NameForType(const std::string& type)
{
    static const std::map<std::string, const char*> endings {
        { "image/jpeg", "jpg" }, { "image/svg+xml", "svg" }, { "image/x-icon", "ico" }, { "image/vnd.microsoft.icon", "ico" },
        { "text/plain", "txt" }, { "text/javascript", "js" }, { "audio/mpeg", "mp3" }, { "audio/mp4", "m4a" }, { "video/quicktime", "mov" },
        { "application/octet-stream", "" },
    };
    const std::string kind = type.substr(0, type.find('/'));
    std::string ending;
    if (auto known = endings.find(type); known != endings.end())
        ending = known->second;
    else if (kind == "image" || kind == "audio" || kind == "video" || type == "application/pdf" || type == "application/json" || type == "application/zip"
        || type == "text/html" || type == "text/css" || type == "text/csv") {
        ending = type.substr(kind.size() + 1);
        if (ending.empty() || ending.size() > 5 || !std::all_of(ending.begin(), ending.end(), [](unsigned char c) { return std::isalnum(c); }))
            ending.clear();
    }
    return (kind == "image" || kind == "audio" || kind == "video" ? kind : std::string("download")) + (ending.empty() ? "" : "." + ending);
}

std::filesystem::path XdgDirectory(const char* base)
{
    return std::filesystem::path(base) / "summit";
}

// How many pages may be live at once, from the machine's memory (as Android:
// pages beyond it are discarded, least recently shown first).
size_t LivePageBudget()
{
    long pages = sysconf(_SC_PHYS_PAGES);
    long pageSize = sysconf(_SC_PAGE_SIZE);
    double gb = pages > 0 && pageSize > 0 ? static_cast<double>(pages) * pageSize / (1024.0 * 1024 * 1024) : 8;
    if (gb < 3)
        return 4;
    if (gb < 6)
        return 8;
    if (gb < 12)
        return 16;
    return 32;
}

std::string EscapeHtml(const std::string& text)
{
    return summit::EscapeHTML(text);
}

std::string ErrorPageHtml(const std::string& title, const std::string& explanation)
{
    // The same page as Android's (browser/ErrorPage.kt), in the system's colours.
    return "<!DOCTYPE html><html data-summit-page><head><meta charset=utf-8><meta name=viewport content='width=device-width'>"
           "<title>" + EscapeHtml(title) + "</title><style>"
           ":root{color-scheme:light dark}body{font:15px system-ui,sans-serif;margin:0;display:flex;"
           "min-height:100vh;align-items:center;justify-content:center}main{max-width:34em;padding:2em}"
           "h1{font-size:1.5em;font-weight:600;margin:0 0 .6em}p{line-height:1.5;opacity:.8}"
           "button{font:inherit;padding:.45em 1.2em;border-radius:6px;border:1px solid #8886;background:#8881}"
           "</style></head><body><main><h1>" + EscapeHtml(title) + "</h1><p>" + EscapeHtml(explanation) +
           "</p><button onclick='location.reload()'>Try Again</button></main></body></html>";
}

bool Online()
{
    return g_network_monitor_get_network_available(g_network_monitor_get_default());
}

// The page the HTTPS-Only failure and the certificate warning show: what
// happened, and Go Back or the Continue the page is for (links of the tab's
// summit-safety: token, as Safe Browsing's warning).
std::string WarningPageHtml(const std::string& title, const std::vector<std::string>& paragraphs, const std::string& url,
    const std::string& token, const std::string& continueAction, const std::string& continueLabel, const std::string& firstAction,
    const std::string& firstLabel)
{
    const std::string link = std::string(summit::desktop::kSafetyScheme) + ":";
    std::string body;
    for (const auto& paragraph : paragraphs)
        body += "<p>" + EscapeHtml(paragraph) + "</p>";
    return "<!DOCTYPE html><html data-summit-page><head><meta charset=utf-8><meta name=viewport content='width=device-width'>"
           "<meta http-equiv=Content-Security-Policy content=\"default-src 'none'; style-src 'unsafe-inline'\">"
           "<title>" + EscapeHtml(title) + "</title><style>"
           ":root{color-scheme:light dark}body{font:15px system-ui,sans-serif;margin:0;display:flex;"
           "min-height:100vh;align-items:center;justify-content:center}main{max-width:36em;padding:2em}"
           "h1{font-size:1.5em;font-weight:600;margin:0 0 .6em}p{line-height:1.5;opacity:.85}.address{word-break:break-all;opacity:.7}"
           "nav{margin:1.4em 0}a{display:inline-block;font:inherit;padding:.45em 1.2em;margin:.3em .4em .3em 0;border-radius:6px;"
           "border:1px solid #8886;background:#8881;color:inherit;text-decoration:none}a.back{font-weight:600}"
           "</style></head><body><main><h1>" + EscapeHtml(title) + "</h1>" + body + "<p class=address>" + EscapeHtml(url)
           + "</p><nav><a class=back href=\"" + link + firstAction + "?token=" + token + "\">" + EscapeHtml(firstLabel) + "</a><a href=\"" + link + continueAction
           + "?token=" + token + "\">" + EscapeHtml(continueLabel) + "</a></nav></main></body></html>";
}

std::string Lower(std::string text)
{
    for (auto& character : text)
        character = static_cast<char>(g_ascii_tolower(character));
    return text;
}

// The host of an http(s) address, lower case ("" for others).
std::string WebHost(const std::string& url)
{
    if (g_ascii_strncasecmp(url.c_str(), "http://", 7) && g_ascii_strncasecmp(url.c_str(), "https://", 8))
        return { };
    GUri* uri = g_uri_parse(url.c_str(), G_URI_FLAGS_NONE, nullptr);
    std::string host = uri && g_uri_get_host(uri) ? Lower(g_uri_get_host(uri)) : std::string();
    if (uri)
        g_uri_unref(uri);
    return host;
}

// The lower-case hex SHA-256 of a certificate's DER form, as
// Profile::trustedCertificates keeps it.
std::string CertificateSha256(GTlsCertificate* certificate)
{
    GByteArray* der = nullptr;
    g_object_get(certificate, "certificate", &der, nullptr);
    if (!der)
        return { };
    gchar* digest = g_compute_checksum_for_data(G_CHECKSUM_SHA256, der->data, der->len);
    std::string result = digest ? digest : "";
    g_free(digest);
    g_byte_array_unref(der);
    return result;
}

// Why the certificate failed, as a phrase ("it has expired").
std::string CertificateProblem(GTlsCertificateFlags errors)
{
    std::vector<std::string> problems;
    if (errors & G_TLS_CERTIFICATE_UNKNOWN_CA)
        problems.push_back("it is not signed by an authority Summit trusts");
    if (errors & G_TLS_CERTIFICATE_BAD_IDENTITY)
        problems.push_back("it is for another site");
    if (errors & G_TLS_CERTIFICATE_NOT_ACTIVATED)
        problems.push_back("it is not valid yet");
    if (errors & G_TLS_CERTIFICATE_EXPIRED)
        problems.push_back("it has expired");
    if (errors & G_TLS_CERTIFICATE_REVOKED)
        problems.push_back("it has been revoked");
    if (errors & G_TLS_CERTIFICATE_INSECURE)
        problems.push_back("it uses an insecure algorithm");
    // The engine's flag for Certificate Transparency (#408,
    // SoupNetworkSession::certificateNotLoggedErrorSummit), as air/OS says it.
    if (errors & (1u << 24))
        problems.push_back("it was not publicly logged as browsers require (Certificate Transparency)");
    std::string text;
    for (size_t i = 0; i < problems.size(); ++i)
        text += (i ? (i + 1 == problems.size() ? " and " : ", ") : "") + problems[i];
    return text;
}


// The desktop's languages for the engine, NULL at the end: GLib's names
// without encodings and "C".
std::vector<const char*> systemLanguages()
{
    std::vector<const char*> preferred;
    for (const char* const* name = g_get_language_names(); *name; ++name) {
        if (!strchr(*name, '.') && !strchr(*name, '@') && strcmp(*name, "C"))
            preferred.push_back(*name);
    }
    preferred.push_back(nullptr);
    return preferred;
}

} // namespace

Browser* Browser::sShared;

// ---------------------------------------------------------------- tabs

std::string Tab::displayTitle() const
{
    if (!fName.empty())
        return fName;
    if (fPinned && !fPinTitle.empty())
        return fPinTitle;
    if (fPinned && !fTitle.empty()) {
        if (auto stripped = unread(); !stripped.title.empty())
            return stripped.title;
    }
    if (!fTitle.empty())
        return fTitle;
    if (fUrl.empty() || fUrl == "about:blank")
        return "New Tab";
    return summit::ShortAddress(fUrl);
}

std::string Tab::unreadSite() const
{
    return summit::AddressHost(fPinTarget.empty() ? fUrl : fPinTarget);
}

summit::UnreadTitle Tab::unread() const
{
    const auto& preferences = Browser::shared().profile().tabPreferences;
    if (!fPinned || !preferences.unreadBadges || preferences.unreadBadgesOff.count(unreadSite()))
        return { 0, fTitle };
    return summit::ParseUnreadTitle(fTitle);
}

std::optional<size_t> Window::indexOf(const Tab& tab) const
{
    for (size_t i = 0; i < fTabs.size(); ++i) {
        if (fTabs[i].get() == &tab)
            return i;
    }
    return std::nullopt;
}

Tab* Window::find(uint64_t id) const
{
    for (auto& tab : fTabs) {
        if (tab->id() == id)
            return tab.get();
    }
    return nullptr;
}

Tab& Window::newTab(const std::string& url, bool select, Tab* after, uint64_t openerCommand, uint32_t container,
    const std::string& savedTitle, const std::string& sessionState)
{
    if (fTabs.empty() && fBrowser->share(*this) && fSelected && url.empty() && sessionState.empty()) {
        const auto id = fSelected->id();
        this->select(*fSelected);
        return *find(id);
    }
    // A small window has one page (#716).
    if (fSmall && !fTabs.empty()) {
        if (Window& home = tabHome(); &home != this) {
            Tab& tab = home.newTab(url, select, nullptr, openerCommand, container, savedTitle, sessionState);
            if (select && home.fDelegate)
                home.fDelegate->presentWindow();
            return tab;
        }
    }
    auto tab = std::unique_ptr<Tab>(new Tab(*this, fBrowser->fNextTabId++, fPrivate));
    // Its back/forward list, restored when its page is made (#627).
    if (!fPrivate && !sessionState.empty() && sessionState.size() <= summit::kMaxTabSessionState) {
        GBytes* bytes = g_bytes_new(sessionState.data(), sessionState.size());
        tab->fState = webkit_web_view_session_state_new(bytes);
        g_bytes_unref(bytes);
    }
    tab->fUrl = url.empty() ? (fTor ? Browser::kTorPageURL : fBrowser->homeUrl()) : url;
    // Private and Tor windows have no containers (#528). A web page whose
    // container is missing keeps its number and is not loaded unasked.
    tab->fContainer = fPrivate ? 0 : container;
    if (fBrowser->containerGone(tab->fContainer) && !tab->containerMissing())
        tab->fContainer = 0;
    // A restored background tab has no page to supply a title until selected.
    tab->fTitle = savedTitle;
    tab->fAwaitsAnswer = sessionState.empty(); // else it is opened again
    tab->fOpenerCommand = openerCommand;
    // In the space of the tab it opens beside, else in the window's (#685).
    if (spacesOn())
        tab->fSpace = after && !after->fPinned ? spaceOf(*after).id : activeSpace().id;
    // A page an off-the-record tab opens on its site is part of its visit (#345).
    if (after && after->fOtr && summit::requestotr::OnSite(tab->fUrl, after->fOtr->site))
        tab->fOtr = after->fOtr;
    size_t index = fTabs.size();
    if (after) {
        if (auto position = indexOf(*after))
            index = *position + 1;
    }
    fBrowser->startSiteMute(*tab);
    Tab& inserted = fBrowser->insertTab(*this, std::move(tab), index, select);
    // Opened between two tabs of a group: in it.
    if (!fGroups.empty())
        normalizeGroups();
    if (!select)
        noticeBackgroundTab(inserted);
    // A new Tor tab shows the Tor page, which has a search field of its own once tor is connected.
    if (select && !fTor && (url.empty() || url == "about:blank") && fDelegate)
        fDelegate->focusAddressField();
    return inserted;
}

void Window::selectAfterRemoval(Tab& fallback)
{
    std::set<Tab*> remaining;
    Tab* first = nullptr;
    for (auto& tab : fTabs) {
        if (!tab->highlighted()) continue;
        if (!first) first = tab.get();
        remaining.insert(tab.get());
    }
    select(first ? *first : fallback, remaining);
}

void Window::select(Tab& tab, const std::set<Tab*>& highlighted)
{
    if (fBrowser->fSharing || &tab.window() != this) return;
    if (tab.mirror()) {
        if (auto* live = fBrowser->takePage(tab)) select(*live, highlighted);
        return;
    }
    if (fBrowser->fShared.Contains(id()) && fBrowser->fShared.Owner(tab.id()))
        fBrowser->fShared.Select(id(), tab.id());
    // Not a link preview's page (#645): it is in no tab until kept.
    if (&tab.window() != this || &tab == fPreview.get())
        return;
    // One of a locked space (#1377) isn't shown, whoever asks for it.
    if (!fBrowser->mayShow(tab)) {
        if (!fSelected && !fRestoring)
            leaveLocked();
        return;
    }
    bool changed = false;
    for (auto& candidate : fTabs) {
        bool selected = candidate.get() != &tab && highlighted.contains(candidate.get());
        if (candidate->fHighlighted == selected)
            continue;
        candidate->fHighlighted = selected;
        changed = true;
        if (fDelegate)
            fDelegate->tabChanged(*candidate, HighlightChanged);
    }
    // A tab of another space (Switch to Tab, Ctrl+Tab, an extension's
    // tabs.update): its space first (#685).
    const std::string space = fSpace;
    followTabToSpace(tab);
    if (fSelected != &tab) {
        if (fSelected) fBrowser->cancelSwipe(*fSelected);
        if (fDelegate)
            fDelegate->dismissNotice(kSeekNotice);
        // The tab left may have been in the strip as the selected one only.
        if (fSelected && spacesOn() && !inSpace(*fSelected, activeSpace().id))
            fStripChanged = true;
        const summit::TabTiling* before = shownTiling();
        // A link preview (#645) belongs to the tab it was opened over.
        if (fPreview && tab.fId != fPreviewSource)
            closePreview();
        // Last use (#633): the tab left and the tab shown. A tab opened
        // from the one shown (or selected from it later) returns there
        // when it closes, while Preferences say so.
        const int64_t now = summit::TabUseNow();
        // Its video goes to the Picture in Picture window (#719), unless it
        // stays in sight in a tile, or is closing.
        if (fSelected && fSelected != fRemoving && (!before || tilingOf(tab) != before) && fBrowser->fPageTools)
            fBrowser->fPageTools->tabLeft(*fSelected);
        showScrolledChrome();
        if (fSelected) {
            fSelected->fLastUsed = now;
            if (tab.fOpenerId == fSelected->fId)
                fOpenerReturn.Opened(static_cast<int64_t>(tab.fId), static_cast<int64_t>(fSelected->fId));
            else
                fOpenerReturn.Selected(static_cast<int64_t>(tab.fId));
        }
        tab.fLastUsed = now;
        fSelected = &tab;
        tab.fSelectionOrder = ++fSelectionOrder;
        tab.fLastShown = NowMs();
        tab.fSelections.push_back(tab.fLastShown);
        if (tab.fSelections.size() > 32)
            tab.fSelections.erase(tab.fSelections.begin());
        fBrowser->ensurePage(tab);
        // The tiles beside it are on screen too (#336).
        if (const auto* tiling = shownTiling()) {
            for (int64_t id : tiling->Tabs()) {
                if (Tab* tile = find(static_cast<uint64_t>(id))) {
                    tile->fLastShown = tab.fLastShown;
                    fBrowser->ensurePage(*tile);
                }
            }
        }
        if (fStripChanged)
            stripChanged();
        if (fDelegate)
            fDelegate->tabSelected(tab);
        // The question about a form (#912) is about a tab on screen.
        for (const auto& other : fTabs)
            if (other->fFormQuestion && !onScreen(*other))
                fBrowser->dropFormQuestion(*other);
        fBrowser->updatePrompts();
        // The unresponsive page notice is the shown tab's (#640).
        fBrowser->unresponsiveChanged(tab);
        fBrowser->busyNoticesChanged();
        // A restored or background page waits for selection before its
        // language probe can load a local translation worker.
        if (fBrowser->fTranslation)
            fBrowser->fTranslation->tabLoaded(tab);
        fBrowser->passkeys().tabSelected(*this);
        if (fBrowser->fPageTools)
            fBrowser->fPageTools->tabShown(tab);
        if (fBrowser->fPageNotices)
            fBrowser->fPageNotices->tabShown(tab);
        if (fDelegate && (before || shownTiling()))
            fDelegate->tilingChanged();
        fBrowser->tabsChanged();
        fBrowser->scheduleBudgetCheck();
    } else {
        if (fStripChanged)
            stripChanged();
        fBrowser->ensurePage(tab);
        if (changed)
            fBrowser->tabsChanged();
    }
    if (fSpace != space)
        fitPinTabs();
}

void Window::close(Tab& tab, bool clearHighlightsOnActiveClose)
{
    closeTabs({ tab.id() }, clearHighlightsOnActiveClose);
}

void Window::closeTabs(const std::vector<uint64_t>& ids, bool clearHighlightsOnActiveClose)
{
    // Undo Tab Change (#724): not for tabs that showed nothing.
    std::optional<StripChange> change;
    if (std::any_of(fTabs.begin(), fTabs.end(), [&](const auto& tab) {
            return tab.get() != fRemoving && !tab->fUrl.empty() && !tab->fOtr && std::find(ids.begin(), ids.end(), tab->fId) != ids.end();
        }))
        change.emplace(*this, ids.size() == 1 ? "Close Tab" : "Close Tabs");
    // Keep IDs, not page pointers: the neighbour, successor or opener can
    // itself be in this batch. Choose once all the removals are finished.
    bool removed = false, grouped = false, tiled = false, temporary = false;
    std::optional<size_t> selectedIndex;
    uint64_t neighbour = 0, successor = 0, opener = 0;
    std::string pin;
    uint64_t batch = 0; // Closed together: one close of the 25 kept (#818).
    for (uint64_t id : ids) {
        auto position = std::find_if(fTabs.rbegin(), fTabs.rend(), [id](const auto& tab) { return tab->id() == id; });
        if (position == fTabs.rend() || position->get() == fRemoving)
            continue;
        size_t index = std::distance(fTabs.begin(), position.base()) - 1;
        if ((*position)->mirror() && !fBrowser->takePage(**position)) continue;
        Tab& tab = **position;
        // A whole closing window already has a single sessions record; the
        // clean-up's tabs go to Recently Cleaned (#633).
        uint64_t closedSession = 0;
        if (!tab.unrecorded() && tab.answered() && !fForgetClosed && !fClosing && !fCleaning && !fBrowser->fQuitting && !tab.fUrl.empty()
            && !fBrowser->containerGone(tab.fContainer)) {
            // Reopened in its container (#634).
            const auto before = fBrowser->fProfile.lastClosedSessionID;
            auto page = fBrowser->closedPage(tab);
            page.closedPlace = std::make_shared<const summit::ClosedPlace>(closedPlace(tab));
            fBrowser->recordClosed({ std::move(page) }, false, index, { tab.fContainer }, ids.size() > 1 ? &batch : nullptr);
            if (fBrowser->fProfile.lastClosedSessionID != before)
                closedSession = fBrowser->fProfile.lastClosedSessionID;
        }
        keepGone(tab, closedSession);
        // A temporary container may have lost its last tab (#634).
        temporary |= fBrowser->isTemporaryContainer(tab.fContainer);
        Tab* tile = dropTile(tab);
        tiled |= tile != nullptr;
        grouped |= tab.fGroup || tab.fPinFolder;
        if (fDelegate) {
            fRemoving = &tab;
            fDelegate->tabRemoving(tab);
            fRemoving = nullptr;
        }
        if (fBrowser->fFeeds)
            fBrowser->fFeeds->tabRemoved(tab);
        if (fBrowser->fTranslation)
            fBrowser->fTranslation->tabRemoved(tab);
        if (fBrowser->fElementPicker)
            fBrowser->fElementPicker->tabRemoved(tab);
        if (fBrowser->fPictureInPicture)
            fBrowser->fPictureInPicture->tabRemoved(tab);
        if (fBrowser->fPageNotices)
            fBrowser->fPageNotices->tabRemoved(tab);
        fBrowser->fTypedRedirects.Closed(static_cast<int64_t>(tab.id()));
        fBrowser->destroyPage(tab, false);
        if (fSelected == &tab) {
            fSelected = nullptr;
            selectedIndex = index;
            pin = tab.fPinID;
            neighbour = tile ? tile->id() : 0;
            successor = tab.fSuccessor;
            // With "return to the opener" on (#633), only when the user did
            // not switch away; off, as before: a tab a page opened goes back
            // to its opener.
            const bool returnToOpener = fBrowser->fProfile.tabPreferences.returnToOpener;
            opener = static_cast<uint64_t>(fOpenerReturn.AfterClose(static_cast<int64_t>(tab.fId), returnToOpener));
            if (!returnToOpener)
                opener = tab.fOpenerId;
        } else if (selectedIndex && index < *selectedIndex)
            --*selectedIndex;
        fTabs.erase(fTabs.begin() + index);
        if (!fClosing && fBrowser->fShared.Close(this->id(), id)) fBrowser->publish(*this);
        removed = true;
    }
    if (!removed)
        return;
    if (temporary)
        fBrowser->scheduleTemporaryCheck();
    for (uint64_t id : ids) {
        fOpenerReturn.Forget(static_cast<int64_t>(id));
        if (id == fPreviewSource)
            closePreview();
    }
    // The window's pins stay (#1030): one of them shows when its last ordinary
    // tab closed, and the window does not close with that.
    Tab* pinned = selectedIndex && !find(neighbour) && !find(successor) ? pinAfterClose(pin) : nullptr;
    if (pinned) {
        fSelected = nullptr;
        fBrowser->showRestored(*this, *pinned);
    } else if (selectedIndex && !fTabs.empty()) {
        Tab* next = neighbour ? find(neighbour) : nullptr;
        if (!next && successor)
            next = find(successor);
        if (!next && opener)
            next = find(opener);
        if (!next)
            next = tabAfterClose(*selectedIndex);
        if (clearHighlightsOnActiveClose)
            select(*next);
        else
            selectAfterRemoval(*next);
    }
    if (grouped)
        normalizeGroups();
    if (tiled && fDelegate)
        fDelegate->tilingChanged();
    if (!fClosing) {
        fBrowser->tabsChanged();
        fBrowser->saveSoon();
    }
    if (fTabs.empty() && fDelegate)
        fDelegate->requestClose();
}

void Window::closeAll()
{
    std::vector<uint64_t> closing;
    closing.reserve(fTabs.size());
    for (auto it = fTabs.rbegin(); it != fTabs.rend(); ++it)
        closing.push_back((*it)->id());
    fClosing = true;
    closeTabs(closing);
    fClosing = false;
}

std::vector<uint64_t> Window::tabsBeside(const Tab& tab, Beside side) const
{
    // Those of the strip: other spaces' tabs are not on show (#685). Pinned
    // tabs hold their place (#632).
    std::vector<uint64_t> found;
    bool after = false;
    for (const Tab* other : stripTabs()) {
        if (other == &tab)
            after = true;
        else if (!other->fPinned && (side == Beside::Both || after == (side == Beside::Right)))
            found.push_back(other->id());
    }
    return found;
}

void Window::closeOtherTabs(Tab& keep)
{
    select(keep);
    closeTogetherAsking(tabsBeside(keep, Beside::Both), "");
}

void Window::closeTabsToRight(Tab& tab)
{
    closeTogetherAsking(tabsBeside(tab, Beside::Right), "");
}

void Window::closeTabsToLeft(Tab& tab)
{
    closeTogetherAsking(tabsBeside(tab, Beside::Left), "");
}

namespace {

std::string TabCount(size_t count)
{
    return count == 1 ? std::string("1 tab") : std::to_string(count) + " tabs";
}

} // namespace

void Window::closeTogetherAsking(const std::vector<uint64_t>& ids, const std::string& message)
{
    auto close = [browser = fBrowser, window = fId, selected = fSelected ? fSelected->fId : 0, ids, message] {
        for (const auto& open : browser->windows()) {
            if (open->id() != window)
                continue;
            // The question may have shown the page it was about.
            if (Tab* tab = open->find(selected); tab && tab != open->fSelected && std::find(ids.begin(), ids.end(), selected) == ids.end())
                open->select(*tab);
            open->closeTogether(ids, message);
            return;
        }
    };
    if (!fBrowser->askPages(*this, ids, close))
        close();
}

void Window::closeTogether(const std::vector<uint64_t>& ids, const std::string& message, bool cleaned)
{
    // Where each was, for Undo (an off-the-record visit's tabs are not kept).
    std::vector<std::pair<uint64_t, size_t>> places;
    for (size_t i = 0; i < fTabs.size(); ++i) {
        const Tab& tab = *fTabs[i];
        if (std::find(ids.begin(), ids.end(), tab.fId) != ids.end() && !tab.fOtr && !tab.fUrl.empty())
            places.push_back({ tab.fStripKey, i });
    }
    const bool selectedClosing = fSelected && std::find(ids.begin(), ids.end(), fSelected->fId) != ids.end();
    fCleaning = cleaned;
    closeTabs(ids, selectedClosing);
    fCleaning = false;
    if (places.empty())
        return;
    fUndo = std::move(places);
    fOfferedSerial = fChangeSerial;
    if (fDelegate)
        fDelegate->offerUndoClose(message.empty() ? "Closed " + TabCount(ids.size()) : message);
}

void Window::undoClose()
{
    auto places = std::exchange(fUndo, {});
    // The message's change is still the last one: the whole strip as it was.
    if (const auto offered = std::exchange(fOfferedSerial, 0); offered && offered == fChangeSerial) {
        undoTabs();
        return;
    }
    // Else only its tabs. In their order: those before each one are back already.
    StripChange quiet(*this, {});
    for (const auto& [key, index] : places)
        if (Tab* tab = findKey(key) ? nullptr : reopenGone(key))
            move(*tab, index);
}

std::vector<summit::HygieneTab> Window::hygieneTabs() const
{
    std::vector<summit::HygieneTab> list;
    list.reserve(fTabs.size());
    for (const auto& tab : fTabs) {
        summit::HygieneTab entry;
        entry.record = tab->mayRecord();
        entry.id = static_cast<int64_t>(tab->fId);
        entry.url = tab->fUrl;
        entry.title = tab->fTitle;
        entry.lastUsed = tab->fLastUsed;
        entry.pinned = tab->fPinned;
        entry.group = tab->fGroup;
        entry.grouped = tab->fGroup != 0;
        const auto* tiling = tilingOf(*tab);
        entry.tiled = tiling != nullptr;
        entry.tiling = tiling ? tiling->id : 0;
        entry.audible = tab->fPlayingAudio && !tab->fMuted;
        entry.capturing = tab->capturing();
        entry.shown = onScreen(*tab);
        entry.space = spaceOf(*tab).id;
        entry.container = tab->fContainer;
        list.push_back(std::move(entry));
    }
    return list;
}

size_t Window::closeDuplicateTabs()
{
    std::vector<uint64_t> ids;
    for (int64_t id : summit::DuplicateTabs(hygieneTabs()))
        ids.push_back(static_cast<uint64_t>(id));
    if (!ids.empty())
        closeTogetherAsking(ids, "Closed " + std::string(ids.size() == 1 ? "1 duplicate tab" : std::to_string(ids.size()) + " duplicate tabs"));
    return ids.size();
}

void Window::sortTabs(summit::TabSort by)
{
    std::vector<Tab*> order;
    for (int64_t id : summit::SortedTabs(hygieneTabs(), by))
        if (Tab* tab = find(static_cast<uint64_t>(id)))
            order.push_back(tab);
    if (order.size() != fTabs.size())
        return;
    StripChange change(*this, "Sort Tabs");
    // Groups stay whole (SortedTabs keeps each within its places).
    fGroupsBusy = true;
    applyOrder(order);
    fGroupsBusy = false;
    fBrowser->tabsChanged();
    fBrowser->saveSoon();
}

void Window::unloadOtherTabs(Tab& keep)
{
    std::vector<uint64_t> others;
    for (const auto& tab : fTabs)
        if (tab.get() != &keep)
            others.push_back(tab->id());
    fBrowser->unloadTabs(*this, others);
}

std::vector<Tab*> Window::clickedTabs(const Tab& clicked) const
{
    const bool all = clicked.fHighlighted
        || (&clicked == fSelected && std::any_of(fTabs.begin(), fTabs.end(), [](auto& tab) { return tab->fHighlighted; }));
    std::vector<Tab*> tabs;
    for (const auto& tab : fTabs)
        if (tab.get() == &clicked || (all && (tab->fHighlighted || tab.get() == fSelected)))
            tabs.push_back(tab.get());
    return tabs;
}

std::string Window::addresses(const Tab& clicked) const
{
    std::vector<std::string> urls;
    for (const Tab* tab : clickedTabs(clicked))
        if (!tab->fUrl.empty())
            urls.push_back(fBrowser->sharingAddress(*tab, false));
    std::erase(urls, std::string());
    return summit::AddressLines(urls);
}

Tab& Window::newTabByUser(const std::string& url, uint32_t container)
{
    const auto& preferences = fBrowser->fProfile.tabPreferences;
    const int64_t group = preferences.newTabsInGroup && fSelected && !fSelected->fPinned ? fSelected->fGroup : 0;
    Tab& tab = newTab(url, true, newTabAfter(), 0, container);
    if (&tab.window() != this || tab.fPinned)
        return tab;
    // Opening it is no change that could be undone.
    StripChange quiet(*this, {});
    if (group && this->group(group)) {
        if (!inGroup(tab, group))
            groupTabs({ &tab }, group);
    } else if (preferences.NewTabPlace() == summit::Profile::TabPreferences::Place::Top) {
        const auto strip = stripTabs();
        move(tab, indexForStrip(size_t(std::count_if(strip.begin(), strip.end(), [](const Tab* each) { return each->fPinned; })), &tab));
    }
    return tab;
}

Tab* Window::newTabAfter() const
{
    if (!fSelected || !fBrowser->fProfile.tabPreferences.newTabsNextToCurrent)
        return nullptr;
    if (!fSelected->fPinned)
        return fSelected;
    // Not among the pinned tabs: after the last of them.
    Tab* after = fSelected;
    for (const auto& tab : fTabs)
        if (tab->fPinned)
            after = tab.get();
        else
            break;
    return after;
}

void Window::openBeside(Tab& tab, Step step, bool front)
{
    std::string url = tab.fUrl;
    if (step != Step::Copy) {
        const auto entries = fBrowser->historyEntries(tab, step == Step::Back, 1);
        url = entries.empty() ? std::string() : entries.front().url;
    }
    if (url.empty())
        return;
    // After the pinned tabs. (One off the record stays its visit's.)
    Tab* after = &tab;
    if (tab.fPinned && !tab.fOtr)
        for (const auto& other : fTabs)
            if (other->fPinned)
                after = other.get();
    Tab& opened = newTab(url, false, after, 0, tab.fContainer);
    opened.fOpenerId = tab.fId;
    if (front)
        select(opened);
}

bool Window::closeByUser(Tab& tab)
{
    if (&tab == fRemoving || &tab.window() != this)
        return true;
    if (fBrowser->askPages(*this, { tab.id() }, [browser = fBrowser, id = tab.id()] {
            if (Tab* tab = browser->findTab(id))
                tab->window().closeOrUnload(*tab);
        }))
        return false;
    return closeOrUnload(tab);
}

bool Window::closeOrUnload(Tab& tab)
{
    if (&tab == fRemoving || &tab.window() != this)
        return true;
    const auto& preferences = fBrowser->fProfile.tabPreferences;
    const bool atPinnedPage = tab.fPinTarget.empty() || tab.fUrl == tab.fPinTarget;
    switch (summit::DecideTabClose(tab.fPinned, summit::ParsePinnedClose(preferences.pinnedClose), tab.unloaded(), atPinnedPage)) {
    case summit::CloseAction::Close:
        close(tab);
        return true;
    case summit::CloseAction::Unload:
        unloadPinned(tab, false);
        return false;
    case summit::CloseAction::Reset:
        unloadPinned(tab, true);
        return false;
    }
    return false;
}

void Window::unloadPinned(Tab& tab, bool reset)
{
    // A tile beside the selected tab leaves its tiling; the selected tab
    // gives way to its neighbour (a new tab when it is the only one).
    if (&tab != fSelected && onScreen(tab))
        untile(tab);
    if (&tab == fSelected) {
        const auto strip = stripTabs();
        const size_t index = std::find(strip.begin(), strip.end(), &tab) - strip.begin();
        Tab* pin = pinAfterClose(tab.fPinID);
        if (pin && pin != &tab)
            fBrowser->showRestored(*this, *pin);
        else if (strip.size() < 2)
            newTab({}, true, nullptr, 0, spaceContainer());
        else
            select(*strip[index + 1 < strip.size() ? index + 1 : index - 1]);
    }
    // Reset: what it loads next is its pinned page, without the back and
    // forward list of the pages it went to, named after its site until it
    // loads (as on air/OS). Another site's icon goes.
    const bool back = reset && !tab.fPinTarget.empty() && tab.fUrl != tab.fPinTarget;
    if (back) {
        if (summit::LeavesPinnedSite(tab.fPinTarget, tab.fUrl))
            tab.fIcon = {};
        tab.fTitle = summit::DisplayAddress(summit::AddressHost(tab.fPinTarget));
    }
    fBrowser->destroyPage(tab, true);
    if (reset && tab.fState) {
        webkit_web_view_session_state_unref(tab.fState);
        tab.fState = nullptr;
    }
    if (back) {
        tab.fUrl = tab.fPinTarget;
        tab.fAwaitsAnswer = false;
    }
    if (fDelegate)
        fDelegate->tabChanged(tab, TitleChanged | AddressChanged | IconChanged | UnloadedChanged);
    fBrowser->tabsChanged();
    fBrowser->saveSoon();
}

void Window::editPin(Tab& tab, const std::string& title, const std::string& address)
{
    if (!tab.fPinned || tab.fOtr)
        return;
    const std::string typed = summit::Trim(title);
    const std::string own = typed == tab.fTitle || typed == summit::ParseUnreadTitle(tab.fTitle).title ? std::string() : typed;
    if (changePin(tab, "Edit Pin", WebActionURL(address), &own, {}))
        return;
    if (auto url = WebActionURL(address); !url.empty()) {
        // An unloaded pin waiting at its old page waits at the new one.
        if (tab.unloaded() && tab.fUrl == tab.fPinTarget && tab.fUrl != url) {
            if (tab.fState) {
                webkit_web_view_session_state_unref(tab.fState);
                tab.fState = nullptr;
            }
            tab.fUrl = url;
        }
        tab.fPinTarget = url;
    }
    // The page's own title is no name of its own (as on air/OS).
    tab.fPinTitle = own;
    if (fDelegate)
        fDelegate->tabChanged(tab, TitleChanged | AddressChanged);
    fBrowser->tabsChanged();
    fBrowser->saveSoon();
}

void Window::separateFromPin(Tab& tab)
{
    if (!tab.fPinned || tab.fOtr || tab.fUrl.empty() || tab.fUrl == tab.fPinTarget)
        return;
    Tab* lastPinned = nullptr;
    for (const auto& other : fTabs)
        if (other->fPinned)
            lastPinned = other.get();
    Tab& page = newTab(tab.restorableURL(), false, lastPinned, 0, tab.fContainer, tab.fTitle, tab.sessionState());
    page.fIcon = tab.fIcon;
    select(page);
    unloadPinned(tab, true);
}

void Window::scheduleCleanUp()
{
    // (A space can have a time of its own, #1361.)
    const int hours = summit::CloseUnusedHours(fBrowser->fProfile.tabPreferences.closeUnusedHours);
    const int64_t due = fPrivate || fClosing ? 0 : summit::NextCleanUpTime(hygieneTabs(), hours, fBrowser->fProfile.spaces);
    if (due == fCleanUpDue && (fCleanUpSource || !due))
        return;
    if (fCleanUpSource)
        g_source_remove(std::exchange(fCleanUpSource, 0));
    fCleanUpDue = due;
    const int64_t delay = summit::CleanUpDelay(due, summit::TabUseNow());
    if (delay < 0)
        return;
    fCleanUpSource = g_timeout_add_seconds(static_cast<guint>(delay), [](gpointer data) -> gboolean {
        for (auto& window : Browser::shared().windows())
            if (window->id() == GPOINTER_TO_SIZE(data)) {
                window->fCleanUpSource = 0;
                window->cleanUp();
                break;
            }
        return G_SOURCE_REMOVE;
    }, GSIZE_TO_POINTER(fId));
}

void Window::cleanUp()
{
    fCleanUpDue = 0;
    const int hours = summit::CloseUnusedHours(fBrowser->fProfile.tabPreferences.closeUnusedHours);
    if (!fPrivate && !fClosing) {
        const int64_t now = summit::TabUseNow();
        std::vector<uint64_t> ids;
        std::vector<summit::CleanedTab> records;
        for (int64_t id : summit::TabsToCleanUp(hygieneTabs(), now, hours, fBrowser->fProfile.spaces)) {
            Tab* tab = find(static_cast<uint64_t>(id));
            if (!tab)
                continue;
            ids.push_back(tab->fId);
            // Its address and title (it comes back as a new page).
            records.emplace_back(tab->closedURL(), tab->fTitle, tab->fSpace, tab->fContainer, tab->mayRecord());
        }
        if (!ids.empty()) {
            g_message("Summit: closed %zu tabs not used for a while", ids.size());
            fBrowser->fProfile.RecordCleanedTabs(std::move(records), now);
            fBrowser->fPages->refresh(summit::kArchivePage);
            closeTogether(ids, "Closed " + TabCount(ids.size()) + " you had not used for a while", true);
            fBrowser->saveSoon();
        }
    }
    scheduleCleanUp();
}

bool Window::previewLink(Tab& source, const std::string& link)
{
    const summit::LinkPreview rule { static_cast<int64_t>(fPreviewSource), fPreview ? static_cast<int64_t>(fPreview->fId) : 0 };
    // In the source's session: an off-the-record visit's own site only.
    const bool shares = !source.fOtr || summit::requestotr::OnSite(link, source.fOtr->site);
    const auto url = &source.window() == this && fDelegate
        ? rule.Target(link, static_cast<int64_t>(source.fId), fSelected ? static_cast<int64_t>(fSelected->fId) : 0, shares)
        : std::string();
    if (url.empty())
        return false;
    auto page = std::unique_ptr<Tab>(new Tab(*this, fBrowser->fNextTabId++, fPrivate));
    page->fContainer = source.fContainer;
    page->fOtr = source.fOtr;
    page->fUrl = url;
    page->fOpenerId = source.fId;
    fPreview = std::move(page);
    fPreviewSource = source.fId;
    fBrowser->createPage(*fPreview);
    fDelegate->showLinkPreview(*fPreview);
    return true;
}

void Window::closePreview(uint64_t preview)
{
    if (!fPreview || (preview && preview != fPreview->fId))
        return;
    if (fDelegate)
        fDelegate->closeLinkPreview(*fPreview);
    auto page = std::move(fPreview);
    fPreviewSource = 0;
    // What a closing tab tells them (closeTabs): none keeps the page.
    if (fBrowser->fFeeds)
        fBrowser->fFeeds->tabRemoved(*page);
    if (fBrowser->fTranslation)
        fBrowser->fTranslation->tabRemoved(*page);
    if (fBrowser->fElementPicker)
        fBrowser->fElementPicker->tabRemoved(*page);
    if (fBrowser->fPictureInPicture)
        fBrowser->fPictureInPicture->tabRemoved(*page);
    fBrowser->destroyPage(*page, false);
}

Tab* Window::keepPreview(uint64_t preview, bool split)
{
    const summit::LinkPreview rule { static_cast<int64_t>(fPreviewSource), fPreview ? static_cast<int64_t>(fPreview->fId) : 0 };
    if (!rule.Finish(preview ? static_cast<int64_t>(preview) : rule.page, true))
        return nullptr;
    Tab* source = find(fPreviewSource);
    if (fDelegate)
        fDelegate->closeLinkPreview(*fPreview);
    auto owned = std::move(fPreview);
    fPreviewSource = 0;
    // Next to its source, after the pinned tabs; the page goes with it.
    const size_t pinned = std::count_if(fTabs.begin(), fTabs.end(), [](auto& tab) { return tab->fPinned; });
    const size_t index = source ? std::max(indexOf(*source).value_or(fTabs.size()) + 1, pinned) : fTabs.size();
    Tab& page = fBrowser->insertTab(*this, std::move(owned), index, false);
    if (fDelegate && page.fView)
        fDelegate->pageCreated(page);
    if (!fGroups.empty())
        normalizeGroups();
    if (split && source) {
        if (auto error = tile(page, *source, summit::TileSide::Right); !error.empty() && fDelegate)
            fDelegate->notice(error);
    }
    select(page);
    fBrowser->scheduleBudgetCheck();
    return &page;
}

void Window::setType(const std::string& type)
{
    if (type == fType || (type != "normal" && type != "popup"))
        return;
    fType = type;
    updateChrome();
    stripChanged();
    if (fDelegate)
        fDelegate->windowChromeChanged();
    fBrowser->tabsChanged();
}

void Window::setState(const std::string& state)
{
    if (state == fState)
        return;
    fState = state;
    // A window that is minimized or full screen is still maximized behind it.
    if ((state == "maximized" || state == "normal") && fFrame.maximized != (state == "maximized")) {
        fFrame.maximized = !fFrame.maximized;
        if (keepsSize())
            fBrowser->saveSoon();
    }
    fBrowser->tabsChanged();
}

void Window::setAttention(bool requested, bool movingFocus)
{
    const bool attention = requested && fDelegate && (movingFocus || !fDelegate->windowIsActive());
    if (attention == fAttention)
        return;
    fAttention = attention;
    if (fDelegate)
        fDelegate->windowChromeChanged();
}

void Window::setTitlePreface(const std::string& preface)
{
    if (preface == fTitlePreface)
        return;
    fTitlePreface = preface;
    if (fDelegate)
        fDelegate->windowChromeChanged();
}

void Window::move(Tab& tab, size_t index)
{
    auto from = indexOf(tab);
    if (!from)
        return;
    index = std::min(index, fTabs.size() - 1);
    // Pinned tabs stay first, the others after them.
    size_t pinned = std::count_if(fTabs.begin(), fTabs.end(), [](auto& other) { return other->fPinned; });
    index = tab.fPinned ? std::min(index, pinned - 1) : std::max(index, pinned);
    if (*from == index)
        return;
    // One drag is one change (#724), however many places it passes.
    std::optional<StripChange> change;
    if (!fDelegate || !fDelegate->draggingTab() || fMovedKey != tab.fStripKey || fMoveSerial != fChangeSerial) {
        change.emplace(*this, "Move Tab");
        fMovedKey = tab.fStripKey;
        fMoveSerial = fChangeSerial;
        fMovedGroup = tab.fGroup;
        fMovedGroups = fGroups;
    } else if (tab.fGroup != fMovedGroup && !fGroupsBusy)
        regroupMovedTab(tab);
    auto owned = std::move(fTabs[*from]);
    fTabs.erase(fTabs.begin() + *from);
    fTabs.insert(fTabs.begin() + index, std::move(owned));
    if (fDelegate)
        fDelegate->tabMoved(tab, index);
    // A grouped tab dragged out of its group leaves it; one dragged into
    // the middle of a group joins it. The tabs it passes stay as they are.
    if (!fGroups.empty() && !fGroupsBusy) {
        if (!tab.fPinned)
            groupMovedTab(tab, index);
        normalizeGroups();
    }
    fBrowser->publish(*this);
    if (fBrowser->fExtensions)
        fBrowser->fExtensions->syncTabs(this, &tab);
    fBrowser->saveSoon();
}

// ---------------------------------------------------------------- tab groups

namespace {
int64_t gNextTabGroup = 1;
}

bool IsTabGroupColor(const std::string& name)
{
    return std::any_of(std::begin(kTabGroupColors), std::end(kTabGroupColors), [&](const auto& color) { return name == color.name; });
}

unsigned TabGroupRGB(const std::string& name)
{
    for (const auto& color : kTabGroupColors)
        if (name == color.name)
            return color.rgb;
    return kTabGroupColors[0].rgb;
}

const Window::TabGroup* Window::group(int64_t id) const
{
    for (const auto& group : fGroups)
        if (group.id == id)
            return &group;
    return nullptr;
}

void Window::groupsChanged()
{
    normalizeGroups();
    fBrowser->publish(*this);
    if (fDelegate)
        fDelegate->tabGroupsChanged();
    if (fBrowser->fExtensions)
        fBrowser->fExtensions->syncTabs(this, nullptr);
    fBrowser->tabsChanged();
    fBrowser->saveSoon();
}

void Window::normalizeGroups()
{
    if (fGroupsBusy)
        return;
    bool changed = false;
    auto clear = [&](Tab& tab) {
        if (tab.fGroup) {
            tab.fGroup = 0;
            changed = true;
        }
    };
    for (auto& tab : fTabs)
        if (tab->fPinned || (tab->fGroup && !group(tab->fGroup)))
            clear(*tab);
    // Groups in groups that are gone, in circles or too deep (#736).
    if (auto core = coreGroups(); summit::groups::Repair(core)) {
        for (size_t i = 0; i < fGroups.size(); ++i)
            fGroups[i].parent = core[i].parent;
        changed = true;
    }
    // A tab put between two tabs of a group (a link opened there) joins it.
    for (size_t i = 1; i + 1 < fTabs.size(); ++i)
        if (!fTabs[i]->fGroup && !fTabs[i]->fPinned)
            if (const int64_t around = commonGroup(fTabs[i - 1]->fGroup, fTabs[i + 1]->fGroup)) {
                fTabs[i]->fGroup = around;
                changed = true;
            }
    // A group's tabs, those of groups inside it among them, stay together:
    // its longest run keeps it. The outer groups first.
    std::vector<TabGroup> outerFirst = fGroups;
    std::stable_sort(outerFirst.begin(), outerFirst.end(), [this](const auto& a, const auto& b) { return groupDepth(a.id) < groupDepth(b.id); });
    for (const auto& group : outerFirst) {
        size_t bestStart = 0, bestLength = 0;
        for (size_t i = 0; i < fTabs.size();) {
            if (!inGroup(*fTabs[i], group.id)) {
                ++i;
                continue;
            }
            size_t end = i;
            while (end < fTabs.size() && inGroup(*fTabs[end], group.id))
                ++end;
            if (end - i > bestLength)
                bestStart = i, bestLength = end - i;
            i = end;
        }
        for (size_t i = 0; i < fTabs.size(); ++i)
            if (inGroup(*fTabs[i], group.id) && (i < bestStart || i >= bestStart + bestLength)) {
                fTabs[i]->fGroup = group.parent;
                changed = true;
            }
    }
    const size_t before = fGroups.size();
    std::vector<int64_t> empty;
    for (const auto& group : fGroups)
        if (std::none_of(fTabs.begin(), fTabs.end(), [&](const auto& tab) { return inGroup(*tab, group.id); }))
            empty.push_back(group.id);
    std::erase_if(fGroups, [&](const TabGroup& group) { return std::find(empty.begin(), empty.end(), group.id) != empty.end(); });
    changed |= normalizePinFolders();
    if ((changed || before != fGroups.size()) && fDelegate)
        fDelegate->tabGroupsChanged();
}

void Window::applyOrder(const std::vector<Tab*>& order)
{
    // Each in its place in turn: those before it already are.
    for (size_t i = 0; i < order.size() && i < fTabs.size(); ++i)
        if (fTabs[i].get() != order[i])
            move(*order[i], i);
}

int64_t Window::groupTabs(const std::vector<Tab*>& tabs, int64_t groupId, const std::string& title, const std::string& color, int64_t inside)
{
    std::vector<Tab*> moving;
    for (Tab* tab : tabs)
        if (tab && &tab->window() == this && std::find(moving.begin(), moving.end(), tab) == moving.end())
            moving.push_back(tab);
    if (moving.empty() || (groupId && !group(groupId)))
        return 0;
    StripChange change(*this, moving.size() == 1 ? "Group Tab" : "Group Tabs");
    fGroupsBusy = true;
    // Pinned tabs are unpinned first, as in Chrome.
    for (Tab* tab : moving)
        if (tab->fPinned && !tab->fPinID.empty() && pinsOn())
            leavePin(*tab, false); // the pin stays, without this tab
        else if (tab->fPinned)
            fBrowser->setPinned(*tab, false);
    // Where they go among the other tabs.
    std::vector<Tab*> rest;
    size_t before = 0;
    bool seenFirst = false;
    for (auto& tab : fTabs) {
        if (tab.get() == moving.front())
            seenFirst = true;
        if (std::find(moving.begin(), moving.end(), tab.get()) != moving.end())
            continue;
        rest.push_back(tab.get());
        if (!seenFirst)
            ++before;
    }
    const size_t pinned = std::count_if(rest.begin(), rest.end(), [](Tab* tab) { return tab->fPinned; });
    size_t position = before;
    const bool joining = groupId != 0;
    if (!groupId) {
        // A new group, in the first colour no group of the window has.
        groupId = gNextTabGroup++;
        std::string chosen = IsTabGroupColor(color) ? color : std::string();
        for (size_t i = 0; chosen.empty() && i < std::size(kTabGroupColors); ++i)
            if (std::none_of(fGroups.begin(), fGroups.end(), [&](const TabGroup& existing) { return existing.color == kTabGroupColors[i].name; }))
                chosen = kTabGroupColors[i].name;
        if (chosen.empty())
            chosen = kTabGroupColors[fGroups.size() % std::size(kTabGroupColors)].name;
        fGroups.push_back({ groupId, title, chosen, false, inside });
    } else {
        // After the group's last tab, its own or one of a group inside it.
        bool own = false;
        for (size_t i = 0; i < rest.size(); ++i)
            if (rest[i]->fGroup == groupId || (!own && inGroup(*rest[i], groupId))) {
                position = i + 1;
                own |= rest[i]->fGroup == groupId;
            }
    }
    position = std::clamp(position, std::min(pinned, rest.size()), rest.size());
    // Not into the middle of another group: after it.
    if (!joining)
        while (position > pinned && position < rest.size() && commonGroup(rest[position - 1]->fGroup, rest[position]->fGroup) != commonGroup(commonGroup(rest[position - 1]->fGroup, rest[position]->fGroup), inside))
            ++position;
    // A group's tabs are in one space (#685): the group's, or their first's.
    const Tab* lead = moving.front();
    for (const Tab* tab : rest)
        if (joining && inGroup(*tab, groupId))
            lead = tab;
    if (spacesOn()) {
        const std::string space = spaceOf(*lead).id;
        for (Tab* tab : moving) {
            fStripChanged |= spaceOf(*tab).id != space;
            tab->fSpace = space;
        }
    }
    for (Tab* tab : moving)
        tab->fGroup = groupId;
    rest.insert(rest.begin() + position, moving.begin(), moving.end());
    applyOrder(rest);
    fGroupsBusy = false;
    // The window goes with the selected tab.
    if (fSelected)
        followTabToSpace(*fSelected);
    if (fStripChanged)
        stripChanged();
    groupsChanged();
    return groupId;
}

void Window::ungroupTabs(const std::vector<Tab*>& tabs, bool ofAll)
{
    if (std::none_of(tabs.begin(), tabs.end(), [this](Tab* tab) { return tab && &tab->window() == this && tab->fGroup; }))
        return;
    StripChange change(*this, "Remove from Group");
    bool changed = false;
    fGroupsBusy = true;
    for (Tab* tab : tabs) {
        if (!tab || &tab->window() != this || !tab->fGroup)
            continue;
        // To the place after its group, so that the group stays together; into
        // the group around it, if there is one (#736).
        int64_t id = tab->fGroup;
        for (const auto* around = group(id); ofAll && around && around->parent; around = group(around->parent))
            id = around->parent;
        size_t last = 0;
        for (size_t i = 0; i < fTabs.size(); ++i)
            if (inGroup(*fTabs[i], id))
                last = i;
        const auto* leaving = group(id);
        tab->fGroup = leaving ? leaving->parent : 0;
        move(*tab, last);
        changed = true;
    }
    fGroupsBusy = false;
    if (changed)
        groupsChanged();
}

bool Window::updateGroup(int64_t id, std::optional<std::string> title, std::optional<std::string> color, std::optional<bool> collapsed)
{
    auto found = std::find_if(fGroups.begin(), fGroups.end(), [&](const TabGroup& group) { return group.id == id; });
    if (found == fGroups.end())
        return false;
    // Collapsing is not a change to undo.
    std::optional<StripChange> change;
    if ((title && *title != found->title) || (color && IsTabGroupColor(*color) && *color != found->color))
        change.emplace(*this, title && *title != found->title ? "Name Group" : "Change Group Color");
    if (title)
        found->title = *title;
    if (color && IsTabGroupColor(*color))
        found->color = *color;
    if (collapsed)
        found->collapsed = *collapsed;
    groupsChanged();
    return true;
}

void Window::ungroupAll(int64_t id)
{
    if (!group(id))
        return;
    StripChange change(*this, "Ungroup");
    // What is in it goes to the group around it, if any.
    const int64_t parent = group(id)->parent;
    for (auto& tab : fTabs)
        if (tab->fGroup == id)
            tab->fGroup = parent;
    for (auto& inner : fGroups)
        if (inner.parent == id)
            inner.parent = parent;
    std::erase_if(fGroups, [id](const TabGroup& group) { return group.id == id; });
    groupsChanged();
}

void Window::closeGroup(int64_t id)
{
    std::vector<uint64_t> closing;
    for (auto& tab : fTabs)
        if (inGroup(*tab, id))
            closing.push_back(tab->id());
    if (closing.empty())
        return;
    StripChange change(*this, "Close Group");
    closeTogether(closing, "Closed the group's " + TabCount(closing.size()));
}

Tab* Window::newTabInGroup(int64_t id)
{
    if (!group(id))
        return nullptr;
    // After its last own tab, else after those of the groups inside it.
    Tab* last = nullptr;
    for (auto& tab : fTabs)
        if (tab->fGroup == id || (inGroup(*tab, id) && (!last || last->fGroup != id)))
            last = tab.get();
    fGroupsBusy = true;
    Tab& tab = newTab({}, true, last);
    tab.fGroup = id;
    fGroupsBusy = false;
    // Open, and those around it too.
    for (int64_t each : summit::groups::Path(coreGroups(), id))
        updateGroup(each, std::nullopt, std::nullopt, false);
    return &tab;
}

void Window::moveGroup(int64_t id, int index)
{
    std::vector<Tab*> moving, rest;
    for (auto& tab : fTabs)
        (inGroup(*tab, id) ? moving : rest).push_back(tab.get());
    if (moving.empty())
        return;
    const size_t pinned = std::count_if(rest.begin(), rest.end(), [](Tab* tab) { return tab->fPinned; });
    size_t position = index < 0 ? rest.size() : std::clamp<size_t>(static_cast<size_t>(index), pinned, rest.size());
    // Not into the middle of another group: after it.
    // One it is in already keeps it; anywhere else it is out of that one.
    auto around = [&] { return position > pinned && position < rest.size() ? commonGroup(rest[position - 1]->fGroup, rest[position]->fGroup) : 0; };
    const int64_t parent = group(id)->parent;
    while (around() && commonGroup(around(), parent) != around())
        ++position;
    // At either end of the group it is in, it stays there.
    const bool beside = parent && ((position > pinned && commonGroup(rest[position - 1]->fGroup, parent) == parent)
        || (position < rest.size() && commonGroup(rest[position]->fGroup, parent) == parent));
    const int64_t into = beside ? parent : around();
    rest.insert(rest.begin() + position, moving.begin(), moving.end());
    StripChange change(*this, "Move Group");
    for (auto& moved : fGroups)
        if (moved.id == id)
            moved.parent = into;
    fGroupsBusy = true;
    applyOrder(rest);
    fGroupsBusy = false;
    groupsChanged();
}

std::string Window::tileGroup(int64_t id)
{
    std::vector<Tab*> tabs;
    for (auto& tab : fTabs)
        if (inGroup(*tab, id))
            tabs.push_back(tab.get());
    if (tabs.size() < 2)
        return "The group has only one tab.";
    const bool cut = tabs.size() > summit::kMaxTiles;
    if (cut)
        tabs.resize(summit::kMaxTiles);
    Tab* selected = std::find(tabs.begin(), tabs.end(), fSelected) != tabs.end() ? fSelected : tabs.front();
    for (Tab* tab : tabs)
        untile(*tab);
    for (size_t i = 1; i < tabs.size(); ++i)
        if (auto error = tile(*tabs[i], *tabs[i - 1], summit::TileSide::Right); !error.empty())
            return error;
    if (tabs.size() > 2)
        arrangeTiling(*tabs.front(), summit::TileArrangement::Grid);
    select(*selected);
    return cut ? "The group's first 16 tabs are tiled: a tiling has at most 16, four rows of four." : std::string();
}

void Window::sessionGroups(std::vector<summit::WindowSession::TabGroup>& groups, std::vector<uint32_t>& tabGroups) const
{
    groups.clear();
    tabGroups.clear();
    std::map<int64_t, uint32_t> index;
    for (const auto& group : fGroups) {
        groups.push_back({ group.title, group.color, group.collapsed });
        index[group.id] = static_cast<uint32_t>(groups.size());
    }
    for (size_t i = 0; i < fGroups.size(); ++i)
        if (auto parent = index.find(fGroups[i].parent); parent != index.end())
            groups[i].parent = parent->second;
    for (const auto& tab : fTabs)
        tabGroups.push_back(tab->fGroup && index.contains(tab->fGroup) ? index[tab->fGroup] : 0);
    if (groups.empty())
        tabGroups.clear();
}

void Window::restoreGroups(const std::vector<summit::WindowSession::TabGroup>& groups, const std::vector<uint32_t>& tabGroups)
{
    if (groups.empty())
        return;
    std::vector<int64_t> ids;
    for (const auto& saved : groups) {
        ids.push_back(gNextTabGroup++);
        fGroups.push_back({ ids.back(), saved.title, IsTabGroupColor(saved.color) ? saved.color : std::string("grey"), saved.collapsed });
    }
    for (size_t i = 0; i < groups.size(); ++i)
        if (groups[i].parent && groups[i].parent <= ids.size())
            fGroups[fGroups.size() - groups.size() + i].parent = ids[groups[i].parent - 1];
    for (size_t i = 0; i < fTabs.size() && i < tabGroups.size(); ++i)
        if (tabGroups[i] && tabGroups[i] <= ids.size())
            fTabs[i]->fGroup = ids[tabGroups[i] - 1];
    groupsChanged();
}

// ---------------------------------------------------------------- tab tiling (#336)

summit::TabTiling* Window::tilingOf(uint64_t tab)
{
    for (auto& tiling : fTilings)
        if (tiling.Contains(static_cast<int64_t>(tab)))
            return &tiling;
    return nullptr;
}

const summit::TabTiling* Window::tilingOf(const Tab& tab) const
{
    for (auto& tiling : fTilings)
        if (tiling.Contains(static_cast<int64_t>(tab.id())))
            return &tiling;
    return nullptr;
}

const summit::TabTiling* Window::shownTiling() const
{
    return fSelected ? tilingOf(*fSelected) : nullptr;
}

bool Window::onScreen(const Tab& tab) const
{
    if (&tab == fSelected)
        return true;
    const auto* tiling = shownTiling();
    return tiling && tiling->Contains(static_cast<int64_t>(tab.id()));
}

bool Window::onScreenNow(const Tab& tab) const
{
    return (!fCovered && onScreen(tab)) || (fBrowser->fPictureInPicture && fBrowser->fPictureInPicture->showing(tab));
}

Tab* Window::dropTile(Tab& tab)
{
    auto* tiling = tilingOf(tab.id());
    if (!tiling)
        return nullptr;
    const int64_t next = summit::NextTile(*tiling, static_cast<int64_t>(tab.id()));
    summit::RemoveTile(*tiling, static_cast<int64_t>(tab.id()));
    if (tiling->Count() < 2)
        std::erase_if(fTilings, [&](const summit::TabTiling& each) { return &each == tiling; });
    return next != static_cast<int64_t>(tab.id()) ? find(static_cast<uint64_t>(next)) : nullptr;
}

void Window::tilingsChanged()
{
    fBrowser->scheduleBudgetCheck();
    for (auto& tiling : fTilings)
        summit::NormalizeTiling(tiling);
    fBrowser->updateFollowers();
    if (const auto* tiling = shownTiling()) {
        for (int64_t id : tiling->Tabs())
            if (Tab* tile = find(static_cast<uint64_t>(id)))
                fBrowser->ensurePage(*tile);
    }
    if (fDelegate)
        fDelegate->tilingChanged();
    fBrowser->tabsChanged();
    fBrowser->saveSoon();
}

std::string Window::tile(Tab& tab, Tab& anchor, summit::TileSide side)
{
    if (&tab == &anchor || &tab.window() != this || &anchor.window() != this)
        return "A tab tiles with another tab of its window.";
    if (const auto* own = tilingOf(anchor); own && own->Contains(static_cast<int64_t>(tab.id()))) {
        // Already together: moved to that side of the anchor.
        auto copy = *own;
        summit::RemoveTile(copy, static_cast<int64_t>(tab.id()));
        if (!summit::AddTile(copy, static_cast<int64_t>(tab.id()), static_cast<int64_t>(anchor.id()), side))
            return "The tile could not move there.";
        *tilingOf(anchor.id()) = copy;
        tilingsChanged();
        return {};
    }
    auto* tiling = tilingOf(anchor.id());
    if (tiling && tiling->Count() >= summit::kMaxTiles)
        return "A tiling has at most 16 tabs: four rows of four.";
    dropTile(tab);
    tiling = tilingOf(anchor.id());
    if (!tiling) {
        summit::TabTiling fresh;
        fresh.id = fNextTiling++;
        fTilings.push_back(std::move(fresh));
        tiling = &fTilings.back();
    }
    if (!summit::AddTile(*tiling, static_cast<int64_t>(tab.id()), static_cast<int64_t>(anchor.id()), side)) {
        if (tiling->Count() < 2)
            std::erase_if(fTilings, [&](const summit::TabTiling& each) { return &each == tiling; });
        return "The tab could not be tiled there.";
    }
    // Tiles are in one space (#685): the anchor's.
    if (spacesOn() && !tab.fPinned && !anchor.fPinned && spaceOf(tab).id != spaceOf(anchor).id) {
        tab.fSpace = spaceOf(anchor).id;
        stripChanged();
    }
    // Next to its neighbour in the strip, unless pinning keeps it apart.
    if (auto from = indexOf(tab), at = indexOf(anchor); from && at && tab.fPinned == anchor.fPinned && *from != *at + 1 && *from + 1 != *at)
        move(tab, *from < *at ? *at : *at + 1);
    if (!fSelected || !onScreen(*fSelected) || !tilingOf(*fSelected))
        select(anchor);
    tilingsChanged();
    return {};
}

std::optional<Window::TileDrop> Window::tileDropAt(const Tab& dragged, float x, float y) const
{
    if (!fDelegate || &dragged.window() != this)
        return std::nullopt;
    const auto area = fDelegate->tileAreaRect();
    if (area.Width() < 2 || area.Height() < 2)
        return std::nullopt;
    // Points in the area's margin count as the nearest tile.
    x = std::clamp(x, area.left, area.right);
    y = std::clamp(y, area.top, area.bottom);
    std::vector<std::pair<int64_t, summit::TileRect>> tiles;
    const auto* tiling = shownTiling();
    if (tiling) {
        const auto frames = summit::TileFrames(*tiling, area, summit::kTileGap);
        const auto tabs = tiling->Tabs();
        for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i)
            tiles.emplace_back(tabs[i], frames[i]);
    } else if (fSelected) {
        tiles.emplace_back(static_cast<int64_t>(fSelected->id()), area);
    }
    // In a gap between tiles: the nearest tile.
    const std::pair<int64_t, summit::TileRect>* under = nullptr;
    float best = 0;
    for (const auto& each : tiles) {
        const auto& frame = each.second;
        float dx = x < frame.left ? frame.left - x : (x > frame.right ? x - frame.right : 0);
        float dy = y < frame.top ? frame.top - y : (y > frame.bottom ? y - frame.bottom : 0);
        if (!under || dx + dy < best) {
            under = &each;
            best = dx + dy;
        }
    }
    if (!under || under->first == static_cast<int64_t>(dragged.id()))
        return std::nullopt;
    const bool together = tiling && tiling->Contains(static_cast<int64_t>(dragged.id()));
    if (tiling && !together && tiling->Count() >= summit::kMaxTiles)
        return std::nullopt;
    const auto side = summit::TileDropSide(under->second, x, y);
    // Only where the tab fits: a row or column has at most four tiles.
    if (tiling) {
        auto copy = *tiling;
        summit::RemoveTile(copy, static_cast<int64_t>(dragged.id()));
        if (!summit::AddTile(copy, static_cast<int64_t>(dragged.id()), under->first, side))
            return std::nullopt;
    }
    return TileDrop { static_cast<uint64_t>(under->first), side, summit::TileDropRect(under->second, side) };
}

bool Window::untile(Tab& tab)
{
    if (!tilingOf(tab))
        return false;
    dropTile(tab);
    tilingsChanged();
    return true;
}

bool Window::endTiling(Tab& tab)
{
    auto* tiling = tilingOf(tab.id());
    if (!tiling)
        return false;
    std::erase_if(fTilings, [&](const summit::TabTiling& each) { return &each == tiling; });
    tilingsChanged();
    return true;
}

std::string Window::toggleSplit()
{
    if (!fSelected)
        return {};
    if (tilingOf(*fSelected)) {
        endTiling(*fSelected);
        return {};
    }
    const auto strip = stripTabs();
    const auto at = std::find(strip.begin(), strip.end(), fSelected);
    if (at != strip.end() && at != strip.begin())
        return tile(*fSelected, **(at - 1));
    if (at != strip.end() && at + 1 != strip.end())
        return tile(*fSelected, **(at + 1), summit::TileSide::Left);
    return "There is no other tab to put beside this one.";
}

void Window::stepTile(int by)
{
    const auto* tiling = shownTiling();
    if (!tiling || !fSelected)
        return;
    if (Tab* next = find(static_cast<uint64_t>(summit::NextTile(*tiling, static_cast<int64_t>(fSelected->id()), by))))
        select(*next);
}

bool Window::arrangeTiling(Tab& tab, summit::TileArrangement arrangement)
{
    auto* tiling = tilingOf(tab.id());
    if (!tiling)
        return false;
    summit::SetTileArrangement(*tiling, arrangement);
    tilingsChanged();
    return true;
}

bool Window::moveTileSplitter(Tab& tab, size_t index, float position, const summit::TileRect& area)
{
    auto* tiling = tilingOf(tab.id());
    if (!tiling)
        return false;
    const auto splitters = summit::TileSplitters(*tiling, area, summit::kTileGap);
    if (index >= splitters.size()
        || !summit::MoveTileSplitter(*tiling, splitters[index], position, area, summit::kTileGap, summit::kTileMinimum))
        return false;
    if (fDelegate)
        fDelegate->tilingChanged();
    fBrowser->saveSoon();
    return true;
}

bool Window::setFollower(Tab& leader, bool on)
{
    auto* tiling = tilingOf(leader.id());
    if (!tiling)
        return false;
    if (on) {
        tiling->leader = static_cast<int64_t>(leader.id());
        tiling->follower = summit::NextTile(*tiling, tiling->leader);
    } else
        tiling->leader = tiling->follower = 0;
    tilingsChanged();
    return true;
}

std::string Window::openTiled(Tab& source, const std::string& url, bool follower)
{
    if (const auto* tiling = tilingOf(source); tiling && tiling->Count() >= summit::kMaxTiles)
        return "A tiling has at most 16 tabs: four rows of four.";
    Tab& tab = newTab(url, false, &source, 0, source.fContainer);
    auto error = tile(tab, source, summit::TileSide::Right);
    if (error.empty() && follower) {
        setFollower(source, true);
        if (const auto* tiling = tilingOf(source); !tiling || !tiling->leader)
            return "Follower mode is for two tiles.";
    }
    return error;
}

std::vector<summit::WindowSession::Tiling> Window::sessionTilings() const
{
    std::vector<summit::WindowSession::Tiling> saved;
    auto index = [&](int64_t id) -> int32_t {
        for (size_t i = 0; i < fTabs.size(); ++i)
            if (static_cast<int64_t>(fTabs[i]->id()) == id)
                return static_cast<int32_t>(i);
        return -1;
    };
    for (const auto& tiling : fTilings) {
        summit::WindowSession::Tiling entry;
        entry.columns = tiling.columns;
        entry.arrangement = summit::TileArrangementName(tiling.arrangement);
        entry.lineShares = tiling.lineShares;
        entry.tileShares = tiling.tileShares;
        bool complete = true;
        for (const auto& line : tiling.lines) {
            std::vector<uint32_t> indices;
            for (int64_t id : line) {
                int32_t at = index(id);
                if (at < 0)
                    complete = false;
                else
                    indices.push_back(static_cast<uint32_t>(at));
            }
            entry.lines.push_back(std::move(indices));
        }
        if (!complete)
            continue;
        entry.leader = tiling.leader ? index(tiling.leader) : -1;
        entry.follower = tiling.follower ? index(tiling.follower) : -1;
        saved.push_back(std::move(entry));
    }
    return saved;
}

void Window::restoreTilings(const std::vector<summit::WindowSession::Tiling>& saved)
{
    fTilings.clear();
    std::set<int64_t> used;
    for (const auto& entry : saved) {
        summit::TabTiling tiling;
        tiling.id = fNextTiling++;
        tiling.columns = entry.columns;
        tiling.arrangement = summit::ParseTileArrangement(entry.arrangement).value_or(summit::TileArrangement::Custom);
        tiling.lineShares = entry.lineShares;
        tiling.tileShares = entry.tileShares;
        bool dropped = false;
        for (const auto& line : entry.lines) {
            std::vector<int64_t> ids;
            for (uint32_t at : line) {
                if (at < fTabs.size() && !used.contains(static_cast<int64_t>(fTabs[at]->id()))) {
                    ids.push_back(static_cast<int64_t>(fTabs[at]->id()));
                    used.insert(ids.back());
                } else
                    dropped = true;
            }
            tiling.lines.push_back(std::move(ids));
        }
        auto idAt = [&](int32_t at) -> int64_t { return at >= 0 && static_cast<size_t>(at) < fTabs.size() ? static_cast<int64_t>(fTabs[at]->id()) : 0; };
        tiling.leader = idAt(entry.leader);
        tiling.follower = idAt(entry.follower);
        // A tiling whose tab did not come back keeps its others, equal.
        if (dropped) {
            tiling.lineShares.clear();
            tiling.tileShares.clear();
        }
        summit::NormalizeTiling(tiling);
        if (tiling.Count() >= 2 && tiling.Count() <= summit::kMaxTiles)
            fTilings.push_back(std::move(tiling));
    }
    if (fDelegate)
        fDelegate->tilingChanged();
}

std::vector<OpenTab> Window::suggestibleTabs() const
{
    std::vector<OpenTab> result;
    size_t position = 0;
    for (const auto& tab : fTabs) {
        ++position;
        if (!fSelected || tab.get() == fSelected || tab->offTheRecord() != fSelected->offTheRecord() || !fBrowser->mayShow(*tab)) continue;
        std::string label = "Tab " + std::to_string(position);
        if (auto* container = fBrowser->findContainer(tab->container())) label += " · " + container->name;
        if (auto* parent = group(tab->group()); parent && !parent->title.empty()) label += " · " + parent->title;
        // Found by its own name (#712), or its pin's, and by the page's title.
        const auto name = tab->name().empty() && tab->fPinned && pinsOn() && tab->displayTitle() != tab->title() ? tab->displayTitle() : tab->name();
        result.push_back({static_cast<int64_t>(tab->id()), tab->url(), name.empty() ? tab->title()
                : tab->title().empty() ? name : name + " — " + tab->title(), std::move(label), {}, tab->container() != fSelected->container()});
    }
    // The pins that no tab here has yet (#1030).
    if (fSelected && !fSelected->offTheRecord() && pinsOn())
        for (const auto& listed : listedTabs(false))
            if (!listed.tab) {
                const auto* container = fBrowser->findContainer(listed.container);
                result.push_back({ static_cast<int64_t>(listed.id), listed.url, listed.title, container ? "Pinned · " + container->name : "Pinned", {},
                    listed.container != fSelected->container() });
            }
    return result;
}

std::vector<SearchEngine> Window::searchChoices(const std::string& text) const
{
    if (fTor || !fSelected || fBrowser->fProfile.bookmarks.ResolveKeyword(text)) return {};
    return SearchChoices(text, fPrivate || fSelected->offTheRecord());
}

void Window::goResolved(const std::string& url)
{
    if (!fSelected || url.empty()) return;
    fBrowser->noteUserGesture();
    if (fGoInNewTab) {
        newTabByUser(url, fSelected->container());
        return;
    }
    fBrowser->navigate(*fSelected, url);
}

void Window::acceptSuggestion(std::string text, uint64_t tabID, std::string engine)
{
    if (tabID) {
        if (!HasOpenTab(suggestibleTabs(), tabID)) return;
        auto* tab = listedTab(tabID);
        if (!tab) return;
        if (auto* parent = group(tab->group()); parent && parent->collapsed)
            updateGroup(parent->id, {}, {}, false);
        select(*tab);
    } else if (!engine.empty()) {
        if (!fTor && fSelected && !fBrowser->fProfile.bookmarks.ResolveKeyword(text))
            goResolved(SearchOnce(engine, text, fPrivate || fSelected->offTheRecord()));
    } else go(text);
}

std::string_view preferencesPage(std::string_view section)
{
    if (section == "security" || section == "data" || section == "compatibility") return "privacy";
    if (section == "links") return "sites";
    if (section == "languages" || section == "since-last-visit") return "browsing";
    for (std::string_view page : { "appearance", "tabs", "browsing", "privacy", "autofill", "sites", "containers", "network", "sync", "shortcuts",
             "developer", "experimental" })
        if (section == page) return page;
    return "general";
}

std::vector<summit::Suggestion> Window::commandRows(const std::string& typed, const std::function<bool(std::string_view)>& supported,
    const std::function<std::string(std::string_view)>& shortcut) const
{
    if (!fWebApp.empty()) return {};
    const auto& url = fSelected ? fSelected->url() : std::string();
    const summit::commands::Where where{url.starts_with("http://") || url.starts_with("https://") || url.starts_with("file:"),
        fPrivate, fTor};
    // Those that would do nothing now are not offered.
    auto useful = [&](std::string_view id) {
        if (id == "duplicate-tab")
            return !url.empty();
        if (!commandUseful(id))
            return false;
        if (id == "split-view")
            return shownTiling() || stripTabs().size() > 1;
        if (id == "next-pane" || id == "previous-pane")
            return shownTiling() != nullptr;
        if (id == "next-space" || id == "previous-space")
            return spacesOn() && fBrowser->spaces().size() > 1;
        if (id == "media-controls")
            return !fBrowser->look().mediaCards(*this).empty();
        return true;
    };
    auto rows = summit::commands::Suggest(typed, where, fBrowser->fProfile.commandPicks, std::time(nullptr), 5,
        [&](std::string_view id) { return useful(id) && supported(id); }, shortcut);
    for (auto& row : rows)
        if (auto label = commandLabel(row.command); !label.empty())
            row.title = std::move(label);
    return rows;
}

void Window::commandChosen(const std::string& typed, std::string_view id)
{
    if (fPrivate || fTor || (fSelected && fSelected->offTheRecord())) return;
    summit::commands::RecordPick(fBrowser->fProfile.commandPicks, typed, id, std::time(nullptr));
    fBrowser->saveSoon();
}

void Window::updatePin(Tab& tab)
{
    const auto url = WebActionURL(tab.url());
    if (!tab.fPinned || tab.fOtr || url.empty()) return;
    if (changePin(tab, "Use Current Page as Pin", url, nullptr, tab.fTitle)) return;
    tab.fPinTarget = url;
    fBrowser->saveSoon();
}

void Window::backToPin(Tab& tab)
{
    if (!tab.fPinned || tab.fOtr || tab.fPinTarget.empty() || tab.fPinTarget == tab.url()) return;
    select(tab);
    goResolved(tab.fPinTarget);
}

std::vector<uint64_t> Window::recentIDs() const
{
    std::vector<Tab*> ordered;
    for (const auto& tab : fTabs)
        if (fSelected && tab->offTheRecord() == fSelected->offTheRecord() && fBrowser->mayShow(*tab)) ordered.push_back(tab.get());
    std::stable_sort(ordered.begin(), ordered.end(), [](auto* a, auto* b) { return a->fSelectionOrder > b->fSelectionOrder; });
    std::vector<uint64_t> ids;
    for (auto* tab : ordered) ids.push_back(tab->id());
    return ids;
}

summit::SearchEngine Window::searchEngine(const Tab* tab) const
{
    if (!tab)
        tab = fSelected;
    return summit::SuggestionSearchEngine(fTor, fPrivate || (tab && tab->unrecorded()));
}

summit::Address Window::resolve(const std::string& text, const Tab* tab) const
{
    auto address = summit::ResolveAddress(text, [this](std::string_view word) {
        return fBrowser->fProfile.bookmarks.ResolveKeyword(word).has_value();
    });
    if (address.search)
        address.url = searchEngine(tab).URL(address.terms.empty() ? text : address.terms);
    return address;
}

void Window::go(const std::string& text, Tab* target)
{
    std::string trimmed = summit::Trim(text);
    if (trimmed.empty())
        return;
    std::string url, http;
    if (auto keyword = fBrowser->fProfile.bookmarks.ResolveKeyword(trimmed))
        url = keyword->url;
    else if (auto tor = fTor ? Browser::torAddress(trimmed) : std::nullopt)
        url = *tor; // an onion site, or DuckDuckGo's onion service
    else
        url = fBrowser->addressToLoad(resolve(trimmed, target), fTor, http);
    if (url.empty())
        return;
    if (!target && fSelected && fGoInNewTab) {
        fBrowser->noteUserGesture();
        newTabByUser(url, fSelected->container()).fHttpOffer = http;
        return;
    }
    Tab& tab = target ? *target : (fSelected ? *fSelected : newTab(url));
    // A typed address is the user's: a download it starts is not the page's.
    fBrowser->noteUserGesture();
    fBrowser->navigate(tab, url);
    tab.fHttpOffer = http;
    tab.fHttpContinued.clear();
}

std::string Browser::addressToLoad(const summit::Address& address, bool tor, std::string& offer) const
{
    // Always on here but in tests (the engine reads the same variable).
    static const bool httpsFirst = g_strcmp0(g_getenv("SUMMIT_HTTPS_FIRST"), "0") != 0;
    const std::string http = summit::AddressToLoad(address, httpsFirst);
    // With HTTPS-Only (always in a Tor window) the page asks before http anyway.
    if (http == address.url || tor || siteHttpsOnly(http))
        return http;
    std::string known = address.url;
    if (g_autofree gchar* ascii = g_hostname_to_ascii(summit::AddressHost(http).c_str()))
        known = std::string("https://") + ascii;
    if (!fProfile.OpenedOverHttps(known))
        return http;
    offer = http;
    return summit::AddressToLoad(address, false);
}

namespace {
std::string sProfileID = summit::BrowserProfiles::kDefaultID;

std::string ApplicationIDFor(const std::string& id)
{
    return id == summit::BrowserProfiles::kDefaultID ? "works.airos.Summit" : "works.airos.Summit.Profile_" + id;
}
} // namespace

void TakeProfileArgument(int& argc, char** argv)
{
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        std::string id;
        if (!strncmp(argv[i], "--profile=", 10))
            id = argv[i] + 10;
        else if (!strcmp(argv[i], "--profile") && i + 1 < argc)
            id = argv[++i];
        else {
            argv[kept++] = argv[i];
            continue;
        }
        if (summit::BrowserProfiles::ValidID(id))
            sProfileID = id;
        else
            fprintf(stderr, "Summit: \"%s\" is not a profile's identifier (lower-case letters and digits)\n", log::Private(id));
    }
    argv[kept] = nullptr;
    argc = kept;
}

const std::string& CurrentProfileID()
{
    return sProfileID;
}

std::string ApplicationID()
{
    return ApplicationIDFor(sProfileID);
}

char** TakeCommandLine(int argc, char** argv)
{
    static std::vector<std::string> texts(argv, argv + argc);
    static std::vector<char*> pointers;
    for (auto& text : texts)
        pointers.push_back(text.data());
    pointers.push_back(nullptr);
    for (int i = 1; i < argc; ++i) {
        char* text = argv[i];
        if (!strncmp(text, "--", 2)) {
            text = strchr(text, '=');
            if (!text)
                continue;
            ++text;
        }
        explicit_bzero(text, strlen(text));
    }
    return pointers.data();
}

void GateSandboxSwitches(int& argc, char** argv)
{
    bool testing = false;
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--testing"))
            testing = true;
        else
            argv[kept++] = argv[i];
    }
    argv[kept] = nullptr;
    argc = kept;

    g_autofree char* binary = g_file_read_link("/proc/self/exe", nullptr);
    // The packages' /opt/summit, and the AppImage's copy of it wherever it is
    // mounted (/tmp/.mount_Summit.../opt/summit).
    const bool release = binary && (g_str_has_prefix(binary, "/opt/summit/") || g_strrstr(binary, "/opt/summit/bin/"));
    // #411's rule for every testing switch (SUMMIT_TEST_INSTALL, SUMMIT_MCP,
    // traces...), as air/OS applies it: unset in the installed packages unless
    // started with --testing, before anything reads them.
    if (release) {
        // WebDriver's address (WEBKIT_INSPECTOR_SERVER) is the one switch
        // --automation keeps: the driver sets it, and AutomationRequested
        // allows it on this computer only.
        std::string automationAddress;
        for (int i = 1; i < argc; ++i)
            if (!strcmp(argv[i], "--automation"))
                if (const char* address = g_getenv("WEBKIT_INSPECTOR_SERVER"))
                    automationAddress = address;
        g_autofree char* folder = g_path_get_dirname(binary);
        summit::testing::GateEnvironment(true, testing, environ, folder);
        if (!automationAddress.empty() && !g_getenv("WEBKIT_INSPECTOR_SERVER"))
            g_setenv("WEBKIT_INSPECTOR_SERVER", automationAddress.c_str(), TRUE);
        std::string names;
        for (const auto& name : summit::testing::IgnoredSwitches())
            if (automationAddress.empty() || name != "WEBKIT_INSPECTOR_SERVER")
                names += (names.empty() ? "" : ", ") + name;
        if (!names.empty())
            fprintf(stderr, "Summit: ignoring %s (start with --testing to keep them)\n", log::Plain(names));
    }
    if (testing || !release)
        return;
    std::string ignored;
    if (const char* disabled = g_getenv("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS"); disabled && strcmp(disabled, "0")) {
        g_unsetenv("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS");
        ignored = "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS";
    }
    if (const char* network = g_getenv("SUMMIT_NETWORK_SANDBOX"); network && !strcmp(network, "0")) {
        g_unsetenv("SUMMIT_NETWORK_SANDBOX");
        ignored += std::string(ignored.empty() ? "" : ", ") + "SUMMIT_NETWORK_SANDBOX";
    }
    if (!ignored.empty())
        fprintf(stderr, "Summit: ignoring %s: the sandbox stays on (start with --testing to keep them)\n", log::Plain(ignored));
}

std::string PermissionLabel(const std::string& permission)
{
    static const std::pair<const char*, const char*> names[] = { { "geolocation", "Location" }, { "notifications", "Notifications" },
        { "camera", "Camera" }, { "microphone", "Microphone" }, { "popups", "Pop-up windows" }, { "autoplay", "Media that play by themselves" }, { "storage-access", "Cross-site cookies" },
        { "local-network", "Local network" }, { "loopback-network", "Apps on this computer" },
        { "protected-media", "Protected video and audio" } };
    for (const auto& [name, label] : names) {
        if (permission == name)
            return label;
    }
    return permission;
}

const std::vector<ClearRange>& ClearRanges()
{
    static const std::vector<ClearRange> ranges = { { "The last hour", 3600 }, { "The last 24 hours", 86400 },
        { "The last 7 days", 7 * 86400 }, { "The last 4 weeks", 28 * 86400 }, { "Everything", 0 } };
    return ranges;
}

// ---------------------------------------------------------------- browser

Browser& Browser::shared()
{
    return *sShared;
}

bool Browser::started()
{
    return sShared;
}

std::string Browser::start(WPEDisplay* display)
{
    if (sShared)
        return {};
    sShared = new Browser;
    return sShared->open(display);
}

// The way of the profile's pages for the sync helper, asked on the sync's thread.
static struct {
    std::mutex lock;
    RequestRoute route;
    std::string paused; // the network lock's reason
    bool refused = false; // the keyring's password for the proxy
} gSyncRoute;

std::string Browser::open(WPEDisplay* display)
{
    fDisplay = display;
    // Before the first web process, which inherits the environment it sets.
    ConfigureVideoForDisplay(display);
    fConfigDir = XdgDirectory(g_get_user_config_dir());
    fDataDir = XdgDirectory(g_get_user_data_dir());
    fCacheDir = XdgDirectory(g_get_user_cache_dir());
    // Another profile than the default (#157): its folders of its own.
    if (sProfileID != summit::BrowserProfiles::kDefaultID) {
        // WebDriver's runs name a profile of their own (--automation
        // --profile wpt): made when there is none yet.
        if (!summit::BrowserProfiles::Load(fConfigDir).Find(sProfileID) && AutomationRequested()) {
            std::string error;
            summit::BrowserProfiles::Update(fConfigDir, [](summit::BrowserProfiles& list) {
                return !list.Find(sProfileID) && list.Add(sProfileID, list.UnusedColor()).id == sProfileID;
            }, error);
            if (!error.empty())
                g_warning("Summit: making the profile \"%s\": %s", log::Private(sProfileID), log::Private(error));
        }
        if (!summit::BrowserProfiles::Load(fConfigDir).Find(sProfileID))
            return "There is no profile \"" + sProfileID + "\".";
        fConfigDir = summit::BrowserProfiles::Directory(fConfigDir, sProfileID);
        fDataDir = summit::BrowserProfiles::Directory(fDataDir, sProfileID);
        fCacheDir = summit::BrowserProfiles::Directory(fCacheDir, sProfileID);
    }
    // The profile's folders are the user's alone (#431, as Chrome's and
    // Firefox's): made 0700, and tightened when an earlier Summit made them
    // readable by others (the files in them then are out of reach too).
    std::error_code ignored;
    for (auto* dir : { &fConfigDir, &fDataDir, &fCacheDir }) {
        std::filesystem::create_directories(*dir, ignored);
        struct stat info;
        if (!lstat(dir->c_str(), &info) && S_ISDIR(info.st_mode) && info.st_uid == geteuid() && (info.st_mode & 077))
            chmod(dir->c_str(), 0700);
    }
    // Before the engine's first process, which inherits it (#1074).
    scriptcache::Start(fCacheDir);
    fProfilePath = fConfigDir / "profile.json";
    summit::ProfileLoad load = summit::Profile::LoadOrRestore(fProfilePath);
    fProfile = std::move(load.profile);
    // Summit's own connections (#625): the user's switches, before any of
    // them can run.
    summit::SetOwnConnectionChoices(fProfile.services);
    // First-run setup (#647): a new profile's own connections wait for it,
    // unless this start skips it (--no-first-run, WebDriver, the MCP server
    // on: test profiles).
    {
        const char* mcp = g_getenv("SUMMIT_MCP");
        fFirstRunSkip = summit::firstrun::SkipReason(fProfile,
            { NoFirstRunRequested(), AutomationRequested(), mcp && !strcmp(mcp, "1"), false });
        fFirstRunPending = fFirstRunSkip.empty();
        summit::HoldOwnConnections(fFirstRunPending);
        if (!fProfile.setupDone && !fFirstRunPending)
            g_message("Summit: first-run setup skipped (%s)", log::Plain(fFirstRunSkip));
    }
    fFamiliarHosts = fProfile.FamiliarHosts();
    fProfileWritable = load.writable;
    fWriter.OnTrouble([](const std::string& reason) {
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::string> reason(static_cast<std::string*>(data));
            Browser::shared().savingTrouble(*reason);
        }, new std::string(reason));
    });
    // Before the first of Summit's own requests.
    giveOwnRequestWay();
    summit::network::SetProxyRefused([] {
        g_idle_add_once([](gpointer) {
            auto& browser = Browser::shared();
            if (browser.fSavedProxySignIns.empty() && ProxySignInsOf(browser.fSession).empty())
                return;
            g_message("Summit: a proxy refused its name and password: not sent again until they are typed");
            browser.fSavedProxySignIns.clear();
            {
                std::lock_guard lock(gSyncRoute.lock);
                gSyncRoute.refused = true;
            }
            ForgetProxySignIns(browser.fSession);
            browser.giveOwnRequestWay();
        }, nullptr);
    });
    fProfile.ApplySearchSettings();
    // !bangs (#624): Kagi's list, built in, indexed when first typed.
    summit::bangs::SetListLoader([] { return std::string(summit::desktop::BuiltInResource("bangs/bangs.tsv")); });
    applyMediaAids(true);
    loadOffTheRecordSites();
    watchPrivateLock();
    // Before the content blocker starts (Protections), which automation skips.
    fAutomation = AutomationRequested();
    // window.print(): the tab's window prints it (printTab).
    webkit_summit_set_print_handler(+[](WebKitWebView* view, guint64 frame, gpointer data) {
        auto* self = static_cast<Browser*>(data);
        for (auto& window : self->fWindows)
            for (auto& tab : window->tabs())
                if (tab->fView == view && window->fDelegate) {
                    self->printTab(*tab, frame);
                    return;
                }
    }, this);
    if (!load.error.empty())
        g_warning("Summit: profile: %s%s%s", log::Private(load.error), load.restoredFrom.empty() ? "" : "; restored ", log::Private(load.restoredFrom));
    fMaxLivePages = LivePageBudget();

    // The Web Inspector's server (inspectorAddress()), only when asked for:
    // any program of any user of the machine can connect to the port.
    if (const char* address = g_getenv("WEBKIT_INSPECTOR_HTTP_SERVER"))
        fInspectorAddress = std::string("http://") + address;
    else if (g_getenv("SUMMIT_INSPECTOR")) {
        int listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in local { };
        local.sin_family = AF_INET;
        local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(local);
        if (listener >= 0 && !bind(listener, reinterpret_cast<sockaddr*>(&local), sizeof(local))
            && !getsockname(listener, reinterpret_cast<sockaddr*>(&local), &length)) {
            std::string address = "127.0.0.1:" + std::to_string(ntohs(local.sin_port));
            g_setenv("WEBKIT_INSPECTOR_HTTP_SERVER", address.c_str(), TRUE);
            fInspectorAddress = "http://" + address;
        }
        if (listener >= 0)
            close(listener);
    }

    webkit_summit_inspector_set_window_handler([](WPEView* view, guint event, gpointer) {
        if (shared().inspectorWindow)
            shared().inspectorWindow(view, event);
    }, nullptr);

    // The network process's sandbox (#486, the engine's BubblewrapLauncher):
    // it may write only to these folders. SUMMIT_NETWORK_SANDBOX=0 leaves it
    // unconfined; WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS turns it off with
    // the web processes' sandbox.
    if (const char* network = g_getenv("SUMMIT_NETWORK_SANDBOX"); !network || strcmp(network, "0")) {
        std::filesystem::path downloads = downloadDirectory();
        std::error_code ignored;
        std::filesystem::create_directories(downloads, ignored);
        if (struct stat info; !stat(downloads.c_str(), &info)) {
            fNetworkDownloads = downloads;
            fNetworkDownloadsID = { info.st_dev, info.st_ino };
        } else
            fNetworkDownloads = fCacheDir / "downloads"; // networkFolder() makes it
        std::string paths = fDataDir.string() + ":" + fCacheDir.string() + ":" + downloads.string();
        g_setenv("SUMMIT_NETWORK_PROCESS_PATHS", paths.c_str(), TRUE);
        // It reads the compiled content rule lists there, and cannot change them.
        g_setenv("SUMMIT_NETWORK_PROCESS_READ_ONLY_PATHS", (fDataDir / "content-blocker" / "Compiled").c_str(), TRUE);
    }
    if (const char* disabled = g_getenv("WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS"); disabled && strcmp(disabled, "0"))
        g_warning("Summit: the sandbox is off (WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS): web pages run with your rights");
    // The desktop's proxy script: before the network process starts, whose
    // environment names it, and before anything asks for a proxy.
    DesktopScript::shared().prepare(fDataDir, fProfile.network.proxy.mode == "pac" ? fProfile.network.proxy.pacURL : std::string(), [this] { proxyScriptAnswered(); });
    fContext = webkit_web_context_new();
    // The notification permissions each new web process and service worker
    // starts with (#148); changes reach the running ones (syncNotificationPermissions).
    fAppliedNotificationPermissions = notificationPermissions();
    g_signal_connect(fContext, "initialize-notification-permissions", G_CALLBACK(+[](WebKitWebContext*, gpointer data) {
        static_cast<Browser*>(data)->initializeNotificationPermissions();
    }), this);
    webkit_web_context_register_uri_scheme(fContext, "summit-reader", [](WebKitURISchemeRequest* request, gpointer data) {
        auto* view = webkit_uri_scheme_request_get_web_view(request);
        const char* uri = webkit_uri_scheme_request_get_uri(request);
        for (const auto& window : static_cast<Browser*>(data)->windows()) {
            for (const auto& tab : window->tabs()) {
                if (!view || tab->view() != view || tab->fReaderHTML.empty() || tab->fReaderURL != uri)
                    continue;
                const auto html = summit::WithReaderLook(tab->fReaderHTML, static_cast<Browser*>(data)->fProfile.readerLook);
                g_autoptr(GBytes) bytes = g_bytes_new(html.data(), html.size());
                g_autoptr(GInputStream) stream = g_memory_input_stream_new_from_bytes(bytes);
                webkit_uri_scheme_request_finish(request, stream, html.size(), "text/html; charset=utf-8");
                return;
            }
        }
        g_autoptr(GError) error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "The Reader article is no longer available.");
        webkit_uri_scheme_request_finish_error(request, error);
    }, this, nullptr);
    // The protections, before the first session and page (#483).
    fProtections = std::make_unique<Protections>(*this);
    fProtections->start(fDataDir / "content-blocker");
    fStartedAt = NowMs();
    fPasswords = std::make_unique<Passwords>(*this);
    fPasskeys = std::make_unique<Passkeys>(*this);
    fPasskeys->install();
    fVpn = std::make_unique<Vpn>(*this);
    vpnSettingsChanged();
    fAutoFill = std::make_unique<AutoFill>(*this);
    fSinceLastVisit = std::make_unique<SinceLastVisit>(*this);
    fPageWatches = std::make_unique<PageWatches>(*this);
    fLook = std::make_unique<Look>(*this);
    if (fProfileWritable && !fAutomation && load.error.empty()) {
        std::error_code error;
        auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
        const auto helper = error ? std::filesystem::path("/opt/summit/bin/summit-rclone") : exe.parent_path() / "summit-rclone";
        auto stores = SyncStores(fAutoFill->formHistory(), sProfileID == summit::BrowserProfiles::kDefaultID, fConfigDir.string());
        // The worker asks for a pulse when it needs the profile, has a
        // sign-in link or has finished (from its own thread).
        stores.wake = [this] {
            g_idle_add_full(G_PRIORITY_DEFAULT, +[](gpointer browser) -> gboolean {
                static_cast<Browser*>(browser)->wakeSync();
                return G_SOURCE_REMOVE;
            }, this, nullptr);
        };
        // An unlock lasts until Lock or Disconnect: the vault keys are kept
        // sealed under a key in the desktop's keyring.
        if (SecretsAvailable())
            stores.protect = [profile = fConfigDir.string()](bool seal, std::string_view in, std::string& out) {
                return ProtectSyncKeys(profile, seal, in, out);
            };
        stores.openTabs = [this] { return tabsForSync(); };
        stores.deviceName = "Linux computer";
        stores.platform = "linux";
        summit::sync::SetHelperNetworkSource([](const std::vector<std::string>& hosts) -> std::optional<summit::sync::HelperNetwork> {
            std::unique_lock lock(gSyncRoute.lock);
            if (!gSyncRoute.paused.empty()) {
                summit::sync::HelperNetwork paused;
                paused.refuse = gSyncRoute.paused;
                return paused;
            }
            // The desktop's setting can take its time to answer.
            const auto route = gSyncRoute.route;
            const bool ask = !gSyncRoute.refused;
            lock.unlock();
            auto network = route.helperNetwork(hosts);
            // At a start the sync can come before the keyring's answer.
            std::string host;
            unsigned port = 0;
            if (ask && network.proxyUser.empty() && ProxyPlace(network.proxy, host, port))
                FindSignIn(host, port, network.proxyUser, network.proxyPassword);
            // The helper does not say whether the proxy took them: a request
            // to the storage finds out, or waits for the one that does (#882).
            if (!network.proxyUser.empty() && !hosts.empty() && ProxyPlace(network.proxy, host, port)) {
                const auto key = ProxySignInKey(host, port);
                if (!summit::network::ProxySignInWorks(key, network.proxyUser, network.proxyPassword)) {
                    auto tried = route;
                    tried.keep(key, { network.proxyUser, network.proxyPassword });
                    const auto& storage = hosts.front();
                    summit::network::OwnRequest probe("https://" + (storage.find(':') == storage.npos ? storage : "[" + storage + "]") + "/", tried.way());
                    curl_easy_setopt(probe.Handle(), CURLOPT_CONNECT_ONLY, 1L);
                    probe.TimeLimit(std::chrono::seconds(20));
                    probe.Perform();
                }
                if (!summit::network::ProxySignInWorks(key, network.proxyUser, network.proxyPassword)) {
                    network.proxyUser.clear();
                    network.proxyPassword.clear();
                }
            }
            return network;
        });
        fSync = std::make_unique<sync::Service>(fConfigDir, helper, std::move(stores));
        // Tabs sent here that wait since the last run (#725) open with the
        // first window, without a notification before it is there.
        for (const auto& sent : fProfile.sentTabs)
            fAnnouncedSentTabs.insert(sent.id);
        fSync->Resume();
        wakeSync();
    }
    // Fraudulent and malicious website warnings (#483).
    fSafeBrowsing = std::make_unique<SafeBrowsing>();
    fSafeBrowsing->start(fDataDir / "safe-browsing");
    // Summit's own pages: the Privacy Report (#342), History, Bookmarks and
    // the Reading List (Pages.h). A local scheme: web pages can neither link
    // to it nor load it.
    fPages = std::make_unique<Pages>(*this);
    fFeeds = std::make_unique<Feeds>(*this);
    fLiveFolders = std::make_unique<LiveFolders>(*this);
    fTranslation = std::make_unique<Translation>(*this);
    fElementPicker = std::make_unique<ElementPicker>(*this);
    fPictureInPicture = std::make_unique<PictureInPicture>(*this);
    fPageNotices = std::make_unique<PageNotices>(*this);
    fNetworkStart = std::make_unique<NetworkStart>(*this);
    fVideoCodecs = std::make_unique<VideoCodecs>(*this);
    fPageTools = std::make_unique<PageTools>(*this);
    if (fAutomation)
        startAutomation();
    // Off unless Preferences › Developer (or SUMMIT_MCP)
    // turns it on.
    fMcp = std::make_unique<McpService>(*this);
    fMcp->apply();
    // profiles.json, which other profiles' Summits change too (#157).
    {
        g_autoptr(GFile) list = g_file_new_for_path((profilesBase() / "profiles.json").c_str());
        fProfilesMonitor = g_file_monitor_file(list, G_FILE_MONITOR_NONE, nullptr, nullptr);
        if (fProfilesMonitor)
            g_signal_connect(fProfilesMonitor, "changed", G_CALLBACK(+[](GFileMonitor*, GFile*, GFile*, GFileMonitorEvent event, Browser* self) {
                if (event != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT && event != G_FILE_MONITOR_EVENT_CREATED && event != G_FILE_MONITOR_EVENT_DELETED
                    && event != G_FILE_MONITOR_EVENT_RENAMED && event != G_FILE_MONITOR_EVENT_MOVED_IN)
                    return;
                for (const auto& window : self->windows())
                    if (window->delegate())
                        window->delegate()->profilesChanged();
            }), this);
    }
    fWebApps = std::make_unique<WebApps>(*this);
    // Preferences › Privacy › Tor (#556).
    {
        gchar* text = nullptr;
        if (g_file_get_contents((fConfigDir / "tor.json").c_str(), &text, nullptr, nullptr)) {
            auto parsed = nlohmann::json::parse(text, nullptr, false);
            if (parsed.is_object())
                fTorChoices = summit::tor::FromJSON(parsed);
        }
        g_free(text);
        fTorPageToken = summit::tor::NewSecret();
    }
    webkit_web_context_register_uri_scheme(fContext, "summit", [](WebKitURISchemeRequest* request, gpointer data) {
        auto* browser = static_cast<Browser*>(data);
        const char* uri = webkit_uri_scheme_request_get_uri(request);
        std::optional<std::string> builtIn = uri ? browser->fPages->page(uri) : std::nullopt;
        // The tabs that were cleaned up are not for a private window.
        if (uri && !strcmp(uri, summit::kArchivePage)) {
            WebKitWebView* view = webkit_uri_scheme_request_get_web_view(request);
            for (auto& window : browser->fWindows)
                for (auto& tab : window->tabs())
                    if (tab->fView == view && tab->unrecorded())
                        builtIn.reset();
        }
        // The Tor page (#556), only in a Tor window's tab (its buttons' token).
        if (uri && !strcmp(uri, kTorPageURL)) {
            builtIn.reset();
            WebKitWebView* view = webkit_uri_scheme_request_get_web_view(request);
            for (auto& window : browser->fWindows) {
                for (auto& tab : window->tabs()) {
                    if (window->isTor() && tab->fView == view)
                        builtIn = browser->torPage(*tab);
                }
            }
        }
        if (!builtIn && uri)
            builtIn = browser->fFeeds->page(uri);
        if (!builtIn && uri && !strcmp(uri, kPrivacyReportURL) && browser->fProtections)
            builtIn = browser->fProtections->privacyReportPage();
        if (!builtIn && uri && !strcmp(uri, summit::privacytest::kPage))
            builtIn = browser->privacyTestErrorPage();
        if (builtIn) {
            std::string& page = *builtIn;
            g_autoptr(GBytes) bytes = g_bytes_new(page.data(), page.size());
            g_autoptr(GInputStream) stream = g_memory_input_stream_new_from_bytes(bytes);
            webkit_uri_scheme_request_finish(request, stream, page.size(), "text/html; charset=utf-8");
            return;
        }
        g_autoptr(GError) error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "There is no such page.");
        webkit_uri_scheme_request_finish_error(request, error);
    }, this, nullptr);
    webkit_security_manager_register_uri_scheme_as_local(webkit_web_context_get_security_manager(fContext), "summit");
    // The Reading List's offline copies (#156), local too.
    webkit_web_context_register_uri_scheme(fContext, Pages::kCopyScheme, [](WebKitURISchemeRequest* request, gpointer data) {
        static_cast<Browser*>(data)->fPages->serveCopy(request);
    }, this, nullptr);
    webkit_security_manager_register_uri_scheme_as_local(webkit_web_context_get_security_manager(fContext), Pages::kCopyScheme);
    // Spelling as the profile says; its dictionaries wait for a text field
    // (textFieldFocused).
    webkit_web_context_set_spell_checking_enabled(fContext, fProfile.spellChecking);
    webkit_web_context_set_preferred_languages(fContext, systemLanguages().data());

    if (fProfileWritable)
        setAsideUnreadableContainers();
    loadContainers();
    // What containers left that were deleted by an older version.
    if (const auto list = fProfileWritable ? sincelastvisit::ReadContainerList(fDataDir / "containers" / "containers.json") : std::nullopt)
        forgetContainers([&](uint32_t id) { return list->Gone(id); });
    openContainerHistories();
    resolveContainerRules();
    fTabCards = std::make_unique<TabCards>(*this);
    fDownloads = std::make_unique<Downloads>(*this);
    fDownloads->load(fDataDir / "downloads.json");
    // Extensions start with the normal session, before its first page.
    fExtensions = std::make_unique<Extensions>(*this);
    // Safe Mode (#628): one new window, the last session kept for later,
    // no extensions until the user turns them back on. Not WebDriver's.
    fSafeMode = SafeModeRequested() && !fAutomation;
    fKeepSavedSession = fSafeMode && !fProfile.windows.empty();
    if (fSafeMode)
        g_message("Summit: Safe Mode: extensions off, the last session kept");
    fExtensions->setSafeMode(fSafeMode);
    fExtensions->start(session(false), fDataDir / "extensions" / "storage", fDataDir / "extensions" / "catalog");
    // Last run's temporary containers go; those the session uses are made
    // again (#634). Before the session's windows.
    loadClosedContainers();
    prepareTemporaryContainers();
    loadPins();
    // Sites that were to be forgotten when their tabs closed (#952).
    fSiteForgetting = std::make_unique<SiteForgetting>(*this, fProfileWritable ? fConfigDir / "sites-to-forget.json" : std::filesystem::path());
    // What the last run was to clear when it quit (#328, #819).
    clearLeftOver();
    // Profiles whose deletion was cut short (#826).
    finishDeletions();
    scheduleUpdateCheck(true);
    // A connection this version added stays off until the user answers in
    // Preferences › Privacy (#625); the first window says so once.
    g_timeout_add_seconds_once(3, [](gpointer) {
        const auto pending = summit::PendingOwnConnections(summit::CurrentOwnConnectionChoices());
        if (!sShared || pending.empty() || sShared->fFirstRunPending)
            return;
        for (auto& window : sShared->fWindows)
            if (window->delegate()) {
                window->delegate()->notice(summit::OwnConnectionsNotice(pending) + " Allow it in Preferences › Privacy.");
                break;
            }
    }, nullptr);
    // What three starts could not clear is said once: it is noted no longer.
    if (!fGivenUpText.empty() && !fAutomation)
        g_timeout_add_seconds(3, [](gpointer) -> gboolean {
            return sShared && !sShared->sayWhatWasGivenUp() ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
        }, nullptr);
    // Once: the next start finds a list that can be read.
    if (!fContainersKeptAs.empty())
        g_timeout_add_seconds(3, [](gpointer) -> gboolean {
            if (!sShared)
                return G_SOURCE_REMOVE;
            for (auto& window : sShared->fWindows)
                if (window->delegate() && window->delegate()->windowIsActive() && !window->pageFullscreen()) {
                    window->delegate()->notice("The list of containers could not be read; the file is kept as " + std::exchange(sShared->fContainersKeptAs, { }));
                    return G_SOURCE_REMOVE;
                }
            return G_SOURCE_CONTINUE;
        }, nullptr);
    // Not over a test's or a script's pages.
    if (!fAutomation)
        g_timeout_add_seconds_once(4, [](gpointer) {
            if (sShared)
                sShared->offerCrashReport();
        }, nullptr);
    SweepPlayerPictures();
    // Reading the filter lists and starting leave free memory behind, some 10 MB,
    // which glibc keeps: given back once, when that is over.
    g_timeout_add_seconds_once(5, [](gpointer) {
        if (sShared)
            sShared->scheduleFreeMemoryRelease();
    }, nullptr);
    return load.error.empty() || load.writable ? std::string() : load.error;
}

Browser::~Browser()
{
    fQuitting = true;
    if (fHeldTimer)
        g_source_remove(fHeldTimer);
    dropHeld(0);
    if (fUpdateSource)
        g_source_remove(fUpdateSource);
    if (fBudgetSource)
        g_source_remove(fBudgetSource);
    stopEnergyChecks();
    stopSync();
    if (fSaveSource)
        g_source_remove(fSaveSource);
    if (fPrivateLockPulse)
        g_source_remove(fPrivateLockPulse);
    if (!fScreenSaverSubscriptions.empty())
        if (g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr))
            for (guint id : fScreenSaverSubscriptions)
                g_dbus_connection_signal_unsubscribe(bus, id);
    for (auto& window : fWindows)
        window->closeAll();
    if (fTorRestart)
        g_source_remove(fTorRestart);
    if (fTorPageRefresh)
        g_source_remove(fTorPageRefresh);
    // tor goes (its owning control connection closes).
    fTor.reset();
    g_clear_object(&fTorPageSettings);
    g_clear_object(&fTorSession);
    g_clear_object(&fSettings);
    g_clear_object(&fScriptsOffSettings);
    g_clear_object(&fPrivateSettings);
    g_clear_object(&fPrivateScriptsOffSettings);
    g_clear_object(&fPrivateSession);
    for (auto& [id, session] : fContainerSessions)
        g_clear_object(&session);
    fContainerSessions.clear();
    g_clear_object(&fSession);
    g_clear_object(&fContext);
}

void Browser::watchSessionDownloads(WebKitNetworkSession* session)
{
    g_signal_connect(session, "download-started", G_CALLBACK((+[](WebKitNetworkSession* session, WebKitDownload* download, Browser* browser) {
        // A page that is only looked at downloads nothing (#1376).
        if (browser->fPageWatches && browser->fPageWatches->isHidden(webkit_download_get_web_view(download))) {
            CancelDownload(download);
            return;
        }
        if (auto* file = Browser::fileOf(download); !(file && file->again) && browser->holdDownload(download)) {
            CancelDownload(download);
            return;
        }
        // One the page began: what it is sent on to follows the rule too.
        if (!Browser::fileOf(download)) {
            auto* view = webkit_download_get_web_view(download);
            auto* request = webkit_download_get_request(download);
            const char* address = request ? webkit_uri_request_get_uri(request) : nullptr;
            for (auto& window : browser->fWindows)
                for (auto& tab : window->tabs())
                    if (view && address && tab->view() == view)
                        browser->guardFile(download, session, browser->fileIn(*tab, address));
        }
        // Safe Browsing (#435, #483): nothing from a listed address.
        auto* request = webkit_download_get_request(download);
        const char* source = request ? webkit_uri_request_get_uri(request) : nullptr;
        if (auto threat = source ? browser->fSafeBrowsing->check(source, kindOf(session)) : summit::safebrowsing::Threat::None;
            threat != summit::safebrowsing::Threat::None) {
            g_message("Summit: safe browsing stopped a download from a %s address: %s", log::Plain(summit::safebrowsing::ThreatName(threat)), log::Address(source));
            if (!webkit_network_session_is_ephemeral(session))
                browser->fProtections->recordDangerousBlocked();
            CancelDownload(download);
            return;
        }
        // Asked for in a menu of Summit's (downloadAddress, saveLinkAs).
        bool ask = false;
        if (auto part = source ? browser->fPagePartDownloads.find(source) : browser->fPagePartDownloads.end(); part != browser->fPagePartDownloads.end()) {
            ask = part->second;
            browser->fPagePartDownloads.erase(part);
            g_object_set_data(G_OBJECT(download), kPagePart, GINT_TO_POINTER(ask ? 2 : 1));
        }
        // Preferences' "Ask where to save each file" (#954), but for one whose
        // place was just chosen.
        else if (auto* file = Browser::fileOf(download);
            browser->fProfile.askDownloadPlace && !(file && !file->saveAs.empty()) && !browser->fDownloads->tracks(download))
            ask = true;
        if (ask)
            g_object_set_data_full(G_OBJECT(download), kAskWhere, g_object_ref(session), g_object_unref);
        g_signal_connect(download, "decide-destination", G_CALLBACK((+[](WebKitDownload* download, const char* suggested, Browser* browser) -> gboolean {
            // The rest of an unfinished file, or that file from the start.
            if (const auto unfinished = browser->fDownloads->continues(download); !unfinished.empty()) {
                webkit_download_set_allow_overwrite(download, TRUE);
                webkit_download_set_destination(download, unfinished.c_str());
                return TRUE;
            }
            const auto place = browser->downloadPlace();
            const std::filesystem::path& dir = place.folder;
            if (!place.problem.empty()) {
                if (auto* window = browser->focusedWindow(); window && window->delegate())
                    window->delegate()->notice(place.problem);
            }
            std::error_code ignored;
            // Save … As (saveLinkAs): where the user chose, overwriting
            // what the save dialog asked about.
            if (auto* file = Browser::fileOf(download); file && !file->saveAs.empty()) {
                webkit_download_set_allow_overwrite(download, TRUE);
                webkit_download_set_destination(download, browser->fDownloads->destination(download, file->saveAs, true).c_str());
                return TRUE;
            }
            std::string name = SafeFileName(suggested ? suggested : "");
            if (g_object_get_data(G_OBJECT(download), kPagePart)) {
                auto* response = webkit_download_get_response(download);
                const char* type = response ? webkit_uri_response_get_mime_type(response) : nullptr;
                name = NameForType(type ? type : "");
            }
            auto target = NumberedFile(dir / name, 1);
            if (g_object_get_data(G_OBJECT(download), kAskWhere)) {
                browser->askWhereToSave(download, target);
                return TRUE;
            }
            // Never over an existing file: "name (2).ext".
            for (int n = 2; std::filesystem::exists(target, ignored) && n < 1000; ++n)
                target = NumberedFile(dir / name, n);
            webkit_download_set_destination(download, browser->fDownloads->destination(download, target, false).c_str());
            return TRUE;
        })), browser);
        // Http after https: the row it has goes on.
        if (browser->fDownloads->tracks(download))
            return;
        if (!ask) {
            browser->fDownloads->track(download, session);
            return;
        }
        // Not in the list before a place is chosen. The page may have given
        // the picture's data back, which ends it before the question.
        g_signal_connect(download, "failed", G_CALLBACK((+[](WebKitDownload* download, GError*, Browser* browser) {
            if (auto* file = Browser::fileOf(download); g_object_get_data(G_OBJECT(download), kAskedWhere) || (file && file->goesOn))
                return;
            if (auto* window = browser->focusedWindow(); window && window->delegate())
                window->delegate()->notice(g_object_get_data(G_OBJECT(download), kPagePart)
                        ? "This could not be saved: the page no longer has its data." : "The file could not be downloaded.");
        })), browser);
    })), this);
}

// Save … As of a part of the page: its type, and with it a name, is known only
// once the download has begun.
void Browser::askWhereToSave(WebKitDownload* started, const std::filesystem::path& suggested)
{
    g_object_set_data(G_OBJECT(started), kAskedWhere, GINT_TO_POINTER(1));
    // Without an answer (its window went) it ends too.
    std::shared_ptr<WebKitDownload> download(WEBKIT_DOWNLOAD(g_object_ref(started)), [](WebKitDownload* download) {
        if (!webkit_download_get_destination(download))
            CancelDownload(download);
        g_object_unref(download);
    });
    // Not inside the engine's question: KDE's file dialog runs its own loop.
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        (*static_cast<std::function<void()>*>(data))();
        return G_SOURCE_REMOVE;
    }, new std::function<void()>([this, download, suggested] {
        Window* window = nullptr;
        bool unrecorded = false;
        auto* view = webkit_download_get_web_view(download.get());
        for (auto& candidate : windows())
            for (auto& tab : candidate->tabs())
                if (view && tab->view() == view) {
                    window = candidate.get();
                    unrecorded = tab->unrecorded();
                }
        // One that no page began, or whose tab closed as it began: in a window
        // of its kind.
        if (!window && !g_object_get_data(G_OBJECT(download.get()), kPagePart)) {
            auto* session = WEBKIT_NETWORK_SESSION(g_object_get_data(G_OBJECT(download.get()), kAskWhere));
            const bool tor = madeAs(session, SessionKind::Tor), isPrivate = tor || madeAs(session, SessionKind::Private);
            for (auto& candidate : windows())
                if (candidate->isTor() == tor && candidate->isPrivate() == isPrivate && (!window || candidate.get() == focusedWindow()))
                    window = candidate.get();
            unrecorded = webkit_network_session_is_ephemeral(session);
        }
        if (!window || !window->delegate())
            return;
        window->delegate()->chooseFile("Save As", true, suggested.string(), [this, download](const std::string& path) {
            if (path.empty())
                return;
            if (g_object_get_data(G_OBJECT(download.get()), kPagePart) && !webkit_download_get_web_view(download.get()))
                return; // its tab was closed meanwhile
            auto* session = WEBKIT_NETWORK_SESSION(g_object_get_data(G_OBJECT(download.get()), kAskWhere));
            if (const uint32_t container = containerOf(session); container && !findContainer(container)) {
                if (auto* window = focusedWindow(); window && window->delegate())
                    window->delegate()->notice("The download was not started: its container has been removed");
                return;
            }
            if (auto* file = Browser::fileOf(download.get()))
                file->saveAs = path; // (not asked for again when it starts once more)
            fDownloads->track(download.get(), session);
            webkit_download_set_allow_overwrite(download.get(), TRUE);
            webkit_download_set_destination(download.get(), fDownloads->destination(download.get(), path, true).c_str());
        }, unrecorded);
    }), [](gpointer data) { delete static_cast<std::function<void()>*>(data); });
}

// The only place that makes a session (tools/test_linux_sessions.py): each
// kind has its way to the network before anything can load in it.
WebKitNetworkSession* Browser::makeSession(SessionKind kind, uint32_t container)
{
    if (kind == SessionKind::Profile || kind == SessionKind::Container) {
        const auto folder = kind == SessionKind::Container ? std::filesystem::path("containers") / std::to_string(container) : std::filesystem::path();
        const auto data = fDataDir / folder;
        // A container's store is "firefox-container-<id>" to extensions
        // (tabs' cookieStoreId).
        auto* session = kind == SessionKind::Container
            ? webkit_summit_network_session_new_for_container((data / "website-data").c_str(), (fCacheDir / folder).c_str(), container)
            : webkit_network_session_new((data / "website-data").c_str(), (fCacheDir / "website-data").c_str());
        g_object_set_data(G_OBJECT(session), kSessionContainer, GUINT_TO_POINTER(container));
        g_object_set_data(G_OBJECT(session), kSessionKind, GINT_TO_POINTER(static_cast<int>(kind) + 1));
        if (kind == SessionKind::Profile)
            fSession = session;
        giveNetwork(session);
        // It leads the network process's name lookups now (applyNetworkSettings).
        if (kind == SessionKind::Profile && fPrivateSession)
            applyNetworkSettings(fPrivateSession);
        PrepareSiteIcons(session);
        if (kind == SessionKind::Profile)
            PrepareContainerSiteIcons(fCacheDir / "containers");
        webkit_website_data_manager_set_favicons_enabled(webkit_network_session_get_website_data_manager(session), TRUE);
        webkit_cookie_manager_set_persistent_storage(webkit_network_session_get_cookie_manager(session),
            (data / "cookies.sqlite").c_str(), WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
        webkit_summit_set_website_policies_function(session, [](const char* uri, void* browser) {
            return static_cast<Browser*>(browser)->websitePolicies(false, uri, false);
        }, this);
        return session;
    }
    auto* session = webkit_network_session_new_ephemeral();
    g_object_set_data(G_OBJECT(session), kSessionKind, GINT_TO_POINTER(static_cast<int>(kind) + 1));
    switch (kind) {
    case SessionKind::Tor:
        // In a network process of its own, started now and ended with the
        // session (#515): its TLS session cache and connections never meet
        // the other windows'. Its way is tor's, whatever Preferences say.
        fTorSession = session;
        webkit_summit_network_session_use_own_network_process(session);
        // Before its process starts: Summit's own certificate authorities,
        // never those added to this computer (#1058), which could read what
        // goes through tor.
        prepareCertificateFiles();
        webkit_summit_network_session_set_network_settings(session, ("{\"ct\":" + certificatePolicy(fTorTLSRoots) + "}").c_str());
        fTorSecret = summit::tor::NewSecret();
        fTorGenerations.clear();
        giveTorSettings();
        break;
    case SessionKind::Offline:
        GiveProxy(session, ProxyChoice::Paused());
        break;
    case SessionKind::Private:
        fPrivateSession = session;
        [[fallthrough]];
    default:
        giveNetwork(session);
        break;
    }
    webkit_summit_set_website_policies_function(session, kind == SessionKind::Tor
        ? +[](const char* uri, void* browser) { return static_cast<Browser*>(browser)->websitePolicies(true, uri, true); }
        : +[](const char* uri, void* browser) { return static_cast<Browser*>(browser)->websitePolicies(false, uri, true); }, this);
    return session;
}

bool Browser::madeAs(WebKitNetworkSession* session, SessionKind kind)
{
    return session && g_object_get_data(G_OBJECT(session), kSessionKind) == GINT_TO_POINTER(static_cast<int>(kind) + 1);
}

uint32_t Browser::containerOf(WebKitNetworkSession* session)
{
    return session ? GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(session), kSessionContainer)) : 0;
}

// What every session but the Tor one gets besides its way to the network:
// tracking prevention, the cookie policy, hardened mode, the protections and
// the downloads.
void Browser::setUpSession(WebKitNetworkSession* session)
{
    giveTrackingPrevention(session);
    giveHardened(session);
    if (!webkit_network_session_is_ephemeral(session)) {
        for (const auto& host : fFamiliarHosts)
            webkit_summit_hardened_set_site_policy(session, ("/" + host).c_str(), 0);
    }
    if (fProtections)
        fProtections->sessionCreated(session);
    watchSessionDownloads(session);
    // A click on a push message's notification opens its page here (#148).
    if (!webkit_network_session_is_ephemeral(session))
        webkit_summit_network_session_set_open_window_handler(session, &Browser::openWindowForServiceWorker, this);
}

WebKitNetworkSession* Browser::session(bool isPrivate, bool tor, uint32_t container)
{
    auto watchDownloads = [this](WebKitNetworkSession* session) { watchSessionDownloads(session); };
    auto applyCommon = [this](WebKitNetworkSession* session) { setUpSession(session); };
    if (tor) {
        if (!fTorSession) {
            // The Tor windows' session (#556): ephemeral, its own (not the
            // private windows'), and before its first page every request of
            // it goes to tor's SOCKS port (a closed one until tor is
            // connected). No secure DNS (tor resolves), no proxy of an
            // extension, none of the profile's per-site choices: tracking
            // prevention, third-party cookie blocking and the strictest
            // fingerprinting protection for every site.
            makeSession(SessionKind::Tor);
            webkit_network_session_set_itp_enabled(fTorSession, TRUE);
            webkit_cookie_manager_set_accept_policy(webkit_network_session_get_cookie_manager(fTorSession), WEBKIT_COOKIE_POLICY_ACCEPT_NO_THIRD_PARTY);
            webkit_summit_fingerprinting_set_site_policy(fTorSession, "*", 1);
            // The content blocker's level and the sites' choices that raise it (#558).
            if (fProtections)
                fProtections->sessionCreated(fTorSession);
            // Hardened mode for every site, as air/OS's Tor windows (#462):
            // set once here, and no choice of the profile changes it.
            webkit_summit_hardened_set_site_policy(fTorSession, "*", 1);
            watchDownloads(fTorSession);
            if (!torService().running())
                torService().start(fTorChoices);
        }
        return fTorSession;
    }
    if (isPrivate) {
        if (!fPrivateSession) {
            makeSession(SessionKind::Private);
            applyCommon(fPrivateSession);
            // The extensions allowed in private browsing serve its pages too.
            if (fExtensions)
                fExtensions->privateSessionCreated(fPrivateSession);
        }
        return fPrivateSession;
    }
    if (container) {
        if (auto found = fContainerSessions.find(container); found != fContainerSessions.end())
            return found->second;
        if (!findContainer(container))
            return session(false);
        // A container's own cookies, site storage, cache and HSTS (#528), apart
        // from the profile's and the other containers', as Firefox's. Made
        // after the profile's session, with which extensions start.
        session(false);
        auto* made = makeSession(SessionKind::Container, container);
        fContainerSessions[container] = made;
        applyCommon(made);
        applyCrossSiteCookies();
        if (fExtensions)
            fExtensions->containerSessionCreated(made);
        return made;
    }
    if (!fSession) {
        makeSession(SessionKind::Profile);
        applyCommon(fSession);
        applyCrossSiteCookies();
    }
    return fSession;
}

std::vector<WebKitNetworkSession*> Browser::profileSessions() const
{
    std::vector<WebKitNetworkSession*> sessions;
    if (fSession)
        sessions.push_back(fSession);
    for (const auto& [id, session] : fContainerSessions)
        sessions.push_back(session);
    return sessions;
}

std::vector<WebKitNetworkSession*> Browser::sessionsForClearing()
{
    session(false);
    for (const auto& container : fContainers) {
        if (fContainerSessions.contains(container.id))
            continue;
        // A container need not have had a tab open in this run. Leave
        // unused containers alone so clearing does not create their stores.
        const auto folder = std::filesystem::path("containers") / std::to_string(container.id);
        std::error_code error;
        if (std::filesystem::exists(fDataDir / folder, error) || std::filesystem::exists(fCacheDir / folder, error))
            session(false, false, container.id);
    }
    return profileSessions();
}

void Browser::clearSiteIcons(std::function<void()> done)
{
    // Whole, also for a time range or one site: its rows have no times and
    // the icons come back with their pages.
    const auto sessions = sessionsForClearing();
    auto remaining = std::make_shared<size_t>(sessions.size());
    auto shared = std::make_shared<std::function<void()>>(std::move(done));
    for (auto* each : sessions)
        ClearSiteIcons(each, [remaining, shared, held = holdQuit()] {
            if (--*remaining == 0 && *shared)
                (*shared)();
        });
}

const Browser::Container* Browser::findContainer(uint32_t id) const
{
    if (!id)
        return nullptr;
    auto found = std::find_if(fContainers.begin(), fContainers.end(), [id](const Container& each) { return each.id == id; });
    return found != fContainers.end() ? &*found : nullptr;
}

std::string Browser::containerColorCode(const std::string& color)
{
    // Firefox's palette (contextualIdentities.getSupportedColors), as air/OS's.
    static const std::map<std::string, std::string> codes {
        { "blue", "#37adff" }, { "turquoise", "#00c79a" }, { "green", "#51cd00" }, { "yellow", "#ffcb00" },
        { "orange", "#ff9f00" }, { "red", "#ff613d" }, { "pink", "#ff4bda" }, { "purple", "#af51f5" },
        { "toolbar", "#7c7c7d" } };
    auto found = codes.find(color);
    return found != codes.end() ? found->second : "#37adff";
}

void Browser::setAsideUnreadableContainers()
{
    const auto unreadable = [](const std::filesystem::path& path) {
        const int file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (file < 0)
            return errno != ENOENT;
        char part[4096];
        ssize_t count;
        while ((count = ::read(file, part, sizeof(part))) > 0 || (count < 0 && errno == EINTR)) { }
        ::close(file);
        return count < 0;
    };
    for (const char* name : { "containers.json.good", "containers.json" }) {
        const auto path = fDataDir / "containers" / name;
        if (!unreadable(path))
            continue;
        auto aside = path;
        aside += ".unreadable";
        // Not over one from before.
        std::error_code error;
        for (int i = 2; i < 100 && std::filesystem::exists(std::filesystem::symlink_status(aside, error)); ++i)
            aside = path.string() + ".unreadable-" + std::to_string(i);
        std::filesystem::rename(path, aside, error);
        g_warning("Summit: containers: could not read %s%s", log::Plain(name), error ? ", nor give it another name" : "");
        if (!error && !std::strcmp(name, "containers.json"))
            fContainersKeptAs = aside.filename().string();
    }
}

void Browser::loadContainers()
{
    // air/OS's list format (ContextualIdentitiesHaiku): {"next", "identities":
    // [{"id", "name", "color", "icon"}]}. A new profile gets Firefox's four.
    // SUMMIT_CONTAINERS=0 starts without containers.
    fContainers.clear();
    if (const char* off = g_getenv("SUMMIT_CONTAINERS"); off && !strcmp(off, "0"))
        return;
    const auto read = [](const std::filesystem::path& path) {
        // Unlike an iterator, << does not throw where reading fails (#1381).
        std::ostringstream text;
        if (std::ifstream in(path, std::ios::binary); in)
            text << in.rdbuf();
        auto list = nlohmann::json::parse(text.str(), nullptr, false);
        return list.is_object() && list.contains("identities") && list["identities"].is_array() ? list : nlohmann::json();
    };
    // The engine keeps the last good list beside it (#1056). It alone writes
    // them: only it knows which numbers have data.
    const auto directory = fDataDir / "containers";
    auto list = read(directory / "containers.json");
    if (list.is_null())
        list = read(directory / "containers.json.good");
    if (list.is_null()) {
        fContainers = { { 1, "Personal", "blue", "fingerprint" }, { 2, "Work", "orange", "briefcase" },
            { 3, "Banking", "green", "dollar" }, { 4, "Shopping", "pink", "cart" } };
        return;
    }
    for (const auto& entry : list["identities"]) {
        if (!entry.is_object() || !entry.contains("id") || !entry["id"].is_number_unsigned())
            continue;
        Container container;
        container.id = entry["id"].get<uint32_t>();
        container.name = entry.value("name", std::string());
        container.color = entry.value("color", std::string("blue"));
        container.icon = entry.value("icon", std::string("circle"));
        if (container.id && !container.name.empty() && !findContainer(container.id) && fContainers.size() < 1000)
            fContainers.push_back(std::move(container));
    }
}

void Browser::containersChanged(const std::string& event, uint32_t container)
{
    // The engine wrote the list (ContextualIdentitiesHaiku): read it again.
    const auto before = containerNames();
    loadContainers();
    if (summit::NoteContainerNames(fProfile.earlierContainerNames, before, containerNames()))
        saveSoon();
    if (event == "removed") {
        // Firefox closes a removed container's tabs; its data went with it.
        for (auto& window : windows()) {
            std::vector<uint64_t> closing;
            for (auto& tab : window->tabs()) {
                if (tab->fContainer == container && !tab->fPrivate)
                    closing.push_back(tab->id());
            }
            window->closeTabs(closing);
        }
        fDownloads->containerRemoved(container);
        if (auto found = fContainerSessions.find(container); found != fContainerSessions.end()) {
            webkit_summit_extensions_attach_container_session(found->second, FALSE);
            g_object_unref(found->second);
            fContainerSessions.erase(found);
        }
        std::error_code ignored;
        std::filesystem::remove_all(fCacheDir / "containers" / std::to_string(container), ignored);
        // Its rules, the choice of it for new tabs, its place among the
        // temporary ones (#634, #635).
        forgetContainer(container);
    }
    resolveContainerRules();
    // Its tabs' marks (a new colour) and the windows' container menus.
    for (auto& window : windows()) {
        if (window->delegate())
            window->delegate()->containersChanged();
        for (auto& tab : window->tabs()) {
            if (tab->fView)
                findContainerAgain(*tab);
            if (tab->fContainer == container)
                changed(*tab, TitleChanged);
        }
    }
}

bool Browser::networkWrites(const std::filesystem::path& target) const
{
    if (fNetworkDownloads.empty())
        return true;
    // Another folder of the same name is not the one in the sandbox.
    struct stat info;
    if (stat(fNetworkDownloads.c_str(), &info) || fNetworkDownloadsID != std::pair<uint64_t, uint64_t>(info.st_dev, info.st_ino))
        return false;
    std::error_code error;
    const auto folder = std::filesystem::canonical(target.parent_path(), error);
    if (error)
        return true; // no such folder: the download says so
    const auto open = std::filesystem::canonical(fNetworkDownloads, error);
    if (error || std::mismatch(open.begin(), open.end(), folder.begin(), folder.end()).first != open.end())
        return false;
    // Below it, but a disk of its own that may have been mounted since.
    struct stat there;
    return !stat(folder.c_str(), &there) && there.st_dev == info.st_dev;
}

std::filesystem::path Browser::networkFolder() const
{
    if (!fNetworkDownloads.empty() && networkWrites(fNetworkDownloads / "file"))
        return fNetworkDownloads;
    if (fNetworkDownloads.empty())
        return downloadDirectory();
    auto folder = fCacheDir / "downloads";
    std::error_code ignored;
    std::filesystem::create_directories(folder, ignored);
    return folder;
}

std::string Browser::usualDownloadDirectory() const
{
    const char* dir = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    if (dir && *dir)
        return dir;
    return (std::filesystem::path(g_get_home_dir()) / "Downloads").string();
}

summit::downloads::Place Browser::downloadPlace() const
{
    return summit::downloads::PlaceFor(fProfile.downloadFolder, usualDownloadDirectory());
}

void Browser::neverAskAfterCrash()
{
    fProfile.askAfterCrash = false;
    saveSoon();
}

void Browser::offerCrashReport()
{
    namespace crash = summit::crash;
    if (!fProfile.askAfterCrash) {
        crash::Take(CrashNoteFolder()); // the notes go all the same
        return;
    }
    auto* window = noticeWindow();
    if (!window || fFirstRunPending)
        return; // a private window's start: another one asks
    if (const auto report = crash::Take(CrashNoteFolder()))
        askAboutCrash(*window, *report);
}

void Browser::offerPageCrashReport(Tab& tab)
{
    namespace crash = summit::crash;
    // Taken in any case, so that it is not another page's later.
    static const auto take = reinterpret_cast<char* (*)()>(dlsym(RTLD_DEFAULT, "webkit_summit_take_web_process_crash_note"));
    g_autofree char* note = take ? take() : nullptr;
    if (!note || !fProfile.askAfterCrash || tab.unrecorded() || tab.isTor())
        return;
    auto report = crash::Parse(note);
    if (!report)
        return;
    report->page = true;
    if (auto* window = tab.window().delegate())
        askAboutCrash(*window, *report);
}

void Browser::askAboutCrash(WindowDelegate& window, const summit::crash::Report& report)
{
    namespace crash = summit::crash;
    g_autofree char* system = g_get_os_info(G_OS_INFO_KEY_PRETTY_NAME);
    utsname machine { };
    uname(&machine);
    const crash::About about { std::string(SUMMIT_VERSION ", WebKit ") + std::to_string(webkit_get_major_version()) + "." + std::to_string(webkit_get_minor_version()) + "." + std::to_string(webkit_get_micro_version()),
        std::string(system ? system : "Linux") + ", " + machine.machine + ", " + program_invocation_short_name };
    const auto text = crash::Text(report, about), form = crash::IssueURL(report, about);
    // A page that crashes on every reload is asked about once.
    static std::set<std::string> asked;
    if (!asked.insert(text).second)
        return;
    const char* title = report.page ? crash::kPageTitle : crash::kTitle;
    window.actionNotice(report.page ? "A page ended unexpectedly." : "Summit ended unexpectedly the last time.", { { "See Report…", [title, text, form] {
        if (auto* delegate = sShared ? sShared->noticeWindow() : nullptr)
            delegate->showCrashReport(title, text, form);
    } }, { "Don't Ask Again", [] {
        if (sShared)
            sShared->neverAskAfterCrash();
    } } });
}

std::string Browser::setDownloadFolder(const std::string& folder)
{
    std::error_code ignored;
    const bool usual = folder.empty() || std::filesystem::equivalent(folder, usualDownloadDirectory(), ignored);
    if (!usual) {
        if (const auto problem = summit::downloads::FolderProblem(folder); !problem.empty())
            return "Files cannot be saved there: the folder " + problem + ".";
    }
    fProfile.downloadFolder = usual ? std::string() : folder;
    saveSoon();
    return { };
}

std::string Browser::downloadDirectory() const
{
    return downloadPlace().folder.string();
}

std::string Browser::homeUrl() const
{
    return fProfile.homeURL.empty() ? "about:blank" : fProfile.homeURL;
}

void Browser::saveProfile(bool removal)
{
    if (!fProfileWritable)
        return;
    if (fQuitNote)
        fQuitNote->Keep(fProfile);
    fWriter.Schedule(fProfile, fProfilePath, removal);
}

void Browser::saveAndScrub(std::function<void(summit::Profile&)> removal, std::optional<int64_t> historySince)
{
    // Saved first, as air/OS's SharedProfile does: the save makes the file
    // it replaces profile.json.1 (#93), with what was just removed still in
    // it. Then the backup copies (that one and the daily ones) forget the
    // same, and the damaged copies go (Profile::ScrubBackups, #425).
    fTypedRedirects.Clear();
    for (auto& window : fWindows)
        window->fSearchSuggestions.Clear();
    if (historySince) {
        // The copies also list tabs that were open when they were made and
        // are closed since: they get the tabs open now.
        saveSession();
        removal = [removal = std::move(removal), since = *historySince, windows = fProfile.windows](summit::Profile& copy) {
            removal(copy);
            copy.ReplaceTabsUsedSince(since, windows);
        };
    } else
        saveProfile();
    if (!fWriter.Flush().empty())
        fScrubWhenSaved.push_back(removal);
    if (fProfileWritable)
        summit::Profile::ScrubBackups(fProfilePath, removal);
}

void Browser::savingTrouble(const std::string& reason)
{
    if (fQuitting)
        return;
    if (!reason.empty()) {
        tell(0, "Summit cannot save your changes: " + reason + ". It keeps trying.");
        return;
    }
    // The save that worked at last kept the file it replaced as a copy.
    if (!fScrubWhenSaved.empty()) {
        fWriter.Flush();
        for (const auto& removal : std::exchange(fScrubWhenSaved, {}))
            summit::Profile::ScrubBackups(fProfilePath, removal);
    }
    tell(0, "Your changes are saved again.");
}

std::function<void(summit::Profile&)> Browser::historyRemoval(int64_t since, int64_t until)
{
    // All time: every page, also those of older profiles that have no visit
    // times, and the recently closed tabs (as air/OS's ClearHistory).
    if (since <= 0) {
        return [](summit::Profile& profile) { profile.ClearHistory(); };
    }
    return [since, until](summit::Profile& profile) { profile.ForgetVisitsSince(since, until); };
}

namespace {
// Whether a page's back/forward list leads to a page of site.
bool ListNamesSite(WebKitWebView* view, const std::string& site)
{
    auto* list = webkit_web_view_get_back_forward_list(view);
    bool found = false;
    for (GList* items : { webkit_back_forward_list_get_back_list(list), webkit_back_forward_list_get_forward_list(list) }) {
        for (GList* item = items; item && !found; item = item->next) {
            auto* entry = WEBKIT_BACK_FORWARD_LIST_ITEM(item->data);
            for (const char* uri : { webkit_back_forward_list_item_get_uri(entry), webkit_back_forward_list_item_get_original_uri(entry) })
                found |= uri && summit::RegistrableDomain(uri) == site;
        }
        g_list_free(items);
    }
    return found;
}
} // namespace

void Browser::clearTabLists(const std::string& site)
{
    for (auto& window : fWindows) {
        for (auto& tab : window->tabs()) {
            if (tab->unrecorded())
                continue;
            if (!site.empty() && !(tab->fView ? ListNamesSite(tab->fView, site) : tab->sessionState().find(site) != std::string::npos))
                continue;
            // A form that did not arrive has a list of its own beside the page's.
            tab->fUnsentForm = nullptr;
            if (tab->fView)
                webkit_summit_web_view_clear_back_forward_list(tab->fView);
            // A sleeping tab loads its address again, without a list.
            if (tab->fState)
                webkit_web_view_session_state_unref(std::exchange(tab->fState, nullptr));
            tab->fCanGoBack = tab->fCanGoForward = false;
            changed(*tab, HistoryChanged);
        }
    }
}

// ---------------------------------------------------------------- follower mode (#336)

namespace {
constexpr const char* kFollowWorld = "summit-follow";
constexpr const char* kFollowHandler = "summitFollow";
// As air/OS's (src/ui/BrowserWindowTiling.cpp), in a world of its own: it
// listens on the window last, so a page that handles a click itself keeps
// it, and does nothing while the handler is not there (follower mode off).
// The message carries the page's address too: pages a page opened share its
// content manager, and only the leader's clicks may go to the follower.
constexpr const char* kFollowScript = R"js((() => {
if (window.__summitFollow) return;
window.__summitFollow = true;
window.addEventListener('click', event => {
  const handlers = window.webkit && window.webkit.messageHandlers;
  const handler = handlers && handlers.summitFollow;
  if (!handler || event.defaultPrevented || event.button !== 0
      || event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
  const link = event.target instanceof Element ? event.target.closest('a[href], area[href]') : null;
  if (!link || link.hasAttribute('download')) return;
  let url;
  try { url = new URL(link.href, document.baseURI); } catch (error) { return; }
  if (url.protocol !== 'http:' && url.protocol !== 'https:') return;
  const here = new URL(location.href);
  if (url.hash && url.origin === here.origin && url.pathname === here.pathname && url.search === here.search) return;
  event.preventDefault();
  handler.postMessage(JSON.stringify({ url: url.href, page: location.href }));
}, false);
})();)js";
} // namespace

void Browser::addFollowerScript(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager || g_object_get_data(G_OBJECT(manager), kFollowWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kFollowWorld, GINT_TO_POINTER(1));
    auto* script = webkit_user_script_new_for_world(kFollowScript, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME, WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END,
        kFollowWorld, nullptr, nullptr);
    if (summit::testing::PageScriptEnabled("follow"))
        webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
    g_signal_connect(manager, "script-message-received::summitFollow", G_CALLBACK(+[](WebKitUserContentManager* manager, JSCValue* value, Browser* self) {
        if (!jsc_value_is_string(value))
            return;
        g_autofree char* text = jsc_value_to_string(value);
        const auto message = nlohmann::json::parse(text ? text : "", nullptr, false);
        if (!message.is_object() || !message.contains("url") || !message["url"].is_string())
            return;
        const std::string url = message["url"].get<std::string>();
        const std::string page = message.value("page", std::string());
        // The leader whose page sent it: its follower loads the link.
        for (auto& window : self->windows()) {
            for (auto& tiling : window->tilings()) {
                Tab* leader = tiling.leader ? window->find(static_cast<uint64_t>(tiling.leader)) : nullptr;
                Tab* follower = tiling.follower ? window->find(static_cast<uint64_t>(tiling.follower)) : nullptr;
                if (!leader || !follower || !leader->view() || webkit_web_view_get_user_content_manager(leader->view()) != manager)
                    continue;
                if (!page.empty() && leader->showsPage() && page != leader->url())
                    continue;
                self->navigate(*follower, url, false);
                return;
            }
        }
        // Another page of that manager (one the leader opened): its link
        // opens where it was clicked, as if follower mode were off.
        for (auto& window : self->windows())
            for (auto& tab : window->tabs())
                if (tab->view() && webkit_web_view_get_user_content_manager(tab->view()) == manager && tab->showsPage()
                    && page == tab->url()) {
                    self->navigate(*tab, url, false);
                    return;
                }
    }), this);
}

namespace {
constexpr const char* kSelectionWorld = "summit-selection";
constexpr const char* kSelectionScript = R"js((() => {
addEventListener('contextmenu', () => {
  try {
    const text = String(getSelection() || '').trim();
    webkit.messageHandlers.summitSelection.postMessage(text.slice(0, 1000));
  } catch (error) { }
}, true);
})();)js";
} // namespace

void Browser::addSelectionScript(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager || g_object_get_data(G_OBJECT(manager), kSelectionWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kSelectionWorld, GINT_TO_POINTER(1));
    auto* script = webkit_user_script_new_for_world(kSelectionScript, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, kSelectionWorld, nullptr, nullptr);
    if (summit::testing::PageScriptEnabled("selection"))
        webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
    webkit_user_content_manager_register_script_message_handler(manager, "summitSelection", kSelectionWorld);
    g_signal_connect(manager, "script-message-received::summitSelection", G_CALLBACK(+[](WebKitUserContentManager* manager, JSCValue* value, Browser* self) {
        g_autofree char* text = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
        // A frame without a selection must not hide its parent's.
        if (text && *text)
            self->fMenuSelections[manager] = std::make_pair(std::string(text), g_get_monotonic_time());
    }), this);
    g_object_weak_ref(G_OBJECT(manager), +[](gpointer self, GObject* manager) {
        static_cast<Browser*>(self)->fMenuSelections.erase(reinterpret_cast<WebKitUserContentManager*>(manager));
    }, this);
}

namespace {
constexpr char kSeekWorld[] = "summit-youtube-seek";

void SeekMessage(WebKitUserContentManager* manager, JSCValue* value, Browser* browser)
{
    g_autofree char* page = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
    if (!page)
        return;
    for (auto& window : browser->windows()) {
        auto* tab = window->selected();
        auto* delegate = window->delegate();
        if (!delegate || !tab || !tab->view() || webkit_web_view_get_user_content_manager(tab->view()) != manager)
            continue;
        if (!*page) {
            delegate->dismissNotice(kSeekNotice);
            continue;
        }
        // A popup can share its opener's manager. Only the selected watch
        // page can offer a retry, and the isolated script checks again at click.
        if (!g_str_has_prefix(page, "https://www.youtube.com/watch?") || page != tab->url())
            continue;
        delegate->actionNotice(kSeekNotice, { { "Reload at This Position", [id = tab->id()] {
            auto* current = Browser::shared().findTab(id);
            if (current && current->view() && current->window().selected() == current)
                webkit_web_view_evaluate_javascript(current->view(), "window.summitRetrySeek?.()", -1, HeldWorld(kSeekWorld), nullptr, nullptr, nullptr, nullptr);
        } } });
    }
}

void AddSeekRecovery(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager || !summit::testing::PageScriptEnabled("youtube-seek") || g_object_get_data(G_OBJECT(manager), kSeekWorld))
        return;
    if (!webkit_user_content_manager_register_script_message_handler(manager, "summitSeek", kSeekWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kSeekWorld, GINT_TO_POINTER(1));
    g_signal_connect(manager, "script-message-received::summitSeek", G_CALLBACK(SeekMessage), &Browser::shared());
    const char* sites[] = { "https://www.youtube.com/*", nullptr };
    auto* script = webkit_user_script_new_for_world(summit::kYouTubeSeekScript, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, kSeekWorld, sites, nullptr);
    webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
}
} // namespace

void Browser::updateFollowers()
{
    // Which managers have a leader in follower mode.
    std::set<WebKitUserContentManager*> leading, known;
    for (auto& window : fWindows) {
        for (auto& tab : window->tabs()) {
            if (!tab->view())
                continue;
            auto* manager = webkit_web_view_get_user_content_manager(tab->view());
            known.insert(manager);
            const auto* tiling = window->tilingOf(*tab);
            if (tiling && tiling->leader == static_cast<int64_t>(tab->id()) && tiling->follower)
                leading.insert(manager);
        }
    }
    for (auto* manager : known) {
        const bool on = leading.contains(manager);
        const bool registered = g_object_get_data(G_OBJECT(manager), "summit-follow-handler");
        if (on == registered)
            continue;
        if (on)
            webkit_user_content_manager_register_script_message_handler(manager, kFollowHandler, kFollowWorld);
        else
            webkit_user_content_manager_unregister_script_message_handler(manager, kFollowHandler, kFollowWorld);
        g_object_set_data(G_OBJECT(manager), "summit-follow-handler", GINT_TO_POINTER(on ? 1 : 0));
    }
}

// ---------------------------------------------------------------- profiles (#157)

std::filesystem::path Browser::profilesBase() const
{
    return XdgDirectory(g_get_user_config_dir());
}

summit::BrowserProfiles Browser::profiles() const
{
    return summit::BrowserProfiles::Load(profilesBase());
}

ProfileLabel Browser::profileLabel() const
{
    ProfileLabel label;
    const auto list = profiles();
    label.shown = list.entries.size() > 1;
    if (const auto* entry = list.Find(sProfileID)) {
        label.name = entry->name;
        const auto& color = summit::FindProfileColor(entry->color);
        label.red = color.red;
        label.green = color.green;
        label.blue = color.blue;
    }
    return label;
}

bool Browser::profileRunning(const std::string& id) const
{
    if (id == sProfileID)
        return true;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus)
        return false;
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "NameHasOwner", g_variant_new("(s)", ApplicationIDFor(id).c_str()), G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, nullptr);
    // Without an answer: perhaps, so nothing of it is deleted.
    gboolean owned = TRUE;
    if (reply)
        g_variant_get(reply, "(b)", &owned);
    return owned;
}

std::string Browser::openProfile(const std::string& id, const std::string& url, bool isPrivate)
{
    if (id == sProfileID) {
        if (windowFactory) {
            if (Window* window = newNormalWindow(); window && window->delegate())
                window->delegate()->presentWindow();
        }
        return {};
    }
    if (!profiles().Find(id))
        return "There is no such profile.";
    // That profile's Summit: started, or (its D-Bus name taken) asked for a
    // new window.
    return startSummit(id, { url.empty() ? (isPrivate ? "--private-window" : "--new-window") : isPrivate ? "--private-url=" + url : url });
}

std::string Browser::startSummit(const std::string& id, const std::vector<std::string>& more)
{
    g_autofree char* binary = g_file_read_link("/proc/self/exe", nullptr);
    if (!binary)
        return "Summit could not find itself.";
    std::vector<std::string> arguments { binary };
    if (id != summit::BrowserProfiles::kDefaultID)
        arguments.push_back("--profile=" + id);
    arguments.insert(arguments.end(), more.begin(), more.end());
    std::vector<char*> argv;
    for (auto& argument : arguments)
        argv.push_back(argument.data());
    argv.push_back(nullptr);
    g_autoptr(GError) error = nullptr;
    g_auto(GStrv) environment = SystemEnvironment();
    if (!g_spawn_async(nullptr, argv.data(), environment, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, &error))
        return error->message;
    return {};
}

std::string Browser::createProfile(const std::string& name, std::string& id)
{
    const std::string clean = summit::BrowserProfiles::CleanName(name);
    if (clean.empty())
        return "Give the profile a name.";
    std::string error;
    summit::BrowserProfiles::Update(profilesBase(), [&](summit::BrowserProfiles& list) {
        id = list.Add(clean, list.UnusedColor()).id;
        return true;
    }, error);
    if (!error.empty())
        return error;
    for (const auto& window : windows())
        if (window->delegate())
            window->delegate()->profilesChanged();
    return {};
}

namespace {
// Beside the window: many files, or a keyring that asks. The list notes the
// profile until nothing of it is left, for the next start (#826).
void EraseProfile(const std::filesystem::path& list, const std::string& id)
{
    std::vector<std::filesystem::path> folders;
    for (const char* base : { g_get_user_config_dir(), g_get_user_data_dir(), g_get_user_cache_dir() })
        folders.push_back(summit::BrowserProfiles::Directory(XdgDirectory(base), id));
    std::thread([list, id, folders] {
        // Its key first: by itself it would open what is on a sync storage.
        bool gone = ForgetSyncKey(folders.front().string());
        // Its folders to the Trash; deleted where there is no Trash.
        for (const auto& folder : folders) {
            std::error_code failure;
            if (!std::filesystem::exists(std::filesystem::symlink_status(folder, failure)))
                continue;
            g_autoptr(GFile) file = g_file_new_for_path(folder.c_str());
            if (!g_file_trash(file, nullptr, nullptr))
                std::filesystem::remove_all(folder, failure);
            if (std::filesystem::exists(std::filesystem::symlink_status(folder, failure))) {
                g_message("Summit: a deleted profile's folder is still there: %s", log::Private(folder));
                gone = false;
            }
        }
        std::string error;
        if (gone)
            summit::BrowserProfiles::Update(list, [&](summit::BrowserProfiles& profiles) { return profiles.FinishDeleting(id); }, error);
    }).detach();
}
} // namespace

void Browser::finishDeletions()
{
    for (const auto& id : profiles().deleting)
        if (!profileRunning(id))
            EraseProfile(profilesBase(), id);
}

std::string Browser::deleteProfile(const std::string& id)
{
    if (id == summit::BrowserProfiles::kDefaultID || id == sProfileID)
        return "This profile cannot be deleted here.";
    if (profileRunning(id))
        return "That profile is open: quit its Summit first.";
    std::string error;
    bool removed = false;
    summit::BrowserProfiles::Update(profilesBase(), [&](summit::BrowserProfiles& list) {
        removed = list.BeginDeleting(id);
        return removed;
    }, error);
    if (!error.empty())
        return error;
    if (removed)
        EraseProfile(profilesBase(), id);
    for (const auto& window : windows())
        if (window->delegate())
            window->delegate()->profilesChanged();
    return {};
}

void Browser::saveSoon()
{
    syncNotificationPermissions();
    if (fSaveSource)
        return;
    fSaveSource = g_timeout_add_seconds(2, [](gpointer data) -> gboolean {
        auto* browser = static_cast<Browser*>(data);
        browser->fSaveSource = 0;
        browser->saveSession();
        return G_SOURCE_REMOVE;
    }, this);
}

void Browser::showInFolder(const std::string& path)
{
    ShowInFolder(path, [path](bool shown) {
        if (shown)
            return;
        Browser::shared().tell(0, "No file manager could open the folder of “" + std::filesystem::path(path).filename().string() + "”");
    });
}

void Browser::saveNow()
{
    if (fSaveSource)
        g_source_remove(std::exchange(fSaveSource, 0));
    saveSession();
}

std::vector<summit::WindowSession> Browser::savedSession() const
{
    if (!fProfile.restoreSession)
        return {};
    return openableSession();
}

void Browser::saveSession()
{
    // The session is the normal windows open now; while none is (only
    // private ones, or Summit is quitting) it stays what it was when the
    // last one closed.
    // Apps' windows are not part of it (#75): their launchers open them.
    bool anyNormal = std::any_of(fWindows.begin(), fWindows.end(), [](auto& w) { return !w->isPrivate() && w->webApp().empty() && !w->fSmall; });
    // A WebDriver run's windows are never the profile's session, nor Safe
    // Mode's until the last session is restored (#628).
    // A window that is being restored has a part of its tabs.
    if (fQuitting || !anyNormal || fAutomation || fKeepSavedSession || fRestoringNext) {
        saveProfile();
        return;
    }
    std::vector<summit::WindowSession> windows;
    bool savedShared = false;
    for (auto& window : fWindows) {
        // Those still to open have their place before the one in front.
        if (window->id() == fRestoredFront)
            windows.insert(windows.end(), fWindowsToRestore.begin(), fWindowsToRestore.end());
        if (window->isPrivate() || window->tabs().empty() || !window->webApp().empty() || window->fSmall)
            continue;
        if (fShared.Contains(window->id()) && std::exchange(savedShared, true)) continue;
        summit::WindowSession session;
        for (auto& row : window->tabs()) {
            auto* tab = row->mirror() ? findTab(row->id()) : row.get();
            if (!tab) continue;
            summit::PageRecord page;
            // An off-the-record tab (#345) is kept as a new tab: its site is recorded nowhere.
            // One of the profile's pins is kept as that, at the pin's own page.
            const auto pin = tab->fOtr && window->pinsOn() ? fProfile.pins.find(tab->fPinID) : fProfile.pins.end();
            const bool own = pin != fProfile.pins.end();
            page.url = own ? pin->second.url : tab->fOtr ? homeUrl() : tab->restorableURL();
            page.title = own ? pin->second.pageTitle : tab->fOtr ? std::string() : tab->title();
            // Back, Forward and the place on the page (#627).
            page.sessionState = tab->sessionState();
            // The tab's own name and icon (#712).
            if (!tab->fOtr) {
                page.tabName = tab->fName;
                page.tabIcon = tab->fChosenIcon;
            }
            page.byForgetting = !tab->fOtr && tab->fByForgetting.Quiet();
            session.tabs.push_back(page);
            session.containers.push_back(tab->fContainer);
            // 0: no page has come from that address yet.
            // A missing container's tab is as it was: it can come back.
            session.lastUsed.push_back(tab->containerMissing() ? (tab->fAwaitsAnswer ? 0 : tab->fLastUsed)
                    : tab->answered() && tab->closedURL() == tab->restorableURL() ? tab->fLastUsed : 0);
            if (row.get() == window->selected())
                session.selected = session.tabs.size() - 1;
            if (tab->fPinned) {
                ++session.pinned;
                const bool unknown = tab->fOtr && !own;
                session.pinTargets.push_back(unknown ? "" : tab->fPinTarget);
                session.pinTitles.push_back(unknown ? "" : tab->fPinTitle);
                session.pinIDs.push_back(unknown ? "" : tab->fPinID);
            }
        }
        session.tilings = window->sessionTilings();
        window->sessionSpaces(session);
        session.compact = window->fCompact;
        session.focus = window->fFocus;
        window->sessionFrame(session);
        session.sidebar = fExtensions ? fExtensions->sessionSidebar(*window) : std::string();
        window->sessionGroups(session.groups, session.tabGroups);
        window->sessionPinFolders(session);
        for (const auto& folder : window->fClosedPins)
            if (fProfile.pins.contains(folder) || !window->pinsOn())
                session.closedPins.push_back(folder);
        windows.push_back(std::move(session));
    }
    fProfile.windows = std::move(windows);
    fitPinsForSaving();
    fSessionTaken = true;
    saveProfile();
}

bool Browser::makeWebApp(Window& window, const std::string& id)
{
    const auto* app = fProfile.FindWebApp(id);
    if (!app || window.isPrivate())
        return false;
    window.fWebApp = app->id;
    window.fWebAppName = app->name;
    window.fWebAppScope = app->scope;
    // As its last window was (#630).
    window.fCompact = false;
    window.fFocus = app->focusMode;
    window.updateChrome(true);
    window.stripChanged();
    window.newTab(app->startURL, true);
    return true;
}

Window* Browser::webAppWindow(const std::string& id) const
{
    for (auto& window : fWindows)
        if (!id.empty() && window->webApp() == id)
            return window.get();
    return nullptr;
}

void Browser::openInBrowser(const std::string& url)
{
    openFromOutside({ url }, false);
}

void Browser::serviceSync()
{
    if (!fSync || fQuitting) return;
    if (auto url = fSync->TakeAuthorizationURL(); !url.empty()) {
        if (auto dismiss = std::exchange(syncSignInReady, {})) dismiss();
        openInBrowser(url);
    } else if (syncSignInReady && !fSync->GetStatus().busy) {
        syncSignInReady = {};
    }
    const auto changes = fSync->Process(fProfile, fWriter, fProfilePath);
    if (changes & sync::Preferences) {
        placePins();
        fProfile.ApplySearchSettings();
        applySettings();
        applyReaderLook();
        applyCrossSiteCookies();
        resolveContainerRules();
        refreshSpaces();
        pinsChanged();
    }
    if (changes & (sync::Bookmarks | sync::Preferences)) bookmarksEdited();
    else if (changes & sync::History) updateFamiliarHosts();
    if (changes & sync::History) fPages->refresh(summit::kHistoryPage);
    if (changes & sync::ReadingList) fPages->refresh(summit::kReadingListPage);
    takeSentTabs();
}

// Serviced at once, then again when the service says (#621): every 500 ms
// while an operation runs or a save completes, at the next automatic sync,
// or not until the worker wakes it. It was serviced every 500 ms for as long
// as Summit ran.
void Browser::wakeSync()
{
    if (fSyncSource)
        g_source_remove(std::exchange(fSyncSource, 0));
    serviceSync();
    if (!fSync || fQuitting)
        return;
    const auto delay = fSync->NextPulseDelay();
    if (!delay)
        return;
    const guint milliseconds = delay->count() > 0 ? static_cast<guint>(std::min<int64_t>(delay->count(), 24LL * 3600 * 1000)) : 500;
    fSyncSource = g_timeout_add(milliseconds, +[](gpointer data) -> gboolean {
        auto* browser = static_cast<Browser*>(data);
        browser->fSyncSource = 0;
        browser->wakeSync();
        return G_SOURCE_REMOVE;
    }, this);
}

// The dictionaries take 10 ms and some megabytes: read when the caret is first
// in a page's text field, not at the start.
void Browser::textFieldFocused()
{
    fTextFieldFocused = true;
    if (fSpellingLoaded == fProfile.spellingLanguage || !fProfile.spellChecking || fQuitting)
        return;
    fSpellingLoaded = fProfile.spellingLanguage;
    if (!fProfile.spellingLanguage.empty()) {
        const char* spelling[] = { fProfile.spellingLanguage.c_str(), nullptr };
        webkit_web_context_set_spell_checking_languages(fContext, spelling);
        // One that is not installed here (sync brought it) checks nothing.
        if (const char* const* loaded = webkit_web_context_get_spell_checking_languages(fContext); loaded && *loaded)
            return;
    }
    webkit_web_context_set_spell_checking_languages(fContext, systemLanguages().data());
}

void Browser::scheduleFreeMemoryRelease()
{
    if (fQuitting)
        return;
    if (fFreeMemorySource)
        g_source_remove(std::exchange(fFreeMemorySource, 0));
    gint64 delay = 5000;
    if (fLastFreeMemoryRelease)
        delay = std::max<gint64>(delay, (fLastFreeMemoryRelease + 30 * G_USEC_PER_SEC - g_get_monotonic_time()) / 1000);
    fFreeMemorySource = g_timeout_add(static_cast<guint>(delay), +[](gpointer data) -> gboolean {
        auto* browser = static_cast<Browser*>(data);
        browser->fFreeMemorySource = 0;
        if (browser->fQuitting)
            return G_SOURCE_REMOVE;
        browser->fLastFreeMemoryRelease = g_get_monotonic_time();
        // The engine's webkit_summit_release_free_memory() releases this
        // process's and the network processes'; an older engine: glibc's here.
        using Release = void (*)();
        static const auto release = reinterpret_cast<Release>(dlsym(RTLD_DEFAULT, "webkit_summit_release_free_memory"));
        if (release)
            release();
#ifdef __GLIBC__
        else
            std::thread([] { malloc_trim(0); }).detach();
#endif
        return G_SOURCE_REMOVE;
    }, this);
}

void Browser::stopSync()
{
    if (fSyncSource) g_source_remove(fSyncSource);
    fSyncSource = 0;
    fSync.reset();
}

void Browser::quit()
{
    // A temporary container's closed tabs are not reopened in a later run,
    // outside it (#634).
    if (fPageWatches)
        fPageWatches->interrupted();
    if (!fQuitting)
        dropClosedTabs([this](uint32_t container, int64_t) { return isTemporaryContainer(container); });
    for (guint* source : { &fTemporaryCheck, &fClosedTemporaryExpiry })
        if (*source)
            g_source_remove(std::exchange(*source, 0));
    stopSync();
    if (fFreeMemorySource)
        g_source_remove(std::exchange(fFreeMemorySource, 0));
    if (fSaveSource) {
        g_source_remove(fSaveSource);
        fSaveSource = 0;
    }
    saveSession();
    fQuitting = true;
    if (fRestoreSource)
        g_source_remove(std::exchange(fRestoreSource, 0));
    DropPlayerPictures();
    // The threads that end here do not wait for the network settings.
    summit::network::SetOwnRequestWay([](CURL*, const std::string&, bool&) { return false; });
    if (fBudgetSource)
        g_source_remove(std::exchange(fBudgetSource, 0));
    stopEnergyChecks();
    clearOnQuit();
    // No window is left to say it in. (Ending runs this twice: said once.)
    static bool said = false;
    auto reason = fWriter.Flush();
    if (auto own = fContainerHistories ? fContainerHistories->Flush() : std::string(); reason.empty())
        reason = std::move(own);
    if (!reason.empty() && !std::exchange(said, true)) {
        desktopNotification("Summit could not save your last changes", reason, "OK", [] { });
        if (g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr))
            g_dbus_connection_flush_sync(bus, nullptr, nullptr);
    }
    flushFormHistory();
    if (fDownloads)
        fDownloads->quit();
    // A file on a slow drive: an export is not cut short.
    FinishFileWork(10000);
    fProtections->saveStatistics();
    fProtections->saveBounces();
    // Browser is never deleted: its threads end here, before exit().
    if (fSafeBrowsing)
        fSafeBrowsing->stop();
}

Window& Browser::newWindow(bool isPrivate, WindowDelegate* delegate, bool tor)
{
    fWindows.push_back(std::unique_ptr<Window>(new Window(*this, fNextWindowId++, isPrivate, tor, delegate)));
    updateScheduledConnections();
    // Tabs other devices sent while no window was open, or before the last
    // quit (#725).
    if (!fProfile.sentTabs.empty())
        g_idle_add_once([](gpointer) { Browser::shared().openSentTabs(nullptr); }, nullptr);
    giveFirstSize(*fWindows.back());
    // Compact Mode as last chosen (#686); the interface is made after this.
    fWindows.back()->fCompact = fProfile.compactMode;
    fWindows.back()->fReveal.setModes({ fProfile.compactMode, false, fProfile.verticalTabs,
        fProfile.addressInSidebar && !fProfile.verticalTabsCollapsed, false });
    if (!fFocused)
        fFocused = fWindows.back().get();
    if (!fEnergySource && !fQuitting)
        startEnergyChecks();
    if (windowCreated)
        windowCreated();
    if (!fProfile.verticalTabs && fWindows.back()->pinsOn())
        fWindows.back()->morePinsSoon(); // once it has a tab
    if (!isPrivate && !tor)
        videoCodecs().start();
    // First-run setup (#647): over the first window, once it is built.
    if (fFirstRunPending && !fFirstRunShown && delegate) {
        fFirstRunShown = true;
        g_timeout_add_once(300, [](gpointer data) {
            const auto id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(data));
            if (!sShared || !sShared->fFirstRunPending)
                return;
            for (auto& window : sShared->fWindows)
                if (window->id() == id && window->delegate()) {
                    window->delegate()->showFirstRun(true);
                    return;
                }
            // Closed already: the next window shows it.
            sShared->fFirstRunShown = false;
        }, reinterpret_cast<gpointer>(static_cast<uintptr_t>(fWindows.back()->id())));
    }
    return *fWindows.back();
}

void Browser::windowLeft(Window& window)
{
    window.fLastFocused = summit::TabUseNow();
    if (window.fSmall)
        scheduleSmallWindows();
}

void Browser::windowFocused(Window& window)
{
    window.setAttention(false);
    if (window.selected() && window.selected()->mirror() && !fSharing)
        window.select(*window.selected());
    if (fFocused == &window)
        return;
    if (fFocused && fFocused->selected()) cancelSwipe(*fFocused->selected());
    fFocused = &window;
    tabsChanged();
}

unsigned Browser::keyboardModifiers(unsigned modifiers)
{
    return modifiers & (WPE_MODIFIER_KEYBOARD_CONTROL | WPE_MODIFIER_KEYBOARD_SHIFT | WPE_MODIFIER_KEYBOARD_ALT | WPE_MODIFIER_KEYBOARD_META);
}

bool Browser::previewClick(unsigned modifiers)
{
    unsigned wanted = 0;
    switch (summit::ParsePreviewClick(shared().fProfile.tabPreferences.linkPreviewClick)) {
    case summit::PreviewClick::Shift:
        wanted = WPE_MODIFIER_KEYBOARD_SHIFT;
        break;
    case summit::PreviewClick::Alt:
        wanted = WPE_MODIFIER_KEYBOARD_ALT;
        break;
    case summit::PreviewClick::Off:
        return false;
    }
    return keyboardModifiers(modifiers) == wanted;
}

void Browser::tabsChanged()
{
    if (fExtensions)
        fExtensions->syncTabsSoon();
    // The clean-up's timers follow the tabs (#633).
    for (auto& window : fWindows)
        window->scheduleCleanUp();
    scheduleSmallWindows();
    if (fSiteForgetting && !fQuitting)
        fSiteForgetting->look();
    // The last off the record tab may have closed.
    forgetAnswersUnlessOpen(summit::BrowsingKind::Private);
}

void Browser::closeWindow(Window& window)
{
    // Not the last one while others are still to open.
    if (!window.isPrivate())
        finishRestoring();
    // The session keeps the last normal window's tabs when it closes.
    bool lastNormal = !window.isPrivate()
        && std::count_if(fWindows.begin(), fWindows.end(), [](auto& w) { return !w->isPrivate(); }) == 1;
    if (lastNormal && !fQuitting) {
        if (fSaveSource) {
            g_source_remove(fSaveSource);
            fSaveSource = 0;
        }
        saveSession();
    }
    const bool retained = releasePages(window);
    if (!retained && !window.isPrivate() && !fQuitting && !window.tabs().empty()) {
        std::vector<summit::PageRecord> pages;
        std::vector<uint32_t> containers;
        for (auto& tab : window.tabs()) {
            if (!tab->unrecorded() && tab->answered() && !window.needsNoTab(*tab) && !containerGone(tab->fContainer)) {
                pages.push_back(closedPage(*tab));
                auto place = window.closedPlace(*tab);
                place.selected = tab.get() == window.selected();
                pages.back().closedPlace = std::make_shared<const summit::ClosedPlace>(std::move(place));
                containers.push_back(tab->fContainer);
            }
        }
        recordClosed(std::move(pages), true, 0, std::move(containers));
    }
    if (fExtensions)
        fExtensions->windowClosed(window);
    window.closePreview();
    window.fDelegate = nullptr;
    if (window.fChromeSource)
        g_source_remove(std::exchange(window.fChromeSource, 0));
    if (window.fCleanUpSource)
        g_source_remove(std::exchange(window.fCleanUpSource, 0));
    if (window.fCoverageSource)
        g_source_remove(std::exchange(window.fCoverageSource, 0));
    window.closeAll();
    if (fFocused == &window)
        fFocused = nullptr;
    std::erase_if(fWindows, [&](auto& w) { return w.get() == &window; });
    updateScheduledConnections();
    if (!fFocused && !fWindows.empty())
        fFocused = fWindows.back().get();
    for (const bool tor : { false, true }) {
        if (std::any_of(fWindows.begin(), fWindows.end(), [&](auto& w) { return w->isPrivate() && w->isTor() == tor; }))
            continue;
        if (fDownloads)
            fDownloads->windowsClosed(tor);
        tor ? endTorBrowsing() : endPrivateBrowsing();
    }
    if (!fWindows.empty() && !fQuitting)
        tabsChanged();
    // Energy Saver's checks run while there are windows.
    if (fWindows.empty())
        stopEnergyChecks();
    if (!lastNormal && !fQuitting)
        saveSoon();
    if (fWindows.empty() && fSiteForgetting && !fQuitting)
        fSiteForgetting->look();
}

void Browser::endPrivateBrowsing()
{
    // The private session goes with its last window, taking its cookies,
    // storage and cache with it.
    DesktopScript::shared().privateClosed();
    g_clear_object(&fPrivateSession);
    fAllowedCertificates[1].clear();
    forgetAnswersUnlessOpen(summit::BrowsingKind::Private);
    if (fExtensions)
        fExtensions->privateSessionCreated(nullptr);
    if (fProtections)
        fProtections->privateSessionsChanged();
}

// ---------------------------------------------------------------- Tor windows (#556)

TorService& Browser::torService()
{
    if (!fTor)
        fTor = std::make_unique<TorService>(fDataDir / "Tor", [this](const TorState& state) { torStateChanged(state); });
    return *fTor;
}

const TorState& Browser::torState() const
{
    static const TorState stopped;
    return fTor ? fTor->state() : stopped;
}

void Browser::setTorSettings(const summit::tor::Settings& settings)
{
    if (settings == fTorChoices)
        return;
    const bool bridgesChanged = settings.bridges != fTorChoices.bridges
        || (settings.bridges == "custom" && settings.customBridges != fTorChoices.customBridges);
    fTorChoices = settings;
    std::error_code ignored;
    std::filesystem::create_directories(fConfigDir, ignored);
    g_file_set_contents((fConfigDir / "tor.json").c_str(), summit::tor::ToJSON(settings).dump(2).c_str(), -1, nullptr);
    // New bridges take a new tor, while Tor windows are open (once typing
    // bridge lines pauses).
    if (!fTorSession || !bridgesChanged)
        return;
    if (fTorRestart)
        g_source_remove(fTorRestart);
    fTorRestart = g_timeout_add(1000, [](gpointer data) -> gboolean {
        auto* browser = static_cast<Browser*>(data);
        browser->fTorRestart = 0;
        if (browser->fTorSession)
            browser->restartTor();
        return G_SOURCE_REMOVE;
    }, this);
}

void Browser::restartTor()
{
    torService().start(fTorChoices);
}

void Browser::giveTorSettings()
{
    if (!fTorSession)
        return;
    // Port 0 until tor is connected: the engine's proxy for the session is a
    // closed loopback port, so nothing loads (and no name is looked up).
    const auto& state = torState();
    const uint16_t port = state.ready() ? state.socksPort : 0;
    webkit_summit_network_session_set_tor(fTorSession, summit::tor::EngineSettingsJSON(port, fTorSecret, fTorGenerations).c_str());
}

void Browser::torStateChanged(const TorState& state)
{
    if (log::Names())
        g_message("Summit: Tor: %s %d%%%s", log::Plain(state.phase), state.progress, state.error.empty() ? "" : log::Private(" (" + state.error + ")"));
    giveTorSettings();
    for (auto& window : fWindows) {
        if (!window->isTor())
            continue;
        for (auto& owned : window->tabs()) {
            Tab& tab = *owned;
            if (state.ready() && !tab.fTorPending.empty())
                navigate(tab, std::exchange(tab.fTorPending, std::string()));
        }
    }
    // The Tor pages show the new state, once changes in quick succession
    // (starting, then failed) settle: a page loaded again while its last
    // load commits may not be painted.
    if (fTorPageRefresh)
        g_source_remove(fTorPageRefresh);
    fTorPageRefresh = g_timeout_add(200, [](gpointer data) -> gboolean {
        auto* browser = static_cast<Browser*>(data);
        browser->fTorPageRefresh = 0;
        for (auto& window : browser->fWindows) {
            if (!window->isTor())
                continue;
            for (auto& tab : window->tabs()) {
                if (tab->fUrl == kTorPageURL && tab->fView)
                    browser->showTorPage(*tab);
            }
        }
        return G_SOURCE_REMOVE;
    }, this);
}

void Browser::endTorBrowsing()
{
    // The session goes with the last Tor window, taking its cookies,
    // storage, cache, certificate exceptions and circuits; tor stops.
    if (fTorSession && log::Names())
        g_message("Summit: the last Tor window closed: Tor session ended");
    g_clear_object(&fTorSession);
    if (fProtections)
        fProtections->privateSessionsChanged();
    fAllowedCertificates[2].clear();
    forgetAnswersUnlessOpen(summit::BrowsingKind::Tor);
    fTorGenerations.clear();
    fTorSecret.clear();
    stopTorUnlessUsed();
}

void Browser::stopTorUnlessUsed()
{
    if (fTor && fTor->running() && !fTorSession && !(fDownloads && fDownloads->leaving(true)))
        fTor->stop();
}

// A lean tab's (#648): no images, and media waits for a click.
static void LeanSettings(WebKitSettings* settings, bool lean)
{
    webkit_settings_set_auto_load_images(settings, !lean);
    webkit_settings_set_media_playback_requires_user_gesture(settings, lean);
}

// One of the engine's features, by its name; false: this engine has none.
static bool setPageFeature(WebKitSettings* settings, const char* name, bool on)
{
    // Kept: the engine makes its list of hundreds anew each time, and this is
    // asked several times for each page made (hundreds at once: ensurePlaceholder).
    static std::map<std::string, WebKitFeature*> known;
    const auto [found, first] = known.try_emplace(name, nullptr);
    if (first) {
        WebKitFeatureList* features = webkit_settings_get_all_features();
        for (gsize i = 0; i < webkit_feature_list_get_length(features) && !found->second; ++i) {
            WebKitFeature* feature = webkit_feature_list_get(features, i);
            if (!g_strcmp0(webkit_feature_get_identifier(feature), name))
                found->second = webkit_feature_ref(feature);
        }
        webkit_feature_list_unref(features);
    }
    if (!found->second || !settings)
        return found->second;
    webkit_settings_set_feature_enabled(settings, found->second, on);
    return !!webkit_settings_get_feature_enabled(settings, found->second) == on;
}

constexpr const char* kAutoscrollFeature = "MiddleClickAutoscrollSummit";

static WebKitSettings* newPageSettings()
{
    WebKitSettings* settings = webkit_settings_new();
    if (g_strcmp0(g_getenv("SUMMIT_SITE_ISOLATION"), "1"))
        return settings;

    // The default shared process puts unrelated public sites together.
    // Request both settings before creating any page, including popups
    // and tabs with their own user agent. Loopback alone misses this (#455).
    bool enabled = setPageFeature(settings, "SiteIsolationSharedProcess", false)
        && setPageFeature(settings, "SiteIsolation", true);
    static bool reported = false;
    if (!reported || !enabled)
        g_message("Summit: experimental site isolation %s", enabled ? "requested" : "unavailable");
    reported = true;
    return settings;
}

WebKitSettings* Browser::torPageSettings()
{
    if (fTorPageSettings)
        return fTorPageSettings;
    // As air/OS's Tor windows: nothing that could connect outside tor
    // (WebRTC, WebTransport; tor carries TCP only), no DNS prefetching, the
    // common Safari macOS user agent whatever Preferences say, no developer
    // tools' remote inspection of these pages, and hardened mode.
    fTorPageSettings = newPageSettings();
    webkit_settings_set_enable_smooth_scrolling(fTorPageSettings, TRUE);
    webkit_settings_set_javascript_can_access_clipboard(fTorPageSettings, FALSE);
    webkit_settings_set_enable_encrypted_media(fTorPageSettings, FALSE);
    webkit_settings_set_media_playback_requires_user_gesture(fTorPageSettings, FALSE);
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    webkit_settings_set_enable_dns_prefetching(fTorPageSettings, FALSE);
    G_GNUC_END_IGNORE_DEPRECATIONS
    const auto& preset = summit::FindUserAgentPreset("safari-macos");
    webkit_settings_set_user_agent(fTorPageSettings, *preset.agent ? preset.agent : nullptr);
    setPageFeature(fTorPageSettings, kAutoscrollFeature, autoscrolls());
    enforceTorPageSettings();
    return fTorPageSettings;
}

void Browser::enforceTorPageSettings()
{
    // Again after each Tor page is made (before it loads): the engine puts
    // Summit's web features (WebRTC among them) on a settings object when
    // its first page is made, after the settings above.
    webkit_settings_set_enable_webrtc(fTorPageSettings, FALSE);
    webkit_settings_set_enable_media_stream(fTorPageSettings, FALSE);
    // Hardened mode, for every page.
    setPageFeature(fTorPageSettings, "ForceLockdownMode", true);
    WebKitFeatureList* features = webkit_settings_get_all_features();
    const guint count = webkit_feature_list_get_length(features);
    for (guint i = 0; i < count; ++i) {
        WebKitFeature* feature = webkit_feature_list_get(features, i);
        const char* identifier = webkit_feature_get_identifier(feature);
        for (const char* off : { "PeerConnection", "WebRTC", "WebTransport", "WebUSB", "WebHID", "WebBluetooth", "WebSerial" }) {
            if (identifier && g_str_has_prefix(identifier, off) && webkit_settings_get_feature_enabled(fTorPageSettings, feature))
                webkit_settings_set_feature_enabled(fTorPageSettings, feature, FALSE);
        }
    }
    webkit_feature_list_unref(features);
}

std::optional<std::string> Browser::torAddress(const std::string& text)
{
    if (auto onion = summit::tor::OnionAddress(text))
        return onion;
    auto resolved = summit::ResolveAddress(text);
    if (resolved.search) {
        // A !bang's site search (#624) looks for its own terms.
        g_autofree char* escaped = g_uri_escape_string((resolved.terms.empty() ? text : resolved.terms).c_str(), nullptr, FALSE);
        return std::string(summit::tor::kTorSearchPrefix) + escaped;
    }
    return std::nullopt;
}

std::string Browser::torPage(const Tab&) const
{
    const auto& state = torState();
    summit::tor::TorPage page;
    page.phase = state.phase == "stopped" ? "starting" : state.phase;
    page.progress = state.progress;
    page.summary = state.summary;
    page.warning = state.warning;
    page.error = state.error;
    page.connection = state.connection;
    page.missing = state.missing;
    page.missingHelp = "Tor windows use your system's tor program, which is not installed. Install the tor package "
        "(on Debian and Ubuntu: sudo apt install tor; on Fedora: sudo dnf install tor), then choose Try Again. "
        "Summit runs a tor of its own for its Tor windows; it does not use or change the system's Tor service.";
    page.token = fTorPageToken;
    return summit::tor::RenderTorPage(page);
}

std::string Tab::addressShown() const
{
    // Without a user name and password, which can look like the site.
    std::string shown = summit::DisplayAddress(entering() ? fAddress.EnteredAddress() : fUrl);
    // An international host in the engine's spelling (punycode) while it waits
    // too: letters that look alike or read from the right mislead nobody.
    const size_t end = summit::AddressHostEnd(shown);
    const size_t start = end ? shown.find("://") + 3 : 0;
    const std::string host = shown.substr(start, end - start);
    if (g_str_is_ascii(host.c_str()))
        return shown;
    if (gchar* ascii = g_hostname_to_ascii(host.c_str())) {
        shown.replace(start, end - start, ascii);
        g_free(ascii);
    }
    return shown;
}

void Browser::loadIn(Tab& tab, const std::string& url, const std::string& entered, bool onward)
{
    // onward: HTTPS-Only sends a load on, which is no new start.
    if (!onward)
        tab.fHttpsOnlyRounds.Reset();
    const std::string target = url, shown = entered;
    const char* uri = webkit_web_view_get_uri(tab.fView);
    const std::string before = uri ? uri : "";
    // Before the engine has the address: it connects at once.
    if (questionBeforeContact(tab, target) != summit::ContactQuestion::None) {
        // For the address shown, as if the engine had asked about it: what
        // comes now is the question's page, not the last page's address.
        tab.fAddress.AppLoads(target);
        tab.fAddress.Decided(target, false, false);
        if (askBeforeContact(tab, target)) {
            tab.fBrowserNavigation.clear();
            return;
        }
    }
    tab.fAddress.AppLoads(target);
    tab.fStoppedEarly = false;
    webkit_web_view_load_uri(tab.fView, target.c_str());
    // As the engine writes it, unless it holds the address back for now.
    uri = webkit_web_view_get_uri(tab.fView);
    tab.fAddress.AppLoads(uri && before != uri ? std::string(uri) : target);
    if (!shown.empty())
        tab.fAddress.Entered(shown);
}

// A step in the tab's back and forward list: the page's address stays until
// the other page shows.
template<typename Step> static void StepIn(summit::PageAddress& address, Step&& step)
{
    address.AppLoads();
    step();
}

summit::TabRecord Tab::mayRecord() const
{
    return summit::RecordOf(unrecorded(), !answered(), true, Browser::shared().hasOwnHistory(fContainer), fUrl);
}

bool Tab::answered() const
{
    const bool web = !g_ascii_strncasecmp(fUrl.c_str(), "http://", 7) || !g_ascii_strncasecmp(fUrl.c_str(), "https://", 8);
    return fOtrPrompt.empty() && (!fAwaitsAnswer || !web) && !containerMissing();
}

const std::string& Tab::closedURL() const
{
    if (!entering() || !showsPage())
        return restorableURL();
    return !fReaderURL.empty() && fUrl == fReaderURL ? fReaderSource : fUrl;
}

unsigned Browser::takeAddress(Tab& tab, const std::string& url)
{
    if (tab.fUrl == url)
        return 0;
    tab.fUrl = url;
    applySiteMute(tab);
    return AddressChanged;
}

void Browser::showTorPage(Tab& tab)
{
    if (!tab.fView)
        return;
    tab.fUrl = kTorPageURL;
    loadIn(tab, kTorPageURL);
}

void Browser::torLink(Tab& tab, const std::string& link)
{
    auto parsed = summit::tor::ParseTorPageLink(link);
    if (!parsed || parsed->token != fTorPageToken || !tab.isTor())
        return;
    if (parsed->action == "retry")
        restartTor();
    else if (parsed->action == "settings" && tab.window().delegate())
        tab.window().delegate()->showTorSettings();
}

void Browser::newTorConnection(Tab& tab)
{
    if (!tab.isTor() || !fTorSession)
        return;
    std::string host = WebHost(tab.fUrl);
    if (host.empty())
        return;
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
    fTorGenerations[host] = ++fTorCircuitCounter;
    if (log::Names())
        g_message("Summit: Tor: new circuits for a site");
    giveTorSettings();
    reload(tab);
}

Window* Browser::openInTorWindow(const std::string& url)
{
    Window* window = torWindowFactory ? torWindowFactory() : nullptr;
    if (!window)
        return nullptr;
    window->newTab(url);
    return window;
}

void Browser::openOnionLocation(Tab& tab)
{
    const std::string onion = tab.onionLocation();
    if (onion.empty())
        return;
    if (tab.isTor())
        navigate(tab, onion);
    else
        openInTorWindow(onion);
}

Tab& Browser::insertTab(Window& window, std::unique_ptr<Tab> owned, size_t index, bool select)
{
    index = std::min(index, window.fTabs.size());
    Tab& tab = *owned;
    // Its last use starts now (#633); a restored tab's is put back after.
    if (!tab.fLastUsed)
        tab.fLastUsed = summit::TabUseNow();
    if (!tab.fStripKey)
        tab.fStripKey = tab.fId;
    window.fTabs.insert(window.fTabs.begin() + index, std::move(owned));
    publish(window);
    if (window.fDelegate)
        window.fDelegate->tabInserted(tab, index);
    if (select || !window.fSelected)
        window.select(tab);
    tabsChanged();
    saveSoon();
    return tab;
}

Tab& Browser::openTab(Window& window, const std::string& url, bool select, uint64_t openerCommand, uint32_t container,
    const std::string& sessionState)
{
    Tab& tab = window.newTab(url, select, nullptr, openerCommand, container, {}, sessionState);
    if (!select && !tab.fView && !url.empty())
        createPage(tab);
    return tab;
}

void Browser::navigate(Tab& tab, const std::string& url, bool entered)
{
    if (url.empty())
        return;
    tab.fByForgetting.Starts(true);
    fTypedRedirects.Closed(static_cast<int64_t>(tab.fId));
    // Another address is a page of no container; the same one has its question.
    bool asked = false;
    if (tab.containerMissing()) {
        if (url == tab.fUrl) {
            reload(tab);
            return;
        }
        // A pin keeps its question, so that it never goes back to its page unasked.
        if (tab.fPinned) {
            tab.window().newTab(url, true);
            return;
        }
        asked = tab.fView;
        destroyPage(tab, false);
        tab.fSafetyToken.clear();
        tab.fSafetyURL.clear();
        tab.fContainer = 0;
    }
    // The privacy self-test (#473): its server's first page in place of the
    // address, as on air/OS (a redirect would give the test a referrer).
    if (url == summit::privacytest::kPage) {
        const std::string start = privacyTestURL(tab);
        if (!start.empty()) {
            navigate(tab, start, entered);
            return;
        }
    }
    // A Tor tab's page waits on the Tor page until tor is connected (#556):
    // nothing it asks for goes out before.
    if (tab.isTor() && !torState().ready() && (!g_ascii_strncasecmp(url.c_str(), "http://", 7) || !g_ascii_strncasecmp(url.c_str(), "https://", 8))) {
        tab.fTorPending = url;
        if (!torService().running())
            restartTor();
        tab.fUrl = kTorPageURL;
        if (tab.fView)
            showTorPage(tab);
        changed(tab, AddressChanged);
        return;
    }
    if (tab.isTor())
        tab.fTorPending.clear();
    // Whether url is an extension's page (asked, then forgotten: the page is
    // made below, if at all).
    bool extensionPage = !tab.isTor() && fExtensions && fExtensions->preparePage(url, false, 0, tab.fPrivate);
    if (extensionPage)
        fExtensions->preparePage(std::string());
    // The page's address stays the tab's until the next one shows.
    const bool keepsPage = tab.fView && extensionPage == tab.fExtensionPage && tab.fAddress.HasPage();
    if (!keepsPage) {
        tab.fUrl = url;
        tab.fAwaitsAnswer = true;
    }
    if (tab.fState) {
        webkit_web_view_session_state_unref(tab.fState);
        tab.fState = nullptr;
    }
    tab.fBrowserNavigation = url;
    if (tab.fView && extensionPage == tab.fExtensionPage)
        loadIn(tab, url, keepsPage && entered ? url : std::string());
    else if (tab.fView) {
        // An extension's page and a web page need pages made for them.
        destroyPage(tab, false);
        createPage(tab);
    } else if (asked || &tab == tab.window().selected())
        ensurePage(tab);
    changed(tab, AddressChanged);
}

std::string Browser::privacyTestURL(const Tab& tab)
{
    summit::privacytest::Settings settings;
    settings.privateWindow = tab.isPrivate();
    settings.gpc = fProfile.network.gpc;
    settings.partition = fProfile.network.partition;
    settings.preventCrossSiteTracking = summit::PreventCrossSiteTrackingInForce(fProfile, tab.isPrivate());
    settings.removeTrackingParameters = tab.isPrivate() || fProfile.removeTrackingParameters;
    settings.fingerprinting = summit::FingerprintingProtectionInForce(fProfile, tab.isPrivate())
        && !fProfile.fingerprintingOff.contains("127.0.0.1") && !fProfile.fingerprintingOff.contains("localhost");
    settings.webrtcPolicy = fProfile.network.proxy.Manual() || (tab.isPrivate() && fProfile.OwnPrivateProxy()) ? "disable_non_proxied_udp" : fProfile.webrtcIPPolicy;
    // Tor windows reach no server on this computer (tor refuses it).
    if (tab.isTor()) {
        fPrivacyTestError = "The privacy test cannot run in a Tor window: its test server is on this computer, which Tor "
                            "does not connect to. Run it in a normal or private window.";
        return {};
    }
    std::string error;
    std::string url = summit::privacytest::Service::Shared().Start(settings, &error);
    if (url.empty())
        fPrivacyTestError = "The privacy test's server could not start: " + error;
    return url;
}

std::string Browser::privacyTestErrorPage() const
{
    std::string text;
    for (char c : fPrivacyTestError.empty() ? std::string("Type summit:privacy-test in the address field to run the test.") : fPrivacyTestError)
        text += c == '<' ? std::string("&lt;") : c == '&' ? std::string("&amp;") : std::string(1, c);
    return "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Privacy test</title></head>"
           "<body style=\"font:15px sans-serif;margin:3em auto;max-width:40em\"><h1>Privacy test</h1><p>" + text + "</p></body></html>";
}

WebKitWebsitePolicies* Browser::websitePolicies(bool tor, const std::string& url, bool unrecorded)
{
    // The site's own user agent (#639): the main frame's requests and
    // navigator.userAgent, from this navigation on. Private and Tor tabs
    // keep the window's.
    const char* agent = nullptr;
    if (!tor && !unrecorded && (url.starts_with("https://") || url.starts_with("http://"))) {
        // Compatibility mode (#628) sends the default one.
        if (auto found = fProfile.siteShields.find(summit::CrossSiteCookieSite(url)); found != fProfile.siteShields.end())
            agent = summit::SiteUserAgent(found->second.UserAgentChoice());
    }
    // Autoplay (#730: the site's own answer first), and Global Privacy
    // Control (#325, #483: Sec-GPC and navigator.globalPrivacyControl,
    // Preferences › Privacy).
    if (!fProfile.DropExpiredSitePermissions(NowSeconds()).empty())
        saveSoon();
    const auto autoplay = summit::AutoplayFor(fProfile.sitePermissions, url, fProfile.autoplay,
        tor ? summit::SavedAnswers::None : unrecorded ? summit::SavedAnswers::Refusals : summit::SavedAnswers::All);
    return webkit_website_policies_new_with_policies("autoplay",
        autoplay == "allow" ? WEBKIT_AUTOPLAY_ALLOW : autoplay == "block" ? WEBKIT_AUTOPLAY_DENY : WEBKIT_AUTOPLAY_ALLOW_WITHOUT_SOUND,
        "global-privacy-control", fProfile.network.gpc || tor ? WEBKIT_GLOBAL_PRIVACY_CONTROL_POLICY_ENABLED : WEBKIT_GLOBAL_PRIVACY_CONTROL_POLICY_UNSET,
        "custom-user-agent", agent, nullptr);
}

WebKitWebView* Browser::makeView(bool isPrivate, bool tor, uint32_t container, WebKitNetworkSession* in, bool tabPage, bool placeholder)
{
    // The settings are one object for all pages, kept up to date for those that
    // are open: hundreds of placeholders need not set them again each (#1311).
    WebKitSettings* known = placeholder && !tor ? (isPrivate ? fPrivateSettings : fSettings) : nullptr;
    WebKitWebsitePolicies* policies = websitePolicies(tor);
    // A tab's page under remote automation is the driver's (its windows are
    // the only ones then); extensions' pages are not.
    auto* view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", fDisplay, "web-context", fContext,
        "network-session", in ? in : session(isPrivate, tor, container), "settings", tor ? torPageSettings() : known ? known : settings(false, isPrivate), "website-policies", policies,
        "is-controlled-by-automation", fAutomation && tabPage, nullptr));
    g_object_unref(policies);
    if (tor)
        enforceTorPageSettings();
    // SummitWebPagePreferences sets the pop-up policy on first use of a
    // settings object. Apply this afterwards so the WPT window and opener
    // tests can call window.open() without a gesture in either mode.
    if (!tor && fAutomation && tabPage && !g_strcmp0(g_getenv("SUMMIT_TEST_POPUPS"), "1"))
        webkit_settings_set_javascript_can_open_windows_automatically(webkit_web_view_get_settings(view), TRUE);
    // WPE's WebKitWebView is a plain GObject, not floating: the reference
    // g_object_new gave is the tab's. Sinking it added a second one that
    // nothing dropped, so a closed tab's page, web process and network
    // session (a private or Tor window's too) lived until quitting (#515).
    if (g_object_is_floating(view))
        g_object_ref_sink(view);
    return view;
}

WebKitWebView* Browser::makeHiddenView(uint32_t container, const std::string& url)
{
    if (fExtensions)
        fExtensions->preparePage(std::string());
    auto* view = makeView(false, false, container, nullptr, false);
    if (siteScriptsOff(url))
        webkit_web_view_set_settings(view, settings(true, false));
    return view;
}

void Browser::ensurePlaceholder(Tab& tab)
{
    // Tor windows' tabs are no extension's (#556): no placeholder names them.
    if (tab.mirror() || tab.fView || tab.fPlaceholder || tab.isTor())
        return;
    if (fExtensions)
        fExtensions->preparePage(std::string());
    tab.fPlaceholder = makeView(tab.fPrivate, false, tab.fContainer, nullptr, true, true);
}

void Browser::showInspector(Tab& tab)
{
    if (tab.view() && !tab.crashed())
        webkit_summit_web_view_show_inspector(tab.view());
}

// ---------------------------------------------------------------- pages

bool Browser::isPageSettings(WebKitSettings* settings) const
{
    return settings && (settings == fSettings || settings == fScriptsOffSettings || settings == fPrivateSettings || settings == fPrivateScriptsOffSettings);
}

bool Browser::autoscrolls() const { return summit::mouse::Autoscrolls(fProfile.mouse, true); }

bool Browser::canAutoscroll()
{
    static const bool can = setPageFeature(nullptr, kAutoscrollFeature, false);
    return can;
}

void Browser::configureSettings(WebKitSettings* settings, bool created, bool isPrivate, bool scriptsOff)
{
    if (created) {
        webkit_settings_set_enable_developer_extras(settings, TRUE);
        webkit_settings_set_enable_smooth_scrolling(settings, TRUE);
        webkit_settings_set_javascript_can_access_clipboard(settings, FALSE);
        webkit_settings_set_enable_webrtc(settings, TRUE);
        webkit_settings_set_enable_media_stream(settings, TRUE);
        // Tests: the engine's own camera and microphone (a test pattern and a tone).
        if (g_getenv("SUMMIT_TEST_MOCK_CAPTURE"))
            webkit_settings_set_enable_mock_capture_devices(settings, TRUE);
        webkit_settings_set_enable_encrypted_media(settings, FALSE);
        webkit_settings_set_enable_webgl(settings, TRUE);
        // As air/OS (main.cpp AutoplayValue): WebKit's gesture preference
        // stays off; the autoplay setting is the website policy.
        webkit_settings_set_media_playback_requires_user_gesture(settings, FALSE);
        // The shield's Block scripts (#319): the page's own scripts do
        // not run (its <noscript> content shows); Summit's script worlds
        // (saved passwords, click to load) and extensions' still do, as
        // with Safari's allowsContentJavaScript on air/OS.
        if (scriptsOff)
            webkit_settings_set_enable_javascript(settings, FALSE);
    }
    webkit_settings_set_enable_caret_browsing(settings, fProfile.caretBrowsing);
    // Shift+right-click opens Summit's menu even where the page cancels
    // its contextmenu event (#638): the engine's ShiftClickContextMenuSummit.
    setPageFeature(settings, "ShiftClickContextMenuSummit", fProfile.shiftContextMenu);
    setPageFeature(settings, kAutoscrollFeature, autoscrolls());
    // In pixels, as air/OS's preference says it.
    webkit_settings_set_minimum_font_size(settings, std::max(fProfile.minimumFontSize, 0));
    webkit_settings_set_zoom_text_only(settings, fProfile.zoomTextOnly);
    const auto& preset = summit::FindUserAgentPreset(fProfile.userAgent);
    webkit_settings_set_user_agent(settings, *preset.agent ? preset.agent : nullptr);
    // As air/OS's page settings (BrowserWindow::ApplyPageAids): Preload
    // pages and connect ahead (#416), never in private windows or with
    // the blocker set to strict; and the WebRTC IP policy (#339), an
    // extension's (chrome.privacy) when it set one.
    webkit_summit_settings_set_network_prediction(settings, fProfile.preloadPages && !isPrivate && fProfile.contentBlocking != "aggressive");
    webkit_summit_settings_set_webrtc_ip_policy(settings, summit::WebRTCIPPolicyInForce(fProfile, isPrivate));
    // Web Share (summit#145): the share menu answers it (watchShares).
    webkit_summit_settings_set_web_share(settings, TRUE);
}

WebKitSettings* Browser::settings(bool scriptsOff, bool isPrivate)
{
    for (WebKitSettings** slot : { &fSettings, &fScriptsOffSettings, &fPrivateSettings, &fPrivateScriptsOffSettings }) {
        const bool privateSlot = slot == &fPrivateSettings || slot == &fPrivateScriptsOffSettings;
        const bool created = !*slot;
        if (created)
            *slot = newPageSettings();
        configureSettings(*slot, created, privateSlot, slot == &fScriptsOffSettings || slot == &fPrivateScriptsOffSettings);
    }
    // Pages in Responsive Design Mode with another user agent: the same
    // choices, and that agent.
    for (const auto& window : fWindows)
        for (const auto& tab : window->tabs())
            if (tab->fResponsiveSettings) {
                configureSettings(tab->fResponsiveSettings.get(), false, tab->isPrivate(), tab->fResponsiveScriptsOff);
                if (const char* agent = ResponsiveUserAgent(tab->fResponsive))
                    webkit_settings_set_user_agent(tab->fResponsiveSettings.get(), agent);
                LeanSettings(tab->fResponsiveSettings.get(), tab->fLean);
            }
    if (isPrivate)
        return scriptsOff ? fPrivateScriptsOffSettings : fPrivateSettings;
    return scriptsOff ? fScriptsOffSettings : fSettings;
}

WebKitSettings* Browser::pageSettings(Tab& tab, bool scriptsOff)
{
    if (tab.isTor())
        return torPageSettings();
    WebKitSettings* base = settings(scriptsOff, tab.isPrivate());
    const char* agent = ResponsiveUserAgent(tab.fResponsive);
    // An MCP client's lean tab (#648) has settings of its own too.
    if (!agent && !tab.fLean) {
        tab.fResponsiveSettings.reset();
        return base;
    }
    if (!tab.fResponsiveSettings || tab.fResponsiveScriptsOff != scriptsOff) {
        tab.fResponsiveSettings.reset(newPageSettings(), g_object_unref);
        tab.fResponsiveScriptsOff = scriptsOff;
        configureSettings(tab.fResponsiveSettings.get(), true, tab.isPrivate(), scriptsOff);
    }
    if (agent)
        webkit_settings_set_user_agent(tab.fResponsiveSettings.get(), agent);
    LeanSettings(tab.fResponsiveSettings.get(), tab.fLean);
    return tab.fResponsiveSettings.get();
}

void Browser::setLean(Tab& tab, bool lean)
{
    if (tab.fLean == lean)
        return;
    tab.fLean = lean;
    if (WebKitWebView* view = tab.fView) {
        WebKitSettings* current = webkit_web_view_get_settings(view);
        if (isPageSettings(current) || (tab.fResponsiveSettings && current == tab.fResponsiveSettings.get())) {
            const bool scriptsOff = current && !webkit_settings_get_enable_javascript(current);
            WebKitSettings* wanted = pageSettings(tab, scriptsOff);
            if (wanted != current)
                webkit_web_view_set_settings(view, wanted);
        }
    }
}

void Browser::setResponsive(Tab& tab, ResponsiveState state)
{
    state = ResponsiveNormalized(std::move(state));
    if (state == tab.fResponsive)
        return;
    const char* before = ResponsiveUserAgent(tab.fResponsive);
    const std::string agentBefore = before ? before : "";
    tab.fResponsive = state;
    if (state.active) {
        tab.window().lastResponsive = state;
        tab.window().lastResponsive.active = false;
    }
    if (WebKitWebView* view = tab.fView) {
        WebKitSettings* current = webkit_web_view_get_settings(view);
        if (isPageSettings(current) || (tab.fResponsiveSettings && current == tab.fResponsiveSettings.get()) || ResponsiveUserAgent(state)) {
            const bool scriptsOff = current && !webkit_settings_get_enable_javascript(current);
            WebKitSettings* wanted = pageSettings(tab, scriptsOff);
            if (wanted != current)
                webkit_web_view_set_settings(view, wanted);
        }
        const char* after = ResponsiveUserAgent(state);
        // As in Safari: the page loads again with the agent it now has.
        if (agentBefore != (after ? after : "") && !tab.fUrl.empty() && tab.fUrl != "about:blank") {
            tab.fLoadStart = summit::LoadStart::Person;
            webkit_web_view_reload(view);
        }
    }
    if (auto* delegate = tab.window().delegate())
        delegate->responsiveChanged(tab);
}

void Browser::applySettings()
{
    if (fExtensions)
        fExtensions->updateWebRTCPolicy();
    settings();
    if (fTorPageSettings)
        setPageFeature(fTorPageSettings, kAutoscrollFeature, autoscrolls());
    vpnSettingsChanged();
    auto sessions = profileSessions();
    if (fPrivateSession)
        sessions.push_back(fPrivateSession);
    for (auto* visit : offTheRecordSessions())
        sessions.push_back(visit);
    for (auto* session : sessions)
        giveTrackingPrevention(session);
    webkit_web_context_set_spell_checking_enabled(fContext, fProfile.spellChecking);
    if (fTextFieldFocused)
        textFieldFocused();
    applyHardened();
    refreshNetworkSettings();
    if (fProtections)
        fProtections->apply();
    // Website colours and Page Tweaks (#643, #637).
    if (fLook)
        fLook->settingsChanged();
    if (fPageTools)
        fPageTools->settingsChanged();
    // Pages share fSettings (or fScriptsOffSettings), so they have the rest
    // already; the autoplay, GPC and HTTPS policies (a navigation's website
    // policies) and hardened mode apply from each page's next load.
}

void Browser::giveTrackingPrevention(WebKitNetworkSession* session)
{
    // "Prevent cross-site tracking" (as air/OS: WebKit's tracking prevention
    // and third-party cookie blocking).
    // Private windows and off-the-record visits always have it (#463, #758).
    // The Tor session has it from the start (session()) and never comes here.
    const bool prevent = summit::PreventCrossSiteTrackingInForce(fProfile, webkit_network_session_is_ephemeral(session));
    webkit_network_session_set_itp_enabled(session, prevent);
    webkit_cookie_manager_set_accept_policy(webkit_network_session_get_cookie_manager(session),
        prevent ? WEBKIT_COOKIE_POLICY_ACCEPT_NO_THIRD_PARTY : WEBKIT_COOKIE_POLICY_ACCEPT_ALWAYS);
}

void Browser::giveHardened(WebKitNetworkSession* session)
{
    // As air/OS gives its contexts "hardened": "*" for every site, then each
    // site's own choice (1 on, 0 off even when on everywhere). The engine
    // applies them to main-frame http(s) navigations. Never for the Tor
    // session, where hardened mode is always on (session()).
    webkit_summit_hardened_set_site_policy(session, "*", fProfile.hardenedEverywhere || fProfile.hardenUnfamiliar ? 1 : -1);
    for (const auto& [site, shields] : fProfile.siteShields) {
        if (shields.hardened || shields.hardenedOff) {
            webkit_summit_hardened_set_site_policy(session, site.c_str(), shields.hardened ? 1 : 0);
            fHardenedSites.insert(site);
        }
    }
}

void Browser::applyCrossSiteCookies()
{
    // The shield's "Cross-site cookies: Allow" (#483, air/OS's
    // "cross-site-cookies" policy): under "Prevent cross-site tracking", the
    // third parties these sites' pages embed keep their cookies. Shields down
    // allow them too (ShieldSitePolicies). The profile's sessions only (the
    // containers' too, #528): private windows do not take the normal
    // windows' turned-down protections (as air/OS, #463).
    if (!fSession)
        return;
    std::vector<std::string> sites;
    for (const auto& site : fProfile.ShieldSites()) {
        for (const auto& [policy, value] : summit::ShieldSitePolicies(fProfile.ShieldChoices(site))) {
            if (policy == "cross-site-cookies" && value > 0)
                sites.push_back(site);
        }
    }
    std::vector<const char*> list;
    for (const auto& site : sites)
        list.push_back(site.c_str());
    list.push_back(nullptr);
    for (auto* session : profileSessions())
        webkit_summit_network_session_set_cross_site_cookie_sites(session, list.data());
}

std::vector<std::string> Browser::systemNameServers()
{
    // With systemd-resolved, /etc/resolv.conf names its stub (127.0.0.53);
    // the servers it asks are in its own copy.
    for (const char* path : { "/run/systemd/resolve/resolv.conf", "/etc/resolv.conf" }) {
        std::ifstream file(path);
        if (!file)
            continue;
        std::stringstream text;
        text << file.rdbuf();
        auto servers = summit::network::NameServers(text.str());
        if (!servers.empty())
            return servers;
    }
    return { };
}

void Browser::refreshNetworkSettings()
{
    auto sessions = profileSessions();
    if (fPrivateSession)
        sessions.push_back(fPrivateSession);
    for (auto* visit : offTheRecordSessions())
        sessions.push_back(visit);
    for (auto* session : sessions)
        giveNetwork(session);
    giveOwnRequestWay();
}

// The session whose page a sign-in dialog is for.
static constexpr const char* kAskingSession = "summit-session";
static constexpr const char* kAskingTab = "summit-tab";

// The sign-in questions that another tab's answer settled. WebKit cancels a
// request that is let go without an answer, and libsoup then forgets the
// sign-in for the whole server, so that the next page would ask again. The
// session has them: they go when it ends, or when its sign-ins are cleared.
static constexpr const char* kServedSignIns = "summit-served-sign-ins";
using ServedSignIns = std::vector<std::shared_ptr<WebKitAuthenticationRequest>>;

static void KeepServedSignIn(const std::shared_ptr<WebKitAuthenticationRequest>& request)
{
    auto* session = static_cast<GObject*>(g_object_get_data(G_OBJECT(request.get()), kAskingSession));
    if (!session)
        return;
    auto* served = static_cast<ServedSignIns*>(g_object_get_data(session, kServedSignIns));
    if (!served) {
        served = new ServedSignIns;
        g_object_set_data_full(session, kServedSignIns, served, [](gpointer data) { delete static_cast<ServedSignIns*>(data); });
    }
    served->push_back(request);
    // It would keep the session alive.
    g_object_set_data(G_OBJECT(request.get()), kAskingSession, nullptr);
}

// Empty: every site's.
static void DropServedSignIns(WebKitNetworkSession* session, const std::string& site = { })
{
    if (auto* served = static_cast<ServedSignIns*>(g_object_get_data(G_OBJECT(session), kServedSignIns)))
        std::erase_if(*served, [&](const auto& request) {
            return site.empty() || summit::RegistrableDomain(webkit_authentication_request_get_host(request.get())) == site;
        });
}

// Summit's own requests go the way of the profile's pages.
void Browser::giveOwnRequestWay()
{
    if (fQuitting)
        return;
    RequestRoute route { proxyChoice(fSession), summit::network::ResolveSecureDNS(fProfile.network.dns, systemNameServers()),
        fSavedProxySignIns };
    // What was typed since goes before what the keyring has.
    for (const auto& [proxy, signIn] : ProxySignInsOf(fSession))
        route.keep(proxy, signIn);
    std::string paused = fNetworkPaused;
    if (stoppedByScript(fSession)) {
        fOwnStoppedByScript = true;
        paused = DesktopScript::shared().page().paragraphs.front();
        // At the start they wait until it is known whether the script loads.
        if (fOwnWayGiven || !DesktopScript::shared().waiting(false))
            summit::network::SetOwnRequestWay([](CURL*, const std::string&, bool&) {
                g_idle_add_once([](gpointer) { DesktopScript::shared().wanted(); }, nullptr);
                return false;
            });
    } else {
        fOwnWayGiven = true;
        summit::network::SetOwnRequestWay(route.way());
    }
    {
        std::lock_guard lock(gSyncRoute.lock);
        gSyncRoute.route = route;
        gSyncRoute.paused = paused;
    }
    // The keyring's, once for each proxy and in the background: finding the
    // proxy can take as long as the desktop's setting takes to answer.
    std::thread([route, asked = fAskedProxySignIns, saved = SecretsAvailable()] {
        for (const char* url : { "https://www.example.com/", "http://www.example.com/" }) {
            std::string host, user, password;
            unsigned port = 0;
            const auto proxy = saved ? route.proxy(url) : std::nullopt;
            if (!proxy || !ProxyPlace(*proxy, host, port) || !asked->first(ProxySignInKey(host, port)) || !FindSignIn(host, port, user, password))
                continue;
            struct Found {
                std::string key;
                ProxySignIn signIn;
            };
            g_idle_add_once([](gpointer data) {
                std::unique_ptr<Found> found(static_cast<Found*>(data));
                shared().fSavedProxySignIns[found->key] = std::move(found->signIn);
                shared().giveOwnRequestWay();
            }, new Found { ProxySignInKey(host, port), { user, password } });
        }
    }).detach();
}

summit::httpsignin::Request Browser::signInRequest(WebKitAuthenticationRequest* request)
{
    summit::httpsignin::Request asked;
    const char* host = webkit_authentication_request_get_host(request);
    const char* realm = webkit_authentication_request_get_realm(request);
    asked.host = host ? host : "";
    asked.port = static_cast<int>(webkit_authentication_request_get_port(request));
    asked.realm = realm ? realm : "";
    asked.proxy = webkit_authentication_request_is_for_proxy(request);
    g_autoptr(WebKitSecurityOrigin) origin = webkit_authentication_request_get_security_origin(request);
    asked.secure = origin && !g_strcmp0(webkit_security_origin_get_protocol(origin), "https");
    if (asked.proxy) {
        // The engine tells the page's scheme, not the proxy's.
        auto* session = static_cast<WebKitNetworkSession*>(g_object_get_data(G_OBJECT(request), kAskingSession));
        const auto choice = shared().proxyChoice(session);
        const auto address = "https://" + asked.host;
        asked.secure = choice.fallback.starts_with(address)
            || std::ranges::any_of(choice.schemes, [&](const auto& scheme) { return scheme.second.starts_with(address); });
    }
    const auto scheme = webkit_authentication_request_get_scheme(request);
    asked.basic = scheme == WEBKIT_AUTHENTICATION_SCHEME_DEFAULT || scheme == WEBKIT_AUTHENTICATION_SCHEME_HTTP_BASIC;
    asked.failed = webkit_authentication_request_is_retry(request);
    return asked;
}

void Browser::signIn(WebKitAuthenticationRequest* request, const std::string& user, const std::string& password)
{
    signInClosed(request);
    auto* session = static_cast<WebKitNetworkSession*>(g_object_get_data(G_OBJECT(request), kAskingSession));
    if (session && webkit_authentication_request_is_for_proxy(request)) {
        // Summit's own requests get it once the page has come with it: a wrong
        // one goes out with one request only (#882).
        g_signal_connect_data(request, "authenticated", G_CALLBACK(+[](WebKitAuthenticationRequest* request, WebKitCredential*, ProxySignIn* typed) {
            auto* session = static_cast<WebKitNetworkSession*>(g_object_get_data(G_OBJECT(request), kAskingSession));
            KeepProxySignIn(session, webkit_authentication_request_get_host(request), webkit_authentication_request_get_port(request), *typed);
            summit::network::ForgetProxyTries();
            auto& browser = Browser::shared();
            if (session == browser.fSession)
                browser.giveOwnRequestWay();
        }), new ProxySignIn { user, password }, [](gpointer data, GClosure*) { delete static_cast<ProxySignIn*>(data); }, G_CONNECT_DEFAULT);
    }
    std::shared_ptr<WebKitCredential> credential(webkit_credential_new(user.c_str(), password.c_str(), WEBKIT_CREDENTIAL_PERSISTENCE_FOR_SESSION), webkit_credential_free);
    const auto* id = static_cast<const uint64_t*>(g_object_get_data(G_OBJECT(request), kAskingTab));
    if (auto* tab = id ? findTab(*id) : nullptr; tab && tab->fView && webkit_authentication_request_is_for_proxy(request)) {
        const char* uri = webkit_web_view_get_uri(tab->fView);
        tab->fProxyAnswer = Tab::ProxyAnswer { { WEBKIT_AUTHENTICATION_REQUEST(g_object_ref(request)), g_object_unref }, credential, summit::linkprivacy::HostOf(uri ? uri : "") };
    }
    webkit_authentication_request_authenticate(request, credential.get());
    dropSignIns([request](const SignInQuestion& question) { return question.request.get() == request; });
}

void Browser::signInClosed(WebKitAuthenticationRequest* request)
{
    for (auto& question : fSignIns) {
        if (question->request.get() != request)
            continue;
        // A page in front that showed it has a connection soon, and asks itself.
        if (question->shownIn)
            for (const auto& tab : question->shownIn->fTabs)
                if (tab.get() != question->tab && question->shownIn->onScreen(*tab))
                    tab->fLoadStartedAt = g_get_monotonic_time();
        question->shownIn = nullptr;
    }
}

void Browser::dropSignIns(const std::function<bool(const SignInQuestion&)>& gone)
{
    std::vector<std::unique_ptr<SignInQuestion>> dropped;
    for (auto it = fSignIns.begin(); it != fSignIns.end();) {
        if (gone(**it)) {
            dropped.push_back(std::move(*it));
            it = fSignIns.erase(it);
        } else
            ++it;
    }
    if (dropped.empty())
        return;
    for (auto& question : dropped)
        if (question->shownIn && question->shownIn->fDelegate)
            question->shownIn->fDelegate->signInHidden(question->request.get());
    updatePrompts();
}

// The engine says "authenticated" at the end of the load that asked. When
// https failed and http follows, that load ends without an answer from the
// site, and nobody would hear that the proxy took the password (#1002).
void Browser::proveProxyAnswer(Tab& tab)
{
    if (!tab.fProxyAnswer)
        return;
    auto* resource = webkit_web_view_get_main_resource(tab.fView);
    auto* response = resource ? webkit_web_resource_get_response(resource) : nullptr;
    const auto status = response ? webkit_uri_response_get_status_code(response) : 0;
    if (status < 200)
        return; // a page of Summit's own, or a load without an answer
    const auto answer = *std::exchange(tab.fProxyAnswer, std::nullopt);
    const std::string url = webkit_uri_response_get_uri(response);
    if (!answer.restarted || !url.starts_with("http://") || summit::linkprivacy::HostOf(url) != answer.host || status == 407 || status >= 500)
        return;
    // Pages over http can have another proxy, or none.
    const auto choice = proxyChoice(session(tab));
    if (choice.mode == ProxyChoice::Mode::None)
        return;
    if (choice.mode == ProxyChoice::Mode::Custom) {
        const auto http = std::ranges::find(choice.schemes, "http", &std::pair<std::string, std::string>::first);
        std::string host;
        unsigned port = 0;
        if (!ProxyPlace(http != choice.schemes.end() ? http->second : choice.fallback, host, port)
            || ProxySignInKey(host, port) != ProxySignInKey(webkit_authentication_request_get_host(answer.request.get()), webkit_authentication_request_get_port(answer.request.get())))
            return;
    }
    g_signal_emit_by_name(answer.request.get(), "authenticated", answer.credential.get());
}

void Browser::cancelSignIn(WebKitAuthenticationRequest* request)
{
    signInClosed(request);
    if (!webkit_authentication_request_is_for_proxy(request)) {
        // The site's own page about it shows, as in other browsers.
        webkit_authentication_request_authenticate(request, nullptr);
        dropSignIns([request](const SignInQuestion& question) { return question.request.get() == request; });
        return;
    }
    webkit_authentication_request_cancel(request);
    const auto* id = static_cast<const uint64_t*>(g_object_get_data(G_OBJECT(request), kAskingTab));
    auto* tab = id ? findTab(*id) : nullptr;
    if (!tab || !tab->fView || tab->fCommitted || !tab->fLoading || !webkit_authentication_request_is_for_proxy(request))
        return;
    const char* uri = webkit_web_view_get_uri(tab->fView);
    if (!uri || !*uri)
        return;
    const auto asked = signInRequest(request);
    const std::string url = uri;
    webkit_web_view_stop_loading(tab->fView);
    showWarningPage(*tab, url, summit::httpsignin::CancelledTitle(), { summit::httpsignin::CancelledText(asked) }, "load-again", "Try Again");
}

void Browser::giveNetwork(WebKitNetworkSession* session)
{
    GiveProxy(session, proxyChoice(session));
    applyNetworkSettings(session);
}

// An extension's proxy.settings (Chrome's ProxyConfig or Firefox's, as far as
// core/NetworkSettings follows them: fixed servers, no PAC scripts), else
// Preferences' proxy (#484: the system's unless the user chose one).
ProxyChoice Browser::proxyChoice(WebKitNetworkSession* session) const
{
    // The network lock (#419): the VPN went down, so nothing loads until it
    // is back or the user goes on without it. A proxy nobody listens on
    // stops every connection at once (the load-failed page says why).
    if (!fNetworkPaused.empty())
        return ProxyChoice::Paused();
    // Off-the-record visits (#345) have no extensions.
    const bool isPrivate = session && session == fPrivateSession;
    // The private windows' own (#952): nothing else counts for them, no
    // extension's either.
    if (isPrivate && fProfile.OwnPrivateProxy())
        return ProxyChoice::OnlyThrough(fProfile.privateProxy);
    if (fExtensions && fExtensions->controlsProxy(isPrivate) && (isPrivate || !session || !webkit_network_session_is_ephemeral(session))) {
        const auto proxy = summit::network::ProxyFromExtension(nlohmann::json::parse(fExtensions->proxyValue(isPrivate), nullptr, false));
        if (proxy && proxy->mode != "pac")
            return ProxyChoice::Of(*proxy, isPrivate);
    }
    return ProxyChoice::Of(fProfile.network.proxy, isPrivate);
}

bool Browser::stoppedByScript(WebKitNetworkSession* session) const
{
    if (!fNetworkPaused.empty() || (session && session == fTorSession))
        return false;
    // proxyChoice() has asked for the desktop's setting only when it counts.
    const bool isPrivate = session && session == fPrivateSession;
    if (isPrivate && fProfile.OwnPrivateProxy())
        return false;
    return DesktopScript::shared().stops(isPrivate) && proxyChoice(session) == ProxyChoice::Paused();
}

void Browser::showScriptPage(Tab& tab, const std::string& url, bool noAnswer)
{
    const auto page = DesktopScript::shared().page(noAnswer);
    tab.fScriptNoAnswer = noAnswer;
    // The same page again would only be one more step back.
    if (std::string text = page.title + page.paragraphs.front(); tab.fSafetyToken.empty() || tab.fSafetyURL != url || tab.fScriptPage != text)
        tab.fScriptPage = std::move(text);
    else {
        tab.fWaitsForScript = url;
        return;
    }
    showWarningPage(tab, url, page.title, page.paragraphs, "script-without", page.without, "script-again", page.tryAgain);
    tab.fWaitsForScript = url;
    if (noAnswer)
        return;
    DesktopScript::shared().wanted();
    // Tried again while a window shows such a page.
    if (!fScriptSource)
        fScriptSource = g_timeout_add_seconds(summit::network::ProxyScriptChoice::kFetchInterval + 1, +[](gpointer data) -> gboolean {
            auto* browser = static_cast<Browser*>(data);
            for (const auto& window : browser->fWindows) {
                if (auto* shown = window->selected(); shown && browser->waitsForScript(*shown)) {
                    DesktopScript::shared().wanted();
                    return G_SOURCE_CONTINUE;
                }
            }
            browser->fScriptSource = 0;
            return G_SOURCE_REMOVE;
        }, this);
}

bool Browser::waitsForScript(const Tab& tab) const
{
    if (tab.fWaitsForScript.empty() || !tab.fView)
        return false;
    const char* uri = webkit_web_view_get_uri(tab.fView);
    return uri && tab.fWaitsForScript == uri;
}

// The desktop's proxy script is there, or it is not, or the person goes on
// without it.
void Browser::proxyScriptAnswered()
{
    const bool stopped = std::exchange(fOwnStoppedByScript, stoppedByScript(fSession));
    refreshNetworkSettings();
    for (auto& window : fWindows) {
        for (auto& tab : window->tabs()) {
            if (!waitsForScript(*tab))
                continue;
            const std::string url = std::exchange(tab->fWaitsForScript, std::string());
            if (stoppedByScript(session(*tab))) {
                showScriptPage(*tab, url);
                continue;
            }
            tab->fSafetyToken.clear();
            tab->fSafetyURL.clear();
            tab->fBrowserNavigation = url;
            loadIn(*tab, url);
        }
    }
    if (stopped && !fOwnStoppedByScript)
        retryOwnRequests();
}

// What failed while nothing could go out is not left for half an hour.
void Browser::retryOwnRequests()
{
    if (const auto status = summit::ContentBlockerService::Shared().CurrentStatus(); !status.error.empty())
        summit::ContentBlockerService::Shared().UpdateNow();
    if (fSafeBrowsing && !fSafeBrowsing->status().error.empty())
        fSafeBrowsing->updateNow();
    if (fProtections)
        fProtections->ownConnectionsReleased();
    if (fSync)
        if (const auto status = fSync->GetStatus(); std::exchange(fSyncStopped, false) || (status.failed && !status.paused)) {
            fSync->SyncNow();
            wakeSync();
        }
}

RequestRoute Browser::requestRoute(WebKitNetworkSession* session)
{
    if (!session || session == fTorSession)
        return {};
    return { proxyChoice(session), summit::network::ResolveSecureDNS(fProfile.network.dns, systemNameServers()),
        ProxySignInsOf(session) };
}

void Browser::applyNetworkSettings(WebKitNetworkSession* session)
{
    // Secure DNS (#484): Preferences › Network, as air/OS's (core
    // NetworkSettings); the profile's own session's choice is the engine's
    // for the network process. Automatic mode follows the system's name
    // server, so it is applied again when the network changes.
    // Off-the-record visits' sessions (#345) are private ones too.
    const bool isPrivate = session == fPrivateSession || (session != fTorSession && webkit_network_session_is_ephemeral(session));
    auto network = fProfile.network;
    const bool ownProxy = session == fPrivateSession && session && fProfile.OwnPrivateProxy();
    if (ownProxy) {
        network.proxy = fProfile.privateProxy;
        // As ProxyChoice::OnlyThrough() has it.
        if (network.proxy.https.empty() && network.proxy.socks.empty())
            network.proxy.https = network.proxy.http;
        if (network.proxy.http.empty() && network.proxy.socks.empty())
            network.proxy.http = network.proxy.https;
    }
    auto json = summit::network::EngineSettingsJSON(network, systemNameServers(), isPrivate, false);
    // Certificate policy applies to all sessions, including private ones.
    if (auto settings = nlohmann::json::parse(json, nullptr, false); settings.is_object()) {
        // The network process has one DNS setting for all of them: that of
        // the profile's session, or of the private windows' while no ordinary
        // window has been opened. Never a container's.
        if (session == fSession || (!fSession && session == fPrivateSession))
            settings["processDefault"] = true;
        prepareCertificateFiles();
        settings["ct"] = nlohmann::json::parse(certificatePolicy(fTLSRoots), nullptr, false);
        json = settings.dump();
    }
    // Blend in's language (#472, as air/OS's "blendIn"): with fingerprinting
    // protection in force, every page of the session sees en-US only, on
    // sites excepted from protection too (the language is the session's web
    // processes'). A Tor session has Tor Browser's anyway.
    if (fProfile.fingerprintingBlendIn && session != fTorSession
        && summit::FingerprintingProtectionInForce(fProfile, webkit_network_session_is_ephemeral(session))) {
        auto settings = nlohmann::json::parse(json, nullptr, false);
        if (settings.is_object()) {
            settings["blendIn"] = true;
            // An extension's proxy supersedes Preferences. Off-the-record
            // visits use the profile's proxy and have no extensions.
            const bool extension = !ownProxy && fExtensions && (!isPrivate || session == fPrivateSession) && fExtensions->controlsProxy(isPrivate);
            const auto& proxy = network.proxy;
            if (!extension) {
                auto zone = proxy.Manual() || ownProxy ? summit::network::ProxyTimeZone(proxy.exitLocation) : fVpnTimeZone;
                if (!zone.empty())
                    settings["timeZone"] = zone;
            }
            json = settings.dump();
        }
    }
    webkit_summit_network_session_set_network_settings(session, json.c_str());
    if (!fWatchingNetwork) {
        fWatchingNetwork = true;
        g_signal_connect(g_network_monitor_get_default(), "network-changed", G_CALLBACK(+[](GNetworkMonitor*, gboolean, Browser* browser) {
            DesktopScript::shared().networkChanged();
            browser->refreshNetworkSettings();
        }), this);
        DesktopScript::shared().watch([this] { refreshNetworkSettings(); });
        // KDE's proxy, whose file Summit reads itself.
        if (const auto files = KdeProxyFiles(); !files.empty()) {
            g_autoptr(GFile) file = g_file_new_for_path(files.back().c_str());
            if (auto* monitor = g_file_monitor_file(file, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr)) // for as long as Summit runs
                g_signal_connect(monitor, "changed", G_CALLBACK(+[](GFileMonitor*, GFile*, GFile*, GFileMonitorEvent event, Browser* browser) {
                    if (event != G_FILE_MONITOR_EVENT_CHANGED && event != G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED)
                        browser->refreshNetworkSettings();
                }), this);
        }
    }
}

// Materialise the embedded certificate policy once for the network process.
static std::string certificateFile(const std::filesystem::path& path, const char* resource, const char* testSwitch, const std::string& more = { })
{
    if (const char* test = g_getenv(testSwitch); test && *test)
        return test;
    std::string data(BuiltInResource(resource));
    if (data.empty())
        return { };
    std::string existing;
    if (std::ifstream in(path, std::ios::binary); in)
        existing.assign(std::istreambuf_iterator<char>(in), { });
    data += more;
    if (existing != data) {
        const auto temporary = path.string() + ".new";
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out.write(data.data(), data.size()))
            return { };
        out.close();
        std::error_code error;
        std::filesystem::rename(temporary, path, error);
        if (error)
            return { };
    }
    return path.string();
}

void Browser::prepareCertificateFiles()
{
    if (fCertificateFilesChecked)
        return;
    fCertificateFilesChecked = true;
    fCTLogList = certificateFile(fDataDir / "ct-logs.cnf", "ct/logs.cnf", "SUMMIT_CT_LOG_LIST");
    // The person's switch (#1058) counts from the next start on, as on
    // Android: the network process reads the list once.
    std::string local;
    if (fProfile.trustLocalAuthorities) {
        for (const auto& authority : LocalAuthorities(BuiltInResource("ct/roots.pem"))) {
            GTlsCertificate* certificate = g_tls_certificate_new_from_pem(authority.pem.data(), authority.pem.size(), nullptr);
            if (!certificate)
                continue;
            fLocalAuthorities.emplace_back(authority.name, std::shared_ptr<GTlsCertificate>(certificate, g_object_unref));
            local += "\n" + authority.pem;
        }
    }
    fTorTLSRoots = certificateFile(fDataDir / "tls-roots.pem", "ct/roots.pem", "WEBKIT_TLS_CAFILE_PEM");
    const auto withLocal = fDataDir / "tls-roots-local.pem";
    fTLSRoots = local.empty() ? fTorTLSRoots : certificateFile(withLocal, "ct/roots.pem", "WEBKIT_TLS_CAFILE_PEM", local);
    std::error_code error;
    if (local.empty())
        std::filesystem::remove(withLocal, error);
}

std::string Browser::certificatePolicy(const std::string& roots) const
{
    const nlohmann::json policy { { "logs", fCTLogList }, { "roots", roots },
        { "revocations", (fDataDir / "safe-browsing" / summit::revocations::kFile).string() } };
    return policy.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

size_t Browser::localAuthorityCount() const
{
    return LocalAuthorities(BuiltInResource("ct/roots.pem")).size();
}

void Browser::applyHardened()
{
    updateFamiliarHosts();
    // Not the Tor session: hardened mode stays on there.
    auto sessions = profileSessions();
    if (fPrivateSession)
        sessions.push_back(fPrivateSession);
    for (auto* visit : offTheRecordSessions())
        sessions.push_back(visit);
    for (auto* session : sessions) {
        for (const auto& site : fHardenedSites) {
            auto found = fProfile.siteShields.find(site);
            const bool kept = found != fProfile.siteShields.end()
                && (found->second.hardened || found->second.hardenedOff);
            if (!kept)
                webkit_summit_hardened_set_site_policy(session, site.c_str(), -1);
        }
    }
    fHardenedSites.clear();
    for (auto* session : sessions)
        giveHardened(session);
}

void Browser::updateFamiliarHosts()
{
    auto next = fProfile.FamiliarHosts();
    if (next == fFamiliarHosts) return;
    for (auto* session : profileSessions()) {
        for (const auto& host : fFamiliarHosts)
            if (!next.contains(host)) webkit_summit_hardened_set_site_policy(session, ("/" + host).c_str(), -1);
        for (const auto& host : next)
            if (!fFamiliarHosts.contains(host)) webkit_summit_hardened_set_site_policy(session, ("/" + host).c_str(), 0);
    }
    fFamiliarHosts = std::move(next);
}

summit::Profile::Hardening Browser::hardeningFor(const Tab& tab) const
{
    if (tab.isTor())
        return { true, true, false };
    static const std::set<std::string> empty;
    return fProfile.HardeningFor(tab.url(), tab.unrecorded() ? &empty : &fFamiliarHosts);
}

void Browser::setSiteHardened(Tab& tab, bool on)
{
    if (tab.unrecorded() || (tab.fUrl.rfind("http://", 0) && tab.fUrl.rfind("https://", 0)))
        return;
    std::string site = summit::CrossSiteCookieSite(tab.fUrl);
    if (site.empty())
        return;
    // As the shield panel on air/OS: "hardened" 1 on, 0 off even when on
    // everywhere, -1 the default.
    auto choices = fProfile.ShieldChoices(site);
    summit::ApplyShieldChange(choices, "hardened", on == hardeningFor(tab).defaultOn ? -1 : int(on));
    if (!fProfile.SetShieldChoices(site, choices))
        return;
    applyHardened();
    saveSoon();
    reload(tab);
}

void Browser::ensurePage(Tab& tab)
{
    // A window that gets its tabs back shows none of them yet.
    if (tab.mirror() || tab.fView || tab.window().fRestoring)
        return;
    // Back within half an hour of its unloading: Memory Saver spares it for a while.
    if (const int64_t now = NowMs(); tab.fUnloadedAt && now - std::exchange(tab.fUnloadedAt, 0) < 30 * 60000)
        tab.fReopened = now;
    createPage(tab);
}

void Browser::createPage(Tab& tab, WebKitWebView* related)
{
    if (tab.mirror()) return;
    tab.fImported = 0;
    // Answered for the pin in another window, or its container is there again.
    if (const auto pin = fProfile.pins.find(tab.fPinID); tab.containerMissing() && pin != fProfile.pins.end() && tab.window().pinsOn())
        tab.fContainer = summit::ContainerOfPinTab(tab.fContainer, true, pin->second, containerOfPin(pin->first));
    WebKitWebView* view;
    if (related) {
        WebKitWebsitePolicies* policies = websitePolicies(tab.isTor());
        if (fExtensions)
            fExtensions->preparePage(std::string());
        view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "related-view", related, "settings", tab.isTor() ? torPageSettings() : settings(false, tab.isPrivate()),
            "website-policies", policies, nullptr));
        if (tab.isTor())
            enforceTorPageSettings();
        g_object_unref(policies);
        if (g_object_is_floating(view)) // Not in WPE (makeView).
            g_object_ref_sink(view);
        tab.fExtensionPage = false;
    } else {
        // An extension's own page (its options in a tab) gets that
        // extension's configuration in the window's own session. A web page
        // takes over the tab's placeholder, so extensions keep seeing one page.
        const auto openerCommand = std::exchange(tab.fOpenerCommand, 0);
        if (tab.fPrivate && !tab.isTor())
            session(true);
        // A Tor window shows no extension's page (#556): the next page is
        // nobody's.
        if (tab.isTor() && fExtensions)
            fExtensions->preparePage(std::string());
        tab.fExtensionPage = !tab.isTor() && fExtensions && fExtensions->preparePage(tab.fUrl, false, openerCommand, tab.fPrivate);
        if (tab.fPlaceholder && !tab.fExtensionPage && !tab.fOtr)
            view = std::exchange(tab.fPlaceholder, nullptr);
        else {
            if (tab.fPlaceholder) {
                webkit_web_view_try_close(tab.fPlaceholder);
                g_clear_object(&tab.fPlaceholder);
            }
            view = makeView(tab.fPrivate, tab.isTor(), tab.fContainer, tab.fOtr ? tab.fOtr->session : nullptr, true);
        }
    }
    tab.fView = view;
    tab.fFreezer.Reset();
    tab.fPageCreated = NowMs();
    scheduleBudgetCheck();
    tab.fCrashed = false;
    configurePage(tab);
    if (fExtensions && !tab.isTor())
        fExtensions->announcePageSoon();
    if (auto* delegate = tab.window().delegate()) {
        delegate->pageCreated(tab);
        if (tab.window().indexOf(tab))
            delegate->tabChanged(tab, UnloadedChanged);
    }

    // The zoom remembered for the site.
    if (!tab.fPrivate) {
        auto zoom = fProfile.siteZoom.find(summit::ZoomKey(tab.fUrl));
        tab.fZoom = zoom != fProfile.siteZoom.end() ? zoom->second : 1;
    }
    applyZoom(tab);
    if (related)
        return;
    if (tab.containerMissing()) {
        askAboutContainer(tab);
        tabsChanged();
        return;
    }
    if (tab.fState) {
        webkit_web_view_restore_session_state(view, tab.fState);
        webkit_web_view_session_state_unref(tab.fState);
        tab.fState = nullptr;
        // Not by the person: a form is not sent again (#912).
        tab.fLoadStart = summit::LoadStart::Summit;
        if (auto* item = webkit_back_forward_list_get_current_item(webkit_web_view_get_back_forward_list(view)))
            StepIn(tab.fAddress, [&] { webkit_web_view_go_to_back_forward_list_item(view, item); });
        else if (!tab.fUrl.empty()) {
            tab.fBrowserNavigation = tab.fUrl;
            loadIn(tab, tab.fUrl);
        }
    } else if (tab.isTor() && !tab.fUrl.empty() && tab.fUrl != kTorPageURL && !torState().ready()
        && (!g_ascii_strncasecmp(tab.fUrl.c_str(), "http://", 7) || !g_ascii_strncasecmp(tab.fUrl.c_str(), "https://", 8))) {
        // A Tor tab's address waits on the Tor page for tor (#556).
        tab.fTorPending = tab.fUrl;
        tab.fUrl = kTorPageURL;
        showTorPage(tab);
    } else if (!tab.fUrl.empty() && tab.fUrl != "about:blank") {
        tab.fBrowserNavigation = tab.fUrl;
        loadIn(tab, tab.fUrl);
    }
    tabsChanged();
}

void Browser::destroyPage(Tab& tab, bool keepState)
{
    pageAskGone(tab);
    if (fPictureInPicture)
        fPictureInPicture->pageDestroyed(tab);
    if (fPageTools)
        fPageTools->pageGone(tab);
    if (!keepState && tab.fPlaceholder) {
        webkit_web_view_try_close(tab.fPlaceholder);
        g_clear_object(&tab.fPlaceholder);
    }
    if (!keepState && tab.fState) {
        webkit_web_view_session_state_unref(tab.fState);
        tab.fState = nullptr;
    }
    WebKitWebView* view = tab.fView;
    if (!view)
        return;
    dropFormQuestion(tab);
    if (keepState && !tab.containerMissing()) // (Its own is still there.)
        tab.fState = tab.fUnsentForm ? webkit_web_view_session_state_ref(tab.fUnsentForm.get()) : webkit_web_view_get_session_state(view);
    tab.fUnsentForm = nullptr;
    tab.fFormRefused = tab.fUnsentFormComes = false;
    // Its sound and capture end with it; the view says so no more.
    const bool captured = tab.capturing();
    const bool active = std::exchange(tab.fPlayingAudio, false) || captured;
    refusePrompts(tab);
    if (fPasswords)
        fPasswords->pageChanged(tab);
    if (fPasskeys)
        fPasskeys->pageDestroying(tab);
    if (fAutoFill)
        fAutoFill->pageChanged(tab);
    if (auto* delegate = tab.window().delegate())
        delegate->pageDestroying(tab);
    for (gulong id : tab.fSignals)
        g_signal_handler_disconnect(view, id);
    tab.fSignals.clear();
    tab.fAddress = { };
    watchWheel(tab, false);
    tab.fView = nullptr;
    tab.fLoading = false;
    webkit_web_view_try_close(view);
    g_object_unref(view);
    scheduleFreeMemoryRelease();
    // Drawn faded now (#632), unless it is going.
    Window& window = tab.window();
    if (window.fDelegate && &tab != window.fRemoving && window.indexOf(tab)) {
        window.fDelegate->tabChanged(tab, UnloadedChanged);
        if (active)
            changed(tab, AudioChanged | CaptureChanged);
    }
}

std::string Tab::sessionState() const
{
    if (unrecorded())
        return {};
    WebKitWebViewSessionState* state = fView && fUnsentForm ? webkit_web_view_session_state_ref(fUnsentForm.get())
        : fView && !containerMissing() ? webkit_web_view_get_session_state(fView)
        : fState ? webkit_web_view_session_state_ref(fState) : nullptr;
    if (!state)
        return {};
    GBytes* bytes = webkit_web_view_session_state_serialize(state);
    webkit_web_view_session_state_unref(state);
    gsize size = 0;
    const auto* data = static_cast<const char*>(g_bytes_get_data(bytes, &size));
    std::string blob = data && size <= summit::kMaxTabSessionState ? std::string(data, size) : std::string();
    g_bytes_unref(bytes);
    return blob;
}

bool Tab::canDiscard() const
{
    // Never a page that plays sound or uses the camera, microphone or screen.
    return fView && !(fPlayingAudio && !fMuted) && !capturing();
}

void Browser::discard(Tab& tab, bool anyway)
{
    if (anyway ? !tab.fView : !tab.canDiscard())
        return;
    destroyPage(tab, true);
    tab.fUnloadedAt = NowMs();
    // No address (#429): the journal keeps it.
    g_message("Summit: discarded tab %" G_GUINT64_FORMAT, tab.fId);
    tabsChanged();
}

void Browser::setPinned(Tab& tab, bool pinned)
{
    if (tab.fPinned == pinned)
        return;
    if (tab.window().pinsOn())
        tab.window().pinTab(tab, pinned);
    else
        markPinned(tab, pinned, WebActionURL(tab.url()));
}

void Browser::markPinned(Tab& tab, bool pinned, const std::string& target)
{
    if (tab.fPinned == pinned)
        return;
    Window& window = tab.window();
    StripChange change(window, pinned ? "Pin Tab" : "Unpin Tab");
    // To the end of the pinned tabs, or to the start of the others.
    size_t others = std::count_if(window.fTabs.begin(), window.fTabs.end(), [](auto& other) { return other->fPinned; });
    tab.fPinned = pinned;
    tab.fPinTarget = pinned && !tab.fOtr ? target : "";
    tab.fPinTitle.clear();
    tab.fPinID.clear();
    // Pinned tabs are the spaces' together; unpinned, in the window's (#685).
    if (!pinned)
        tab.fSpace = window.activeSpace().id;
    window.move(tab, pinned ? others : others - 1);
    // Out of its folder of pins (#736).
    const bool wasFolded = !pinned && std::exchange(tab.fPinFolder, 0);
    // A pinned tab is in no group, whether or not it had to move.
    if (wasFolded || (pinned && tab.fGroup))
        window.normalizeGroups();
    if (window.fDelegate)
        window.fDelegate->tabPinnedChanged(tab);
    // (A saved window's strip is made once, by restoreSpaces.)
    if (window.spacesOn() && spaces().size() > 1 && !window.fRestoring)
        window.stripChanged();
    if (fExtensions)
        fExtensions->tabPinnedChanged(tab);
    // Pinned, it stays awake.
    updateFreezing();
    tabsChanged();
    saveSoon();
}

void Browser::restoreTab(Tab& tab, const summit::WindowSession& saved, size_t index)
{
    StripChange quiet(tab.window(), {});
    if (index < saved.pinned) {
        markPinned(tab, true, saved.PinTarget(index));
        tab.fPinTitle = saved.PinTitle(index);
        if (index < saved.pinIDs.size())
            tab.fPinID = saved.pinIDs[index];
        // (An older version opened it without its container.)
        if (const auto pin = fProfile.pins.find(tab.fPinID); pin != fProfile.pins.end() && tab.window().pinsOn())
            tab.fContainer = summit::ContainerOfPinTab(tab.fContainer, tab.containerMissing(), pin->second, containerOfPin(pin->first));
    }
    if (index < saved.tabs.size()) {
        restoreName(tab, saved.tabs[index]);
        if (saved.tabs[index].byForgetting)
            tab.fByForgetting.Begin();
    }
    if (index < saved.lastUsed.size() && saved.lastUsed[index] > 0)
        tab.fLastUsed = saved.lastUsed[index];
    // (0: none, as for a tab whose site had not answered.)
    tab.fAwaitsAnswer = index >= saved.pinned && (index >= saved.lastUsed.size() || !saved.lastUsed[index]);
}

void Browser::tabPreferencesChanged()
{
    for (auto& window : fWindows) {
        if (auto* delegate = window->delegate())
            for (auto& tab : window->tabs())
                if (tab->fPinned)
                    delegate->tabChanged(*tab, TitleChanged | IconChanged);
        window->scheduleCleanUp();
    }
    saveSoon();
}

std::vector<std::pair<std::string, std::string>> Browser::cleanedMenu() const
{
    std::vector<std::pair<std::string, std::string>> rows;
    const auto& cleaned = fProfile.recentlyCleaned;
    for (auto page = cleaned.rbegin(); page != cleaned.rend() && rows.size() < 30; ++page)
        if (summit::spacelock::MayShow(fProfile, *page))
            rows.push_back({ summit::ArchiveID(*page), page->title.empty() ? page->url : page->title });
    return rows;
}

void Browser::reopenCleaned(Window& window, const std::string& id)
{
    if (window.isPrivate() || window.fClosing)
        return;
    const auto page = fProfile.TakeCleanedTab(id);
    if (!page)
        return;
    std::vector<summit::PageRecord> kept { *page };
    dropOfGoneContainers(kept, &window);
    if (kept.empty()) {
        fPages->refresh(summit::kArchivePage);
        saveSoon();
        return;
    }
    // In its container, and in its space when that is still there.
    const auto place = page->closedPlace;
    const bool placed = window.spacesOn() && place && summit::HasSpace(fSpaces, place->space);
    Tab& tab = openTab(window, page->url, false, 0, summit::ContainerOf(*page), page->sessionState);
    tab.fAwaitsAnswer = false;
    if (placed && tab.fSpace != place->space) {
        tab.fSpace = place->space;
        window.fStripChanged = true;
    }
    window.select(tab);
    if (window.fStripChanged)
        window.stripChanged();
    fPages->refresh(summit::kArchivePage);
    saveSoon();
}

bool Browser::transferTab(Tab& tab, Window& target, size_t index)
{
    Window& source = tab.window();
    if (&source == &target)
        return true;
    if (fShared.Contains(source.id())) {
        share(target);
        if (auto* same = target.find(tab.id())) {
            target.move(*same, index);
            target.select(*same);
            return true;
        }
        return false;
    }
    if ((!mayShow(tab) && !target.fGroupsBusy) || source.fPrivate != target.fPrivate || source.fTor != target.fTor || target.fClosing || source.fClosing)
        return false;
    auto position = source.indexOf(tab);
    if (!position)
        return false;
    // Out of the source window first (its interface no longer finds it),
    // keeping the page: the target window's interface shows it.
    bool wasSelected = source.fSelected == &tab;
    // A tile taken to another window leaves its tiling (#336).
    const bool wasTiled = source.tilingOf(tab) != nullptr;
    if (wasTiled) {
        source.dropTile(tab);
        if (source.fDelegate)
            source.fDelegate->tilingChanged();
    }
    hidePrompts(tab);
    if (tab.fView && source.fDelegate)
        source.fDelegate->pageDestroying(tab);
    auto owned = std::move(source.fTabs[*position]);
    source.fTabs.erase(source.fTabs.begin() + *position);
    if (source.fDelegate)
        source.fDelegate->tabRemoving(tab);
    tab.interfaceData = nullptr;
    if (wasSelected) {
        source.fSelected = nullptr;
        if (!source.fTabs.empty())
            source.selectAfterRemoval(*source.tabAfterClose(*position));
    }
    // A new window shows the tab's space; one with tabs takes it into its own.
    const bool fresh = target.fTabs.empty();
    if (fresh && source.spacesOn())
        target.fSpace = tab.fSpace == summit::kFavorites ? source.activeSpace().id : source.spaceOf(tab).id;
    tab.fWindow = &target;
    tab.fSpace = target.activeSpace().id;
    tab.fHighlighted = false;
    tab.fSelectionOrder = 0;
    // Out of its group (which goes when this was its last tab); dropped
    // between two of the target's grouped tabs, into theirs.
    const bool wasGrouped = tab.fGroup || tab.fPinFolder;
    tab.fGroup = tab.fPinFolder = 0;
    // The same pin's tab there (#1030), if it has none; else an ordinary one.
    if (tab.fPinned && !tab.fOtr && (source.pinsOn() || target.pinsOn())
        && (!target.pinsOn() || !fProfile.pins.contains(tab.fPinID) || target.tabOfPin(tab.fPinID))) {
        tab.fPinned = false;
        tab.fPinID.clear();
        tab.fPinTarget.clear();
        tab.fPinTitle.clear();
    }
    if (wasGrouped)
        source.normalizeGroups();
    size_t pinned = std::count_if(target.fTabs.begin(), target.fTabs.end(), [](auto& other) { return other->fPinned; });
    index = tab.fPinned ? std::min(index, pinned) : std::clamp(index, pinned, target.fTabs.size());
    target.fTabs.insert(target.fTabs.begin() + index, std::move(owned));
    if (target.fDelegate) {
        // (The interface may select it at once, which shows the page of a
        // tab that had none.)
        const bool hadPage = tab.fView;
        target.fDelegate->tabInserted(tab, index);
        if (hadPage)
            target.fDelegate->pageCreated(tab);
    }
    if (!target.fGroups.empty())
        target.normalizeGroups();
    target.refreshPins();
    // The only tab of a new window is the one it shows.
    if (fresh) {
        target.select(tab);
        target.stripChanged();
    }
    updatePrompts();
    if (source.fTabs.empty() && source.fDelegate)
        source.fDelegate->requestClose();
    scheduleBudgetCheck();
    tabsChanged();
    saveSoon();
    return true;
}

void Browser::recordClosed(std::vector<summit::PageRecord> tabs, bool window, size_t index, std::vector<uint32_t> containers,
    uint64_t* batch)
{
    if (tabs.empty())
        return;
    const auto before = fProfile.lastClosedSessionID;
    fProfile.RecordClosedSession(std::move(tabs), window, index, batch);
    // Their containers (#634), when it was recorded.
    if (fProfile.lastClosedSessionID != before)
        rememberClosedContainers(window, containers);
    if (fProfile.closedSessions.size() == 1)
        for (const auto& open : fWindows)
            if (open->fDelegate)
                open->fDelegate->closedTabsKept();
    saveSoon();
    if (fExtensions)
        fExtensions->sessionsChanged();
}

std::optional<ClosedSession> Browser::takeClosed(uint64_t id)
{
    // (A tab of a closed window has a number of its own.)
    if (!id)
        return lastClosed();
    for (const auto& session : fProfile.closedSessions)
        if (!summit::spacelock::MayShow(fProfile, session)
            && (session.id == id || std::any_of(session.tabs.begin(), session.tabs.end(), [&](const auto& tab) { return tab.closedWindowTabID == id; })))
            return std::nullopt;
    auto taken = fProfile.TakeClosedSession(std::to_string(id));
    if (!taken) return std::nullopt;
    saveSoon();
    if (fExtensions)
        fExtensions->sessionsChanged();
    return taken;
}

std::vector<Tab*> Browser::reopen(ClosedSession session, Window* window)
{
    dropOfGoneContainers(session.tabs, window);
    if (session.tabs.empty())
        return { };
    if (session.window) {
        Window* made = newNormalWindow();
        if (!made)
            return { };
        std::vector<Tab*> tabs;
        size_t selected = 0;
        // As a session's window at the start: the tab it showed loads, the
        // others when they are selected (#1246).
        made->beginRestoring();
        for (auto& page : session.tabs) {
            if (page.closedPlace && page.closedPlace->selected)
                selected = tabs.size();
            // In its container again (#634).
            tabs.push_back(&made->newTab(page.url, false, nullptr, 0, closedContainer(page.closedWindowTabID), page.title, page.sessionState));
            tabs.back()->fAwaitsAnswer = false;
            restoreName(*tabs.back(), page);
            if (page.closedPlace)
                made->restorePlace(*tabs.back(), *page.closedPlace, tabs.size() - 1);
        }
        if (!tabs.empty())
            showRestored(*made, *tabs[selected]);
        return tabs;
    }
    if (window)
        window = &window->tabHome();
    if (!window || window->isPrivate()) {
        window = fFocused && !fFocused->isPrivate() ? fFocused : nullptr;
        for (auto& candidate : fWindows) {
            if (!window && !candidate->isPrivate())
                window = candidate.get();
        }
    }
    if (!window)
        window = newNormalWindow();
    if (!window || session.tabs.empty())
        return { };
    Tab& tab = openTab(*window, session.tabs.front().url, true, 0, closedContainer(session.id), session.tabs.front().sessionState);
    tab.fAwaitsAnswer = false;
    restoreName(tab, session.tabs.front());
    StripChange quiet(*window, {});
    if (const auto& place = session.tabs.front().closedPlace)
        window->restorePlace(tab, *place, session.index);
    else
        window->move(tab, session.index);
    // The closed tab itself for Undo Tab Change (#724): not opened twice.
    for (auto it = window->fGone.begin(); it != window->fGone.end(); ++it)
        if (it->second.closedSession == session.id) {
            tab.fStripKey = it->first;
            window->fGone.erase(it);
            break;
        }
    return { &tab };
}

void Browser::scheduleBudgetCheck(int64_t deadline)
{
    // One check for all windows. Never destroy a page inside the engine
    // callback that opened a tab or changed its eligibility.
    if (fQuitting || (fBudgetSource && fBudgetDeadline <= deadline))
        return;
    if (fBudgetSource)
        g_source_remove(fBudgetSource);
    fBudgetDeadline = deadline;
    auto delay = static_cast<guint>(std::max<int64_t>(0, deadline - NowMs()));
    fBudgetSource = g_timeout_add_full(G_PRIORITY_DEFAULT_IDLE, delay, [](gpointer data) -> gboolean {
        auto* browser = static_cast<Browser*>(data);
        browser->fBudgetSource = 0;
        browser->enforceBudget();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

// Tabs that stay awake however long they are hidden (#617), as air/OS's
// BrowserWindow::FreezeExempt: what the user would miss (sound, capture,
// notifications), keeps at hand (pinned tabs), works with (Split View,
// Picture in Picture, Reader view)
// and pages that are not ordinary web pages. The engine refuses more by
// itself (connections, loads, locks, Web Inspector, WebDriver).
bool Browser::freezeExempt(const Tab& tab) const
{
    if (!tab.fView || tab.fCrashed || tab.fPlayingAudio || tab.capturing() || tab.fExtensionPage || tab.fReaderActive || tab.fPinned)
        return true;
    if (tab.fUrl.empty() || tab.fUrl.starts_with("summit:") || summit::IsExtensionPageURL(tab.fUrl))
        return true;
    if (tab.window().tilingOf(tab) || (fPictureInPicture && fPictureInPicture->showing(tab)))
        return true;
    const std::string origin = summit::ProtocolOrigin(tab.fUrl);
    const auto permission = fProfile.sitePermissions.find("notifications");
    if (origin.empty() || permission == fProfile.sitePermissions.end())
        return false;
    const auto found = permission->second.find(origin);
    return found != permission->second.end() && found->second;
}

void Browser::updateFreezing()
{
    // Freezing a hidden tab's page (#617, UIProcess/API/wpe/SummitFreezingWPE.cpp),
    // looked up so that an engine without it still runs (nothing freezes).
    using SetFrozen = void (*)(WebKitWebView*, gboolean frozen,
        void (*answer)(WebKitWebView*, gboolean frozen, const char* blocker, gpointer), gpointer userData);
    static const auto webkit_summit_web_view_set_frozen = reinterpret_cast<SetFrozen>(dlsym(RTLD_DEFAULT, "webkit_summit_web_view_set_frozen"));
    if (fQuitting || !webkit_summit_web_view_set_frozen)
        return;
    const int64_t now = NowMs();
    int64_t next = 0;
    for (auto& window : fWindows) {
        for (auto& tab : window->tabs()) {
            // No page (not loaded, discarded) or none running: nothing frozen.
            if (!tab->fView || tab->fCrashed) {
                tab->fFreezer.Reset();
                continue;
            }
            const summit::TabFreezer::Facts facts { fProfile.freezeHiddenTabs, window->onScreen(*tab), freezeExempt(*tab) };
            const auto action = tab->fFreezer.Update(facts, now, fFreezeTimings);
            if (action != summit::FreezeAction::None && tab->fView) {
                webkit_summit_web_view_set_frozen(tab->fView, action == summit::FreezeAction::Freeze,
                    +[](WebKitWebView* view, gboolean frozen, const char* blocker, gpointer) {
                        Browser& browser = Browser::shared();
                        for (auto& window : browser.fWindows) {
                            for (auto& tab : window->tabs()) {
                                if (tab->fView != view)
                                    continue;
                                tab->fFreezer.Answered(frozen, blocker && *blocker, NowMs(), browser.fFreezeTimings);
                                if (g_getenv("SUMMIT_FREEZE_TRACE"))
                                    g_message("Summit: tab %" G_GUINT64_FORMAT " %s%s%s", tab->fId, frozen ? "frozen" : "awake",
                                        blocker ? ": " : "", log::Plain(blocker));
                            }
                        }
                        browser.updateFreezing();
                    }, nullptr);
            }
            if (const int64_t due = tab->fFreezer.NextCheck(); due && (!next || due < next))
                next = due;
        }
    }
    if (fFreezeSource && next == fFreezeDue)
        return;
    if (fFreezeSource)
        g_source_remove(std::exchange(fFreezeSource, 0));
    fFreezeDue = next;
    if (!next)
        return;
    fFreezeSource = g_timeout_add_full(G_PRIORITY_DEFAULT_IDLE, static_cast<guint>(std::max<int64_t>(500, next - now)), [](gpointer data) -> gboolean {
        auto* browser = static_cast<Browser*>(data);
        browser->fFreezeSource = 0;
        browser->fFreezeDue = 0;
        browser->updateFreezing();
        return G_SOURCE_REMOVE;
    }, this, nullptr);
}

void Browser::enforceBudget()
{
    updateFreezing();
    // Every live page costs memory, including young and protected pages.
    size_t live = 0;
    for (auto& window : fWindows)
        for (auto& tab : window->tabs())
            if (tab->fView)
                ++live;
    if (live <= fMaxLivePages)
        return;

    const int64_t now = NowMs();
    int64_t next = 0;
    std::vector<Tab*> candidates;
    for (auto& window : fWindows) {
        for (auto& tab : window->tabs()) {
            if (!tab->fAutoDiscardable || !tab->canDiscard() || window->onScreen(*tab))
                continue;
            const int64_t eligible = tab->fPageCreated + kNewPageGraceMs;
            if (now >= eligible)
                candidates.push_back(tab.get());
            else if (!next || eligible < next)
                next = eligible;
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](Tab* a, Tab* b) { return a->fLastShown < b->fLastShown; });
    for (Tab* tab : candidates) {
        discard(*tab);
        if (!tab->fView && --live <= fMaxLivePages)
            return;
    }
    // Protected pages wake us when their state changes. Only the grace
    // period needs a timer when the user stays on the same tab.
    if (next)
        scheduleBudgetCheck(next);
}

void Browser::changed(Tab& tab, unsigned changes)
{
    if (!fSharing && !tab.mirror() && fShared.Owner(tab.id()) && (changes & (AddressChanged | TitleChanged | IconChanged))) {
        for (auto& window : fWindows) {
            auto* row = window->find(tab.id());
            if (!row || !row->mirror()) continue;
            copyRow(*row, tab);
            if (window->fDelegate) window->fDelegate->tabChanged(*row, changes);
        }
    }
    if ((changes & (AddressChanged | CrashedChanged)) && tab.window().selected() == &tab && tab.window().delegate())
        tab.window().delegate()->dismissNotice(kSeekNotice);
    if (changes & (AudioChanged | CaptureChanged)) {
        scheduleBudgetCheck();
        // Sound and capture keep a tab from the clean-up (#633).
        tab.window().scheduleCleanUp();
    }
    // A capture draws a covered window again (#619).
    if ((changes & CaptureChanged) && tab.window().fCovered)
        updateCoverage(tab.window());
    if (fLook)
        fLook->tabChanged(tab, changes);
    if (auto* delegate = tab.window().delegate())
        delegate->tabChanged(tab, changes);
}

void Browser::setWindowCovered(Window& window, bool covered)
{
    if (window.fCovered == covered)
        return;
    window.fCovered = covered;
    if (!covered && fLiveFolders)
        fLiveFolders->shown();
    if (covered)
        window.fCoveredSince = g_get_monotonic_time();
    // Its tab was on screen until now, or is again.
    const int64_t now = NowMs();
    for (const auto& tab : window.tabs())
        if (window.onScreen(*tab))
            tab->fLastOnScreen = now;
    if (!covered)
        busyNoticesChanged();
    updateCoverage(window);
}

void Browser::noteMcpRequest()
{
    fLastMcpRequest = g_get_monotonic_time();
    for (auto& window : fWindows) {
        if (window->fOccluded)
            updateCoverage(*window);
    }
}

void Browser::updateCoverage(Window& window)
{
    static const bool disabled = [] {
        const char* value = g_getenv("SUMMIT_COVERED_DRAWING");
        return value && !std::strcmp(value, "1");
    }();
    constexpr int64_t settle = 1000000, mcpHold = 60000000;
    const int64_t now = g_get_monotonic_time();
    const bool covered = !disabled && window.fCovered;
    bool exempt = fAutomation;
    for (auto& tab : window.tabs())
        exempt = exempt || tab->capturing() || (fPictureInPicture && fPictureInPicture->showing(*tab));
    int64_t recheck = 0;
    if (covered && fLastMcpRequest && now - fLastMcpRequest < mcpHold) {
        exempt = true;
        recheck = fLastMcpRequest + mcpHold - now;
    }
    bool occluded = covered && !exempt;
    if (occluded && !window.fOccluded && now - window.fCoveredSince < settle) {
        occluded = false;
        recheck = std::max(recheck, window.fCoveredSince + settle - now);
    }
    if (occluded != window.fOccluded) {
        window.fOccluded = occluded;
        if (auto* delegate = window.delegate())
            delegate->setPagesOccluded(occluded);
        if (g_getenv("SUMMIT_COVERAGE_TRACE"))
            g_printerr("[coverage] window %" G_GUINT64_FORMAT ": pages %s\n", window.id(), occluded ? "not drawn (covered)" : "drawn");
    }
    if (window.fCoverageSource)
        g_source_remove(std::exchange(window.fCoverageSource, 0));
    if (recheck > 0) {
        window.fCoverageSource = g_timeout_add(static_cast<guint>((recheck + 999) / 1000), [](gpointer data) -> gboolean {
            auto& browser = Browser::shared();
            for (auto& window : browser.windows()) {
                if (window->id() == GPOINTER_TO_SIZE(data)) {
                    window->fCoverageSource = 0;
                    browser.updateCoverage(*window);
                    break;
                }
            }
            return G_SOURCE_REMOVE;
        }, GSIZE_TO_POINTER(window.id()));
    }
}

void Browser::reload(Tab& tab, bool bypassCache, summit::LoadStart start)
{
    if (!tab.fView) {
        ensurePage(tab);
        return;
    }
    if (tab.containerMissing()) {
        if (!findContainerAgain(tab))
            askAboutContainer(tab);
        return;
    }
    tab.fLoadStart = start;
    tab.fByForgetting.Starts(start != summit::LoadStart::Summit);
    // A tab that shows that its form was not sent again (#912).
    if (tab.fUnsentForm) {
        resendForm(tab);
        return;
    }
    // The question about an off-the-record visit stands for the site it asks about.
    if (!tab.fOtrPrompt.empty() && tab.fUrl == "about:blank#off-the-record") {
        loadIn(tab, tab.fOtrPrompt);
        return;
    }
    // The person's own load goes on from its start; a page that ended before
    // it had loaded, or was stopped, has nothing to load again yet (#812, #821).
    const bool noPage = !tab.fAddress.HasPage()
        || (tab.fCrashed && !webkit_back_forward_list_get_current_item(webkit_web_view_get_back_forward_list(tab.fView)));
    const std::string asked = tab.fLoading ? tab.fAddress.EnteredAddress() : std::string();
    const std::string unshown = tab.fUrl.empty() ? tab.fAddress.UnshownAddress() : tab.fUrl;
    if (const auto address = summit::AddressToLoad(asked, noPage, unshown); !address.empty()) {
        // Where the page that opened the tab may write into it, the address
        // shows only with its page.
        if (noPage && tab.fOpenedByPage && tab.fUrl.empty())
            loadIn(tab, address);
        else
            navigate(tab, address);
        return;
    }
    tab.fStoppedEarly = false;
    if (bypassCache)
        webkit_web_view_reload_bypass_cache(tab.fView);
    else
        webkit_web_view_reload(tab.fView);
}

void Browser::stop(Tab& tab)
{
    if (!tab.fView)
        return;
    dropHeld(tab.fId);
    dropFormQuestion(tab);
    // A new tab without a page keeps its address, for Reload and the saved
    // session (#821). Not one that a page opened: that page may write into it,
    // and would do so under the other site's address.
    const std::string kept = tab.fOpenedByPage ? std::string() : tab.fAddress.UnshownAddress();
    tab.fStoppedUnshown = !kept.empty();
    tab.fStoppedEarly = !tab.fLoading;
    webkit_web_view_stop_loading(tab.fView);
    heldEnded(tab);
    if (tab.fStoppedUnshown && takeAddress(tab, kept)) {
        changed(tab, AddressChanged);
        saveSoon();
    }
}

void Browser::goBack(Tab& tab, summit::LoadStart start)
{
    tab.fLoadStart = start;
    tab.fByForgetting.Starts(start != summit::LoadStart::Summit);
    if (tab.fView && webkit_web_view_can_go_back(tab.fView))
        StepIn(tab.fAddress, [&] { webkit_web_view_go_back(tab.fView); });
}

void Browser::goForward(Tab& tab, summit::LoadStart start)
{
    tab.fLoadStart = start;
    tab.fByForgetting.Starts(start != summit::LoadStart::Summit);
    if (tab.fView && webkit_web_view_can_go_forward(tab.fView))
        StepIn(tab.fAddress, [&] { webkit_web_view_go_forward(tab.fView); });
}

std::vector<Browser::HistoryEntry> Browser::historyEntries(const Tab& tab, bool back, int limit) const
{
    std::vector<HistoryEntry> entries;
    if (!tab.fView)
        return entries;
    auto* list = webkit_web_view_get_back_forward_list(tab.fView);
    for (int step = 1; step <= limit; ++step) {
        const int offset = back ? -step : step;
        auto* item = webkit_back_forward_list_get_nth_item(list, offset);
        if (!item)
            break;
        const char* title = webkit_back_forward_list_item_get_title(item);
        const char* uri = webkit_back_forward_list_item_get_uri(item);
        entries.push_back({ title ? title : "", uri ? uri : "", offset });
    }
    return entries;
}

void Browser::goToHistoryOffset(Tab& tab, int offset)
{
    if (!tab.fView || !offset)
        return;
    tab.fLoadStart = summit::LoadStart::Person;
    tab.fByForgetting.Starts(true);
    if (auto* item = webkit_back_forward_list_get_nth_item(webkit_web_view_get_back_forward_list(tab.fView), offset))
        StepIn(tab.fAddress, [&] { webkit_web_view_go_to_back_forward_list_item(tab.fView, item); });
}

void Browser::applyZoom(Tab& tab)
{
    if (!tab.fView)
        return;
    const double text = fLook && !tab.isTor() ? fLook->textFactor(tab.fUrl) : 1.0;
    // Page Tweaks' text size beside the page's zoom (#695), where the engine
    // has it; both are the text's with Zoom Text Only.
    static auto setTextZoom = reinterpret_cast<void (*)(WebKitWebView*, double)>(dlsym(RTLD_DEFAULT, "webkit_summit_web_view_set_text_zoom"));
    const bool beside = setTextZoom && !fProfile.zoomTextOnly;
    const double level = std::clamp(beside ? tab.fZoom : tab.fZoom * text, summit::kMinimumZoom, summit::kMaximumZoom);
    if (beside)
        setTextZoom(tab.fView, text);
    if (std::fabs(webkit_web_view_get_zoom_level(tab.fView) - level) > 0.0001)
        webkit_web_view_set_zoom_level(tab.fView, level);
}

void Browser::setZoom(Tab& tab, double zoom)
{
    zoom = std::clamp(zoom, summit::kMinimumZoom, summit::kMaximumZoom);
    tab.fZoom = zoom;
    applyZoom(tab);
    if (tab.window().selected() == &tab && tab.window().delegate())
        tab.window().delegate()->selectionSearch(nullptr);
    if (!tab.unrecorded()) {
        std::string key = summit::ZoomKey(tab.fUrl);
        if (!key.empty()) {
            if (summit::IsDefaultZoom(zoom))
                fProfile.siteZoom.erase(key);
            else
                fProfile.siteZoom[key] = zoom;
            saveSoon();
        }
    }
    changed(tab, ZoomChanged);
}

void Browser::zoom(Tab& tab, int direction)
{
    setZoom(tab, direction ? summit::NextZoomLevel(tab.fZoom, direction) : 1.0);
    if (!direction)
        UnpinchPage(tab.fView);
}

bool Browser::isExternalLink(const std::string& url)
{
    const std::string scheme = summit::URLScheme(url);
    // Summit's and the engine's own schemes are no other application's.
    return !scheme.empty() && summit::IsExternalScheme(scheme) && scheme.rfind("summit", 0) != 0 && scheme.rfind("webkit", 0) != 0
        && scheme != "ws" && scheme != "wss" && scheme != "resource";
}

void Browser::openExternal(Tab& tab, const std::string& url, bool userGesture, bool typed)
{
    auto* delegate = tab.window().delegate();
    const std::string scheme = summit::URLScheme(url);
    if (!delegate || !isExternalLink(url) || url.size() > 64 * 1024)
        return;
    GAppInfo* application = g_app_info_get_default_for_uri_scheme(scheme.c_str());
    if (!application) {
        delegate->notice("No application on this computer opens " + scheme + ": links");
        return;
    }
    const std::string name = g_app_info_get_display_name(application) ?: scheme;
    g_object_unref(application);
    const std::string origin = typed || !tab.showsPage() ? std::string() : summit::ProtocolOrigin(tab.url());
    auto launch = [url, window = tab.window().id()] {
        g_autoptr(GAppLaunchContext) context = LaunchContext();
        g_app_info_launch_default_for_uri_async(url.c_str(), context, nullptr, +[](GObject*, GAsyncResult* result, gpointer data) {
            std::unique_ptr<uint64_t> window(static_cast<uint64_t*>(data));
            GError* error = nullptr;
            if (g_app_info_launch_default_for_uri_finish(result, &error))
                return;
            g_warning("Summit: opening a link in another application: %s", error ? log::Private(error->message) : "");
            for (auto& each : Browser::shared().windows()) {
                if (each->id() == *window && each->delegate())
                    each->delegate()->notice("The application for this link did not start");
            }
            g_clear_error(&error);
        }, new uint64_t(window));
    };
    // Without asking: a click on a site that was always allowed, in a normal window.
    const bool privateTab = tab.isPrivate();
    if (userGesture && !privateTab && !origin.empty() && fProfile.ExternalApplicationAllowed(scheme, origin)) {
        launch();
        return;
    }
    // One question at a time: a page cannot stack them.
    if (fExternalPrompt)
        return;
    fExternalPrompt = true;
    std::string shown = url.size() > 200 ? url.substr(0, 200) + "…" : url;
    std::string message = (origin.empty() ? std::string("Open this link in ") + name + "?" : origin + " wants to open a link in " + name + ".")
        + "\n\n" + shown;
    const std::string option = !privateTab && !origin.empty() ? "Always allow " + origin + " to open " + scheme + ": links" : std::string();
    delegate->confirmWithOption("Open in " + name + "?", message, "Open", option, [this, scheme, origin, launch](bool accepted, bool always) {
        fExternalPrompt = false;
        if (accepted && always && !origin.empty() && fProfile.AllowExternalApplication(scheme, origin, true))
            saveSoon();
        if (accepted)
            launch();
    });
}

WebKitMediaCaptureState Tab::capture(Capture kind) const
{
    if (!fView)
        return WEBKIT_MEDIA_CAPTURE_STATE_NONE;
    switch (kind) {
    case Capture::Camera:
        return webkit_web_view_get_camera_capture_state(fView);
    case Capture::Microphone:
        return webkit_web_view_get_microphone_capture_state(fView);
    case Capture::Display:
        return webkit_web_view_get_display_capture_state(fView);
    }
    return WEBKIT_MEDIA_CAPTURE_STATE_NONE;
}

bool Tab::capturing() const
{
    for (auto kind : { Capture::Camera, Capture::Microphone, Capture::Display }) {
        if (capture(kind) != WEBKIT_MEDIA_CAPTURE_STATE_NONE)
            return true;
    }
    return false;
}

void Browser::setCapture(Tab& tab, Capture kind, WebKitMediaCaptureState state)
{
    if (!tab.fView || tab.capture(kind) == WEBKIT_MEDIA_CAPTURE_STATE_NONE)
        return;
    switch (kind) {
    case Capture::Camera:
        webkit_web_view_set_camera_capture_state(tab.fView, state);
        break;
    case Capture::Microphone:
        webkit_web_view_set_microphone_capture_state(tab.fView, state);
        break;
    case Capture::Display:
        webkit_web_view_set_display_capture_state(tab.fView, state);
        break;
    }
    changed(tab, CaptureChanged);
}

// The page's origin (scheme://host[:port]), as saved answers are keyed.
// Of the page that shows, not of one that loads.
static std::string PageOrigin(const Tab& tab)
{
    std::string origin;
    if (tab.showsPage()) {
        if (GUri* parsed = g_uri_parse(summit::AnswerAddress(tab.url()).c_str(), G_URI_FLAGS_NONE, nullptr)) {
            origin = std::string(g_uri_get_scheme(parsed)) + "://" + (g_uri_get_host(parsed) ? g_uri_get_host(parsed) : "");
            if (g_uri_get_port(parsed) > 0)
                origin += ":" + std::to_string(g_uri_get_port(parsed));
            g_uri_unref(parsed);
        }
    }
    return origin;
}

static GTlsCertificate* LoadClientCertificate(const std::string& path)
{
    struct stat info;
    if (stat(path.c_str(), &info) || !S_ISREG(info.st_mode) || info.st_size <= 0 || info.st_size > 1024 * 1024)
        return nullptr;
    g_autoptr(GTlsCertificate) certificate = g_tls_certificate_new_from_file(path.c_str(), nullptr);
    if (!certificate)
        return nullptr;
    // GIO also accepts public certificates without a signing key.
    g_autoptr(GByteArray) key = nullptr;
    g_object_get(certificate, "private-key", &key, nullptr);
    return key && key->len ? g_steal_pointer(&certificate) : nullptr;
}

// TLS client authentication is a separate WebKit challenge. Never look up
// a saved password or hand the network process a path in the user's home.
static void ChooseClientCertificate(Tab& tab, WebKitAuthenticationRequest* request)
{
    webkit_authentication_request_set_can_save_credentials(request, FALSE);
    const char* uri = webkit_web_view_get_uri(tab.view());
    g_autoptr(WebKitSecurityOrigin) page = uri ? webkit_security_origin_new_for_uri(uri) : nullptr;
    g_autoptr(WebKitSecurityOrigin) target = webkit_authentication_request_get_security_origin(request);
    g_autofree char* origin = page ? webkit_security_origin_to_string(page) : nullptr;
    auto* delegate = tab.window().delegate();
    if (!delegate || tab.window().selected() != &tab || !origin || !target || webkit_authentication_request_is_for_proxy(request)
        || g_strcmp0(webkit_security_origin_get_protocol(page), "https") || g_strcmp0(webkit_security_origin_get_protocol(target), "https")
        || !webkit_security_origin_get_host(page) || g_strcmp0(webkit_security_origin_get_host(page), webkit_security_origin_get_host(target))
        || (webkit_security_origin_get_port(page) ?: 443) != webkit_authentication_request_get_port(request)) {
        webkit_authentication_request_authenticate(request, nullptr);
        return;
    }

    // Both dialogs are asynchronous. The request may have been withdrawn
    // or the tab may have gone away or navigated while either was open.
    g_signal_connect(request, "cancelled", G_CALLBACK(+[](WebKitAuthenticationRequest* request, gpointer) {
        g_object_set_data(G_OBJECT(request), "summit-cancelled", GINT_TO_POINTER(1));
    }), nullptr);
    auto held = std::shared_ptr<WebKitAuthenticationRequest>(WEBKIT_AUTHENTICATION_REQUEST(g_object_ref(request)), g_object_unref);
    auto current = [held, id = tab.id(), url = std::string(uri)]() -> WindowDelegate* {
        if (g_object_get_data(G_OBJECT(held.get()), "summit-cancelled"))
            return nullptr;
        for (auto& window : Browser::shared().windows()) {
            auto* selected = window->selected();
            if (selected && selected->id() == id && selected->view()
                && !g_strcmp0(webkit_web_view_get_uri(selected->view()), url.c_str()) && window->delegate())
                return window->delegate();
        }
        webkit_authentication_request_authenticate(held.get(), nullptr);
        return nullptr;
    };
    delegate->confirmWithOption("Use a client certificate?",
        std::string(origin) + " wants to identify you with a client certificate. Choose a PEM file containing your certificate and private key. "
        "Cancel to continue without a certificate.", "Choose File…", {}, [current, request, site = std::string(origin), unrecorded = tab.unrecorded()](bool choose, bool) {
            auto* delegate = current();
            if (!delegate)
                return;
            if (!choose) {
                webkit_authentication_request_authenticate(request, nullptr);
                return;
            }
            delegate->chooseFile("Use a client certificate for " + site, false, {}, [current, request](const std::string& path) {
                auto* delegate = current();
                if (!delegate)
                    return;
                g_autoptr(GTlsCertificate) certificate = path.empty() ? nullptr : LoadClientCertificate(path);
                if (!path.empty() && !certificate)
                    delegate->notice("Summit needs a PEM file with a certificate and its unencrypted private key.");
                g_autoptr(WebKitCredential) credential = certificate
                    ? webkit_credential_new_for_certificate(certificate, WEBKIT_CREDENTIAL_PERSISTENCE_NONE) : nullptr;
                webkit_authentication_request_authenticate(request, credential);
            }, unrecorded);
        });
}

static const char* const kCapturePermissions[] = { "camera", "microphone", "screen" };

bool Browser::hasCaptureAnswers(const Tab& tab)
{
    const std::string origin = tab.fView ? PageOrigin(tab) : std::string();
    if (origin.empty())
        return false;
    for (const char* permission : kCapturePermissions) {
        auto list = fProfile.sitePermissions.find(permission);
        if (list != fProfile.sitePermissions.end() && list->second.count(origin))
            return true;
    }
    return false;
}

void Browser::forgetCaptureAnswers(const Tab& tab)
{
    const std::string origin = tab.fView ? PageOrigin(tab) : std::string();
    if (origin.empty())
        return;
    for (const char* permission : kCapturePermissions)
        removeSavedPermission(permission, origin);
}

void Browser::setMuted(Tab& tab, bool muted)
{
    tab.fMuted = muted;
    tab.fMutedBySite = false;
    if (tab.fView)
        webkit_web_view_set_is_muted(tab.fView, muted);
    changed(tab, AudioChanged);
}

bool Browser::isBookmarked(const std::string& url) const
{
    return fProfile.bookmarks.Contains(url);
}

void Browser::setVerticalTabs(bool vertical)
{
    if (fProfile.verticalTabs == vertical)
        return;
    fProfile.verticalTabs = vertical;
    saveSoon();
    for (auto& window : fWindows) {
        window->updateChrome();
        if (window->fDelegate)
            window->fDelegate->windowChromeChanged();
        window->fitPinTabs();
    }
}

void Browser::setVerticalTabsCollapsed(bool collapsed)
{
    if (fProfile.verticalTabsCollapsed == collapsed)
        return;
    fProfile.verticalTabsCollapsed = collapsed;
    saveSoon();
    for (auto& window : fWindows) {
        window->updateChrome();
        if (window->fDelegate)
            window->fDelegate->windowChromeChanged();
    }
}

void Browser::setSidebarOnRight(bool right)
{
    if (sidebarOnRight() == right)
        return;
    fProfile.sidebarSide = right ? "right" : "left";
    saveSoon();
    for (auto& window : fWindows)
        if (window->fDelegate)
            window->fDelegate->windowChromeChanged();
}

void Browser::setAddressInSidebar(bool on)
{
    if (fProfile.addressInSidebar == on)
        return;
    fProfile.addressInSidebar = on;
    saveSoon();
    for (auto& window : fWindows) {
        window->updateChrome();
        if (window->fDelegate)
            window->fDelegate->windowChromeChanged();
    }
}

void Browser::setVerticalTabsWidth(int width)
{
    width = std::clamp(width, 0, 1000);
    if (fProfile.verticalTabsWidth == width)
        return;
    fProfile.verticalTabsWidth = width;
    saveSoon();
}

void Browser::setBookmarksBarShown(bool shown)
{
    if (fProfile.showBookmarksBar == shown)
        return;
    fProfile.showBookmarksBar = shown;
    saveSoon();
    for (auto& window : fWindows) {
        if (window->fDelegate)
            window->fDelegate->bookmarksChanged();
    }
}

std::string Browser::addToBookmarksBar(const Tab& tab)
{
    if (!summit::IsBookmarkableURL(tab.fUrl))
        return "This page cannot be bookmarked.";
    if (const auto* existing = fProfile.bookmarks.FindURL(tab.fUrl))
        fProfile.bookmarks.Move(existing->id, summit::kBookmarksBarFolder, summit::kBookmarkEnd);
    else {
        summit::PageRecord page;
        page.url = tab.fUrl;
        page.title = tab.fTitle;
        if (!fProfile.bookmarks.Add(page, summit::kBookmarksBarFolder))
            return "Summit's bookmarks are full.";
    }
    saveProfile();
    bookmarksEdited();
    if (!fProfile.showBookmarksBar)
        return "Added to the bookmarks bar, which is hidden: View › Bookmarks Bar shows it.";
    return {};
}

void Browser::deleteBookmark(int64_t id)
{
    if (!fProfile.bookmarks.Remove(id))
        return;
    saveProfile();
    bookmarksEdited();
}

void Browser::askDeleteBookmark(int64_t id, WindowDelegate* delegate, std::function<void()> done)
{
    const auto* node = fProfile.bookmarks.Find(id);
    if (!node || !fProfile.bookmarks.Parent(id))
        return;
    auto remove = [this, id, done = std::move(done)] {
        if (!fProfile.bookmarks.Find(id))
            return;
        deleteBookmark(id);
        if (done)
            done();
    };
    const size_t inside = node->folder ? summit::CountBookmarks(*node) : 0;
    if (!inside || !delegate) {
        remove();
        return;
    }
    delegate->confirm("Delete Folder", "Delete the folder “" + node->title + "” and the "
        + (inside == 1 ? std::string("bookmark") : std::to_string(inside) + " bookmarks") + " in it?", "Delete", [remove](bool accepted) {
        if (accepted)
            remove();
    });
}

std::string Browser::removeFromBookmarksBar(int64_t id)
{
    const auto* parent = fProfile.bookmarks.Parent(id);
    if (!parent || parent->id != summit::kBookmarksBarFolder
        || !fProfile.bookmarks.Move(id, summit::kOtherBookmarksFolder, summit::kBookmarkEnd))
        return {};
    saveProfile();
    bookmarksEdited();
    return "Moved to Other Bookmarks";
}

std::string Browser::newBookmarkFolder(int64_t parent, const std::string& name)
{
    const auto* folder = fProfile.bookmarks.Find(parent);
    if (!folder || !folder->folder)
        return "That folder is gone.";
    std::string title = name;
    title.erase(0, title.find_first_not_of(" \t"));
    title.erase(title.find_last_not_of(" \t") + 1);
    if (!fProfile.bookmarks.AddFolder(parent, title.empty() ? "New Folder" : title, summit::kBookmarkEnd, std::time(nullptr)))
        return "Summit's bookmarks are full.";
    saveProfile();
    bookmarksEdited();
    return {};
}

bool Browser::bookmarkFields(int64_t id, BookmarkFields& fields)
{
    const auto& bookmarks = fProfile.bookmarks;
    const auto* node = bookmarks.Find(id);
    const auto* parent = bookmarks.Parent(id);
    if (!node || !parent || node->separator)
        return false;
    fields.id = id;
    fields.folder = parent->id;
    fields.isFolder = node->folder;
    fields.title = node->title;
    fields.url = node->url;
    fields.tags = summit::BookmarkTagsText(node->metadata.tags);
    fields.keywords = summit::BookmarkKeywordsText(node->metadata.keywords);
    fields.description = node->metadata.description;
    // A folder cannot go inside itself.
    fields.folders = bookmarks.Folders(node->folder ? id : 0);
    return true;
}

int64_t Browser::bookmarkOf(const Tab& tab) const
{
    const auto* node = fProfile.bookmarks.FindURL(tab.fUrl);
    return node ? node->id : 0;
}

std::string Browser::editBookmark(const BookmarkFields& fields)
{
    auto& bookmarks = fProfile.bookmarks;
    const auto* node = bookmarks.Find(fields.id);
    if (!node)
        return "The bookmark is gone.";
    const bool isFolder = node->folder;
    const std::string url = isFolder ? std::string() : summit::NormalizeBookmarkAddress(fields.url);
    if (!isFolder && url.empty())
        return "That address cannot be bookmarked.";
    summit::BookmarkMetadata metadata;
    metadata.description = fields.description;
    metadata.tags = summit::ParseBookmarkTags(fields.tags);
    metadata.keywords = isFolder ? node->metadata.keywords : summit::EditBookmarkKeywords(node->metadata.keywords, fields.keywords);
    bool changed = bookmarks.Edit(fields.id, fields.title, url);
    changed = bookmarks.SetMetadata(fields.id, metadata) || changed;
    if (const auto* parent = bookmarks.Parent(fields.id); parent && parent->id != fields.folder)
        changed = bookmarks.Move(fields.id, fields.folder, summit::kBookmarkEnd) || changed;
    if (!changed)
        return { };
    saveProfile();
    bookmarksEdited();
    return isFolder ? "Folder saved" : "Bookmark saved";
}

void Browser::openFolderInTabs(Window& window, int64_t folder)
{
    const auto* node = fProfile.bookmarks.Find(folder);
    if (!node)
        return;
    std::vector<std::string> urls;
    // A smart folder: its page results (Pages::smartFolderPages).
    if (summit::IsBookmarkQueryURL(node->url)) {
        Tab* after = window.selected();
        for (const auto& url : Pages::smartFolderPages(*node, fProfile.bookmarks, fProfile.history))
            after = &window.newTab(url, false, after);
        return;
    }
    std::function<void(const summit::BookmarkNode&)> collect = [&](const summit::BookmarkNode& from) {
        for (const auto& child : from.children) {
            if (urls.size() >= 100)
                return;
            if (child.folder)
                collect(child);
            else if (!child.url.empty())
                urls.push_back(child.url);
        }
    };
    collect(*node);
    Tab* after = window.selected();
    for (const auto& url : urls)
        after = &window.newTab(url, false, after);
}

bool Browser::toggleBookmark(const Tab& tab)
{
    bool bookmarked;
    if (fProfile.bookmarks.Contains(tab.fUrl)) {
        fProfile.RemoveBookmark(tab.fUrl);
        bookmarked = false;
    } else {
        summit::PageRecord page;
        page.url = tab.fUrl;
        if (tab.fHTTPStatus < 400) page.title = tab.fTitle;
        fProfile.AddBookmark(page, false);
        bookmarked = true;
    }
    saveProfile();
    bookmarksEdited();
    return bookmarked;
}

void Browser::downloadAddress(Tab& tab, const std::string& url, bool ask)
{
    if (!tab.view() || url.empty())
        return;
    if (PartOfPage(url))
        fPagePartDownloads[url] = ask;
    noteUserGesture();
    startFile(fileIn(tab, url));
}

Browser::FileDownload* Browser::fileOf(WebKitDownload* download)
{
    return static_cast<FileDownload*>(g_object_get_data(G_OBJECT(download), kFile));
}

std::unique_ptr<Browser::FileDownload> Browser::FileDownload::following() const
{
    auto next = std::make_unique<FileDownload>();
    next->file = file;
    next->saveAs = saveAs;
    next->tab = tab;
    next->isPrivate = isPrivate;
    next->container = container;
    g_set_object(&next->session, session);
    next->from = from;
    next->validator = validator;
    next->referrer = referrer;
    next->again = true;
    return next;
}

std::unique_ptr<Browser::FileDownload> Browser::fileIn(const Tab& tab, const std::string& url) const
{
    auto wanted = std::make_unique<FileDownload>();
    wanted->file = summit::SecureFile(url, kindOf(tab), siteHttpsOnly(url));
    wanted->tab = tab.id();
    wanted->isPrivate = tab.isPrivate();
    wanted->container = tab.isPrivate() ? 0 : tab.container();
    return wanted;
}

WebKitDownload* Browser::startFile(std::unique_ptr<FileDownload> wanted)
{
    const std::string address = wanted->file.Start(fHttpsOnly);
    const bool tor = wanted->file.From() == summit::HttpsOnly::Window::Tor;
    WebKitWebView* view = nullptr;
    for (auto& window : fWindows)
        if (Tab* tab = window->find(wanted->tab); tab && tab->isTor() == tor
            && containerOf(webkit_web_view_get_network_session(tab->view())) == wanted->container)
            view = tab->view();
    // Its own session, or that of the open windows of its kind: a Tor window's
    // goes through tor only, and none is made for a private window that has gone.
    WebKitNetworkSession* files = view ? webkit_web_view_get_network_session(view)
        : wanted->session ? wanted->session : tor ? fTorSession : wanted->isPrivate ? fPrivateSession : session(false, false, wanted->container);
    // Nor in a session of another kind, whatever led here.
    if (!files || madeAs(files, SessionKind::Tor) != tor || (wanted->isPrivate && !webkit_network_session_is_ephemeral(files)))
        return nullptr;
    // In its container or not at all, also when that has been removed.
    if (containerOf(files) != wanted->container || (wanted->container && !findContainer(wanted->container)))
        return nullptr;
    // Only an ordinary window's file goes on from where it stopped.
    if (wanted->from && webkit_network_session_is_ephemeral(files))
        return nullptr;
    g_autoptr(WebKitDownload) download = wanted->from ? ContinueDownload(files, address, wanted->referrer, wanted->from, wanted->validator)
        : view ? webkit_web_view_download_uri(view, address.c_str()) : DownloadAgain(files, address, wanted->referrer);
    if (!download)
        return nullptr;
    if (wanted->file.Upgraded()) {
        // No answer over https: as long as the engine's HTTPS-First waits for
        // a page; longer before a question (tor may be slow).
        auto* waiting = wanted.get();
        waiting->timer = g_timeout_add(wanted->file.Strict() ? 120000 : 3000, [](gpointer data) -> gboolean {
            auto* download = WEBKIT_DOWNLOAD(data);
            auto* file = Browser::fileOf(download);
            file->timer = 0;
            if (!webkit_download_get_response(download)) {
                file->late = true;
                CancelDownload(download);
            }
            return G_SOURCE_REMOVE;
        }, download);
    }
    guardFile(download, files, std::move(wanted));
    // The engine keeps it while it runs.
    return download;
}

void Browser::guardFile(WebKitDownload* download, WebKitNetworkSession* session, std::unique_ptr<FileDownload> wanted)
{
    g_set_object(&wanted->session, session);
    wanted->container = containerOf(session);
    // Asked for by a page: what it was told of the page, for asking again.
    if (auto* request = webkit_download_get_request(download); request && wanted->referrer.empty())
        if (auto* headers = webkit_uri_request_get_http_headers(request))
            if (const char* sent = soup_message_headers_get_one(headers, "Referer"))
                wanted->referrer = sent;
    g_object_set_data_full(G_OBJECT(download), kFile, wanted.release(), [](gpointer data) { delete static_cast<FileDownload*>(data); });
    webkit_summit_download_set_redirect_handler(download, [](const char* url, gpointer data) -> char* {
        auto* download = WEBKIT_DOWNLOAD(data);
        auto* file = Browser::fileOf(download);
        if (file->file.Redirect(sShared->fHttpsOnly, url)) {
            // Answered: the next host has the time that any host has.
            if (file->timer)
                g_source_remove(std::exchange(file->timer, 0));
            return nullptr;
        }
        file->stopped = true;
        CancelDownload(download);
        return g_strdup("");
    }, download);
    // Before the list's own (Downloads::watch).
    g_signal_connect(download, "failed", G_CALLBACK((+[](WebKitDownload* download, GError* error, Browser* browser) {
        browser->fileFailed(download, *Browser::fileOf(download), g_error_matches(error, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER));
    })), this);
}

void Browser::fileFailed(WebKitDownload* download, FileDownload& file, bool byPerson)
{
    using Next = summit::SecureFile::Next;
    if (file.timer)
        g_source_remove(std::exchange(file.timer, 0));
    if (byPerson && !file.late && !file.stopped)
        return;
    const Next next = file.stopped ? Next::Ask : file.file.Failed(webkit_download_get_response(download));
    file.goesOn = next == Next::LoadHttp || next == Next::Ask;
    if (next == Next::LoadHttp) {
        if (auto* fresh = startFile(file.following()))
            fDownloads->replace(download, fresh);
        return;
    }
    if (next != Next::Ask)
        return;
    const uint64_t item = fDownloads->stopped(download, "No secure connection to " + file.file.AskedHost());
    // Not inside the engine's signal: a question may run its own loop.
    auto* ask = new std::function<void()>([this, item, again = std::shared_ptr<FileDownload>(file.following())] { askAboutFile(item, again); });
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        (*static_cast<std::function<void()>*>(data))();
        return G_SOURCE_REMOVE;
    }, ask, [](gpointer data) { delete static_cast<std::function<void()>*>(data); });
}

// In its window, or another of the same kind. Without an answer it stays in the
// list as failed, while there are such windows; Try Again asks again.
void Browser::askAboutFile(uint64_t item, std::shared_ptr<FileDownload> file)
{
    if (item && !fDownloads->find(item))
        return;
    const bool tor = file->file.From() == summit::HttpsOnly::Window::Tor;
    Window* asker = nullptr;
    for (auto& window : fWindows) {
        if (window->isTor() != tor || window->isPrivate() != file->isPrivate || !window->delegate())
            continue;
        if (window->find(file->tab)) {
            asker = window.get();
            break;
        }
        if (!asker || window.get() == focusedWindow())
            asker = window.get();
    }
    if (!asker)
        return;
    asker->delegate()->confirm(file->file.Title(), file->file.Text(), "Download", [this, item, file](bool yes) {
        if (!yes)
            return;
        file->file.Allow();
        if (startFile(file->following()))
            fDownloads->remove(item);
    });
}

void Browser::saveLinkAs(Tab& tab, const std::string& url)
{
    auto* delegate = tab.window().delegate();
    if (!delegate || !tab.view() || url.empty())
        return;
    if (PartOfPage(url)) {
        downloadAddress(tab, url, true);
        return;
    }
    // The address's last path part, unescaped, as the name to suggest.
    std::string name;
    if (g_autoptr(GUri) uri = g_uri_parse(url.c_str(), G_URI_FLAGS_NONE, nullptr)) {
        std::string path = g_uri_get_path(uri) ? g_uri_get_path(uri) : "";
        if (auto slash = path.rfind('/'); slash != std::string::npos)
            path = path.substr(slash + 1);
        g_autofree char* plain = g_uri_unescape_string(path.c_str(), "/");
        name = SafeFileName(plain ? plain : path);
    }
    if (name.empty())
        name = "download";
    // In the downloads folder, as a download would be.
    const std::filesystem::path folder = downloadDirectory();
    std::error_code ignored;
    std::filesystem::create_directories(folder, ignored);
    const uint64_t tabId = tab.id();
    delegate->chooseFile("Save As", true, NumberedFile(folder / name, 1).string(), [this, tabId, url](const std::string& path) {
        if (path.empty())
            return;
        for (auto& window : windows())
            if (Tab* tab = window->find(tabId); tab && tab->view()) {
                auto wanted = fileIn(*tab, url);
                wanted->saveAs = path;
                noteUserGesture();
                startFile(std::move(wanted));
                return;
            }
    }, tab.unrecorded());
}

std::string Browser::sharingAddress(const Tab& tab, bool clean) const
{
    const auto& url = tab.url();
    if (!url.starts_with("https://") && !url.starts_with("http://"))
        return url.starts_with("file:") ? url : std::string();
    return clean ? fProtections->cleanForSharing(url) : copiedAddress(url, tab.isPrivate());
}

std::string Browser::copiedAddress(const std::string& url, bool isPrivate) const
{
    return fProtections->copiedAddress(url, fProfile.removeTrackingParameters, isPrivate);
}

void Browser::copyLinkWithHighlight(Tab& tab, std::function<void(const std::string&, const std::string&)> done)
{
    static const std::string source(BuiltInResource("text-fragment/selection-link.js"));
    const auto& url = tab.url();
    if (!tab.view() || (!url.starts_with("https://") && !url.starts_with("http://")) || tab.readerActive()) {
        done({}, "Copy Link with Highlight works on a web page’s own text.");
        return;
    }
    struct Context {
        Browser* browser;
        uint64_t tab;
        std::string url;
        std::function<void(const std::string&, const std::string&)> done;
    };
    auto* context = new Context { this, tab.id(), url, std::move(done) };
    webkit_web_view_evaluate_javascript(tab.view(), source.c_str(), source.size(), HeldWorld("summit-text-fragment"), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, &error);
            std::string json;
            if (value && jsc_value_is_string(value)) {
                g_autofree char* string = jsc_value_to_string(value);
                json = string ? string : "";
            }
            // The tab, still on the page whose selection was asked about.
            Tab* tab = nullptr;
            for (const auto& window : context->browser->windows())
                if (Tab* found = window->find(context->tab)) tab = found;
            if (!tab || tab->url() != context->url)
                return;
            const auto answer = nlohmann::json::parse(json, nullptr, false);
            const std::string directive = answer.is_object() ? answer.value("directive", std::string()) : std::string();
            const auto link = directive.empty() ? std::nullopt
                : summit::WithTextDirective(context->browser->sharingAddress(*tab, true), directive);
            if (!link) {
                const std::string why = answer.is_object() ? answer.value("error", std::string()) : std::string();
                context->done({}, why.empty() ? "Summit could not make a link to this selection." : why);
                return;
            }
            std::string text = answer.value("text", std::string());
            if (text.size() > 60) {
                size_t cut = text.rfind(' ', 57);
                if (cut == std::string::npos || cut < 20)
                    for (cut = 57; cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80; --cut) {}
                text = text.substr(0, cut) + "…";
            }
            context->done(*link, "Copied a link to “" + text + "”");
        }, context);
}

void Browser::forcePaste(Tab& tab, const std::string& text)
{
    if (!tab.view() || tab.crashed() || text.empty())
        return;
    std::string typed = text;
    for (size_t at = 0; (at = typed.find("\r\n", at)) != std::string::npos;)
        typed.erase(at, 1);
    webkit_web_view_execute_editing_command_with_argument(tab.view(), "InsertText", typed.c_str());
}

void Browser::speak(Tab& tab, bool start)
{
    if (!tab.view() || tab.crashed())
        return;
    static constexpr const char* kStart = R"JS((() => {
        const synth = window.speechSynthesis;
        if (!synth) return 'unavailable';
        synth.cancel();
        let text = String(window.getSelection ? window.getSelection() : '').trim();
        if (!text) {
            const article = document.querySelector('article, main, [role=main]') || document.body;
            text = article ? article.innerText.trim() : '';
        }
        if (!text) return 'empty';
        const utterance = new SpeechSynthesisUtterance(text.slice(0, 100000));
        utterance.lang = document.documentElement.lang || navigator.language;
        synth.speak(utterance);
        return 'speaking';
    })())JS";
    static constexpr const char* kStop = "window.speechSynthesis && window.speechSynthesis.cancel(), 'stopped'";
    const char* source = start ? kStart : kStop;
    webkit_web_view_evaluate_javascript(tab.view(), source, -1, HeldWorld("summit-speech"), nullptr, nullptr, nullptr, nullptr);
}

std::string Browser::bookmarkLink(const std::string& url, const std::string& title)
{
    if (!summit::IsBookmarkableURL(url))
        return "This address can't be bookmarked.";
    if (fProfile.bookmarks.Contains(url))
        return "Already bookmarked";
    summit::PageRecord page;
    page.url = url;
    // Up to 200 characters of the link's text, as air/OS's.
    g_autofree char* shortened = g_utf8_make_valid(title.c_str(), -1);
    std::string text = shortened;
    if (g_utf8_strlen(text.c_str(), -1) > 200) {
        g_autofree char* cut = g_utf8_substring(text.c_str(), 0, 200);
        text = cut;
    }
    page.title = text;
    fProfile.AddBookmark(page, false);
    saveProfile();
    bookmarksEdited();
    return "Bookmarked";
}

Window* Browser::openInPrivateWindow(const std::string& url)
{
    Window* window = windowFactory ? windowFactory(true) : nullptr;
    if (!window)
        return nullptr;
    window->newTab(url);
    return window;
}

Window* Browser::openInPrivateWindow(const std::vector<std::string>& urls)
{
    Window* window = urls.empty() ? nullptr : openInPrivateWindow(urls.front());
    for (size_t i = 1; window && i < urls.size(); ++i)
        window->newTab(urls[i], false);
    return window;
}

std::pair<size_t, std::string> Browser::bookmarkTabs(const Window& window)
{
    char name[64] = "Tabs";
    const std::time_t now = std::time(nullptr);
    if (std::tm local; localtime_r(&now, &local))
        std::strftime(name, sizeof name, "Tabs %Y-%m-%d %H:%M", &local);
    const int64_t folder = fProfile.bookmarks.AddFolder(summit::kOtherBookmarksFolder, name);
    if (!folder)
        return { 0, { } };
    size_t added = 0;
    for (const auto& tab : window.tabs()) {
        summit::PageRecord page;
        page.url = tab->url();
        if (tab->fHTTPStatus < 400) page.title = tab->title();
        if (summit::IsBookmarkableURL(page.url) && fProfile.bookmarks.Add(page, folder))
            ++added;
    }
    if (!added) {
        fProfile.bookmarks.Remove(folder);
        return { 0, { } };
    }
    saveProfile();
    bookmarksEdited();
    return { added, name };
}

void Browser::importBookmarks(const std::string& path, std::function<void(std::string)> told)
{
    auto imported = std::make_shared<summit::ImportedBookmarks>();
    auto read = std::make_shared<bool>(false);
    WorkOnFile(path, [path, imported, read] {
        summit::BookmarkImportOptions options;
        options.sqliteLibrary = "libsqlite3.so.0";
        // Folders of bookmark files are WebPositive's (air/OS).
        options.readBookmarkFile = [](const std::filesystem::path&, std::string&, std::string&) { return false; };
        std::string error;
        *read = summit::ReadImport(path, options, *imported, error);
        return *read || !error.empty() ? error : "Could not read bookmarks from that file.";
    }, [this, imported, read, told = std::move(told)](std::string error) {
        if (fQuitting)
            return;
        if (*read)
            error = addImportedBookmarks(*imported);
        told(error.empty() ? "Nothing to import." : error);
    });
}

std::string Browser::addImportedBookmarks(const summit::ImportedBookmarks& imported)
{
    bool changed = false;
    auto text = summit::importing::StoreBookmarks(fProfile, imported, changed);
    if (changed) {
        saveProfile();
        bookmarksEdited();
        if (fPages)
            fPages->refresh(summit::kHistoryPage);
    }
    return text;
}

namespace {
// The window still open with this id (a file dialog outlives nothing else).
Window* LiveWindow(Browser& browser, uint64_t id)
{
    for (auto& window : browser.windows())
        if (window->id() == id)
            return window.get();
    return nullptr;
}
} // namespace

Browser::Paper Browser::defaultPaper()
{
    Paper paper;
    // glibc's LC_PAPER, in millimetres: US Letter where the locale says so.
#ifdef _NL_PAPER_WIDTH
    const auto width = static_cast<int>(reinterpret_cast<intptr_t>(nl_langinfo(_NL_PAPER_WIDTH)));
    const auto height = static_cast<int>(reinterpret_cast<intptr_t>(nl_langinfo(_NL_PAPER_HEIGHT)));
    if (width == 216 && height == 279) {
        paper.width = 612;
        paper.height = 792;
    }
#endif
    return paper;
}

void Browser::pagePaper(Tab& tab, std::function<void(Tab&, const Paper&, bool)> done)
{
    if (!tab.view()) return;
    struct Request {
        Browser* browser;
        uint64_t id;
        std::string url;
        std::function<void(Tab&, const Paper&, bool)> done;
    };
    auto* request = new Request { this, tab.id(), tab.url(), std::move(done) };
    webkit_web_view_evaluate_javascript(tab.view(), printing::kPaperScript, -1, HeldWorld("summit-print-paper"), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Request> request(static_cast<Request*>(data));
            auto* view = WEBKIT_WEB_VIEW(object);
            g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(view, result, nullptr);
            g_autofree char* hint = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
            Paper paper = defaultPaper();
            const bool suggested = hint && printing::ApplySize(hint, paper);
            for (auto& window : request->browser->windows()) {
                auto* tab = window->find(request->id);
                if (tab && tab->view() == view && tab->url() == request->url) {
                    request->done(*tab, paper, suggested);
                    return;
                }
            }
        }, request);
}

void Browser::printTab(Tab& tab, uint64_t frame)
{
    // window.print() can be waiting in another frame. Do not ask the
    // top-level page for its paper or wait on a script that is blocked.
    if (frame) {
        if (auto* delegate = tab.window().delegate()) delegate->printTab(tab, frame, 0, 0);
        return;
    }
    pagePaper(tab, [](Tab& tab, const Paper& paper, bool suggested) {
        if (auto* delegate = tab.window().delegate())
            delegate->printTab(tab, 0, suggested ? paper.width : 0, suggested ? paper.height : 0);
    });
}

void Browser::printToPDF(Tab& tab, uint64_t frame, const Paper& paper, bool backgrounds, std::function<void(std::string, unsigned)> done)
{
    if (!tab.fView) {
        done({}, 0);
        return;
    }
    auto* callback = new std::function<void(std::string, unsigned)>(std::move(done));
    webkit_summit_web_view_print_to_pdf(tab.fView, frame, paper.width, paper.height, paper.top, paper.right, paper.bottom, paper.left, backgrounds,
        +[](GBytes* pdf, guint pages, gpointer data) {
            std::unique_ptr<std::function<void(std::string, unsigned)>> done(static_cast<std::function<void(std::string, unsigned)>*>(data));
            gsize size = 0;
            const auto* bytes = pdf ? static_cast<const char*>(g_bytes_get_data(pdf, &size)) : nullptr;
            (*done)(bytes ? std::string(bytes, size) : std::string(), pages);
        }, callback);
}

void Browser::savePageAsPDF(Window& window)
{
    auto* tab = window.selected();
    if (!tab || !window.fDelegate)
        return;
    const uint64_t windowID = window.id(), tabID = tab->id();
    std::string name = tab->fTitle.empty() ? std::string("page") : tab->fTitle;
    for (char& c : name)
        if (c == '/' || c == '\\' || c == ':')
            c = '-';
    window.fDelegate->chooseFile("Save as PDF", true, name.substr(0, 100) + ".pdf", [this, windowID, tabID](const std::string& path) {
        auto* window = LiveWindow(*this, windowID);
        Tab* tab = window ? window->find(tabID) : nullptr;
        if (!tab || path.empty())
            return;
        pagePaper(*tab, [this, windowID, path](Tab& tab, const Paper& paper, bool) {
            printToPDF(tab, 0, paper, true, [this, windowID, path](std::string pdf, unsigned pages) {
                auto* window = LiveWindow(*this, windowID);
                std::string message;
                if (pdf.empty())
                    message = "The page could not be made into a PDF.";
                else {
                    std::ofstream file(path, std::ios::binary | std::ios::trunc);
                    file << pdf;
                    message = file.flush() ? "Saved " + std::to_string(pages) + (pages == 1 ? " page to " : " pages to ") + path + "."
                                           : "Could not write " + path + ": " + std::strerror(errno);
                }
                if (window && window->fDelegate)
                    window->fDelegate->notice(message);
            });
        });
    }, tab->unrecorded());
}

void Browser::savePageIn(Window& window)
{
    auto* tab = window.selected();
    if (!tab || !tab->fView || !window.fDelegate)
        return;
    WebKitWebResource* resource = webkit_web_view_get_main_resource(tab->fView);
    WebKitURIResponse* response = resource ? webkit_web_resource_get_response(resource) : nullptr;
    const char* mime = response ? webkit_uri_response_get_mime_type(response) : nullptr;
    const std::string type = mime ? mime : "";
    if (type != "text/html" && type != "application/xhtml+xml") {
        noteUserGesture();
        startFile(fileIn(*tab, tab->fUrl));
        return;
    }
    const uint64_t windowID = window.id(), tabID = tab->id();
    std::string name = tab->fTitle.empty() ? std::string("page") : tab->fTitle;
    for (char& c : name)
        if (c == '/' || c == '\\' || c == ':')
            c = '-';
    window.fDelegate->chooseFile("Save Page As (.mhtml: Web Archive, .html: page source, .txt: text)", true, name.substr(0, 100) + ".mhtml",
        [this, windowID, tabID](const std::string& path) {
            auto* window = LiveWindow(*this, windowID);
            Tab* tab = window ? window->find(tabID) : nullptr;
            if (!tab || !tab->fView || path.empty())
                return;
            auto lower = path;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
            auto endsWith = [&](const char* suffix) {
                const size_t length = std::strlen(suffix);
                return lower.size() >= length && lower.compare(lower.size() - length, length, suffix) == 0;
            };
            struct Saving {
                Browser* browser;
                uint64_t window;
                std::string path;
            };
            auto finish = [](Saving& saving, const std::string& message) {
                if (auto* window = LiveWindow(*saving.browser, saving.window); window && window->fDelegate)
                    window->fDelegate->notice(message);
            };
            auto* saving = new Saving { this, windowID, path };
            if (endsWith(".txt")) {
                // The text, as air/OS's Text format: what the page shows.
                webkit_web_view_evaluate_javascript(tab->fView, "document.body ? document.body.innerText : ''", -1, HeldWorld("summit-text"), nullptr, nullptr,
                    +[](GObject* object, GAsyncResult* result, gpointer data) {
                        std::unique_ptr<Saving> saving(static_cast<Saving*>(data));
                        JSCValue* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, nullptr);
                        gchar* text = value && jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
                        const std::string content = text ? text : "";
                        g_free(text);
                        if (value)
                            g_object_unref(value);
                        std::ofstream file(saving->path, std::ios::binary | std::ios::trunc);
                        file << content;
                        const std::string message = file.flush() ? "Saved " + saving->path + "." : "Could not write " + saving->path + ": " + std::strerror(errno);
                        if (auto* window = LiveWindow(*saving->browser, saving->window); window && window->fDelegate)
                            window->fDelegate->notice(message);
                    }, saving);
            } else if (endsWith(".html") || endsWith(".htm")) {
                // The page's source as it came, as View Page Source shows it.
                WebKitWebResource* resource = webkit_web_view_get_main_resource(tab->fView);
                if (!resource) {
                    finish(*saving, "This page has no source to save.");
                    delete saving;
                    return;
                }
                webkit_web_resource_get_data(resource, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
                    std::unique_ptr<Saving> saving(static_cast<Saving*>(data));
                    gsize length = 0;
                    guchar* bytes = webkit_web_resource_get_data_finish(WEBKIT_WEB_RESOURCE(object), result, &length, nullptr);
                    std::ofstream file(saving->path, std::ios::binary | std::ios::trunc);
                    if (bytes)
                        file.write(reinterpret_cast<const char*>(bytes), static_cast<std::streamsize>(length));
                    g_free(bytes);
                    const std::string message = bytes && file.flush() ? "Saved " + saving->path + "." : "Could not save the page's source.";
                    if (auto* window = LiveWindow(*saving->browser, saving->window); window && window->fDelegate)
                        window->fDelegate->notice(message);
                }, saving);
            } else {
                // A Web Archive: the page and what it shows, in one MHTML file.
                GFile* file = g_file_new_for_path(path.c_str());
                webkit_web_view_save_to_file(tab->fView, file, WEBKIT_SAVE_MODE_MHTML, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
                    std::unique_ptr<Saving> saving(static_cast<Saving*>(data));
                    GError* error = nullptr;
                    const bool saved = webkit_web_view_save_to_file_finish(WEBKIT_WEB_VIEW(object), result, &error);
                    const std::string message = saved ? "Saved " + saving->path + "." : std::string("Could not save the page: ") + (error ? error->message : "");
                    g_clear_error(&error);
                    if (auto* window = LiveWindow(*saving->browser, saving->window); window && window->fDelegate)
                        window->fDelegate->notice(message);
                }, saving);
                g_object_unref(file);
            }
        }, tab->unrecorded());
}

void Browser::openFileIn(Window& window)
{
    if (!window.fDelegate)
        return;
    const uint64_t id = window.id();
    window.fDelegate->chooseFile("Open File", false, {}, [this, id](const std::string& path) {
        auto* window = LiveWindow(*this, id);
        if (!window || path.empty())
            return;
        g_autofree char* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
        if (uri)
            window->newTab(uri);
    });
}

void Browser::importBookmarksIn(Window& window)
{
    if (!window.fDelegate)
        return;
    const uint64_t id = window.id();
    window.fDelegate->chooseFile("Import Bookmarks and History", false, {}, [this, id](const std::string& path) {
        auto* window = LiveWindow(*this, id);
        if (!window || path.empty())
            return;
        importBookmarks(path, [this, id](std::string message) { tell(id, message); });
    });
}

void Browser::exportBookmarksIn(Window& window)
{
    if (!window.fDelegate)
        return;
    const uint64_t id = window.id();
    window.fDelegate->chooseFile("Export Bookmarks", true, "bookmarks.html", [this, id](const std::string& path) {
        auto* window = LiveWindow(*this, id);
        if (!window || path.empty())
            return;
        exportBookmarks(path, [this, id](std::string message) { tell(id, message); });
    });
}

void Browser::exportBookmarks(const std::string& path, std::function<void(std::string)> told)
{
    // As they are now, whatever is changed while the file is written.
    auto html = std::make_shared<std::string>(summit::WriteNetscapeBookmarks(fProfile.bookmarks));
    const size_t count = fProfile.bookmarks.Count();
    WorkOnFile(path, [path, html, count] {
        if (const auto error = WriteWholeFile(path, *html); !error.empty())
            return "Could not export the bookmarks: " + error;
        return "Exported " + std::to_string(count) + (count == 1 ? " bookmark to " : " bookmarks to ") + std::filesystem::path(path).filename().string() + ".";
    }, std::move(told));
}

void Browser::tell(uint64_t id, const std::string& message)
{
    Window* window = LiveWindow(*this, id);
    if (!window || !window->fDelegate)
        window = fFocused;
    if (!window || !window->fDelegate) {
        window = nullptr;
        for (auto& other : fWindows)
            if (other->fDelegate)
                window = other.get();
    }
    if (window)
        window->fDelegate->notice(message);
    else
        desktopNotification("Summit", message, "OK", [] { });
}

void Browser::bookmarksEdited(bool byExtension)
{
    updateFamiliarHosts();
    for (auto& window : fWindows) {
        if (window->fDelegate)
            window->fDelegate->bookmarksChanged();
    }
    if (!byExtension && fExtensions)
        fExtensions->bookmarksChanged();
    if (fPages)
        fPages->refresh(summit::kBookmarksPage);
}

namespace {
// The largest icon that fits, else scale down the smallest.
Icon BestIcon(WebKitImageList* icons, int limit)
{
    Icon icon;
    if (!icons)
        return icon;
    WebKitImage* best = nullptr;
    for (guint i = 0; i < webkit_image_list_get_length(icons); ++i) {
        WebKitImage* image = webkit_image_list_get(icons, i);
        int size = std::max(webkit_image_get_width(image), webkit_image_get_height(image));
        if (!best)
            best = image;
        else {
            int bestSize = std::max(webkit_image_get_width(best), webkit_image_get_height(best));
            if ((size <= limit && (bestSize > limit || size > bestSize)) || (bestSize > limit && size < bestSize))
                best = image;
        }
    }
    if (!best)
        return icon;
    // The image's own bytes (transfer none): unreferencing them freed them
    // under the image, which later unreferenced them again (#561).
    GBytes* bytes = webkit_image_as_bytes(best);
    if (!bytes)
        return icon;
    gsize size = 0;
    auto* data = static_cast<const uint8_t*>(g_bytes_get_data(bytes, &size));
    return FitIcon(data, size, webkit_image_get_width(best), webkit_image_get_height(best),
        webkit_image_get_stride(best), limit);
}
}

void Browser::updateIcon(Tab& tab)
{
    tab.fIcon = {};
    if (!tab.fView)
        return;
    tab.fIcon = BestIcon(webkit_web_view_get_page_icons(tab.fView), 64);
    // The bar uses the normal session's database. Never fill its cache
    // from a private window, an off-the-record visit or a container.
    if (!tab.unrecorded() && !tab.fContainer) {
        if (auto icon = fSiteIcons->Fill(tab.fUrl, tab.fIcon))
            siteIconArrived(tab.fUrl, *icon);
    }
}

void Browser::loadSiteIcons()
{
    fSiteIcons->Restart();
    fIconsWanted.children.clear();
    if (bookmarksBarShown())
        fIconsWanted.children = fProfile.bookmarks.Bar().children;
    // Pins that are not loaded show their site's icon too: as many as the
    // cache holds.
    for (const auto& placed : fPlacedPins) {
        if (fIconsWanted.children.size() >= BookmarkIcons::kEntries)
            break;
        if (const auto& pin = placed.pin; !pin.folder) {
            fIconsWanted.children.emplace_back();
            fIconsWanted.children.back().url = pin.url;
        }
    }
    requestSiteIcons();
}

void Browser::requestSiteIcons()
{
    if (fQuitting || !fSession || fIconsWanted.children.empty())
        return;
    auto* database = webkit_website_data_manager_get_favicon_database(webkit_network_session_get_website_data_manager(fSession));
    if (!database)
        return;
    struct Asked {
        Browser* browser;
        std::weak_ptr<BookmarkIcons> cache;
        BookmarkIcons::Request request;
    };
    while (auto request = fSiteIcons->Next(fIconsWanted)) {
        auto* asked = new Asked { this, fSiteIcons, std::move(*request) };
        webkit_favicon_database_get_page_icons(database, asked->request.url.c_str(), nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Asked> asked(static_cast<Asked*>(data));
            WebKitImageList* icons = webkit_favicon_database_get_page_icons_finish(WEBKIT_FAVICON_DATABASE(source), result, nullptr);
            auto image = BestIcon(icons, BookmarkIcons::kSize);
            if (icons)
                webkit_image_list_unref(icons);
            auto cache = asked->cache.lock();
            if (!cache)
                return;
            if (auto icon = cache->Finish(asked->request, std::move(image)))
                asked->browser->siteIconArrived(asked->request.url, *icon);
            asked->browser->requestSiteIcons();
        }, asked);
    }
}

void Browser::siteIconArrived(const std::string& url, const Icon& icon)
{
    // Rebuilding the bar on each arrival would keep looking up evicted
    // entries on a bar larger than the cache.
    for (auto& window : fWindows) {
        // A pin's tab that has not loaded.
        for (auto& tab : window->fTabs)
            if (tab->fPinned && !tab->fPinID.empty() && !tab->fView && tab->fIcon.empty() && tab->fUrl == url) {
                tab->fIcon = icon;
                if (window->delegate())
                    window->delegate()->tabChanged(*tab, IconChanged);
            }
        if (window->delegate())
            window->delegate()->siteIconChanged(url, icon);
    }
}

std::string Browser::dropOnBookmarksBar(int64_t id, const std::string& url, const std::string& title, int64_t folder, size_t index)
{
    int64_t moving = id;
    if (!moving) {
        if (!summit::IsBookmarkableURL(url))
            return "This page cannot be bookmarked.";
        if (const auto* existing = fProfile.bookmarks.FindURL(url))
            moving = existing->id;
    }
    if (moving) {
        if (!fProfile.bookmarks.Move(moving, folder, index))
            return {};
    } else {
        summit::PageRecord page;
        page.url = url;
        page.title = title.empty() ? url : title;
        if (!fProfile.bookmarks.Add(page, folder, index, std::time(nullptr)))
            return "Summit's bookmarks are full.";
    }
    saveProfile();
    bookmarksEdited();
    return {};
}

// A proxy that opens no connection to an https site says so with an error of
// its own (502, 403), which libsoup gives as the site's answer, without
// headers or text. A site can answer like that too, so the decision waits for
// whether the page goes through a proxy at all.
bool Browser::refusedByProxy(Tab& tab, WebKitPolicyDecision* decision)
{
    auto* response = webkit_response_policy_decision_get_response(WEBKIT_RESPONSE_POLICY_DECISION(decision));
    const char* uri = response ? webkit_uri_response_get_uri(response) : nullptr;
    auto* of = session(tab);
    if (!uri || !of || tab.isTor() || of == fTorSession || webkit_uri_response_get_status_code(response) < 400 || g_ascii_strncasecmp(uri, "https://", 8))
        return false;
    if (auto* headers = webkit_uri_response_get_http_headers(response)) {
        SoupMessageHeadersIter each;
        const char *name, *value;
        soup_message_headers_iter_init(&each, headers);
        if (soup_message_headers_iter_next(&each, &name, &value))
            return false;
    }
    // Ignored when the tab goes somewhere else first.
    struct Waiting {
        WebKitPolicyDecision* decision;
        ~Waiting()
        {
            if (decision)
                webkit_policy_decision_ignore(decision);
            g_clear_object(&decision);
        }
    };
    auto waiting = std::make_shared<Waiting>(WEBKIT_POLICY_DECISION(g_object_ref(decision)));
    tab.fProxyAttempt = RequestRoute(proxyChoice(of), { }).askProxy(uri,
        [id = tab.id(), url = std::string(uri), waiting](RequestRoute::ProxyReach reach) {
            if (reach == RequestRoute::ProxyReach::None) {
                webkit_policy_decision_use(waiting->decision);
                g_clear_object(&waiting->decision);
                return;
            }
            auto& browser = shared();
            auto* tab = browser.fQuitting ? nullptr : browser.findTab(id);
            if (!tab || !tab->fView)
                return;
            // It did answer, whatever it does now.
            g_autoptr(GError) error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_PROXY_FAILED, "");
            browser.showLoadError(*tab, url.c_str(), error, true, RequestRoute::ProxyReach::Answers);
        });
    return true;
}

void Browser::showProxyPage(Tab& tab, const std::string& url)
{
    const auto text = summit::DescribeLoadFailure(summit::LoadFailure::Proxy, url, "");
    std::vector<std::string> paragraphs { text.explanation };
    if (session(tab) == fPrivateSession && fProfile.OwnPrivateProxy()) {
        const auto& proxy = fProfile.privateProxy;
        const auto& used = !proxy.http.empty() ? proxy.http : proxy.socks;
        paragraphs.push_back(used.empty() ? "Private windows have a proxy of their own, but none is filled in."
                                          : "Private windows have a proxy of their own: " + used + ".");
    }
    showWarningPage(tab, url, text.title, paragraphs, "network-settings", "Network Settings", "load-again", "Try Again");
}

void Browser::showLoadError(Tab& tab, const char* uri, GError* error, bool scriptAsked, std::optional<RequestRoute::ProxyReach> proxy)
{
    std::string domain = g_quark_to_string(error->domain);
    if (summit::IsMediaTakeover(domain, error->code))
        return;
    summit::LoadFailure failure = summit::LoadFailure::Other;
    if (error->domain == WEBKIT_NETWORK_ERROR) {
        if (error->code == WEBKIT_NETWORK_ERROR_CANCELLED)
            return;
    }
    if (error->domain == WEBKIT_POLICY_ERROR || error->domain == WEBKIT_DOWNLOAD_ERROR)
        return;
    if (error->domain == G_RESOLVER_ERROR)
        failure = Online() ? summit::LoadFailure::HostNotFound : summit::LoadFailure::Offline;
    else if (error->domain == G_IO_ERROR) {
        switch (error->code) {
        case G_IO_ERROR_CONNECTION_REFUSED:
            failure = Online() ? summit::LoadFailure::Refused : summit::LoadFailure::Offline;
            break;
        case G_IO_ERROR_TIMED_OUT:
            failure = summit::LoadFailure::TimedOut;
            break;
        case G_IO_ERROR_CONNECTION_CLOSED: // also G_IO_ERROR_BROKEN_PIPE
            failure = summit::LoadFailure::Reset;
            break;
        case G_IO_ERROR_HOST_UNREACHABLE:
        case G_IO_ERROR_NETWORK_UNREACHABLE:
            failure = summit::LoadFailure::Offline;
            break;
        case G_IO_ERROR_PROXY_FAILED:
        case G_IO_ERROR_PROXY_AUTH_FAILED:
        case G_IO_ERROR_PROXY_NEED_AUTH:
        case G_IO_ERROR_PROXY_NOT_ALLOWED:
            failure = summit::LoadFailure::ByProxy;
            break;
        case G_IO_ERROR_CANCELLED:
            return;
        default:
            break;
        }
    } else if (error->domain == G_TLS_ERROR)
        failure = summit::LoadFailure::Secure;
    else
        failure = summit::ClassifyLoadFailure(domain, error->code);
    if (failure == summit::LoadFailure::None)
        return;
    // What the page's buttons load. The checks below are about the address that failed.
    const std::string again = uri ? summit::AddressToTryAgain(tab.fAskedUrl, uri) : std::string();
    // The network lock (#419) stopped it: say so, and offer to go on.
    if (!fNetworkPaused.empty() && !tab.isTor() && uri) {
        showWarningPage(tab, again, "Loading is paused", { fNetworkPaused,
            "Connect the VPN again and reload, or load pages without it until it is back." }, "vpn-continue", "Load Without VPN");
        return;
    }
    // The desktop's proxy script is not there, so nothing goes out.
    if (uri && Online() && stoppedByScript(session(tab))) {
        showScriptPage(tab, again);
        return;
    }
    // Or it is there and has an error for this address. Only the library knows.
    if (auto* of = session(tab); uri && !scriptAsked && failure != summit::LoadFailure::Secure && of != fTorSession
        && DesktopScript::shared().decides(of && of == fPrivateSession) && proxyChoice(of) == ProxyChoice()) {
        struct Asked {
            uint64_t tab;
            std::string uri;
            GError* error;
            ~Asked() { g_error_free(error); }
        };
        g_proxy_resolver_lookup_async(g_proxy_resolver_get_default(), uri, nullptr, +[](GObject* resolver, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Asked> asked(static_cast<Asked*>(data));
            g_auto(GStrv) proxies = g_proxy_resolver_lookup_finish(G_PROXY_RESOLVER(resolver), result, nullptr);
            auto& browser = shared();
            auto* tab = browser.fQuitting ? nullptr : browser.findTab(asked->tab);
            // Unless it goes somewhere else by now.
            if (!tab || !tab->fView || tab->fLoading)
                return;
            if (proxies && proxies[0] && !std::strcmp(proxies[0], summit::network::kProxyScriptError))
                browser.showScriptPage(*tab, summit::AddressToTryAgain(tab->fAskedUrl, asked->uri), true);
            else
                browser.showLoadError(*tab, asked->uri.c_str(), asked->error, true);
        }, new Asked { tab.id(), uri, g_error_copy(error) });
        return;
    }
    // No connection: to the site, or to the proxy already (#923)? Asked before
    // the HTTPS-Only page, whose http address would go the same way.
    if (auto* of = session(tab); uri && !proxy && Online() && !tab.isTor() && of != fTorSession
        && (error->domain == G_RESOLVER_ERROR || error->domain == G_IO_ERROR) && failure != summit::LoadFailure::Reset) {
        // Tab::fProxyAttempt: stopped when the tab goes somewhere else.
        tab.fProxyAttempt = RequestRoute(proxyChoice(of), { }).askProxy(uri,
            [id = tab.id(), url = std::string(uri), error = std::shared_ptr<GError>(g_error_copy(error), g_error_free)](RequestRoute::ProxyReach reach) {
                auto& browser = shared();
                auto* tab = browser.fQuitting ? nullptr : browser.findTab(id);
                if (!tab || !tab->fView)
                    return;
                browser.showLoadError(*tab, url.c_str(), error.get(), true, reach);
            });
        return;
    }
    if (proxy == RequestRoute::ProxyReach::Down) {
        showProxyPage(tab, again);
        return;
    }
    if (proxy == RequestRoute::ProxyReach::Answers && (failure == summit::LoadFailure::Refused || failure == summit::LoadFailure::Offline))
        failure = summit::LoadFailure::ByProxy;
    // Its proxy is Tor's, not one the person set.
    if (failure == summit::LoadFailure::ByProxy && tab.isTor())
        failure = summit::LoadFailure::Refused;
    auto text = summit::DescribeLoadFailure(failure, uri, error->message);
    // An onion site outside Tor windows (refused before any name lookup):
    // "Open in a Tor Window".
    if (failure == summit::LoadFailure::Onion && uri && !tab.isTor()) {
        tab.fBlockedOnion = uri;
        showWarningPage(tab, uri, text.title, { text.explanation }, "tor", "Open in a Tor Window");
        return;
    }
    // HTTPS-Only's https address failed (not its certificate: that is the
    // certificate warning): the HTTPS-Only page.
    if (uri && !tab.fHttpsOnlyURL.empty() && tab.fHttpsOnlyURL == uri) {
        tab.fHttpsOnlyURL.clear();
        failure = summit::LoadFailure::HttpsOnly;
        text = summit::DescribeLoadFailure(failure, uri, "");
    }
    if (failure == summit::LoadFailure::HttpsOnly && uri) {
        // HTTPS-Only (#343): the page offers the http address, which then
        // loads on the site until Summit quits (as air/OS's Continue), in a
        // Tor window until the last one closes.
        std::string http = uri;
        if (!g_ascii_strncasecmp(http.c_str(), "https://", 8))
            http = "http://" + http.substr(8);
        showWarningPage(tab, http, text.title, { text.explanation }, "http", "Continue to the http Page");
        return;
    }
    // Typed without a scheme, and https because the host has had it (#1016).
    if (uri && !tab.fHttpOffer.empty() && summit::AddressToTryAgain(tab.fHttpOffer, uri) == tab.fHttpOffer) {
        showWarningPage(tab, uri, text.title, { text.explanation, summit::KnownSecureText(WebHost(uri)) },
            "load-http", "Continue to the http Page", "load-again", "Try Again");
        return;
    }
    // Continue came back as https (#1016): the site demands it.
    if (uri && !tab.fHttpContinued.empty() && tab.fHttpContinued != uri && summit::AddressToTryAgain(tab.fHttpContinued, uri) == tab.fHttpContinued)
        text.explanation += " " + summit::DemandsSecureText(WebHost(uri));
    std::string html = ErrorPageHtml(text.title, text.explanation);
    loadErrorPage(tab, html, uri ? again.c_str() : nullptr);
}

void Browser::loadErrorPage(Tab& tab, const std::string& html, const char* uri)
{
    if (!tab.fView)
        return;
    tab.fErrorPageComes = uri ? uri : "";
    webkit_web_view_load_alternate_html(tab.fView, nameSettings(html).c_str(), uri, uri);
}

std::string Browser::nameSettings(std::string text) const
{
    constexpr std::string_view kName = "Preferences";
    if (preferencesName != kName)
        for (size_t at = 0; (at = text.find("Preferences ›", at)) != std::string::npos; at += preferencesName.size())
            text.replace(at, kName.size(), preferencesName);
    return text;
}

void Browser::showWarningPage(Tab& tab, const std::string& url, const std::string& title, const std::vector<std::string>& paragraphs,
    const std::string& continueAction, const std::string& continueLabel, const std::string& firstAction, const std::string& firstLabel)
{
    if (!tab.fView)
        return;
    // A token no page knows: the page's links act only in this tab, for this page.
    std::random_device random;
    char token[33];
    snprintf(token, sizeof(token), "%08x%08x%08x%08x", random(), random(), random(), random());
    tab.fSafetyURL = url;
    tab.fSafetyToken = token;
    tab.fSafetyList.clear();
    tab.fWarningCertificate = nullptr;
    tab.fWarningHost.clear();
    std::string html = WarningPageHtml(title, paragraphs, url, tab.fSafetyToken, continueAction, continueLabel, firstAction, firstLabel);
    loadSafetyPage(tab, html, url.c_str());
}

std::string Browser::webSite(const std::string& url)
{
    return WebHost(url).empty() ? std::string() : summit::RegistrableDomain(url);
}

void Browser::noteUserGesture(WPEView* view)
{
    ++fGestures;
    for (auto& window : fWindows) {
        for (auto& tab : window->tabs()) {
            if (tab->fView && !tab->unrecorded() && webkit_web_view_get_wpe_view(tab->fView) == view) {
                tab->fByForgetting.Used();
                fProtections->interacted(tab->fUrl);
                return;
            }
        }
    }
}

void Browser::forgetSiteData(const std::string& site)
{
    // Data goes by site, also when only a host is named: not the whole site's
    // for one of its hosts (what is bounced through is noted by site).
    if (!site.empty() && summit::RegistrableDomain(site) == site)
        clearWebsiteData(WEBKIT_WEBSITE_DATA_ALL, { }, { site }, nullptr);
}

bool Browser::siteScriptsOff(const std::string& url) const
{
    const std::string site = WebHost(url).empty() ? std::string() : summit::CrossSiteCookieSite(url);
    return !site.empty() && fProfile.ShieldChoices(site).shields.scriptsOff;
}

bool Browser::siteHttpsOnly(const std::string& url) const
{
    const std::string site = WebHost(url).empty() ? std::string() : summit::CrossSiteCookieSite(url);
    if (site.empty())
        return false;
    const auto shields = fProfile.ShieldChoices(site).shields;
    return shields.httpsOnly || (fProfile.httpsOnly && !shields.httpsOnlyOff);
}

summit::BrowsingKind Browser::kindOf(const Tab& tab)
{
    return summit::BrowsingKindOf(tab.unrecorded(), tab.isTor());
}

summit::BrowsingKind Browser::kindOf(WebKitNetworkSession* session)
{
    return summit::BrowsingKindOf(madeAs(session, SessionKind::Private) || madeAs(session, SessionKind::OffTheRecord), madeAs(session, SessionKind::Tor));
}

bool Browser::kindOpen(summit::BrowsingKind kind) const
{
    for (const auto& window : fWindows) {
        if (summit::BrowsingKindOf(window->isPrivate(), window->isTor()) == kind)
            return true;
    }
    return kind == summit::BrowsingKind::Private && !offTheRecordSessions().empty();
}

void Browser::forgetAnswersUnlessOpen(summit::BrowsingKind kind)
{
    if (kindOpen(kind))
        return;
    fHttpsOnly.WindowsClosed(kind);
    if (fSafeBrowsing)
        fSafeBrowsing->windowsClosed(kind);
    summit::ContentBlockerService::Shared().WindowsClosed(kind);
    fDownloadSites.WindowsClosed(kind);
    fHeldDownloads.WindowsClosed(kind);
}

bool Browser::siteHttpsOnly(const Tab& tab) const
{
    return tab.isTor() || siteHttpsOnly(tab.fUrl);
}

bool Browser::siteHttpContinued(const Tab& tab) const
{
    return !WebHost(tab.fUrl).empty() && fHttpsOnly.Allowed(tab.fUrl, kindOf(tab));
}

std::optional<std::string> Browser::httpsOnlyAddress(const Tab& tab, const std::string& url) const
{
    // HTTPS-First is the engine's (SummitWebPagePreferences: every http
    // address is tried over https first, http when that fails). HTTPS-Only
    // sends the page to the https address itself, which has no fallback:
    // when it fails, the HTTPS-Only page offers the http one.
    return fHttpsOnly.AddressInstead(url, kindOf(tab), !tab.isTor() && siteHttpsOnly(url));
}

bool Browser::applySitePolicies(Tab& tab, WebKitPolicyDecision* decision, const char* url, const char* method)
{
    if (!tab.fView)
        return false;
    const bool web = !WebHost(url).empty();
    tab.fAskedUrl = web ? url : "";
    if (tab.fHttpsOnlyURL != url)
        tab.fHttpsOnlyURL.clear();
    // HTTPS-Only (#343): an http address of the site goes over https (a
    // redirect to one too). A form is asked about while it is held, as its
    // data is lost otherwise (#1018); where nobody can be asked it is not sent.
    // A site whose https address leads back to http ends at the same page.
    if (auto secure = web ? httpsOnlyAddress(tab, url) : std::nullopt) {
        const std::string entered = tab.fAddress.DecidedEntered() ? tab.fAddress.EnteredAddress() : std::string();
        if (method && strcmp(method, "GET") && askToSendFormOverHttp(tab, decision, url, method))
            return true;
        webkit_policy_decision_ignore(decision);
        if ((method && strcmp(method, "GET")) || !tab.fHttpsOnlyRounds.Another(*secure)) {
            auto text = summit::DescribeLoadFailure(summit::LoadFailure::HttpsOnly, url, "");
            showWarningPage(tab, url, text.title, { text.explanation }, "http", "Continue to the http Page");
            return true;
        }
        if (!tab.isTor() || log::Names())
            g_message("Summit: https-only: %s goes over https", log::Site(summit::CrossSiteCookieSite(url)));
        tab.fHttpsOnlyURL = *secure;
        tab.fFilteredNavigation = *secure;
        tab.fFilteredUserStarted = false;
        loadIn(tab, *secure, entered, true);
        return true;
    }
    // Scripts: the page's settings before it loads (a page of Summit's own
    // or an extension's keeps the settings it has).
    WebKitSettings* current = webkit_web_view_get_settings(tab.fView);
    if (isPageSettings(current) || (tab.fResponsiveSettings && current == tab.fResponsiveSettings.get())) {
        WebKitSettings* wanted = pageSettings(tab, web && siteScriptsOff(url));
        if (wanted != current)
            webkit_web_view_set_settings(tab.fView, wanted);
    }
    if (!web)
        return false;
    // The page's website policies as Preferences say now (GPC, autoplay,
    // the site's user agent).
    WebKitWebsitePolicies* policies = websitePolicies(tab.isTor(), url, tab.unrecorded());
    webkit_policy_decision_use_with_policies(decision, policies);
    g_object_unref(policies);
    return true;
}

std::optional<summit::ContentBlockerService::PageBlock> Browser::pageBlock(const Tab& tab, const std::string& address) const
{
    if (!fProtections->blockerAvailable())
        return std::nullopt;
    const auto choices = fProfile.ShieldChoices(summit::CrossSiteCookieSite(address));
    if (choices.shields.off || choices.shields.compatibility || choices.blockerOff)
        return std::nullopt;
    auto block = summit::ContentBlockerService::Shared().PageBlockedBy(address, kindOf(tab));
    return block.empty() ? std::nullopt : std::optional(std::move(block));
}

bool Browser::stopBlockedPage(Tab& tab, const char* url, bool mainFrame)
{
    if (!url)
        return false;
    const std::string address = url;
    const bool unrecorded = tab.unrecorded() || tab.isTor();
    const auto found = pageBlock(tab, address);
    if (!found)
        return false;
    const auto& block = *found;
    g_message("Summit: content blocker stopped a %s (%s): %s", mainFrame ? "page" : "frame", log::Plain(block.list), log::Address(url));
    if (!tab.unrecorded() && block.dangerous)
        fProtections->recordDangerousBlocked();
    if (!mainFrame || !tab.fView) {
        // A frame is not loaded; the page stays, and its shield counts it.
        if (tab.fProtections.Add("page", address, block.list, "") && tab.window().delegate())
            tab.window().delegate()->tabChanged(tab, ProtectionsChanged);
        return true;
    }
    std::random_device random;
    char token[33];
    snprintf(token, sizeof(token), "%08x%08x%08x%08x", random(), random(), random(), random());
    tab.fSafetyURL = address;
    tab.fSafetyToken = token;
    tab.fSafetyList = block.list;
    std::string html = BlockedPageWarningPage(block, address, tab.fSafetyToken, unrecorded);
    loadSafetyPage(tab, html, url);
    return true;
}

summit::ContactQuestion Browser::questionBeforeContact(const Tab& tab, const std::string& url) const
{
    summit::ContactFacts facts;
    if (!tab.unrecorded() && tab.window().webApp().empty())
        facts.asksForOffTheRecord = [this](const std::string& address) { return offTheRecordListed(address); };
    facts.dangerous = [this, &tab](const std::string& address) { return fSafeBrowsing->check(address, kindOf(tab)) != summit::safebrowsing::Threat::None; };
    facts.blockedPage = [this, &tab](const std::string& address) { return pageBlock(tab, address).has_value(); };
    return summit::QuestionBeforeContact(url, facts);
}

// Whether the tab shows a question or a warning instead of the page. Asked
// where a tab loads an address, before the engine has it, and again for each
// navigation of the page.
bool Browser::askBeforeContact(Tab& tab, const std::string& url)
{
    switch (questionBeforeContact(tab, url)) {
    case summit::ContactQuestion::None:
        return false;
    case summit::ContactQuestion::OffTheRecord:
        askOffTheRecord(tab, url, "list");
        return true;
    case summit::ContactQuestion::Dangerous:
    case summit::ContactQuestion::BlockedPage:
        return stopDangerousNavigation(tab, url.c_str(), true);
    }
    return false;
}

bool Browser::stopDangerousNavigation(Tab& tab, const char* url, bool mainFrame)
{
    const auto threat = fSafeBrowsing->check(url, kindOf(tab));
    if (threat == summit::safebrowsing::Threat::None)
        return stopBlockedPage(tab, url, mainFrame);
    g_message("Summit: safe browsing stopped a %s (%s): %s", mainFrame ? "page" : "frame", log::Plain(summit::safebrowsing::ThreatName(threat)), log::Address(url));
    if (!tab.unrecorded())
        fProtections->recordDangerousBlocked();
    // A frame is not loaded; the page stays.
    if (!mainFrame || !tab.fView)
        return true;
    // A token no page knows: the warning's links act only in this tab, for this warning.
    std::random_device random;
    char token[33];
    snprintf(token, sizeof(token), "%08x%08x%08x%08x", random(), random(), random(), random());
    tab.fSafetyURL = url;
    tab.fSafetyToken = token;
    tab.fSafetyList.clear();
    std::string html = SafetyWarningPage(threat, url, tab.fSafetyToken);
    loadSafetyPage(tab, html, url);
    return true;
}

void Browser::loadSafetyPage(Tab& tab, const std::string& html, const char* url)
{
    std::string text = html;
    for (size_t at; !tab.fSafetyToken.empty() && (at = text.find(tab.fSafetyToken)) != std::string::npos;)
        text.erase(at, tab.fSafetyToken.size());
    // Reload and Try Again end where they began: the same page again would
    // only be one more step back. Back and Forward go to their own entry.
    if (tab.fSafetyShown && !tab.fSafetyComes && !tab.fHistoryLoad && text == tab.fSafetyText) {
        tab.fSafetyToken = tab.fSafetyTextToken;
        return;
    }
    tab.fSafetyText = std::move(text);
    tab.fSafetyTextToken = tab.fSafetyToken;
    tab.fSafetyComes = true;
    webkit_web_view_load_alternate_html(tab.fView, html.c_str(), url, kSafetyPage);
}

void Browser::safetyLink(Tab& tab, const std::string& link)
{
    const std::string prefix = std::string(kSafetyScheme) + ":";
    const size_t query = link.find("?token=");
    if (!tab.fSafetyShown || tab.fSafetyToken.empty() || query == std::string::npos || link.substr(query + 7) != tab.fSafetyToken || !tab.fView)
        return;
    const std::string action = link.substr(prefix.size(), query - prefix.size());
    const std::string url = tab.fSafetyURL;
    const std::string blockedList = std::exchange(tab.fSafetyList, std::string());
    auto certificate = std::exchange(tab.fWarningCertificate, nullptr);
    const std::string host = std::exchange(tab.fWarningHost, std::string());
    tab.fSafetyToken.clear();
    tab.fSafetyURL.clear();
    if (action == "http") {
        // HTTPS-Only's Continue: the site's http pages until Summit quits, or
        // in a private or a Tor window until the last one closes.
        fHttpsOnly.Allow(url, kindOf(tab));
        if (!tab.isTor() || log::Names())
            g_message("Summit: https-only: http allowed for %s until quit", log::Site(summit::CrossSiteCookieSite(url)));
        tab.fBrowserNavigation = url;
        loadIn(tab, url);
    } else if (action == "certificate" && certificate && !host.empty()) {
        // The certificate warning's Continue (#409): a normal window's choice
        // is kept for a week and applies to private windows too; a private
        // window's lasts as long as its session.
        const std::string sha256 = CertificateSha256(certificate.get());
        if (tab.isTor()) {
            // In the Tor session only, until the last Tor window closes.
            webkit_network_session_allow_tls_certificate_for_host(session(tab), certificate.get(), host.c_str());
            fAllowedCertificates[2].insert(host + " " + sha256);
            tab.fBrowserNavigation = url;
            loadIn(tab, url);
            return;
        }
        if (!tab.fPrivate) {
            gchar* subject = g_tls_certificate_get_subject_name(certificate.get());
            fProfile.TrustCertificate({ host, sha256, subject ? subject : "", static_cast<int64_t>(time(nullptr)) });
            g_free(subject);
            saveSoon();
        }
        for (bool isPrivate : { false, true }) {
            if (tab.fPrivate && !isPrivate)
                continue;
            if (auto* session = existingSession(isPrivate)) {
                webkit_network_session_allow_tls_certificate_for_host(session, certificate.get(), host.c_str());
                fAllowedCertificates[isPrivate].insert(host + " " + sha256);
            }
        }
        // The containers' sessions too: an exception is the profile's (#528).
        if (!tab.fPrivate) {
            for (auto& [id, session] : fContainerSessions) {
                webkit_network_session_allow_tls_certificate_for_host(session, certificate.get(), host.c_str());
                fAllowedContainerCertificates[id].insert(host + " " + sha256);
            }
        }
        g_message("Summit: certificate accepted for %s", log::Site(host));
        tab.fBrowserNavigation = url;
        loadIn(tab, url);
    } else if (action == "vpn-continue" && !fNetworkPaused.empty()) {
        // The network lock (#419): loading goes on without the VPN.
        continueWithoutVpn();
        tab.fBrowserNavigation = url;
        loadIn(tab, url);
    } else if (action == "load-http" && url.starts_with("https://")) {
        // The page of a host that has had https before (#1016).
        tab.fHttpOffer.clear();
        tab.fHttpContinued = "http://" + url.substr(8);
        tab.fBrowserNavigation = tab.fHttpContinued;
        loadIn(tab, tab.fHttpContinued);
    } else if (action == "load-again") {
        tab.fBrowserNavigation = url;
        loadIn(tab, url);
    } else if (action == "network-settings") {
        // The page and its buttons stay.
        tab.fSafetyURL = url;
        tab.fSafetyToken = link.substr(query + 7);
        if (preferencesOpener)
            preferencesOpener("network");
    } else if (action == "script-again" || action == "script-without") {
        // The tab loads when the script has answered (proxyScriptAnswered).
        // Until then the page and its buttons stay.
        tab.fWaitsForScript = tab.fSafetyURL = url;
        tab.fSafetyToken = link.substr(query + 7);
        if (action == "script-again")
            DesktopScript::shared().tryAgain();
        else
            DesktopScript::shared().loadWithout(session(tab) == fPrivateSession, tab.fScriptNoAnswer);
    } else if (action == "tor" && !tab.fBlockedOnion.empty()) {
        // An onion site outside Tor windows (#331): it opens in a Tor window.
        openInTorWindow(std::exchange(tab.fBlockedOnion, std::string()));
        if (webkit_web_view_can_go_back(tab.fView))
            StepIn(tab.fAddress, [&] { webkit_web_view_go_back(tab.fView); });
    } else if (action == "container-open" && tab.containerMissing()) {
        openWithoutContainer(tab);
    } else if (action == "container-close" && tab.containerMissing()) {
        tab.window().closeTabs({ tab.id() });
    } else if (action == "otr-visit" && tab.fOtrPrompt == url) {
        // Off the record (#345): the page in a session of its own.
        startOffTheRecord(tab, url);
    } else if (action == "otr-normally" && tab.fOtrPrompt == url) {
        // Not asked again for the host until Summit quits; the choice is
        // kept nowhere.
        tab.fOtrPrompt.clear();
        if (auto host = WebHost(url); !host.empty())
            fOtrVisitedNormally.insert(host);
        tab.fBrowserNavigation = url;
        loadIn(tab, url);
    } else if (action == "visit" && !blockedList.empty()) {
        // A page the filter lists block (#636): the site is not stopped
        // again, kept with the profile (a private window's until its
        // session ends), as on air/OS.
        summit::ContentBlockerService::Shared().SetPageAllowed(url, kindOf(tab));
        g_message("Summit: content blocker: visiting %s anyway", log::Address(url));
        tab.fBrowserNavigation = url;
        loadIn(tab, url);
    } else if (action == "visit") {
        // In windows of this kind: until Summit quits, or the last private or Tor one closes.
        fSafeBrowsing->allowURL(url, kindOf(tab));
        g_message("Summit: safe browsing: visiting %s anyway", log::Address(url));
        tab.fBrowserNavigation = url;
        loadIn(tab, url);
    } else if (action == "form") {
        // The form of a tab that returned without its page (#912): asks first.
        tab.fSafetyURL = url;
        tab.fSafetyToken = link.substr(query + 7);
        tab.fLoadStart = summit::LoadStart::Person;
        resendForm(tab);
    } else if (webkit_web_view_can_go_back(tab.fView))
        goBack(tab);
    else
        loadIn(tab, homeUrl());
}

bool Browser::holdFormResend(Tab& tab, WebKitPolicyDecision* decision, const std::string& url, bool mainFrame, const char* method)
{
    // The same step once more, while the question about it is open: it takes
    // the place of the one the engine has given up.
    if (tab.fFormQuestion && tab.fFormQuestion->mainFrame == mainFrame && tab.fFormQuestion->url == url) {
        auto* old = std::exchange(tab.fFormQuestion->decision, WEBKIT_POLICY_DECISION(g_object_ref(decision)));
        webkit_policy_decision_ignore(old);
        g_object_unref(old);
        return true;
    }
    Window& window = tab.window();
    summit::FormResendFacts facts;
    facts.start = tab.fLoadStart;
    facts.onScreen = window.onScreen(tab);
    facts.refused = tab.fFormRefused;
    facts.driven = fAutomation;
    for (const auto& other : window.tabs())
        facts.questionOpen |= other->fFormQuestion != nullptr;
    auto what = summit::BeforeFormIsSentAgain(facts);
    if (what == summit::FormResend::Send)
        return false;
    if (what == summit::FormResend::ShowTabAndAsk) {
        window.select(tab);
        if (!window.onScreen(tab))
            what = summit::FormResend::Refuse;
    }
    if (what == summit::FormResend::Refuse || !window.delegate()) {
        g_message("Summit: a form is not sent again: %s", summit::log::Address(url));
        const bool page = tab.fAddress.HasPage();
        // A tab that returned: its list, with the form, for the person's Reload.
        if (mainFrame && !page && !tab.fUnsentForm)
            tab.fUnsentForm = std::shared_ptr<WebKitWebViewSessionState>(webkit_web_view_get_session_state(tab.fView), webkit_web_view_session_state_unref);
        webkit_policy_decision_ignore(decision);
        if (!mainFrame)
            return true;
        tab.fLoadStart = summit::LoadStart::Page;
        if (page) {
            tab.fAddress.Idle();
            return true;
        }
        const auto text = summit::FormNotSent(url);
        tab.fUnsentFormComes = true;
        showWarningPage(tab, url, text.title, { text.text }, "form", text.confirm);
        return true;
    }
    auto question = std::make_shared<Tab::FormQuestion>();
    question->url = url;
    question->mainFrame = mainFrame;
    question->decision = WEBKIT_POLICY_DECISION(g_object_ref(decision));
    question->method = method ? method : "";
    tab.fFormQuestion = question;
    std::weak_ptr<Tab::FormQuestion> asked = question;
    auto close = window.delegate()->askToSendFormAgain(summit::AskToSendFormAgain(url), [this, id = tab.fId, asked](bool send) {
        Tab* tab = findTab(id);
        if (auto question = asked.lock(); question && tab && tab->fFormQuestion == question)
            answerFormQuestion(*tab, send);
    });
    question->close = std::move(close);
    return true;
}

bool Browser::askToSendFormOverHttp(Tab& tab, WebKitPolicyDecision* decision, const std::string& url, const char* method)
{
    auto& window = tab.window();
    if (!window.delegate() || !window.onScreen(tab) || fAutomation)
        return false;
    for (const auto& other : window.tabs())
        if (other->fFormQuestion)
            return false;
    // After a no, a page that sends its form again by itself is not asked about.
    if (WEBKIT_IS_NAVIGATION_POLICY_DECISION(decision) && tab.fFormRefused
        && !webkit_navigation_action_is_user_gesture(webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision)))) {
        webkit_policy_decision_ignore(decision);
        tab.fAddress.Idle();
        return true;
    }
    auto question = std::make_shared<Tab::FormQuestion>();
    question->url = url;
    question->decision = WEBKIT_POLICY_DECISION(g_object_ref(decision));
    question->method = method;
    question->overHttp = true;
    tab.fFormQuestion = question;
    std::weak_ptr<Tab::FormQuestion> asked = question;
    question->close = window.delegate()->askToSendFormAgain(summit::AskToSendFormOverHttp(url), [this, id = tab.fId, asked](bool send) {
        Tab* tab = findTab(id);
        if (auto question = asked.lock(); question && tab && tab->fFormQuestion == question)
            answerFormQuestion(*tab, send);
    });
    return true;
}

void Browser::answerFormQuestion(Tab& tab, bool send)
{
    auto question = std::exchange(tab.fFormQuestion, nullptr);
    if (!question)
        return;
    const bool person = tab.fLoadStart == summit::LoadStart::Person;
    tab.fFormRefused = !send;
    if (send && question->overHttp)
        fHttpsOnly.Allow(question->url, kindOf(tab));
    if (!send || !tab.fView || !tab.window().onScreen(tab)) {
        tab.fLoadStart = summit::LoadStart::Page;
        webkit_policy_decision_ignore(question->decision);
        if (question->mainFrame && tab.fView)
            tab.fAddress.Idle();
        g_message("Summit: a form is not sent%s: %s", question->overHttp ? " over http" : " again", person ? "cancelled" : "cancelled, the page wanted it");
    } else if (!question->mainFrame || !applySitePolicies(tab, question->decision, question->url.c_str(), question->method.c_str()))
        webkit_policy_decision_use(question->decision);
    g_object_unref(question->decision);
}

void Browser::dropFormQuestion(Tab& tab)
{
    auto question = std::exchange(tab.fFormQuestion, nullptr);
    if (!question)
        return;
    tab.fFormRefused = true;
    webkit_policy_decision_ignore(question->decision);
    g_object_unref(question->decision);
    if (question->close)
        question->close();
}

void Browser::resendForm(Tab& tab)
{
    if (!tab.fView || !tab.fUnsentForm)
        return;
    webkit_web_view_restore_session_state(tab.fView, tab.fUnsentForm.get());
    if (auto* item = webkit_back_forward_list_get_current_item(webkit_web_view_get_back_forward_list(tab.fView)))
        StepIn(tab.fAddress, [&] { webkit_web_view_go_to_back_forward_list_item(tab.fView, item); });
}

void Browser::certificateFailed(Tab& tab, const char* uri, GTlsCertificate* certificate, GTlsCertificateFlags errors)
{
    const std::string url = uri ? uri : "", host = WebHost(url);
    // A positive revocation or an issuance cutoff is final, even if a
    // different problem with this certificate was accepted earlier.
    constexpr unsigned distrusted = 1u << 25; // SoupNetworkSession::certificateDistrustedErrorSummit
    if (errors & (G_TLS_CERTIFICATE_REVOKED | distrusted)) {
        const char* reason = errors & G_TLS_CERTIFICATE_REVOKED
            ? "The website's certificate has been revoked."
            : "The issuer is no longer trusted for this certificate.";
        auto html = ErrorPageHtml("Summit stopped the connection", reason);
        loadErrorPage(tab, html, uri);
        return;
    }
    const std::string sha256 = certificate ? CertificateSha256(certificate) : std::string();
    // A host that asks for secure connections only (HSTS) has no way past the
    // warning, and an exception accepted before does not count (RFC 6797, 12.1).
    constexpr unsigned secureOnly = 1u << 26; // SoupNetworkSession::hostRequiresSecureTransportErrorSummit
    if (!certificate || host.empty() || sha256.empty() || (errors & secureOnly)) {
        auto text = summit::DescribeLoadFailure(summit::LoadFailure::Secure, url, "");
        const std::string problem = CertificateProblem(errors);
        if (errors & secureOnly)
            text.explanation = "Summit could not verify the certificate of " + host + (problem.empty() ? std::string(".") : ": " + problem + ".")
                + " " + host + " asks browsers to use only secure connections, so Summit can't open it until this is fixed.";
        std::string html = ErrorPageHtml(text.title, text.explanation);
        loadErrorPage(tab, html, uri);
        return;
    }
    // Tor windows (#513, #556) use none of the profile's exceptions: only
    // those of the Tor session, in memory.
    const auto saved = tab.isTor() ? std::vector<summit::TrustedCertificate>() : trustedCertificates();
    // A certificate trusted already (in an earlier run, or in a normal
    // window for a private one): the engine gets it and the page loads
    // again. Once only: given and still failing, the warning shows.
    auto& allowed = allowedCertificates(tab);
    const bool trusted = std::any_of(saved.begin(), saved.end(), [&](const auto& entry) { return entry.host == host && entry.sha256 == sha256; });
    if (trusted && !sha256.empty() && !allowed.contains(host + " " + sha256) && tab.fView) {
        webkit_network_session_allow_tls_certificate_for_host(session(tab), certificate, host.c_str());
        allowed.insert(host + " " + sha256);
        tab.fBrowserNavigation = url;
        loadIn(tab, url);
        return;
    }
    // As air/OS's certificate alert (BrowserWindow.cpp): a host the person
    // accepted another certificate for has changed its identity, which is
    // more than a certificate Summit cannot check.
    const bool changed = std::any_of(saved.begin(), saved.end(), [&](const auto& entry) { return entry.host == host && entry.sha256 != sha256; });
    std::vector<std::string> paragraphs;
    std::string title;
    if (changed) {
        title = "The identity of " + host + " has changed";
        paragraphs = { "You accepted a different certificate for " + host + " before. The device may have been reset or given a new "
                       "certificate, or someone may be impersonating it to read what you send it.",
            "Continue only if you know why the certificate changed." };
    } else {
        title = "This connection is not private";
        const std::string problem = CertificateProblem(errors);
        paragraphs = { "Summit could not verify the certificate of " + host + (problem.empty() ? std::string(".") : ": " + problem + ".")
                + " Someone could be impersonating " + host + " to read what you send it.",
            "Continue only if you know this device or site, such as your own router, and trust the network you are on. Summit will "
            "then remember this certificate for " + host + (tab.isTor() ? " until the Tor windows close" : tab.fPrivate ? " until the private windows close" : " for a week")
                + ", and not ask again unless the certificate changes." };
    }
    showWarningPage(tab, url, title, paragraphs, "certificate", "Continue to " + host);
    tab.fWarningCertificate = std::shared_ptr<GTlsCertificate>(G_TLS_CERTIFICATE(g_object_ref(certificate)), g_object_unref);
    tab.fWarningHost = host;
}

Browser::CertificateSummary Browser::certificateSummary(Tab& tab)
{
    GTlsCertificate* certificate = nullptr;
    GTlsCertificateFlags errors = static_cast<GTlsCertificateFlags>(0);
    if (!tab.fView || !webkit_web_view_get_tls_info(tab.fView, &certificate, &errors) || !certificate)
        return { };
    const std::string host = WebHost(tab.fUrl), sha256 = CertificateSha256(certificate);
    const auto saved = trustedCertificates();
    const bool exception = errors && std::any_of(saved.begin(), saved.end(), [&](const auto& entry) { return entry.host == host && entry.sha256 == sha256; });
    CertificateSummary summary;
    summary.heading = errors ? "Certificate not verified" : "Connection is encrypted and verified";
    auto date = [](GDateTime* time) {
        if (!time)
            return std::string("Unknown");
        gchar* text = g_date_time_format(time, "%d %B %Y, %H:%M:%S UTC");
        std::string result = text ? text : "Unknown";
        g_free(text);
        g_date_time_unref(time);
        return result;
    };
    std::string& text = summary.text;
    text = "Page: " + tab.fUrl + "\n\n";
    if (exception)
        text += "This certificate was accepted using a saved exception for this host.\n\n";
    else if (errors)
        text += "Summit could not verify this certificate.\n\n";
    if (errors)
        text += "Certificate warning: " + CertificateProblem(errors) + "\n\n";
    gchar* subject = g_tls_certificate_get_subject_name(certificate);
    gchar* issuer = g_tls_certificate_get_issuer_name(certificate);
    text += std::string("Issued to: ") + (subject ? subject : "Unknown") + "\n\nIssued by: " + (issuer ? issuer : "Unknown") + "\n\n";
    g_free(subject);
    g_free(issuer);
    if (!errors) {
        for (const auto& [name, authority] : fLocalAuthorities) {
            if (!(g_tls_certificate_verify(certificate, nullptr, authority.get()) & G_TLS_CERTIFICATE_UNKNOWN_CA)) {
                text += "Trusted because of an authority added to this computer: " + name + "\n\n";
                break;
            }
        }
    }
    if (GPtrArray* names = g_tls_certificate_get_dns_names(certificate)) {
        std::string list;
        for (guint i = 0; i < names->len; ++i) {
            gsize size = 0;
            const auto* bytes = static_cast<const char*>(g_bytes_get_data(static_cast<GBytes*>(g_ptr_array_index(names, i)), &size));
            if (bytes && size)
                list += (list.empty() ? "" : ", ") + std::string(bytes, size);
        }
        g_ptr_array_unref(names);
        if (!list.empty())
            text += "Valid for: " + list + "\n\n";
    }
    auto utc = [](GDateTime* time) {
        GDateTime* converted = time ? g_date_time_to_utc(time) : nullptr;
        if (time)
            g_date_time_unref(time);
        return converted;
    };
    text += "Valid from: " + date(utc(g_tls_certificate_get_not_valid_before(certificate))) + "\n";
    text += "Valid until: " + date(utc(g_tls_certificate_get_not_valid_after(certificate))) + "\n\nSHA-256 fingerprint:\n";
    for (size_t i = 0; i < sha256.size(); ++i) {
        if (i && i % 2 == 0)
            text += i % 32 ? ':' : '\n';
        text += static_cast<char>(g_ascii_toupper(sha256[i]));
    }
    return summary;
}

std::vector<summit::TrustedCertificate> Browser::trustedCertificates()
{
    const int64_t now = time(nullptr);
    if (std::erase_if(fProfile.trustedCertificates, [now](const auto& entry) { return summit::TrustedCertificateExpired(entry, now); }))
        saveSoon();
    return fProfile.trustedCertificates;
}

void Browser::removeTrustedCertificate(const std::string& host, const std::string& sha256)
{
    // Also from the backup copies: a copy restored later would trust it again.
    auto removal = [host, sha256](summit::Profile& profile) {
        return std::erase_if(profile.trustedCertificates, [&](const auto& entry) { return entry.host == host && entry.sha256 == sha256; }) > 0;
    };
    if (removal(fProfile))
        saveAndScrub(removal);
}

void Browser::removeAllTrustedCertificates()
{
    if (fProfile.trustedCertificates.empty())
        return;
    auto removal = [](summit::Profile& profile) { profile.trustedCertificates.clear(); };
    removal(fProfile);
    saveAndScrub(removal);
}

std::optional<bool> Browser::savedPermission(const std::string& permission, const std::string& origin)
{
    if (!fProfile.DropExpiredSitePermissions(NowSeconds()).empty())
        saveSoon();
    if (auto list = fProfile.sitePermissions.find(permission); list != fProfile.sitePermissions.end()) {
        if (auto entry = list->second.find(origin); entry != list->second.end())
            return entry->second;
    }
    return std::nullopt;
}

// A page can ask for these whenever it likes, so that a no holds for it. For
// screen sharing and the clipboard it takes a click or key each time.
static bool HoldsForPage(const std::string& permission)
{
    return permission == "camera" || permission == "microphone" || permission == "geolocation" || permission == "notifications";
}

void Browser::handlePermission(Tab& tab, WebKitPermissionRequest* request)
{
    // Tor windows refuse location outright (#330, #556): it would tell sites
    // where the person is, which Tor hides.
    if (tab.isTor() && WEBKIT_IS_GEOLOCATION_PERMISSION_REQUEST(request)) {
        webkit_permission_request_deny(request);
        return;
    }
    std::vector<std::string> permissions;
    auto* network = static_cast<const char*>(g_object_get_data(G_OBJECT(request), "summit-network-permission"));
    auto* networkOrigin = static_cast<const char*>(g_object_get_data(G_OBJECT(request), "summit-network-origin"));
    if (network) {
        if (tab.isTor() || !networkOrigin || !*networkOrigin || PageOrigin(tab) != networkOrigin
            || (strcmp(network, "local-network") && strcmp(network, "loopback-network"))) {
            webkit_permission_request_deny(request);
            return;
        }
        permissions.emplace_back(network);
    } else if (WEBKIT_IS_GEOLOCATION_PERMISSION_REQUEST(request))
        permissions.push_back("geolocation");
    else if (WEBKIT_IS_NOTIFICATION_PERMISSION_REQUEST(request))
        permissions.push_back("notifications");
    else if (WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(request)) {
        auto* media = WEBKIT_USER_MEDIA_PERMISSION_REQUEST(request);
        if (webkit_user_media_permission_is_for_display_device(media))
            permissions.push_back("screen");
        else {
            if (webkit_user_media_permission_is_for_video_device(media))
                permissions.push_back("camera");
            if (webkit_user_media_permission_is_for_audio_device(media))
                permissions.push_back("microphone");
        }
    } else if (!strcmp(G_OBJECT_TYPE_NAME(request), "WebKitPointerLockPermissionRequest")) {
        // (webkit.h declares the type only for ENABLE_POINTER_LOCK, an engine define.)
        // As other browsers: pointer lock needs no prompt.
        webkit_permission_request_allow(request);
        return;
    } else if (WEBKIT_IS_CLIPBOARD_PERMISSION_REQUEST(request))
        permissions.push_back("clipboard");
    else if (WEBKIT_IS_WEBSITE_DATA_ACCESS_PERMISSION_REQUEST(request))
        permissions.push_back("storage-access");
    else if (WEBKIT_IS_MEDIA_KEY_SYSTEM_PERMISSION_REQUEST(request)) {
        webkit_permission_request_deny(request);
        return;
    } else if (WEBKIT_IS_DEVICE_INFO_PERMISSION_REQUEST(request)) {
        // Device names (enumerateDevices) go with camera and microphone grants.
        webkit_permission_request_deny(request);
        return;
    } else {
        webkit_permission_request_deny(request);
        return;
    }

    std::string origin;
    if (WEBKIT_IS_WEBSITE_DATA_ACCESS_PERMISSION_REQUEST(request)) {
        auto* access = WEBKIT_WEBSITE_DATA_ACCESS_PERMISSION_REQUEST(request);
        origin = std::string(webkit_website_data_access_permission_request_get_current_domain(access)) + " "
            + webkit_website_data_access_permission_request_get_requesting_domain(access);
    } else
        origin = PageOrigin(tab);
    // A page without an origin is asked about each time; notifications are
    // an origin's.
    if (origin.empty() && std::find(permissions.begin(), permissions.end(), "notifications") != permissions.end()) {
        webkit_permission_request_deny(request);
        return;
    }

    // Saved answers (Profile::sitePermissions, as air/OS and Android keep
    // them); answers given for a time lapse (#344).
    if (!fProfile.DropExpiredSitePermissions(NowSeconds()).empty())
        saveSoon();
    bool allAllowed = !permissions.empty(), anyDenied = false;
    for (auto& permission : permissions) {
        auto list = fProfile.sitePermissions.find(permission);
        std::optional<bool> saved;
        if (list != fProfile.sitePermissions.end()) {
            auto entry = list->second.find(origin);
            if (entry != list->second.end())
                saved = entry->second;
        }
        if (!saved || !*saved)
            allAllowed = false;
        if (saved && !*saved)
            anyDenied = true;
    }
    if (!tab.unrecorded() && allAllowed) {
        webkit_permission_request_allow(request);
        return;
    }
    if (anyDenied) {
        webkit_permission_request_deny(request);
        return;
    }
    // Refused before: not again until the page is loaded anew. A request for
    // several is refused with any one of them.
    bool refused = false, answered = false;
    for (auto& permission : permissions) {
        if (auto entry = tab.fRefused.find(permission + " " + origin); entry != tab.fRefused.end()) {
            refused = true;
            answered |= entry->second;
        }
    }
    if (refused) {
        if (answered)
            webkit_permission_request_deny(request);
        else
            denyUnanswered(request, origin);
        return;
    }
    // A page can try again every few seconds: one question is enough.
    if (network) {
        if (auto answer = tab.fNetworkAnswers.find(network); answer != tab.fNetworkAnswers.end()) {
            if (answer->second)
                webkit_permission_request_allow(request);
            else
                webkit_permission_request_deny(request);
            return;
        }
    }
    // No site may ask to send notifications (#730); those allowed did above.
    if (fProfile.blockNotificationRequests && permissions == std::vector<std::string> { "notifications" }) {
        webkit_permission_request_deny(request);
        return;
    }
    auto* delegate = tab.window().delegate();
    if (!delegate) {
        webkit_permission_request_deny(request);
        return;
    }
    auto prompt = std::make_unique<PermissionPrompt>();
    prompt->tab = &tab;
    prompt->request = WEBKIT_PERMISSION_REQUEST(g_object_ref(request));
    prompt->origin = origin;
    prompt->unrecorded = tab.unrecorded();
    prompt->permissions = permissions;
    prompt->site = origin.empty() ? "this page" : summit::ShortAddress(origin);
    if (WEBKIT_IS_WEBSITE_DATA_ACCESS_PERMISSION_REQUEST(request)) {
        // As air/OS and Windows ask it.
        auto* access = WEBKIT_WEBSITE_DATA_ACCESS_PERMISSION_REQUEST(request);
        const std::string site = webkit_website_data_access_permission_request_get_current_domain(access);
        const std::string embedded = webkit_website_data_access_permission_request_get_requesting_domain(access);
        prompt->question = "Allow " + embedded + " to use cookies and website data while you browse " + site + "?";
        prompt->detail = "This lets " + embedded + " recognize you here, for example to keep you signed in, and to see your activity on "
            + site + ".";
    }
    const auto& saveable = summit::SitePermissionNames();
    prompt->rememberable = !tab.unrecorded() && !origin.empty() && std::all_of(permissions.begin(), permissions.end(), [&](const std::string& permission) {
        return std::find(saveable.begin(), saveable.end(), permission) != saveable.end();
    });
    PermissionPrompt* raw = prompt.get();
    prompt->answer = [this, raw](PermissionAnswer answer, bool remember) {
        auto it = std::find_if(fPrompts.begin(), fPrompts.end(), [&](auto& p) { return p.get() == raw; });
        if (it == fPrompts.end())
            return;
        auto owned = std::move(*it);
        fPrompts.erase(it);
        owned->shownIn = nullptr;
        bool allow = answer == PermissionAnswer::Allow;
        if (answer == PermissionAnswer::NotNow || !owned->rememberable)
            remember = false;
        if (g_object_get_data(G_OBJECT(owned->request), "summit-network-permission")
            && PageOrigin(*owned->tab) != owned->origin) {
            // The page left while its question was up. Don't save an answer.
            allow = false;
            remember = false;
        } else if (!remember && g_object_get_data(G_OBJECT(owned->request), "summit-network-permission"))
            owned->tab->fNetworkAnswers[owned->permissions.front()] = allow;
        if (!allow && !remember) {
            for (auto& permission : owned->permissions) {
                if (HoldsForPage(permission))
                    owned->tab->fRefused[permission + " " + owned->origin] = answer == PermissionAnswer::DontAllow;
            }
        }
        if (remember) {
            for (auto& permission : owned->permissions)
                fProfile.SetSitePermission(permission, owned->origin, allow);
            saveSoon();
        } else if (!owned->unrecorded && std::find(owned->permissions.begin(), owned->permissions.end(), "notifications") != owned->permissions.end()) {
            // For this run: service workers (push messages) need it too. A no
            // is the page's (fRefused).
            if (allow)
                fSessionNotificationPermissions[owned->origin] = true;
            else if (answer == PermissionAnswer::DontAllow)
                fSessionNotificationPermissions.erase(owned->origin);
            syncNotificationPermissions();
        }
        if (allow)
            webkit_permission_request_allow(owned->request);
        else if (answer == PermissionAnswer::NotNow)
            denyUnanswered(owned->request, owned->origin);
        else
            webkit_permission_request_deny(owned->request);
        g_object_unref(owned->request);
        updatePrompts(); // the next one
    };
    fPrompts.push_back(std::move(prompt));
    updatePrompts();
}

// The engine has a few connections to a server, and a page that asks for a
// sign-in keeps its own. With enough of them behind it, the page in front never
// gets as far as asking: it shows the question of one of them. Only a page that
// comes from that very server, as the address bar says too, and only in the
// same session.
const Tab* Browser::waitsBehind(const Window& window, const SignInQuestion& question)
{
    auto* request = question.request.get();
    if (webkit_authentication_request_is_for_proxy(request))
        return nullptr;
    auto fromItsServer = [request](const std::string& address) {
        const auto flags = static_cast<GUriFlags>(G_URI_FLAGS_ENCODED | G_URI_FLAGS_SCHEME_NORMALIZE); // The latter gives the scheme's port.
        g_autoptr(GUri) url = g_uri_parse(address.c_str(), flags, nullptr);
        if (!url || !g_uri_get_host(url))
            return false;
        auto* asks = webkit_authentication_request_get_security_origin(request);
        const bool same = !g_strcmp0(g_uri_get_scheme(url), webkit_security_origin_get_protocol(asks))
            && !g_ascii_strcasecmp(g_uri_get_host(url), webkit_authentication_request_get_host(request))
            && g_uri_get_port(url) == static_cast<int>(webkit_authentication_request_get_port(request));
        webkit_security_origin_unref(asks);
        return same;
    };
    for (const auto& tab : window.fTabs) {
        if (tab.get() == question.tab || !tab->fView || !tab->fLoading || tab->fCommitted || tab->fAsked || !window.onScreen(*tab)
            || session(*tab) != session(*question.tab))
            continue;
        const char* uri = webkit_web_view_get_uri(tab->fView);
        if (uri && fromItsServer(uri) && fromItsServer(tab->entering() ? tab->fAddress.EnteredAddress() : tab->fUrl))
            return tab.get();
    }
    return nullptr;
}

void Browser::denyUnanswered(WebKitPermissionRequest* request, const std::string& origin)
{
    webkit_permission_request_deny(request);
    if (WEBKIT_IS_NOTIFICATION_PERMISSION_REQUEST(request))
        correctNotificationPermission(origin);
}

void Browser::correctNotificationPermission(const std::string& origin)
{
    if (!fContext)
        return;
    const auto known = notificationPermissions();
    const auto answer = known.find(origin);
    webkit_summit_web_context_notification_permission_changed(fContext, origin.c_str(), answer == known.end() ? -1 : answer->second ? 1 : 0);
}

void Browser::updatePrompts()
{
    // (A link preview's page is on screen, though in no tab.)
    auto visible = [](const auto& prompt) {
        const Window& window = prompt.tab->window();
        return window.onScreen(*prompt.tab) || prompt.tab == window.fPreview.get();
    };
    for (auto& prompt : fPrompts)
        if (prompt->shownIn && !visible(*prompt))
            hidePrompts(*prompt->tab);
    for (auto& question : fSignIns)
        if (question->shownIn && !(visible(*question) && &question->tab->window() == question->shownIn) && !waitsBehind(*question->shownIn, *question))
            hidePrompts(*question->tab);
    for (auto& window : fWindows) {
        auto here = [&](auto& prompt) { return prompt->shownIn == window.get(); };
        if (!window->fDelegate || std::any_of(fPrompts.begin(), fPrompts.end(), here) || std::any_of(fSignIns.begin(), fSignIns.end(), here))
            continue;
        auto waits = [&](auto& prompt) { return !prompt->shownIn && &prompt->tab->window() == window.get() && visible(*prompt); };
        // Without the sign-in the page does not come: it goes first.
        if (auto question = std::find_if(fSignIns.begin(), fSignIns.end(), waits); question != fSignIns.end()) {
            (*question)->shownIn = window.get();
            window->fDelegate->authenticate(*(*question)->tab, (*question)->request.get());
            continue;
        }
        const Tab* behind = nullptr;
        auto question = std::find_if(fSignIns.begin(), fSignIns.end(), [&](auto& question) {
            return !question->shownIn && (behind = waitsBehind(*window, *question));
        });
        if (question != fSignIns.end()) {
            // Usually its own question comes in a moment.
            static constexpr gint64 patience = 2 * G_USEC_PER_SEC;
            if (const gint64 left = behind->fLoadStartedAt + patience - g_get_monotonic_time(); left > 0) {
                if (!fPromptsSource)
                    fPromptsSource = g_timeout_add(static_cast<guint>(left / 1000 + 1), +[](gpointer data) -> gboolean {
                        auto* browser = static_cast<Browser*>(data);
                        browser->fPromptsSource = 0;
                        browser->updatePrompts();
                        return G_SOURCE_REMOVE;
                    }, this);
            } else {
                (*question)->shownIn = window.get();
                window->fDelegate->authenticate(*(*question)->tab, (*question)->request.get());
                continue;
            }
        }
        auto next = std::find_if(fPrompts.begin(), fPrompts.end(), waits);
        if (next == fPrompts.end())
            continue;
        (*next)->shownIn = window.get();
        window->fDelegate->showPermissionPrompt(**next);
    }
}

void Browser::hidePrompts(const Tab& tab)
{
    for (auto& prompt : fPrompts) {
        if (prompt->tab != &tab)
            continue;
        if (Window* window = std::exchange(prompt->shownIn, nullptr); window && window->fDelegate)
            window->fDelegate->permissionPromptCancelled(*prompt);
    }
    for (auto& question : fSignIns) {
        if (question->tab != &tab)
            continue;
        if (Window* window = std::exchange(question->shownIn, nullptr); window && window->fDelegate)
            window->fDelegate->signInHidden(question->request.get());
    }
}

void Browser::refusePrompts(const Tab& tab, bool committed)
{
    hidePrompts(tab);
    // WebKit withdraws only the question of the page itself.
    std::vector<std::unique_ptr<SignInQuestion>> signIns;
    for (auto it = fSignIns.begin(); it != fSignIns.end();) {
        if ((*it)->tab == &tab && committed && !(*it)->ofPart) {
            KeepServedSignIn((*it)->request);
            it = fSignIns.erase(it);
        } else if ((*it)->tab == &tab) {
            signIns.push_back(std::move(*it));
            it = fSignIns.erase(it);
        } else
            ++it;
    }
    for (auto& question : signIns)
        webkit_authentication_request_cancel(question->request.get());
    std::erase_if(fPrompts, [&](auto& prompt) {
        if (prompt->tab != &tab)
            return false;
        denyUnanswered(prompt->request, prompt->origin);
        g_object_unref(prompt->request);
        return true;
    });
    updatePrompts();
}

namespace {
// Override Page Colours, as air/OS's (BrowserWindow.cpp kOverrideColorsStyle).
constexpr const char* kOverrideColorsStyle =
    "*, *::before, *::after { background-color: #000 !important; color: #fff !important; border-color: #ccc !important;"
    " background-image: none !important; text-shadow: none !important; box-shadow: none !important;"
    " outline-color: #fff !important; caret-color: #fff !important; }"
    " a:link, a:link * { color: #ffe066 !important; } a:visited, a:visited * { color: #d4b8ff !important; }"
    " :focus-visible { outline: 2px solid #ffe066 !important; }"
    " ::selection { background-color: #fff !important; color: #000 !important; }"
    " img, video, canvas, svg, picture, iframe { background-color: transparent !important; }";
} // namespace

bool Browser::aid(Aid which) const
{
    switch (which) {
    case Aid::CaretBrowsing: return fProfile.caretBrowsing;
    case Aid::ZoomTextOnly: return fProfile.zoomTextOnly;
    case Aid::ReduceMotion: return fProfile.reduceMotion;
    case Aid::IncreaseContrast: return fProfile.increaseContrast;
    case Aid::OverrideColors: return fProfile.overrideColors;
    }
    return false;
}

void Browser::setAid(Aid which, bool on)
{
    if (aid(which) == on)
        return;
    switch (which) {
    case Aid::CaretBrowsing: fProfile.caretBrowsing = on; break;
    case Aid::ZoomTextOnly: fProfile.zoomTextOnly = on; break;
    case Aid::ReduceMotion: fProfile.reduceMotion = on; break;
    case Aid::IncreaseContrast: fProfile.increaseContrast = on; break;
    case Aid::OverrideColors: fProfile.overrideColors = on; break;
    }
    if (which == Aid::CaretBrowsing || which == Aid::ZoomTextOnly) {
        settings();
        // The engine moved one zoom to the other: each page's own again,
        // with its Page Tweaks text size (#695).
        if (which == Aid::ZoomTextOnly)
            for (auto& window : fWindows)
                for (auto& tab : window->fTabs)
                    applyZoom(*tab);
    } else if (which == Aid::OverrideColors) {
        for (auto& window : fWindows) {
            for (const auto& tab : window->tabs()) {
                if (tab->fView)
                    applyOverrideColors(tab->fView);
            }
        }
    } else
        applyMediaAids(false);
    saveSoon();
    for (auto& window : fWindows) {
        if (window->fDelegate)
            window->fDelegate->aidsChanged();
    }
}

void Browser::setMinimumFontSize(int pixels)
{
    fProfile.minimumFontSize = std::clamp(pixels, 0, 72);
    settings();
    saveSoon();
}

void Browser::applyMediaAids(bool initial)
{
    // The display's settings, which every page's media queries read (WPE's
    // SystemSettingsManagerProxy). At start only an aid that is on: off
    // leaves the desktop's own choice.
    WPESettings* settings = fDisplay ? wpe_display_get_settings(fDisplay) : nullptr;
    if (!settings)
        return;
    if (!initial || fProfile.reduceMotion)
        wpe_settings_set_boolean(settings, WPE_SETTING_REDUCED_MOTION, fProfile.reduceMotion, WPE_SETTINGS_SOURCE_APPLICATION, nullptr);
    if (!initial || fProfile.increaseContrast)
        wpe_settings_set_byte(settings, WPE_SETTING_INTERFACE_CONTRAST, fProfile.increaseContrast
            ? WPE_SETTINGS_INTERFACE_CONTRAST_MORE : WPE_SETTINGS_INTERFACE_CONTRAST_NO_PREFERENCE, WPE_SETTINGS_SOURCE_APPLICATION, nullptr);
}

void Browser::setDesktopDark(bool dark)
{
    if (WPESettings* settings = fDisplay ? wpe_display_get_settings(fDisplay) : nullptr)
        wpe_settings_set_boolean(settings, WPE_SETTING_DARK_MODE, dark, WPE_SETTINGS_SOURCE_PLATFORM, nullptr);
    if (fPageTools)
        fPageTools->setDesktopDark(dark);
}

void Browser::applyOverrideColors(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager)
        return;
    if (!fOverrideColorsSheet)
        fOverrideColorsSheet = webkit_user_style_sheet_new(kOverrideColorsStyle, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
            WEBKIT_USER_STYLE_LEVEL_USER, nullptr, nullptr);
    const bool has = g_object_get_data(G_OBJECT(manager), "summit-override-colors");
    if (fProfile.overrideColors == has)
        return;
    if (fProfile.overrideColors)
        webkit_user_content_manager_add_style_sheet(manager, fOverrideColorsSheet);
    else
        webkit_user_content_manager_remove_style_sheet(manager, fOverrideColorsSheet);
    g_object_set_data(G_OBJECT(manager), "summit-override-colors", GINT_TO_POINTER(fProfile.overrideColors));
}

void Browser::cancelSwipe(Tab& tab)
{
    if (tab.fSwipeTimer) g_source_remove(std::exchange(tab.fSwipeTimer, 0));
    tab.fHistorySwipe.Cancel();
    if (!std::exchange(tab.fSwipeLabel, {}).empty()) changed(tab, HoverChanged);
}

void Browser::watchWheel(Tab& tab, bool attach)
{
    using Observer = void (*)(double, double, gboolean, gboolean, gboolean, gboolean, gpointer);
    using SetObserver = void (*)(WebKitWebView*, Observer, gpointer);
    static const auto set = reinterpret_cast<SetObserver>(dlsym(RTLD_DEFAULT, "webkit_summit_web_view_set_wheel_observer"));
    if (!set) return;
    if (!attach) {
        set(tab.view(), nullptr, nullptr);
        if (tab.fSwipeTimer) g_source_remove(std::exchange(tab.fSwipeTimer, 0));
        tab.fHistorySwipe.Cancel();
        tab.fSwipeLabel.clear();
        return;
    }
    set(tab.view(), +[](double x, double y, gboolean precise, gboolean used, gboolean end, gboolean pending, gpointer data) {
        auto& browser = Browser::shared();
        auto& tab = *static_cast<Tab*>(data);
        if (tab.fSwipeTimer) g_source_remove(std::exchange(tab.fSwipeTimer, 0));
        auto& swipe = tab.fHistorySwipe;
        if (!browser.profile().mouse.historySwipe || browser.focusedWindow() != &tab.window()
            || tab.window().selected() != &tab || !precise) {
            swipe.Cancel();
        } else {
            swipe.Result(x, y, true, used, pending, tab.canGoBack(), tab.canGoForward(), false, g_get_monotonic_time() / 1000);
            if (!pending) tab.fSwipeTimer = g_timeout_add(end ? 1 : summit::HistorySwipe::kPause, +[](gpointer data) -> gboolean {
                auto& tab = *static_cast<Tab*>(data);
                auto& browser = Browser::shared();
                tab.fSwipeTimer = 0;
                const int go = tab.fHistorySwipe.End();
                if (!std::exchange(tab.fSwipeLabel, {}).empty()) browser.changed(tab, HoverChanged);
                if (go && browser.profile().mouse.historySwipe && browser.focusedWindow() == &tab.window()
                    && tab.window().selected() == &tab) {
                    if (go < 0) browser.goBack(tab);
                    else browser.goForward(tab);
                }
                return G_SOURCE_REMOVE;
            }, &tab);
        }
        auto label = swipe.Label();
        if (tab.fSwipeLabel != label) {
            tab.fSwipeLabel = std::move(label);
            browser.changed(tab, HoverChanged);
        }
    }, &tab);
}

void Browser::configurePage(Tab& tab)
{
    auto* view = tab.fView;
    watchWheel(tab, true);
    tab.fSafetyComes = tab.fSafetyShown = false;
    // A muted tab that was unloaded is still muted.
    if (tab.fMuted)
        webkit_web_view_set_is_muted(view, TRUE);
    applyOverrideColors(view);
    fProtections->pageCreated(view);
    fPasswords->pageCreated(view);
    fPasskeys->pageCreated(tab);
    fAutoFill->pageCreated(view);
    fSinceLastVisit->pageCreated(tab);
    fLook->pageCreated(tab);
    fTranslation->pageCreated(view);
    fElementPicker->pageCreated(view);
    fPictureInPicture->pageCreated(view);
    fPageNotices->pageCreated(view);
    fPageTools->pageCreated(view, tab);
    fPageTools->pageStarting(tab);
    PageDrops::pageCreated(view);
    fPages->installHistoryScript(view);
    addFollowerScript(view);
    addSelectionScript(view);
    addTabKeysScript(view);
    AddSeekRecovery(view);
    updateFollowers();
    // navigator.share() (summit#145): Tor pages have none (their settings).
    if (!tab.isTor())
        watchShares(tab);
    auto connect = [&](const char* signal, GCallback callback) {
        tab.fSignals.push_back(g_signal_connect(view, signal, callback, &tab));
    };

    connect("load-changed", G_CALLBACK(+[](WebKitWebView* view, WebKitLoadEvent event, Tab* tab) {
        auto& browser = Browser::shared();
        unsigned changes = LoadingChanged | HistoryChanged;
        switch (event) {
        case WEBKIT_LOAD_STARTED:
            // CNAME uncloaking's hosts are looked for once a load started (#484).
            summit::ContentBlockerService::Shared().PageLoadStarted();
            tab->fLoading = true;
            tab->fLoadStartedAt = g_get_monotonic_time();
            tab->fAsked = false;
            tab->fProxyAttempt = nullptr;
            // The engine's http after https, for one.
            if (tab->fProxyAnswer)
                tab->fProxyAnswer->restarted = true;
            tab->fCommitted = false;
            if (!browser.fSignIns.empty())
                browser.updatePrompts();
            tab->fStoppedUnshown = false;
            // Before the page's scripts look at Notification.permission.
            for (const auto& [refused, answered] : tab->fRefused) {
                if (answered && refused.starts_with("notifications "))
                    browser.correctNotificationPermission(refused.substr(strlen("notifications ")));
            }
            if (const bool entered = tab->entering(); tab->fAddress.Started(), entered != tab->entering())
                changes |= AddressChanged;
            browser.fPageTools->pageStarting(*tab);
            tab->fAwaitingHistoryTitle.clear();
            tab->fCrashed = tab->fEndedForSite = false;
            browser.fExtensions->readerPageChanged(*tab, false);
            tab->fProtections.Clear();
            // The blocked page warning (#636) counts on its own page.
            if (!tab->fSafetyList.empty()) {
                const char* shown = webkit_web_view_get_uri(view);
                if (shown && tab->fSafetyURL == shown)
                    tab->fProtections.Add("page", tab->fSafetyURL, tab->fSafetyList, "");
            }
            // The page's translation went with it.
            browser.fTranslation->tabLoadStarted(*tab);
            browser.fElementPicker->tabLoadStarted(*tab);
            changes |= CrashedChanged | ProtectionsChanged;
            break;
        case WEBKIT_LOAD_COMMITTED: {
            // The page that shows from now on.
            const bool answered = tab->answered();
            tab->fCommitted = true;
            tab->fAwaitsAnswer = false;
            tab->fNetworkAnswers.clear();
            tab->fRefused.clear();
            if (browser.fExtensions)
                browser.fExtensions->lookForBlockingFaults();
            browser.refusePrompts(*tab, true);
            tab->fHttpsOnlyRounds.Reset();
            {
                const bool entered = tab->entering();
                const char* uri = webkit_web_view_get_uri(view);
                changes |= browser.takeAddress(*tab, tab->fAddress.Committed(uri ? uri : ""));
                if (entered != tab->entering())
                    changes |= AddressChanged;
            }
            // A form's answer (POST) is not unloaded by Energy Saver (#626):
            // loading it again would send the form again.
            tab->fPostPage = std::exchange(tab->fPostPending, false);
            // Another document shows (#912).
            tab->fFormRefused = false;
            if (!std::exchange(tab->fUnsentFormComes, false))
                tab->fUnsentForm = nullptr;
            // What the tab shows (website rules, #635: a tab that showed
            // nothing closes when a rule moves its page away).
            tab->fCommittedPage = tab->fUrl;
            auto* resource = webkit_web_view_get_main_resource(view);
            auto* response = resource ? webkit_web_resource_get_response(resource) : nullptr;
            tab->fHTTPStatus = response ? webkit_uri_response_get_status_code(response) : 0;
            if (browser.fSiteForgetting)
                browser.fSiteForgetting->look();
            tab->fErrorPage = !tab->fUrl.empty() && std::exchange(tab->fErrorPageComes, {}) == tab->fUrl;
            // The link under the pointer was the last page's; the pointer
            // may stay where it is.
            tab->fHistorySwipe.Cancel();
            if (!std::exchange(tab->fSwipeLabel, {}).empty()) changes |= HoverChanged;
            if (!std::exchange(tab->fHoveredLink, { }).empty())
                changes |= HoverChanged;
            // The last document's login form went with it.
            browser.fPasswords->pageChanged(*tab);
            browser.fAutoFill->pageChanged(*tab);
            browser.fPageTools->pageCommitted(*tab);
            browser.fPageNotices->pageCommitted(*tab);
            // Another page than Safe Browsing's warning (or the off-the-record
            // prompt, under about:blank#off-the-record): its links are dead.
            // So are they when the address's real page came.
            tab->fSafetyShown = std::exchange(tab->fSafetyComes, false)
                && (tab->fSafetyURL == tab->fUrl || (!tab->fOtrPrompt.empty() && tab->fUrl == "about:blank#off-the-record"));
            if (!tab->fSafetyToken.empty() && !tab->fSafetyShown) {
                tab->fSafetyToken.clear();
                tab->fSafetyURL.clear();
                tab->fSafetyList.clear();
                tab->fOtrPrompt.clear();
            }
            // The clean-up passed over it until now.
            if (answered != tab->answered()) {
                tab->window().scheduleCleanUp();
                browser.scheduleSmallWindows();
            }
            GTlsCertificate* certificate = nullptr;
            GTlsCertificateFlags errors = static_cast<GTlsCertificateFlags>(0);
            tab->fSecure = webkit_web_view_get_tls_info(view, &certificate, &errors) && !errors;
            changes |= SecurityChanged;
            // The zoom remembered for the new page's site.
            if (!tab->fPrivate) {
                auto zoom = browser.fProfile.siteZoom.find(summit::ZoomKey(tab->fUrl));
                double level = zoom != browser.fProfile.siteZoom.end() ? zoom->second : 1;
                if (level != tab->fZoom) {
                    tab->fZoom = level;
                    changes |= ZoomChanged;
                }
            }
            // With the new page's Page Tweaks text size (#637).
            browser.applyZoom(*tab);
            browser.typedCommitted(*tab);
            break;
        }
        case WEBKIT_LOAD_FINISHED: {
            tab->fLoading = false;
            // A load that ended without a page of its own, as a download's.
            for (const auto& question : browser.fSignIns)
                if (question->tab == tab && !question->ofPart)
                    KeepServedSignIn(question->request);
            browser.dropSignIns([tab](const SignInQuestion& question) { return question.tab == tab && !question.ofPart; });
            if (!browser.fSignIns.empty())
                browser.updatePrompts(); // one of another tab may have shown here
            browser.proveProxyAnswer(*tab);
            tab->fLoadStart = summit::LoadStart::Page;
            tab->fProgress = 1;
            const bool entered = tab->entering();
            // A load that ended before its page showed is no visit.
            const bool showed = tab->fAddress.Ended();
            if (entered != tab->entering())
                changes |= AddressChanged;
            const char* uri = tab->fUrl.c_str();
            // Not Safe Browsing's warning (#483) for a listed page, nor a page
            // that says why another did not open.
            if (showed && !tab->fErrorPage && !tab->unrecorded() && !tab->fByForgetting.Quiet() && g_str_has_prefix(uri, "http") && (tab->fSafetyToken.empty() || tab->fSafetyURL != uri)) {
                summit::PageRecord page;
                page.url = uri;
                if (tab->fHTTPStatus < 400) page.title = tab->fTitle;
                if (browser.changeHistory(*tab, [&](summit::Profile& records) { return records.Visit(page, NowSeconds()); })) {
                    browser.updateFamiliarHosts();
                    if (tab->fHTTPStatus < 400 && (page.title.empty() || page.title == uri))
                        tab->fAwaitingHistoryTitle = uri;
                }
                // Extensions know the profile's history only.
                if (!browser.hasOwnHistory(tab->fContainer))
                    browser.fExtensions->historyVisited(uri);
            }
            if (showed)
                tab->window().titlePin(*tab);
            browser.fExtensions->readerPageChanged(*tab, true);
            if (showed)
                browser.fExtensions->updateStoreOffer(*tab);
            // A page added to the Reading List while it loaded: its offline copy.
            browser.fPages->tabLoaded(*tab);
            // The feeds the page lists: the feed button (Feeds.h).
            browser.fFeeds->tabLoaded(*tab);
            if (showed && !tab->fErrorPage && (tab->fSafetyToken.empty() || tab->fSafetyURL != uri))
                browser.look().runSiteScript(*tab);
            // The page's language: the translate button and offer (Translation.h).
            browser.fTranslation->tabLoaded(*tab);
            break;
        }
        default:
            break;
        }
        tab->fCanGoBack = webkit_web_view_can_go_back(view);
        tab->fCanGoForward = webkit_web_view_can_go_forward(view);
        browser.changed(*tab, changes);
    }));
    connect("load-failed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent, const char* uri, GError* error, Tab* tab) -> gboolean {
        tab->fLoading = false;
        Browser::shared().showLoadError(*tab, uri, error);
        Browser::shared().changed(*tab, LoadingChanged);
        return TRUE;
    }));
    connect("load-failed-with-tls-errors", G_CALLBACK(+[](WebKitWebView*, const char* uri, GTlsCertificate* certificate,
                                                           GTlsCertificateFlags errors, Tab* tab) -> gboolean {
        tab->fLoading = false;
        Browser::shared().certificateFailed(*tab, uri, certificate, errors);
        Browser::shared().changed(*tab, LoadingChanged);
        return TRUE;
    }));
    connect("notify::estimated-load-progress", G_CALLBACK(+[](WebKitWebView* view, GParamSpec*, Tab* tab) {
        tab->fProgress = webkit_web_view_get_estimated_load_progress(view);
        Browser::shared().changed(*tab, ProgressChanged);
    }));
    connect("notify::title", G_CALLBACK(+[](WebKitWebView* view, GParamSpec*, Tab* tab) {
        const char* title = webkit_web_view_get_title(view);
        tab->fTitle = title ? title : "";
        // A short load can finish before notify::title. Returning to
        // filtered History should still find the page by its title.
        if (!tab->fAwaitingHistoryTitle.empty() && !tab->unrecorded() && tab->fUrl == tab->fAwaitingHistoryTitle
            && !tab->fTitle.empty() && tab->fTitle != tab->fUrl && tab->fTitle.size() <= 65536) {
            tab->fAwaitingHistoryTitle.clear();
            const auto stored = summit::WithoutUserInfo(tab->fUrl);
            Browser::shared().changeHistory(*tab, [&](summit::Profile& records) {
                auto page = std::find_if(records.history.begin(), records.history.end(), [&](const auto& page) { return page.url == stored; });
                if (page == records.history.end() || (!page->title.empty() && page->title != page->url))
                    return false;
                page->title = tab->fTitle;
                return true;
            });
        }
        Browser::shared().typedTitled(*tab);
        if (!tab->fLoading)
            tab->window().titlePin(*tab);
        Browser::shared().changed(*tab, TitleChanged);
        Browser::shared().saveSoon();
        // The store card names the extension after the page's title.
        if (tab->fStoreOfferShown)
            Browser::shared().fExtensions->updateStoreOffer(*tab);
    }));
    connect("notify::uri", G_CALLBACK(+[](WebKitWebView* view, GParamSpec*, Tab* tab) {
        const char* uri = webkit_web_view_get_uri(view);
        if (!uri || !*uri) {
            // A page that ended before it had loaded: web-process-terminated.
            if (tab->fCrashed && !webkit_back_forward_list_get_current_item(webkit_web_view_get_back_forward_list(view)))
                return;
            // Nor does a page that ended leave its tab without its address.
            if (tab->showsPage())
                return;
            // Stopped before its first page came: the address stays.
            if (tab->fStoppedUnshown)
                return;
            if (!tab->fUrl.empty())
                tab->fUrlBefore = tab->fUrl;
        }
        // The page's address, not that of a load that waits (PageAddress).
        unsigned changes = HistoryChanged;
        if (!uri || !*uri)
            changes |= Browser::shared().takeAddress(*tab, {});
        else if (auto page = tab->fAddress.Reported(tab->fUrl, uri, webkit_web_view_is_loading(view)))
            changes |= Browser::shared().takeAddress(*tab, *page);
        tab->fCanGoBack = webkit_web_view_can_go_back(view);
        tab->fCanGoForward = webkit_web_view_can_go_forward(view);
        Browser::shared().changed(*tab, changes);
        Browser::shared().saveSoon();
    }));
    connect("notify::is-loading", G_CALLBACK(+[](WebKitWebView* view, GParamSpec*, Tab* tab) {
        if (webkit_web_view_is_loading(view))
            return;
        const bool entered = tab->entering();
        tab->fAddress.Idle();
        unsigned changes = entered ? AddressChanged : 0;
        const char* uri = webkit_web_view_get_uri(view);
        if (auto page = tab->fAddress.Reported(tab->fUrl, uri ? uri : "", false))
            changes |= Browser::shared().takeAddress(*tab, *page);
        // A step within the document changes the address before its place in the list.
        const bool back = webkit_web_view_can_go_back(view);
        const bool forward = webkit_web_view_can_go_forward(view);
        if (tab->fCanGoBack != back || tab->fCanGoForward != forward)
            changes |= HistoryChanged;
        tab->fCanGoBack = back;
        tab->fCanGoForward = forward;
        if (changes)
            Browser::shared().changed(*tab, changes);
    }));
    connect("notify::page-icons", G_CALLBACK(+[](WebKitWebView*, GParamSpec*, Tab* tab) {
        Browser::shared().updateIcon(*tab);
        // The engine's store has the page's address beside it.
        if (!tab->fIcon.empty() && tab->fByForgetting.Quiet() && !tab->unrecorded())
            Browser::shared().clearSiteIcons();
        Browser::shared().changed(*tab, IconChanged);
    }));
    WatchPlayerPicture(tab.fView);
    connect("notify::is-playing-audio", G_CALLBACK(+[](WebKitWebView* view, GParamSpec*, Tab* tab) {
        const bool played = std::exchange(tab->fPlayingAudio, bool(webkit_web_view_is_playing_audio(view)));
        if (played && !tab->fPlayingAudio)
            tab->fAudibleUntil = g_get_monotonic_time() / 1000;
        Browser::shared().changed(*tab, AudioChanged);
    }));
    // The capture button (#439): the camera, microphone or screen in use.
    for (const char* property : { "notify::camera-capture-state", "notify::microphone-capture-state", "notify::display-capture-state" }) {
        connect(property, G_CALLBACK(+[](WebKitWebView*, GParamSpec*, Tab* tab) {
            Browser::shared().changed(*tab, CaptureChanged);
        }));
    }
    connect("mouse-target-changed", G_CALLBACK(+[](WebKitWebView*, WebKitHitTestResult* hit, guint, Tab* tab) {
        std::string link = webkit_hit_test_result_context_is_link(hit) ? webkit_hit_test_result_get_link_uri(hit) : "";
        // The buttons of Summit's own warnings lead nowhere a person knows.
        link = g_str_has_prefix(link.c_str(), "summit-safety:") ? std::string() : summit::DisplayAddress(link);
        if (link == tab->fHoveredLink)
            return;
        tab->fHoveredLink = link;
        Browser::shared().changed(*tab, HoverChanged);
    }));
    // A page whose web process stops answering (#640): "This page isn't
    // responding", with Wait and End This Page, until it answers again.
    tab.fUnresponsive = tab.fWaitedForPage = false;
    connect("notify::is-web-process-responsive", G_CALLBACK(+[](WebKitWebView* view, GParamSpec*, Tab* tab) {
        const bool unresponsive = !webkit_web_view_get_is_web_process_responsive(view);
        if (unresponsive == tab->fUnresponsive)
            return;
        tab->fUnresponsive = unresponsive;
        if (!unresponsive)
            tab->fWaitedForPage = false;
        g_message("Summit: the page of tab %" G_GUINT64_FORMAT " %s", tab->fId, unresponsive ? "is not responding" : "responds again");
        Browser::shared().unresponsiveChanged(*tab);
    }));
    connect("web-process-terminated", G_CALLBACK(+[](WebKitWebView* view, WebKitWebProcessTerminationReason reason, Tab* tab) {
        g_warning("Summit: the web process of tab %" G_GUINT64_FORMAT " ended (%d)", tab->fId, reason);
        tab->fLoading = false;
        // Not one that Summit ended to load it again (Forget This Site).
        tab->fCrashed = !tab->fEndedForSite;
        tab->fSafetyComes = tab->fSafetyShown = false;
        Browser::shared().dropFormQuestion(*tab);
        Browser::shared().refusePrompts(*tab);
        Browser::shared().fPageTools->pageGone(*tab);
        tab->window().showScrolledChrome();
        if (std::exchange(tab->fUnresponsive, false))
            Browser::shared().unresponsiveChanged(*tab);
        // Ended before the tab's first page had loaded, the engine forgets
        // the address: the tab keeps it, so that Reload can load it (#748).
        unsigned changes = CrashedChanged | LoadingChanged;
        if (tab->entering()) {
            tab->fAddress.ForgetEntered();
            changes |= AddressChanged;
        }
        if (tab->fUrl.empty() && !tab->fUrlBefore.empty()
            && !webkit_back_forward_list_get_current_item(webkit_web_view_get_back_forward_list(view))) {
            tab->fUrl = tab->fUrlBefore;
            changes |= AddressChanged;
        }
        Browser::shared().changed(*tab, changes);
        Browser::shared().offerPageCrashReport(*tab);
    }));
    connect("close", G_CALLBACK(+[](WebKitWebView*, Tab* tab) {
        // Asked, it lets the tab go; the others may not (askPages).
        if (Browser::shared().pageAnswered(*tab))
            return;
        // Later: the engine is inside the page's window.close().
        uint64_t id = tab->fId;
        g_idle_add_once([](gpointer data) {
            uint64_t id = GPOINTER_TO_SIZE(data);
            for (auto& window : Browser::shared().windows()) {
                if (Tab* tab = window->find(id)) {
                    // Closed by its page (a sign-in window): not undone (#724).
                    StripChange quiet(*window, {});
                    window->close(*tab);
                    return;
                }
            }
        }, GSIZE_TO_POINTER(id));
    }));
    // window.open(): the new window's page is made now, related to this one
    // (the same web process, this page its opener), in a tab after this one,
    // shown once the engine says it is ready. The tab holds the view (WebKit
    // takes no reference of its own).
    connect("create", G_CALLBACK(+[](WebKitWebView* view, WebKitNavigationAction* action, Tab* tab) -> WebKitWebView* {
        auto& browser = Browser::shared();
        Window& window = tab->window().tabHome();
        auto owned = std::unique_ptr<Tab>(new Tab(window, browser.fNextTabId++, tab->fPrivate));
        owned->fOpenerId = tab->fId;
        owned->fOpenedByPage = true;
        // A link in a frame with a sandbox comes here, not to decide-policy:
        // with the middle button or Ctrl its tab opens behind too (#1020).
        owned->fOpensBehind = webkit_navigation_action_is_user_gesture(action)
            && webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED
            && (webkit_navigation_action_get_mouse_button(action) == 2 || (webkit_navigation_action_get_modifiers(action) & WPE_MODIFIER_KEYBOARD_CONTROL));
        // A pop-up stays in its opener's container (#528): the related view
        // shares its session.
        owned->fContainer = tab->fContainer;
        // And in its off-the-record visit (#345): the same session.
        owned->fOtr = tab->fOtr;
        owned->fUrl.clear();
        size_t index = window.indexOf(*tab).value_or(window.tabs().size() - 1) + 1;
        Tab& created = browser.insertTab(window, std::move(owned), index, false);
        browser.createPage(created, view);
        return created.fView;
    }));
    connect("ready-to-show", G_CALLBACK(+[](WebKitWebView* view, Tab* tab) {
        if (std::exchange(tab->fOpensBehind, false))
            return;
        // A window with a size of its own, where Preferences keep it one (#740).
        if (auto* properties = webkit_web_view_get_window_properties(view); properties && !Browser::shared().profile().PopUpsAsTabs(true)) {
            WebKitRectangle size {};
            webkit_window_properties_get_geometry(properties, &size);
            if (size.width > 0 || size.height > 0) {
                Browser::shared().moveToSmallWindow(*tab);
                if (tab->window().fSmall) {
                    tab->window().askSize(std::clamp(size.width > 0 ? size.width : 520, 320, 2000),
                        std::clamp(size.height > 0 ? size.height : 720, 240, 1600) + 48);
                    return;
                }
            }
        }
        tab->window().select(*tab);
        // A small window's (#716), in another window.
        if (Window* focused = Browser::shared().fFocused; focused && focused->fSmall && focused != &tab->window() && focused->find(tab->fOpenerId)
            && tab->window().delegate())
            tab->window().delegate()->presentWindow();
    }));
    connect("enter-fullscreen", G_CALLBACK(+[](WebKitWebView*, Tab* tab) -> gboolean {
        Browser::shared().look().fullscreenChanged(*tab, true);
        tab->window().setPageFullscreen(true);
        if (auto* delegate = tab->window().delegate())
            delegate->fullscreenChanged(*tab, true);
        return FALSE;
    }));
    connect("leave-fullscreen", G_CALLBACK(+[](WebKitWebView*, Tab* tab) -> gboolean {
        Browser::shared().look().fullscreenChanged(*tab, false);
        tab->window().setPageFullscreen(false);
        if (auto* delegate = tab->window().delegate())
            delegate->fullscreenChanged(*tab, false);
        return FALSE;
    }));
    connect("permission-request", G_CALLBACK(+[](WebKitWebView*, WebKitPermissionRequest* request, Tab* tab) -> gboolean {
        Browser::shared().handlePermission(*tab, request);
        return TRUE;
    }));
    // The saved answers about the local network: for a page's
    // navigator.permissions.query(), and for a site's shared worker or service
    // worker, which has no page to ask in (any tab of the session is asked then).
    connect("query-permission-state", G_CALLBACK(+[](WebKitWebView*, WebKitPermissionStateQuery* query, Tab* tab) -> gboolean {
        const std::string name = webkit_permission_state_query_get_name(query);
        if (tab->isTor() || (name != "local-network" && name != "loopback-network"))
            return FALSE;
        auto* origin = webkit_permission_state_query_get_security_origin(query);
        char* text = origin ? webkit_security_origin_to_string(origin) : nullptr;
        const auto saved = text ? Browser::shared().savedPermission(name, text) : std::nullopt;
        g_free(text);
        auto state = WEBKIT_PERMISSION_STATE_PROMPT;
        if (saved && !*saved)
            state = WEBKIT_PERMISSION_STATE_DENIED;
        else if (saved && !tab->unrecorded())
            state = WEBKIT_PERMISSION_STATE_GRANTED;
        webkit_permission_state_query_finish(query, state);
        return TRUE;
    }));
    connect("script-dialog", G_CALLBACK(+[](WebKitWebView*, WebKitScriptDialog* dialog, Tab* tab) -> gboolean {
        // The site is forgotten: its page goes without a question.
        if (tab->fEmptiedForSite && webkit_script_dialog_get_dialog_type(dialog) == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM) {
            webkit_script_dialog_confirm_set_confirmed(dialog, TRUE);
            return TRUE;
        }
        if (webkit_script_dialog_get_dialog_type(dialog) == WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM && Browser::shared().pageAnswered(*tab, dialog))
            return TRUE;
        auto* delegate = tab->window().delegate();
        return delegate && delegate->showScriptDialog(*tab, dialog);
    }));
    connect("run-file-chooser", G_CALLBACK(+[](WebKitWebView* view, WebKitFileChooserRequest* request, Tab* tab) -> gboolean {
        if (PageDrops::chooseFiles(view, request))
            return TRUE;
        auto* delegate = tab->window().delegate();
        return delegate && delegate->showFileChooser(*tab, request);
    }));
    connect("show-option-menu", G_CALLBACK(+[](WebKitWebView*, WebKitOptionMenu* menu, WebKitRectangle* rectangle, Tab* tab) -> gboolean {
        auto* delegate = tab->window().delegate();
        return delegate && delegate->showOptionMenu(*tab, menu, *rectangle);
    }));
    connect("run-color-chooser", G_CALLBACK(+[](WebKitWebView*, WebKitColorChooserRequest* request, Tab* tab) -> gboolean {
        auto* delegate = tab->window().delegate();
        return delegate && delegate->showColorChooser(*tab, request);
    }));
    connect("authenticate", G_CALLBACK(+[](WebKitWebView*, WebKitAuthenticationRequest* request, Tab* tab) -> gboolean {
        switch (webkit_authentication_request_get_scheme(request)) {
        case WEBKIT_AUTHENTICATION_SCHEME_CLIENT_CERTIFICATE_REQUESTED:
            ChooseClientCertificate(*tab, request);
            return TRUE;
        case WEBKIT_AUTHENTICATION_SCHEME_CLIENT_CERTIFICATE_PIN_REQUESTED:
        case WEBKIT_AUTHENTICATION_SCHEME_SERVER_TRUST_EVALUATION_REQUESTED:
            webkit_authentication_request_authenticate(request, nullptr);
            return TRUE;
        default:
            break;
        }
        // Asked again: the proxy did not take the last answer.
        if (webkit_authentication_request_is_for_proxy(request))
            tab->fProxyAnswer.reset();
        // Another site's picture or frame: the server's own answer shows. The
        // first page of a Tor tab has no address in the engine yet, and the
        // tab may have lost its own with that (notify::uri).
        const char* page = webkit_web_view_get_uri(tab->view());
        if (!summit::httpsignin::Asks(Browser::signInRequest(request), page && *page ? std::string(page) : !tab->fUrl.empty() ? tab->fUrl : tab->fUrlBefore)) {
            webkit_authentication_request_authenticate(request, nullptr);
            return TRUE;
        }
        if (!tab->window().delegate())
            return FALSE;
        g_object_set_data_full(G_OBJECT(request), kAskingSession, g_object_ref(Browser::shared().session(*tab)), g_object_unref);
        g_object_set_data_full(G_OBJECT(request), kAskingTab, new uint64_t(tab->id()), [](gpointer data) { delete static_cast<uint64_t*>(data); });
        // The page went before an answer.
        g_signal_connect(request, "cancelled", G_CALLBACK(+[](WebKitAuthenticationRequest* request, gpointer) {
            Browser::shared().dropSignIns([request](const SignInQuestion& question) { return question.request.get() == request; });
        }), nullptr);
        auto& browser = Browser::shared();
        tab->fAsked = tab->fAsked || !tab->fCommitted;
        browser.fSignIns.push_back(std::make_unique<SignInQuestion>(SignInQuestion {
            tab, { WEBKIT_AUTHENTICATION_REQUEST(g_object_ref(request)), g_object_unref }, tab->fCommitted }));
        browser.updatePrompts();
        return TRUE;
    }));
    connect("context-menu", G_CALLBACK(+[](WebKitWebView*, WebKitContextMenu* menu, WebKitHitTestResult* hit, Tab* tab) -> gboolean {
        auto* delegate = tab->window().delegate();
        if (!delegate)
            return FALSE;
        ContextMenuInfo info;
        info.tab = tab;
        info.menu = menu;
        if (webkit_hit_test_result_context_is_link(hit)) {
            info.linkUrl = webkit_hit_test_result_get_link_uri(hit) ?: "";
            info.linkText = webkit_hit_test_result_get_link_label(hit) ?: "";
        }
        if (webkit_hit_test_result_context_is_image(hit))
            info.imageUrl = webkit_hit_test_result_get_image_uri(hit) ?: "";
        if (webkit_hit_test_result_context_is_media(hit))
            info.mediaUrl = webkit_hit_test_result_get_media_uri(hit) ?: "";
        // Players cover their video: the script found it under the pointer.
        info.pictureInPictureToken = Browser::shared().fPictureInPicture->contextToken(*tab);
        info.editable = webkit_hit_test_result_context_is_editable(hit);
        // The selection the page's contextmenu event posted (addSelectionScript),
        // if it came just now.
        if (webkit_hit_test_result_context_is_selection(hit)) {
            auto& selections = Browser::shared().fMenuSelections;
            if (auto found = selections.find(webkit_web_view_get_user_content_manager(tab->view())); found != selections.end()) {
                if (g_get_monotonic_time() - found->second.second < 2 * G_USEC_PER_SEC)
                    info.selectedText = found->second.first;
                selections.erase(found);
            }
        }
        // Private windows' pages too: the engine leaves out the extensions
        // not allowed in private browsing.
        info.extensionMenus = Browser::shared().fExtensions->contextMenuItems();
        // WPE gives the menu's position in its event (WPEEvent); the
        // interface uses the pointer's last position.
        return delegate->showContextMenu(info);
    }));
    static constexpr Browser::PolicyHandler decidePolicy = +[](WebKitWebView* view, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, Tab* tab) -> gboolean {
        if (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
            // A link with target=_blank, or a middle click: a new tab.
            auto* action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
            auto* request = webkit_navigation_action_get_request(action);
            const char* uri = webkit_uri_request_get_uri(request);
            unsigned modifiers = webkit_navigation_action_get_modifiers(action);
            unsigned button = webkit_navigation_action_get_mouse_button(action);
            bool background = button == 2 || (modifiers & WPE_MODIFIER_KEYBOARD_CONTROL);
            // A link for another application opens there, not in a new tab.
            if (uri && Browser::isExternalLink(uri)) {
                webkit_policy_decision_ignore(decision);
                Browser::shared().openExternal(*tab, uri, webkit_navigation_action_is_user_gesture(action));
                return TRUE;
            }
            // A web app's link to a page outside the app (#75): a browser window.
            if (uri && !tab->window().webApp().empty() && (g_str_has_prefix(uri, "https://") || g_str_has_prefix(uri, "http://"))
                && !summit::InWebAppScope(tab->window().webAppScope(), uri)) {
                webkit_policy_decision_ignore(decision);
                Browser::shared().openInBrowser(uri);
                return TRUE;
            }
            // Link preview (#645): a click with Preferences' modifier.
            if (webkit_navigation_action_is_user_gesture(action) && uri && button == 1 && Browser::previewClick(modifiers)
                && tab->window().previewLink(*tab, uri)) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            // A rule for links to another site (#715).
            if (webkit_navigation_action_is_user_gesture(action) && uri && (background || button == 1)
                && webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED
                && Browser::shared().routeFollowed(*tab, uri, !background)) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            // The tab that already shows it (#731); a middle click opens a copy.
            if (webkit_navigation_action_is_user_gesture(action) && uri && !background && button == 1
                && webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED
                && Browser::shared().switchToOpenTab(uri, tab->fContainer, tab)) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            if (webkit_navigation_action_is_user_gesture(action) && uri && (background || button == 1)) {
                Tab& created = tab->window().newTab(uri, false, tab, 0, tab->fContainer);
                // Its opener first: closing it returns there (#633).
                created.fOpenerId = tab->fId;
                if (!background)
                    created.window().select(created);
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            return FALSE; // "create" makes the window (window.open)
        }
        if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
            auto* response = WEBKIT_RESPONSE_POLICY_DECISION(decision);
            if (webkit_response_policy_decision_is_main_frame_main_resource(response)
                && Browser::shared().refusedByProxy(*tab, decision))
                return TRUE;
            if (!webkit_response_policy_decision_is_mime_type_supported(response)
                && webkit_response_policy_decision_is_main_frame_main_resource(response)) {
                webkit_policy_decision_download(decision);
                return TRUE;
            }
            // Onion-Location (#331, #556): an https site that names its onion
            // service gets the onion button, and goes there at once in a Tor
            // window when Preferences › Privacy › Tor says so (as Tor
            // Browser's "prioritize .onion sites").
            if (webkit_response_policy_decision_is_main_frame_main_resource(response)) {
                auto* uriResponse = webkit_response_policy_decision_get_response(response);
                const char* page = uriResponse ? webkit_uri_response_get_uri(uriResponse) : nullptr;
                SoupMessageHeaders* headers = uriResponse ? webkit_uri_response_get_http_headers(uriResponse) : nullptr;
                const char* header = headers ? soup_message_headers_get_one(headers, "Onion-Location") : nullptr;
                auto offer = page && header ? summit::tor::OnionLocationOffer(page, header) : std::nullopt;
                auto& browser = Browser::shared();
                if (offer && tab->isTor() && browser.fTorChoices.openOnionAutomatically) {
                    if (log::Names())
                        g_message("Summit: Tor: the site's onion address (Onion-Location)");
                    tab->fOnionPage.clear();
                    tab->fOnionAddress.clear();
                    webkit_policy_decision_ignore(decision);
                    browser.navigate(*tab, *offer, false);
                    return TRUE;
                }
                // Request-OTR: 1 (#345) on an https page of a normal tab: the
                // prompt before the page is shown. Ignoring this response
                // drops its held cookies in NetworkDataTaskSoup.
                const char* otr = headers ? soup_message_headers_get_one(headers, "Request-OTR") : nullptr;
                if (otr && !strcmp(otr, "1") && page && g_str_has_prefix(page, "https://") && !tab->unrecorded()
                    && tab->window().webApp().empty() && !browser.fOtrVisitedNormally.count(WebHost(page))) {
                    webkit_policy_decision_ignore(decision);
                    browser.askOffTheRecord(*tab, page, "header");
                    return TRUE;
                }
                std::string onionPage = offer && page ? std::string(page) : std::string();
                std::string onionAddress = offer ? *offer : std::string();
                if (onionPage != tab->fOnionPage || onionAddress != tab->fOnionAddress) {
                    tab->fOnionPage = std::move(onionPage);
                    tab->fOnionAddress = std::move(onionAddress);
                    browser.changed(*tab, OnionChanged);
                }
            }
        }
        if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION) {
            auto* action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
            // The links of the card on an extension's store page.
            auto* request = webkit_navigation_action_get_request(action);
            const char* target = webkit_uri_request_get_uri(request);
            // Whether the page it commits is a form's answer (#626).
            if (auto* frame = webkit_navigation_action_get_target_frame_info(action); !frame || webkit_frame_info_is_main_frame(frame)) {
                if (!webkit_navigation_action_is_redirect(action))
                    tab->fHistoryLoad = webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_BACK_FORWARD;
                if (target)
                    tab->fAddress.Decided(target, webkit_navigation_action_is_redirect(action),
                        webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_BACK_FORWARD);
                const char* method = webkit_uri_request_get_http_method(request);
                tab->fPostPending = method && !g_ascii_strcasecmp(method, "POST");
                // The tab goes on: the question about its form goes (#912),
                // unless this is the same step again. A step back first looks
                // for a kept copy, with a POST that is not sent.
                const auto kind = webkit_navigation_action_get_navigation_type(action);
                tab->fByForgetting.Starts(webkit_navigation_action_is_user_gesture(action), webkit_navigation_action_is_redirect(action));
                const bool again = tab->fPostPending && (kind == WEBKIT_NAVIGATION_TYPE_BACK_FORWARD || kind == WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED);
                if (tab->fFormQuestion && !(again && target && tab->fFormQuestion->mainFrame && tab->fFormQuestion->url == target))
                    Browser::shared().dropFormQuestion(*tab);
                if (tab->fLoadStart == summit::LoadStart::Person || webkit_navigation_action_is_user_gesture(action))
                    tab->fFormRefused = false;
                if (!again && kind != WEBKIT_NAVIGATION_TYPE_BACK_FORWARD && kind != WEBKIT_NAVIGATION_TYPE_RELOAD && !webkit_navigation_action_is_redirect(action))
                    tab->fLoadStart = summit::LoadStart::Page;
            }
            // Started by the user (typed, a bookmark, another application, a
            // click or key press) or by the browser: before the bounce
            // tracker below takes the browser's mark (website rules, #635).
            const bool userStarted = webkit_navigation_action_is_user_gesture(action)
                || (!webkit_navigation_action_is_redirect(action) && !tab->fBrowserNavigation.empty())
                || (target && !tab->fFilteredNavigation.empty() && target == tab->fFilteredNavigation && tab->fFilteredUserStarted);
            if (target && Browser::shared().fExtensions->storeOfferChosen(*tab, target)) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            // The links of the Bookmarks and Reading List pages (Pages.h).
            auto* linkFrame = webkit_navigation_action_get_target_frame_info(action);
            if (target && (!linkFrame || webkit_frame_info_is_main_frame(linkFrame))
                && (Browser::shared().fPages->pageLink(*tab, target) || Browser::shared().fFeeds->pageLink(*tab, target))) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            // The Tor page's buttons (summit-tor:, #556).
            if (target && g_str_has_prefix(target, summit::tor::kTorPageScheme) && target[strlen(summit::tor::kTorPageScheme)] == ':') {
                webkit_policy_decision_ignore(decision);
                Browser::shared().torLink(*tab, target);
                return TRUE;
            }
            // The links of Safe Browsing's warning (summit-safety:).
            // Only a link of the page itself, chosen by the person: no
            // script's navigation, and none that another page starts.
            if (target && g_str_has_prefix(target, kSafetyScheme) && target[strlen(kSafetyScheme)] == ':') {
                webkit_policy_decision_ignore(decision);
                auto* source = webkit_navigation_action_get_source_frame_info(action);
                if (webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED
                    && source && webkit_frame_info_is_main_frame(source) && (!linkFrame || webkit_frame_info_is_main_frame(linkFrame)))
                    Browser::shared().safetyLink(*tab, target);
                return TRUE;
            }
            // A web app's link to a page outside the app (#75), clicked: a
            // browser window. (Redirects, such as a sign-in's, stay.)
            if (target && !tab->window().webApp().empty() && webkit_navigation_action_is_user_gesture(action)
                && !webkit_navigation_action_is_redirect(action) && (!linkFrame || webkit_frame_info_is_main_frame(linkFrame))
                && (g_str_has_prefix(target, "https://") || g_str_has_prefix(target, "http://"))
                && !summit::InWebAppScope(tab->window().webAppScope(), target)) {
                webkit_policy_decision_ignore(decision);
                Browser::shared().openInBrowser(target);
                return TRUE;
            }
            // A rule for links to another site (#715).
            if (target && webkit_navigation_action_is_user_gesture(action) && !webkit_navigation_action_is_redirect(action)
                && webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED
                && (!linkFrame || webkit_frame_info_is_main_frame(linkFrame)) && Browser::shared().routeFollowed(*tab, target, true)) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            // A link for another application (mailto:, tel:, ...) (#437).
            if (target && Browser::isExternalLink(target)) {
                webkit_policy_decision_ignore(decision);
                const bool typed = !webkit_navigation_action_is_redirect(action) && !tab->fBrowserNavigation.empty();
                tab->fBrowserNavigation.clear();
                Browser::shared().openExternal(*tab, target, webkit_navigation_action_is_user_gesture(action), typed);
                return TRUE;
            }
            // Link tracking protection (#324, #326): a page's own navigation
            // skips known tracking redirectors and loses the tracking
            // parameters on its way to another site. Not form submissions.
            auto* frame = webkit_navigation_action_get_target_frame_info(action);
            auto type = webkit_navigation_action_get_navigation_type(action);
            const char* method = webkit_uri_request_get_http_method(request);
            // A link, a form, Back or Reload: no longer what was typed (#722).
            if ((!frame || webkit_frame_info_is_main_frame(frame)) && !webkit_navigation_action_is_redirect(action) && type != WEBKIT_NAVIGATION_TYPE_OTHER) {
                Browser::shared().fTypedRedirects.Closed(static_cast<int64_t>(tab->fId));
                tab->fHttpsOnlyRounds.Reset();
            }
            // Bounce tracking (#326): what the user acted on, and the sites
            // a navigation went through on its way elsewhere. A redirect
            // comes from the address the last navigation went to.
            if (target && (!frame || webkit_frame_info_is_main_frame(frame)) && !tab->unrecorded() && type != WEBKIT_NAVIGATION_TYPE_BACK_FORWARD
                && type != WEBKIT_NAVIGATION_TYPE_RELOAD) {
                const bool redirect = webkit_navigation_action_is_redirect(action);
                const char* current = webkit_web_view_get_uri(view);
                const std::string source = redirect ? tab->fLastNavigationTarget : current ? current : "";
                if (target == tab->fFilteredNavigation)
                    tab->fFilteredNavigation.clear();
                else {
                    // (Compared loosely: the engine may write the address its own way.)
                    const bool browserInitiated = !redirect && !tab->fBrowserNavigation.empty();
                    Browser::shared().fProtections->navigationDecided(source, target, redirect, webkit_navigation_action_is_user_gesture(action),
                        type == WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED || type == WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED, browserInitiated);
                }
                if (!redirect)
                    tab->fBrowserNavigation.clear();
                tab->fLastNavigationTarget = target;
            }
            if (target && (!frame || webkit_frame_info_is_main_frame(frame)) && type != WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED
                && type != WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED && (!method || !strcmp(method, "GET"))) {
                const char* current = webkit_web_view_get_uri(view);
                auto replacement = Browser::shared().fProtections->filterNavigation(target, current ? current : "", tab->fPrivate);
                if (replacement && !tab->unrecorded())
                    Browser::shared().fProtections->recordParametersStripped();
                // The addresses that are rewritten (#715).
                if (!webkit_navigation_action_is_redirect(action) && type != WEBKIT_NAVIGATION_TYPE_BACK_FORWARD && type != WEBKIT_NAVIGATION_TYPE_RELOAD)
                    if (auto rewritten = Browser::shared().rewrittenAddress(replacement ? *replacement : std::string(target)))
                        replacement = std::move(rewritten);
                if (replacement) {
                    const std::string entered = tab->fAddress.DecidedEntered() ? tab->fAddress.EnteredAddress() : std::string();
                    webkit_policy_decision_ignore(decision);
                    tab->fFilteredNavigation = *replacement;
                    tab->fFilteredUserStarted = userStarted;
                    Browser::shared().loadIn(*tab, *replacement, entered);
                    return TRUE;
                }
            }
            // Off the record (#345): a visit's page that goes to another
            // site loads there in the window's own session; a normal tab
            // asks before it goes to a site on the list.
            if (target && (!frame || webkit_frame_info_is_main_frame(frame)) && strcmp(target, "about:blank")
                && !g_str_has_prefix(target, "about:blank#")) {
                if (tab->fOtr && !summit::requestotr::OnSite(target, tab->fOtr->site)) {
                    webkit_policy_decision_ignore(decision);
                    std::string leaving = target;
                    g_idle_add_once([](gpointer data) {
                        auto* call = static_cast<std::pair<uint64_t, std::string>*>(data);
                        for (auto& window : Browser::shared().fWindows) {
                            if (Tab* tab = window->find(call->first)) {
                                Browser::shared().endOffTheRecord(*tab, call->second);
                                break;
                            }
                        }
                        delete call;
                    }, new std::pair<uint64_t, std::string>(tab->fId, leaving));
                    return TRUE;
                }
            }
            // The questions before a site is contacted, for links, redirects
            // and steps in the history; frames on the block lists (#483).
            if (target && (!frame || webkit_frame_info_is_main_frame(frame) ? Browser::shared().askBeforeContact(*tab, target)
                                                                           : Browser::shared().stopDangerousNavigation(*tab, target, false))) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            unsigned modifiers = webkit_navigation_action_get_modifiers(action);
            unsigned button = webkit_navigation_action_get_mouse_button(action);
            if (target && button == 1 && webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED
                && webkit_navigation_action_is_user_gesture(action) && (!frame || webkit_frame_info_is_main_frame(frame))) {
                Window& window = tab->window();
                // Link preview (#645): a click with Preferences' modifier.
                if (Browser::previewClick(modifiers) && window.previewLink(*tab, target)) {
                    webkit_policy_decision_ignore(decision);
                    return TRUE;
                }
                // The tab that already shows it (#731).
                if (!Browser::keyboardModifiers(modifiers) && (!method || !strcmp(method, "GET"))
                    && Browser::shared().switchToOpenTab(target, tab->fContainer, tab)) {
                    webkit_policy_decision_ignore(decision);
                    return TRUE;
                }
                // A pinned tab's plain click to another site (#632): the
                // pinned page stays; the link in a preview, else in a tab
                // after the pinned ones.
                if (tab->fPinned && !tab->fOtr && !Browser::keyboardModifiers(modifiers) && tab->showsPage()
                    && summit::LeavesPinnedSite(tab->fUrl, target)) {
                    webkit_policy_decision_ignore(decision);
                    if (!window.previewLink(*tab, target)) {
                        Tab* lastPinned = nullptr;
                        for (const auto& other : window.tabs())
                            if (other->fPinned)
                                lastPinned = other.get();
                        Tab& created = window.newTab(target, false, lastPinned, 0, tab->fContainer);
                        created.fOpenerId = tab->fId;
                        window.select(created);
                    }
                    return TRUE;
                }
            }
            // Control-click or a middle click on a link: a background tab. A
            // page may repeat the click itself: the engine gives that one the
            // keys of the person's click, but no button (#1097).
            const bool repeated = !button && webkit_navigation_action_is_user_gesture(action);
            if (webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED
                && (button == 2 || ((button == 1 || repeated) && (modifiers & WPE_MODIFIER_KEYBOARD_CONTROL)))) {
                const char* uri = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
                Tab& created = tab->window().newTab(uri, false, tab, 0, tab->fContainer);
                created.fOpenerId = tab->fId;
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            // Website rules (#635): a site that always opens in another
            // container opens in a new tab of it. Not going back or forward,
            // nor a reload.
            if (target && (!frame || webkit_frame_info_is_main_frame(frame)) && type != WEBKIT_NAVIGATION_TYPE_BACK_FORWARD
                && type != WEBKIT_NAVIGATION_TYPE_RELOAD && (g_str_has_prefix(target, "https://") || g_str_has_prefix(target, "http://"))) {
                const bool form = type == WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED || type == WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED
                    || (method && strcmp(method, "GET"));
                if (Browser::shared().routeToContainer(*tab, target, webkit_navigation_action_is_redirect(action), form, userStarted)) {
                    webkit_policy_decision_ignore(decision);
                    return TRUE;
                }
            }
            // A form would be sent again (#912): asked last, so that nothing
            // else asks after the yes.
            if (target && type == WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED && !webkit_navigation_action_is_redirect(action)
                && Browser::shared().holdFormResend(*tab, decision, target, !frame || webkit_frame_info_is_main_frame(frame), method))
                return TRUE;
            // The site's scripts and HTTPS choices, for the page's own navigations.
            if (target && (!frame || webkit_frame_info_is_main_frame(frame)))
                return Browser::shared().applySitePolicies(*tab, decision, target, method);
        }
        return FALSE;
    };
    connect("decide-policy", G_CALLBACK(+[](WebKitWebView* view, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, Tab* tab) -> gboolean {
        if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION && Browser::shared().holdForLists(*tab, view, decision, decidePolicy))
            return TRUE;
        return decidePolicy(view, decision, type, tab);
    }));
}

// The cookies and data of a time range, by site (SiteForgetting.h). uses: what
// the history says; the dates of the cookies are added, and the sites that have
// data. One decision for the profile and every container.
void Browser::clearSitesSince(int64_t since, int64_t until, bool usedBefore, summit::forgetting::SiteUses uses, std::function<void(const std::string&)> done)
{
    struct Gathering {
        int count = 1;
        summit::forgetting::SiteUses uses;
        std::string error;
        std::function<void(Gathering&)> decide;
        void gathered(GError* failed)
        {
            if (failed && error.empty())
                error = failed->message;
            g_clear_error(&failed);
            if (--count == 0)
                decide(*this);
        }
    };
    using Shared = std::shared_ptr<Gathering>;
    auto all = std::make_shared<Gathering>();
    all->uses = std::move(uses);
    all->decide = [this, since, until, usedBefore, done = std::move(done)](Gathering& all) {
        // Without the cookies' dates a site used before may look new.
        if (!all.error.empty()) {
            ++fClearingErrors;
            done(all.error);
            return;
        }
        // First used after the range.
        std::erase_if(all.uses, [&](const auto& entry) { return !entry.second.unknown && entry.second.first > until; });
        std::set<std::string> kept;
        for (const auto& [site, shields] : fProfile.siteShields) {
            if (shields.keepSignedIn)
                kept.insert(site);
        }
        const auto sites = summit::forgetting::SitesToClearSince(all.uses, since, usedBefore, kept);
        for (const auto& saved : savedPermissions()) {
            if (summit::forgetting::ClearsPermission(sites, saved.origin))
                removeSavedPermission(saved.permission, saved.origin);
        }
        if (sites.empty())
            done({ });
        else
            clearWebsiteData(DataTypes(true, false), { }, sites, [done] { done({ }); });
    };
    for (auto* session : sessionsForClearing()) {
        all->count += 2;
        webkit_cookie_manager_get_all_cookies(webkit_network_session_get_cookie_manager(session), nullptr,
            [](GObject* object, GAsyncResult* result, gpointer data) {
                std::unique_ptr<Shared> all(static_cast<Shared*>(data));
                GError* error = nullptr;
                GList* cookies = webkit_cookie_manager_get_all_cookies_finish(WEBKIT_COOKIE_MANAGER(object), result, &error);
                for (GList* item = cookies; item; item = item->next) {
                    auto* cookie = static_cast<SoupCookie*>(item->data);
                    const char* domain = soup_cookie_get_domain(cookie);
                    if (domain && *domain)
                        (*all)->uses[summit::RegistrableDomain(domain + (*domain == '.'))].At(soup_cookie_get_last_modified(cookie) / G_TIME_SPAN_SECOND);
                }
                g_list_free_full(cookies, reinterpret_cast<GDestroyNotify>(soup_cookie_free));
                (*all)->gathered(error);
            }, new Shared(all));
        webkit_website_data_manager_fetch(webkit_network_session_get_website_data_manager(session),
            static_cast<WebKitWebsiteDataTypes>(DataTypes(true, false)), nullptr,
            [](GObject* object, GAsyncResult* result, gpointer data) {
                std::unique_ptr<Shared> all(static_cast<Shared*>(data));
                GError* error = nullptr;
                GList* found = webkit_website_data_manager_fetch_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, &error);
                for (GList* item = found; item; item = item->next) {
                    const char* name = webkit_website_data_get_name(static_cast<WebKitWebsiteData*>(item->data));
                    (*all)->uses.try_emplace(summit::RegistrableDomain(name ? name : ""));
                }
                g_list_free_full(found, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
                (*all)->gathered(error);
            }, new Shared(all));
    }
    all->gathered(nullptr);
}

void Browser::clearBounces(int64_t since, std::function<void()> done)
{
    // Those that still have something stored are not forgotten as used: their
    // sign-ins would go with the next page that redirects through them. The
    // time says nothing of the range.
    fSiteForgetting->fetch([this, since, done = std::move(done), held = holdQuit()](std::vector<SiteData> sites) {
        std::set<std::string> withData;
        for (const auto& data : sites)
            if (data.cookies || data.storage)
                withData.insert(data.site);
        fProtections->forgetBouncesSince(since, withData, since > 0 ? since - 1 : std::time(nullptr));
        if (done)
            done();
    });
}

void Browser::clearBrowsingData(int64_t since, const ClearChoices& choices, std::function<void(const std::string&)> done, std::shared_ptr<Clearing> left)
{
    DropPlayerPictures();
    // A time range clears cookies and data by site (#1007): what the history
    // says of the sites, before it goes.
    const bool bySite = choices.cookies && since > 0;
    summit::forgetting::SiteUses uses;
    for (const auto& source : bySite ? historySources() : std::vector<summit::HistorySource>()) {
        for (const auto& [site, use] : summit::forgetting::UsesOf(*source.history)) {
            auto& all = uses[site];
            if (use.unknown)
                all.At(0);
            for (const auto time : { use.first, use.last })
                if (time > 0)
                    all.At(time);
        }
    }
    // Noted first, with a fixed end: what comes later stays when the next
    // start has to do it again.
    if (!left) {
        summit::quitclearing::Pending::Clearing what;
        // One container's is cleared at once, not again after a crash.
        for (const auto& [chosen, kind] : { std::pair { choices.history && !choices.historyOf, "history" }, { choices.cookies, "cookies" }, { choices.cache, "cache" },
                 { choices.downloads, "downloads" }, { choices.usedBefore, "used-before" } })
            if (chosen)
                what.kinds.insert(kind);
        what.since = std::max<int64_t>(since, 0);
        what.until = std::time(nullptr);
        // The history's word for these sites goes at once.
        for (const auto& [site, use] : uses)
            if (use.last >= since)
                what.visited.insert(site);
        left = noteClearing(std::move(what));
    } else if (bySite) {
        for (const auto& site : left->what.visited)
            uses[site].At(left->what.until);
    }
    const int64_t until = left->what.until;
    const bool sharedHistory = choices.history && !choices.historyOf.value_or(0);
    if (choices.history) {
        clearFormHistory(since, choices.historyOf);
        if (choices.historyOf != 0u)
            clearOwnHistories(since, until, choices.historyOf);
    }
    if (sharedHistory) {
        auto removal = historyRemoval(since, until);
        removal(fProfile);
        clearTabLists();
        dropTabChanges();
        fSinceLastVisit->forgetSince(since);
        // What was learned of the sites' own dark versions went with it (#739).
        fPageTools->sitesChanged();
        updateFamiliarHosts();
        // The Privacy Report's counts say which sites were visited.
        fProtections->forgetStatisticsSince(since);
        saveAndScrub(removal, since);
    }
    if (choices.downloads)
        fDownloads->clear(true);
    // Since Last Visit's pages are site data, as the cookies are.
    if (choices.cookies && !bySite)
        fSinceLastVisit->forgetSiteData({ }, 0, { });
    const unsigned types = DataTypes(choices.cookies && !bySite, choices.cache);
    // done once the engine finished every part, with the first error.
    struct Pending {
        int count = 1;
        std::string error;
        std::function<void(const std::string&)> done;
        void finished(const std::string& message = { })
        {
            if (error.empty())
                error = message;
            if (--count == 0 && done)
                done(error);
        }
    };
    auto pending = std::make_shared<Pending>();
    pending->done = [this, since, bounces = sharedHistory || choices.cookies, done = std::move(done), left = std::move(left)](const std::string& error) mutable {
        auto finish = [done = std::move(done), left = std::move(left), error]() mutable {
            left.reset();
            if (done)
                done(error);
        };
        if (bounces)
            clearBounces(since, std::move(finish));
        else
            finish();
    };
    // The engine forgets the names and passwords typed for websites and
    // proxies with the cookies; Summit's own requests do as well. What the
    // person chose to remember stays in the keyring.
    if (choices.cookies) {
        for (auto* each : sessionsForClearing()) {
            ForgetProxySignIns(each);
            DropServedSignIns(each);
        }
        // Also an answer that waits for its page (#1002).
        for (auto& window : fWindows)
            for (auto& tab : window->tabs())
                if (!tab->fPrivate)
                    tab->fProxyAnswer.reset();
        giveOwnRequestWay();
    }
    if (choices.history) {
        ++pending->count;
        clearSiteIcons([pending] { pending->finished(); });
    }
    // The profile's session and every container's (#528, as Firefox).
    for (auto* each : types ? sessionsForClearing() : std::vector<WebKitNetworkSession*>()) {
        auto* manager = webkit_network_session_get_website_data_manager(each);
        if (choices.cache)
            scriptcache::Remove({ containerOf(each), { }, { }, since });
        auto cleared = [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::shared_ptr<Pending>> pending(static_cast<std::shared_ptr<Pending>*>(data));
            GError* error = nullptr;
            if (!webkit_website_data_manager_clear_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, &error))
                ++Browser::shared().fClearingErrors;
            std::string message = error && error->message ? error->message : "";
            g_clear_error(&error);
            (*pending)->finished(message);
        };
        // With a time range only the cache is left here: what was stored in
        // that time goes. The memory cache goes whole.
        const GTimeSpan span = since > 0 ? std::max<GTimeSpan>(1, (static_cast<GTimeSpan>(std::time(nullptr)) - since) * G_TIME_SPAN_SECOND) : 0;
        ++pending->count;
        webkit_website_data_manager_clear(manager, static_cast<WebKitWebsiteDataTypes>(types), span, nullptr, cleared, new std::shared_ptr<Pending>(pending));
    }
    if (bySite) {
        ++pending->count;
        clearSitesSince(since, until, choices.usedBefore, std::move(uses), [pending](const std::string& error) { pending->finished(error); });
    }
    pending->finished();
}

std::vector<Browser::SavedPermission> Browser::savedPermissions()
{
    if (!fProfile.DropExpiredSitePermissions(NowSeconds()).empty())
        saveSoon();
    std::vector<SavedPermission> list;
    for (const auto& [permission, origins] : fProfile.sitePermissions) {
        for (const auto& [origin, allowed] : origins) {
            std::string site = origin;
            if (const auto space = origin.find(' '); permission == "storage-access" && space != std::string::npos)
                site = origin.substr(space + 1) + " on " + origin.substr(0, space);
            list.push_back({ permission, origin, site, allowed, fProfile.SitePermissionUntil(permission, origin) });
        }
    }
    std::sort(list.begin(), list.end(), [](const SavedPermission& a, const SavedPermission& b) {
        return std::tie(a.origin, a.permission) < std::tie(b.origin, b.permission);
    });
    return list;
}

std::map<std::string, bool> Browser::notificationPermissions() const
{
    std::map<std::string, bool> permissions = fSessionNotificationPermissions;
    if (auto saved = fProfile.sitePermissions.find("notifications"); saved != fProfile.sitePermissions.end()) {
        for (const auto& [origin, allowed] : saved->second)
            permissions[origin] = allowed;
    }
    return permissions;
}

void Browser::initializeNotificationPermissions()
{
    // The running processes first, so that what they know matches.
    syncNotificationPermissions();
    GList* allowed = nullptr;
    GList* denied = nullptr;
    for (const auto& [origin, allow] : fAppliedNotificationPermissions) {
        if (auto* securityOrigin = webkit_security_origin_new_for_uri(origin.c_str()))
            (allow ? allowed : denied) = g_list_prepend(allow ? allowed : denied, securityOrigin);
    }
    webkit_web_context_initialize_notification_permissions(fContext, allowed, denied);
    g_list_free_full(allowed, reinterpret_cast<GDestroyNotify>(webkit_security_origin_unref));
    g_list_free_full(denied, reinterpret_cast<GDestroyNotify>(webkit_security_origin_unref));
}

void Browser::syncNotificationPermissions()
{
    if (!fContext)
        return;
    auto current = notificationPermissions();
    for (const auto& [origin, allowed] : current) {
        auto applied = fAppliedNotificationPermissions.find(origin);
        if (applied == fAppliedNotificationPermissions.end() || applied->second != allowed)
            webkit_summit_web_context_notification_permission_changed(fContext, origin.c_str(), allowed ? 1 : 0);
    }
    for (const auto& [origin, allowed] : fAppliedNotificationPermissions) {
        if (!current.count(origin))
            webkit_summit_web_context_notification_permission_changed(fContext, origin.c_str(), -1);
    }
    fAppliedNotificationPermissions = std::move(current);
}

bool Browser::keepRunningForNotifications() const
{
    if (fAutomation || fQuitting || !fProfile.backgroundNotifications)
        return false;
    auto notifications = fProfile.sitePermissions.find("notifications");
    if (notifications == fProfile.sitePermissions.end())
        return false;
    return std::any_of(notifications->second.begin(), notifications->second.end(), [](const auto& entry) { return entry.second; });
}

WebKitWebView* Browser::openWindowForServiceWorker(WebKitNetworkSession* session, const char* url, gpointer data)
{
    auto& browser = *static_cast<Browser*>(data);
    if (!url || !*url)
        return nullptr;
    // The tab goes in the session's container, as air/OS's.
    uint32_t container = 0;
    for (const auto& [id, each] : browser.fContainerSessions) {
        if (each == session)
            container = id;
    }
    if (!container && session != browser.fSession)
        return nullptr;
    auto browserWindow = [](Window* window) { return window && !window->isPrivate() && window->webApp().empty(); };
    Window* target = browserWindow(browser.fFocused) ? browser.fFocused : nullptr;
    for (auto it = browser.fWindows.rbegin(); !target && it != browser.fWindows.rend(); ++it) {
        if (browserWindow(it->get()))
            target = it->get();
    }
    if (!target && browser.windowFactory)
        target = browser.newNormalWindow();
    if (!target)
        return nullptr;
    Tab& tab = browser.openTab(*target, url, true, 0, container);
    if (!tab.fView)
        browser.createPage(tab);
    if (target->delegate())
        target->delegate()->presentWindow();
    return tab.fView;
}

void Browser::removeSavedPermission(const std::string& permission, const std::string& origin)
{
    if (fProfile.SetSitePermission(permission, origin, std::nullopt))
        saveSoon();
    // Counts at once, also in a page that was refused before the answer was saved.
    for (auto& window : fWindows)
        for (auto& tab : window->tabs())
            tab->fRefused.erase(permission + " " + origin);
}

std::optional<bool> Browser::siteAutoplay(const Tab& tab) const
{
    const auto list = fProfile.sitePermissions.find("autoplay");
    if (list == fProfile.sitePermissions.end() || !tab.fView)
        return std::nullopt;
    const auto answer = list->second.find(PageOrigin(tab));
    return answer == list->second.end() ? std::nullopt : std::optional(answer->second);
}

void Browser::setSiteAutoplay(Tab& tab, std::optional<bool> allowed)
{
    if (!shieldEditable(tab) || !tab.fView)
        return;
    const std::string origin = PageOrigin(tab);
    if (!fProfile.SetSitePermission("autoplay", origin, allowed))
        return;
    saveSoon();
    for (auto& window : fWindows) {
        for (auto& other : window->tabs()) {
            if (!other->unrecorded() && other->fView && PageOrigin(*other) == origin)
                reload(*other, false, other.get() == &tab ? summit::LoadStart::Person : summit::LoadStart::Summit);
        }
    }
}

void Browser::removeAllSavedPermissions()
{
    for (const auto& saved : savedPermissions())
        removeSavedPermission(saved.permission, saved.origin);
}

// ---------------------------------------------------------------- shields, forgetting (#483)

// The lists of a new profile, or of one after an update, are put in place while
// the first pages already load (#858). Such a page waits here with its decision
// not yet made, and then goes through decide-policy as it would have. So does
// every page while what the last run left over is cleared (#819), and while an
// extension that blocks loads after a start and brings its rules (#1072, #1213):
// whenever the page comes, for the time summit::PagesWaitForRules says (#1314).
bool Browser::holdForLists(Tab& tab, WebKitWebView* view, WebKitPolicyDecision* decision, PolicyHandler decide)
{
    constexpr int64_t kStart = 10000; // a first page later than this does not wait for the lists
    // Nothing of an extension runs in a Tor window.
    const bool rules = !tab.isTor() && fExtensions && fExtensions->pagesWaitForRules(tab.fPrivate);
    if (!fListsWaitOver && fHeld.empty() && ((!rules && (!fProtections || !fProtections->pagesWaitForLists()))
        || (!fListsWaitSince && NowMs() - fStartedAt > kStart))) {
        fListsWaitOver = true;
        if (fProtections && fProtections->pagesWaitForLists() && !summit::ContentBlockerService::Shared().ListsReady())
            std::fprintf(stderr, "Summit: content blocker: lists not ready %lld ms after the start; pages load without them\n", static_cast<long long>(NowMs() - fStartedAt));
    }
    const bool lists = fHoldForClearing || (!fListsWaitOver && fProtections && fProtections->pagesWaitForLists());
    if (!lists && !rules)
        return false;
    auto* action = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    auto* frame = webkit_navigation_action_get_target_frame_info(action);
    const char* target = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
    if (!target || (frame && !webkit_frame_info_is_main_frame(frame)))
        return false;
    if (!g_str_has_prefix(target, "https://") && !g_str_has_prefix(target, "http://")) {
        dropHeld(tab.fId); // in place of a page that waits
        return false;
    }
    // A site whose blocker is off, with its subdomains as in the engine.
    if (!fHoldForClearing && !rules && !tab.unrecorded()) {
        const auto off = fProfile.BlockerSitesOff();
        for (std::string host = summit::CrossSiteCookieSite(target); !host.empty();) {
            if (off.count(host))
                return false;
            const size_t dot = host.find('.');
            host = dot == std::string::npos ? std::string() : host.substr(dot + 1);
        }
    }
    // One page a tab: the navigation this one replaces is over.
    dropHeld(tab.fId);
    fHeld.push_back({ tab.fId, view, WEBKIT_POLICY_DECISION(g_object_ref(decision)), decide, tab.fPrivate, lists, rules, NowMs() });
    // The engine says that a load started only after this decision. The window
    // shows it from now on, with Stop. Not a page that was stopped before the
    // engine asked for it: that one never loads.
    if (!std::exchange(tab.fStoppedEarly, false) && !tab.fLoading) {
        tab.fLoading = true;
        tab.fProgress = 0;
        changed(tab, LoadingChanged);
    }
    if (!fListsWaitSince) {
        fListsWaitSince = NowMs();
        fListsClock = summit::RulesClock(fListsWaitSince, 50);
        // The tracker hosts are looked for from now on too, and what waits for
        // them waits no longer than from now on (#865).
        summit::ContentBlockerService::Shared().PageLoadStarted();
    }
    if (!fHeldTimer) {
        fHeldTimer = g_timeout_add(5, [](gpointer) -> gboolean {
            auto& browser = Browser::shared();
            const int64_t waited = NowMs() - browser.fListsWaitSince;
            const int64_t counted = browser.fListsClock.Look(NowMs());
            // Ten seconds at most, for an engine that does not answer.
            if (browser.fHoldForClearing && waited < 10000)
                return G_SOURCE_CONTINUE;
            browser.fHoldForClearing = false;
            if (!browser.fListsWaitOver) {
                const bool ready = !browser.fProtections || !browser.fProtections->pagesWaitForLists()
                    || summit::ContentBlockerService::Shared().ListsReady();
                // The service says ready on its own thread; the engine takes the
                // lists on this one. So a turn later.
                if (ready && !std::exchange(browser.fListsSeenReady, true))
                    return G_SOURCE_CONTINUE;
                // Two seconds, without those in which this thread was blocked
                // (#1311, #1314); ten in all.
                browser.fListsWaitOver = ready || counted >= 2000 || waited >= 10000;
                if (!ready && browser.fListsWaitOver)
                    std::fprintf(stderr, "Summit: content blocker: lists not ready after %lld ms; pages load without them\n", static_cast<long long>(waited));
            }
            return browser.releaseHeld() ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
        }, nullptr);
    }
    return true;
}

// The tab's page is no longer wanted (0: no tab's is).
void Browser::dropHeld(uint64_t tab)
{
    for (size_t i = fHeld.size(); i--;) {
        if (tab && fHeld[i].tab != tab)
            continue;
        auto* decision = fHeld[i].decision;
        fHeld.erase(fHeld.begin() + i);
        webkit_policy_decision_ignore(decision);
        g_object_unref(decision);
    }
}

// A page that waited does not load after all: it was stopped, or its address
// went elsewhere.
void Browser::heldEnded(Tab& tab)
{
    if (!tab.fLoading || !tab.fView || webkit_web_view_is_loading(tab.fView))
        return;
    tab.fLoading = false;
    changed(tab, LoadingChanged);
}

// The pages that wait for nothing any more, each by itself: one in a Tor window
// does not wait for an extension.
bool Browser::releaseHeld()
{
    std::vector<HeldNavigation> ready;
    for (size_t i = 0; i < fHeld.size();) {
        auto& held = fHeld[i];
        if ((held.lists && !fListsWaitOver) || (held.rules && fExtensions && fExtensions->pagesWaitForRules(held.isPrivate))) {
            ++i;
            continue;
        }
        ready.push_back(held);
        fHeld.erase(fHeld.begin() + i);
    }
    // A decision can bring the next page that waits, with a timer of its own.
    const bool more = !fHeld.empty();
    if (!more)
        fHeldTimer = 0;
    int64_t longest = 0;
    for (const auto& held : ready)
        longest = std::max(longest, NowMs() - held.since);
    if (longest >= 100)
        std::fprintf(stderr, "Summit: content blocker: the first page waited %lld ms for the lists%s\n", static_cast<long long>(longest),
            std::any_of(ready.begin(), ready.end(), [](const auto& held) { return held.rules; }) ? " or an extension's rules" : "");
    for (auto& held : ready) {
        // Each looked up anew: a decision can close tabs.
        Tab* tab = nullptr;
        for (auto& window : fWindows)
            if (!tab)
                tab = window->find(held.tab);
        if (!tab || tab->fView != held.view)
            webkit_policy_decision_ignore(held.decision);
        else if (!held.decide(held.view, held.decision, WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION, tab))
            webkit_policy_decision_use(held.decision);
        else if (Tab* still = findTab(held.tab); still && still->fView == held.view)
            heldEnded(*still);
        g_object_unref(held.decision);
    }
    return more;
}

std::string Browser::shieldSite(const Tab& tab)
{
    if (tab.fUrl.rfind("http://", 0) && tab.fUrl.rfind("https://", 0))
        return { };
    return summit::CrossSiteCookieSite(tab.fUrl);
}

bool Browser::shieldEditable(const Tab& tab) const
{
    return !tab.fPrivate && !shieldSite(tab).empty();
}

void Browser::changeShield(Tab& tab, const std::string& permission, int32_t state)
{
    if (!shieldEditable(tab))
        return;
    const std::string site = shieldSite(tab);
    auto choices = fProfile.ShieldChoices(site);
    if (!summit::ApplyShieldChange(choices, permission, state) || !fProfile.SetShieldChoices(site, choices))
        return;
    // Only HTTPS chosen again takes back the HTTPS-Only page's Continue.
    if (permission == "https-only" || permission == "forget")
        fHttpsOnly.Forget(site);
    // Forget takes back a visit despite the blocked page warning (#636).
    if (permission == "forget")
        summit::ContentBlockerService::Shared().SetPageAllowed(site, summit::BrowsingKind::Ordinary, false);
    fProtections->siteChanged(site);
    applyHardened();
    applyCrossSiteCookies();
    saveSoon();
    fSiteForgetting->look();
    // When its tabs close is nothing its pages show.
    if (permission == "forget-on-close")
        return;
    // Its pages load again with the change (the blocker's lists, hardened
    // mode and fingerprinting are decided as a page loads).
    for (auto& window : fWindows) {
        for (auto& other : window->tabs()) {
            if (!other->fPrivate && shieldSite(*other) == site && other->fView)
                reload(*other, false, other.get() == &tab ? summit::LoadStart::Person : summit::LoadStart::Summit);
        }
    }
}

void Browser::clearWebsiteData(unsigned types, std::set<std::string> kept, std::vector<std::string> sites, std::function<void()> done)
{
    // Shields name hosts ("mail.example.com"), the engine's data is by site.
    std::set<std::string> keptSites;
    for (const auto& host : kept)
        keptSites.insert(summit::RegistrableDomain(host));
    kept = std::move(keptSites);
    const bool chosen = !sites.empty();
    for (auto& host : sites)
        host = summit::RegistrableDomain(host);
    std::erase(sites, "");
    if (chosen && sites.empty()) { // None of them is a site: that is not all of them.
        if (done)
            done();
        return;
    }
    // Since Last Visit's pages go with the sites' cookies.
    if ((types & WEBKIT_WEBSITE_DATA_COOKIES) && fSinceLastVisit)
        fSinceLastVisit->forgetSiteData(sites, 0, { kept.begin(), kept.end() });
    // Forget This Site and clearing on quit wait for every store (#528).
    const auto sessions = sessionsForClearing();
    auto remaining = std::make_shared<size_t>(sessions.size());
    auto shared = std::make_shared<std::function<void()>>(std::move(done));
    for (auto* each : sessions) {
        // What was typed for the sites' sign-in questions goes with the cookies.
        if (types & WEBKIT_WEBSITE_DATA_COOKIES)
            for (const auto& site : sites) {
                DropServedSignIns(each, site);
                webkit_summit_network_session_forget_site_sign_ins(each, site.c_str());
            }
        clearWebsiteDataOf(each, types, kept, sites, [remaining, shared] {
            if (--*remaining == 0 && *shared)
                (*shared)();
        });
    }
}

void Browser::clearWebsiteDataOf(WebKitNetworkSession* session, unsigned types, std::set<std::string> kept, std::vector<std::string> sites, std::function<void()> done)
{
    auto* manager = webkit_network_session_get_website_data_manager(session);
    // The engine's clearing does not know the compiled scripts.
    if (types & WEBKIT_WEBSITE_DATA_DISK_CACHE)
        scriptcache::Remove({ containerOf(session), { sites.begin(), sites.end() }, kept, 0 });
    auto* callback = new std::function<void()>([done = std::move(done), held = holdQuit()] {
        if (done)
            done();
    });
    auto finished = [](GObject* object, GAsyncResult* result, gpointer data) {
        std::unique_ptr<std::function<void()>> done(static_cast<std::function<void()>*>(data));
        GError* error = nullptr;
        if (!webkit_website_data_manager_clear_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, &error)) {
            ++Browser::shared().fClearingErrors;
            g_warning("Summit: clearing website data: %s", error ? log::Plain(error->message) : "?");
        }
        g_clear_error(&error);
        if (*done)
            (*done)();
    };
    if (sites.empty() && kept.empty()) {
        if (types & WEBKIT_WEBSITE_DATA_COOKIES) {
            ForgetProxySignIns(session);
            DropServedSignIns(session);
        }
        webkit_website_data_manager_clear(manager, static_cast<WebKitWebsiteDataTypes>(types), 0, nullptr, finished, callback);
        return;
    }
    // Only some sites (forgotten), or all but some (kept signed in): which
    // have data first, by registrable domain.
    struct Request {
        unsigned types;
        std::set<std::string> kept, sites;
        std::function<void()>* done;
    };
    auto* request = new Request { types, std::move(kept), { sites.begin(), sites.end() }, callback };
    webkit_website_data_manager_fetch(manager, static_cast<WebKitWebsiteDataTypes>(types), nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Request> request(static_cast<Request*>(data));
            auto* manager = WEBKIT_WEBSITE_DATA_MANAGER(object);
            GError* error = nullptr;
            GList* all = webkit_website_data_manager_fetch_finish(manager, result, &error);
            if (error) {
                ++Browser::shared().fClearingErrors;
                g_warning("Summit: looking for website data to clear: %s", log::Plain(error->message));
                g_error_free(error);
            }
            GList* chosen = nullptr;
            for (GList* item = all; item; item = item->next) {
                auto* data = static_cast<WebKitWebsiteData*>(item->data);
                const char* name = webkit_website_data_get_name(data);
                const std::string site = summit::RegistrableDomain(name ? name : "");
                const bool remove = request->sites.empty() ? !request->kept.contains(site) : request->sites.contains(site);
                if (remove)
                    chosen = g_list_prepend(chosen, data);
            }
            if (!chosen) {
                g_list_free_full(all, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
                std::unique_ptr<std::function<void()>> done(request->done);
                if (*done)
                    (*done)();
                return;
            }
            webkit_website_data_manager_remove(manager, static_cast<WebKitWebsiteDataTypes>(request->types), chosen, nullptr,
                [](GObject* object, GAsyncResult* result, gpointer data) {
                    std::unique_ptr<std::function<void()>> done(static_cast<std::function<void()>*>(data));
                    GError* error = nullptr;
                    if (!webkit_website_data_manager_remove_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, &error)) {
                        ++Browser::shared().fClearingErrors;
                        g_warning("Summit: removing website data: %s", error ? log::Plain(error->message) : "?");
                    }
                    g_clear_error(&error);
                    if (*done)
                        (*done)();
                }, request->done);
            g_list_free(chosen);
            g_list_free_full(all, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
        }, request);
}

std::string Browser::siteToForget(const Tab& tab)
{
    return summit::RegistrableDomain(shieldSite(tab));
}

std::string Browser::forgetSiteText(const std::string& site) const
{
    const auto& folders = fProfile.liveFolders;
    const bool live = std::any_of(folders.begin(), folders.end(), [&](const auto& folder) {
        return summit::RegistrableDomain(summit::live::PageURL(folder)) == site;
    });
    return std::string("Its cookies, sign-ins, stored data and cache, its pages in History, what you typed into its forms, its downloads in the list")
        + (live ? ", its live folders" : "") + " and its permissions and protection choices are removed. Saved passwords stay."
        + (formsSyncedText() ? std::string(" ") + formsSyncedText() : std::string());
}

const char* Browser::formsSyncedText() const
{
    const auto status = fSync ? fSync->GetStatus() : summit::sync::Status();
    if (!status.connected)
        return nullptr;
    // What is synced is not known until it is unlocked.
    if (status.locked)
        return "If form values are synced, they are deleted on your other devices too.";
    return status.categories & summit::sync::Forms ? "Form values are synced: they are deleted on your other devices too." : nullptr;
}

void Browser::forgetSite(const std::string& site, std::shared_ptr<Clearing> left)
{
    if (site.empty())
        return;
    if (!left) {
        summit::quitclearing::Pending::Clearing what;
        what.forget = true;
        what.sites = { site };
        what.until = std::time(nullptr);
        left = noteClearing(std::move(what));
    }
    clearSiteIcons([left] { });
    // Its data goes, and its tabs load again once that is done
    // (SiteStopping.cpp).
    forgetSitePages(site, left);
    for (auto& window : fWindowsToRestore)
        summit::MarkForgotten(window, site);
    // Its history and everything the profile keeps about it, also in the
    // profile's backup copies; certificate exceptions too.
    // Shields and the like are kept by host: those of all its hosts go.
    const auto ofSite = [site](const std::string& host) { return summit::RegistrableDomain(host) == site; };
    std::set<std::string> hosts { site };
    for (const auto& [host, shields] : fProfile.siteShields)
        if (ofSite(host))
            hosts.insert(host);
    for (const auto* list : { &fProfile.crossSiteCookieSites, &fProfile.contentBlockingOff, &fProfile.fingerprintingOff })
        std::copy_if(list->begin(), list->end(), std::inserter(hosts, hosts.end()), ofSite);
    auto forget = [site, ofSite](summit::Profile& profile) {
        profile.ForgetSiteHistory(site);
        std::erase_if(profile.siteShields, [&](const auto& entry) { return ofSite(entry.first); });
        std::erase_if(profile.crossSiteCookieSites, ofSite);
        std::erase_if(profile.contentBlockingOff, ofSite);
        std::erase_if(profile.fingerprintingOff, ofSite);
        profile.ForgetSite(site);
        std::erase_if(profile.trustedCertificates, [&](const auto& certificate) { return summit::RegistrableDomain(certificate.host) == site; });
    };
    forget(fProfile);
    clearTabLists(site);
    fPageTools->sitesChanged();
    dropTabChanges();
    fAutoFill->formHistory().ForgetSites({ site });
    fContainerHistories->ForgetSite(site);
    fContainerHistories->Flush();
    fSinceLastVisit->forgetSite(site);
    // "Always for this site" of its embeds, and a visit despite the blocked page warning (#636).
    summit::ContentBlockerService::Shared().ForgetSite(site);
    fHttpsOnly.Forget(site);
    fProtections->forgetBouncesSite(site);
    fProtections->forgetStatisticsSite(site);
    std::vector<uint64_t> downloads;
    for (const auto& item : fDownloads->items()) {
        if (item->record.state != summit::DownloadStatus::State::Active
            && (summit::RegistrableDomain(item->record.url) == site || summit::RegistrableDomain(item->record.requestURL) == site))
            downloads.push_back(item->id);
    }
    for (uint64_t id : downloads)
        fDownloads->remove(id);
    for (const auto kind : summit::kBrowsingKinds)
        std::erase_if(fDownloadSites[kind], [&](const auto& entry) { return ofSite(entry.first); });
    for (const auto& host : hosts)
        fProtections->siteChanged(host);
    applyHardened();
    applyCrossSiteCookies();
    fLiveFolders->changed();
    saveAndScrub(forget, 0);
}

void Browser::clearChosen(const summit::quitclearing::Work& work, std::function<void()> done)
{
    std::function<void(summit::Profile&)> removal;
    if (work.Has("history")) {
        removal = historyRemoval(0);
        removal(fProfile);
        clearTabLists();
        clearOwnHistories(0, INT64_MAX);
        fSinceLastVisit->forgetAll();
        fProtections->forgetStatisticsSince(0);
    }
    if (work.Has("forms")) {
        clearFormHistory();
        flushFormHistory(); // before the note of it goes
    }
    if (work.Has("downloads"))
        fDownloads->clear(true);
    if (removal)
        saveAndScrub(removal, 0);
    else
        saveProfile();
    if (removal) {
        done = [parts = std::make_shared<int>(2), done = std::move(done)] {
            if (--*parts == 0)
                done();
        };
        clearSiteIcons(done);
    }
    if (removal || work.Has("cookies"))
        done = [this, done = std::move(done)] { clearBounces(0, done); };
    // Sites kept signed in keep their cookies and data.
    if (const unsigned types = DataTypes(work.Has("cookies"), work.Has("cache")))
        clearWebsiteData(types, work.kept, { }, std::move(done));
    else
        done();
}

Browser::Clearing::~Clearing()
{
    --browser.fClearings;
    if (note && browser.fPending && errors == browser.fClearingErrors)
        browser.fPending->Finished(*note);
}

std::shared_ptr<Browser::Clearing> Browser::holdQuit()
{
    ++fClearings;
    return std::shared_ptr<Clearing>(new Clearing { *this, { }, fClearingErrors, { } });
}

std::shared_ptr<Browser::Clearing> Browser::noteClearing(summit::quitclearing::Pending::Clearing what)
{
    auto clearing = holdQuit();
    if (fPending)
        clearing->note = fPending->Started(what);
    clearing->what = std::move(what);
    return clearing;
}

namespace {
std::optional<std::vector<std::string>> gStartNext;
}

bool Browser::leaveToNextStart(const std::vector<std::string>& arguments)
{
    if (!sShared || !sShared->fQuitting)
        return false;
    if (!gStartNext)
        gStartNext.emplace();
    gStartNext->insert(gStartNext->end(), arguments.begin(), arguments.end());
    return true;
}

void Browser::startNext()
{
    if (!gStartNext)
        return;
    // This one's D-Bus name is given back before the new one asks for it.
    if (g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr))
        g_dbus_connection_flush_sync(bus, nullptr, nullptr);
    startSummit(sProfileID, *std::exchange(gStartNext, std::nullopt));
}

void Browser::clearOnQuit()
{
    if (std::exchange(fQuitCleared, true))
        return;
    auto wait = [this, start = NowMs()](int64_t span, const std::function<bool()>& goesOn) {
        const int64_t deadline = NowMs() + span;
        while (goesOn() && NowMs() < deadline) {
            if (quitTakesTime && NowMs() - start > 300)
                std::exchange(quitTakesTime, nullptr)();
            if (!g_main_context_iteration(nullptr, FALSE))
                g_usleep(5000);
        }
    };
    // What was cleared or forgotten just before.
    wait(2000, [this] { return fClearings > 0; });
    if (fClearings) {
        g_message("Summit: what was still being cleared is cleared at the next start");
        fPending.reset(); // the note stays
    }
    const auto work = summit::quitclearing::WorkOf(fProfile);
    const auto closed = fSiteForgetting ? fSiteForgetting->closing() : std::vector<std::string>();
    if (work.choices.empty() && closed.empty())
        return;
    // Forgotten sites and the cache: no compiled script is written any more.
    if (work.choices.contains("cache") || !closed.empty())
        scriptcache::Seal();
    // What the engine has not finished when Summit is gone is cleared at the
    // next start, and so is what this start still clears.
    if (fQuitNote)
        fQuitNote->Keep(fProfile);
    auto left = std::make_shared<int>(0);
    if (!work.choices.empty()) {
        ++*left;
        clearChosen(work, [this, left, whole = !fLeftOver, errors = fClearingErrors] {
            --*left;
            if (fQuitNote && whole && errors == fClearingErrors)
                fQuitNote->End();
        });
    }
    if (!closed.empty()) {
        ++*left;
        fSiteForgetting->remove(closed, [this, left, closed, errors = fClearingErrors] {
            --*left;
            if (errors == fClearingErrors)
                fSiteForgetting->forgotten(closed);
        });
    }
    // Up to two seconds for the network process.
    wait(2000, [left] { return *left > 0; });
    if (*left)
        g_message("Summit: website data is cleared at the next start");
}

// What is to be cleared when Summit quits is noted while it runs: after a
// crash or a kill the next start clears it, before its first page (#819).
void Browser::clearLeftOver()
{
    if (!fProfileWritable)
        return;
    const auto path = fConfigDir / "clear-on-quit.json";
    // A version before #819 noted only the engine's types.
    if (std::ifstream file(path, std::ios::binary); file) {
        const auto old = nlohmann::json::parse(file, nullptr, false);
        file.close();
        if (old.is_object() && old.contains("types") && old["types"].is_number_unsigned()) {
            const auto types = old["types"].get<unsigned>();
            auto choices = nlohmann::json::array();
            if (types & WEBKIT_WEBSITE_DATA_COOKIES)
                choices.push_back("cookies");
            if (types & WEBKIT_WEBSITE_DATA_DISK_CACHE)
                choices.push_back("cache");
            std::ofstream(path, std::ios::binary | std::ios::trunc)
                << nlohmann::json { { "choices", choices }, { "kept", old.value("kept", nlohmann::json::array()) } }.dump();
        }
    }
    fQuitNote = std::make_unique<summit::quitclearing::Note>(path);
    const auto left = fQuitNote->Begin(fProfile);
    // What was cleared or forgotten and not finished.
    fPending = std::make_unique<summit::quitclearing::Pending>(fConfigDir / "clear-at-start.json");
    const auto unfinished = fPending->Left();
    std::set<std::string> sites;
    for (const auto& what : fPending->GivenUp())
        if (what.forget)
            sites.insert(what.sites.begin(), what.sites.end());
    if (fQuitNote->GivenUp() || !fPending->GivenUp().empty()) {
        g_warning("Summit: what was to be cleared is still there after %d starts", summit::quitclearing::kStarts);
        fGivenUpText = "You asked Summit to clear it. Summit tried again at its last three starts and could not finish.";
        if (!sites.empty()) {
            std::string names;
            for (const auto& site : sites)
                names += (names.empty() ? "" : ", ") + site;
            fGivenUpText += " It may still have data of: " + names + ".";
        }
    }
    if (!left && unfinished.empty())
        return;
    // Pages wait until the last of these is done.
    fHoldForClearing = true;
    std::shared_ptr<void> pages(this, [](Browser* browser) { browser->fHoldForClearing = false; });
    for (const auto& [id, what] : unfinished) {
        g_message("Summit: clearing what the last run did not finish");
        auto clearing = holdQuit();
        clearing->note = id;
        clearing->what = what;
        if (what.forget) {
            for (const auto& site : what.sites)
                forgetSite(site, clearing);
            clearing->pages = pages;
            continue;
        }
        // Another version's: not known what it would clear.
        const std::set<std::string> known { "history", "cookies", "cache", "downloads", "used-before" };
        if (!std::includes(known.begin(), known.end(), what.kinds.begin(), what.kinds.end()))
            continue;
        ClearChoices choices { what.kinds.contains("history"), what.kinds.contains("cookies"), what.kinds.contains("cache"),
            what.kinds.contains("downloads"), what.kinds.contains("used-before") };
        clearBrowsingData(what.since, choices, [pages](const std::string&) { }, std::move(clearing));
    }
    if (!left)
        return;
    g_message("Summit: clearing what the last run was to clear when it quit");
    fLeftOver = true;
    clearChosen(*left, [this, pages, errors = fClearingErrors] {
        fLeftOver = false;
        if (errors == fClearingErrors)
            fQuitNote->Cleared(fProfile);
    });
}

// False while no window can show it.
bool Browser::sayWhatWasGivenUp()
{
    for (auto& window : fWindows) {
        auto* delegate = window->delegate();
        // It names sites: not over a private window, nor over a page that
        // plays full screen. The timer asks again.
        if (!delegate || window->isPrivate() || window->isTor() || !window->webApp().empty() || window->small() || window->type() == "popup"
            || !delegate->windowIsActive() || window->pageFullscreen())
            continue;
        delegate->confirm("Some website data is still there", std::exchange(fGivenUpText, { }), "Clear Again…", [id = window->id()](bool again) {
            for (auto& window : Browser::shared().fWindows)
                if (again && window->id() == id && window->delegate())
                    window->delegate()->showClearData();
        });
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- repeated downloads (#436)

bool Browser::holdDownload(WebKitDownload* download)
{
    auto* view = webkit_download_get_web_view(download);
    Tab* tab = nullptr;
    for (auto& window : fWindows) {
        for (auto& candidate : window->tabs()) {
            if (view && candidate->fView == view)
                tab = candidate.get();
        }
    }
    if (!tab)
        return false;
    std::string site = summit::RegistrableDomain(tab->fUrl);
    if (site.empty())
        site = summit::AddressHost(tab->fUrl);
    if (site.empty())
        return false;
    // The page's first download after a click or key press (or with none
    // yet) goes ahead; the next one without a new one is the page's own.
    auto& last = fLastDownloadGesture[tab->fId];
    const bool repeated = last == fGestures;
    last = fGestures;
    if (!repeated)
        return false;
    const auto kind = kindOf(*tab);
    if (auto known = fDownloadSites[kind].find(site); known != fDownloadSites[kind].end())
        return !known->second;
    auto* request = webkit_download_get_request(download);
    const char* uri = request ? webkit_uri_request_get_uri(request) : nullptr;
    auto& held = fHeldDownloads[kind][site];
    if (uri && held.size() < 20)
        held.push_back(fileIn(*tab, uri));
    if (held.size() > 1 || !tab->fWindow->delegate())
        return true;
    g_message("Summit: %s wants to download multiple files: held", log::Site(site));
    tab->fWindow->delegate()->confirm(site + " wants to download multiple files",
        std::string("The page started another download without you clicking or pressing a key. Allow this site to download multiple files ")
        + (kind == summit::BrowsingKind::Ordinary ? "until Summit quits?" : kind == summit::BrowsingKind::Tor ? "until the last Tor window closes?" : "until the last private window closes?"),
        "Allow", [this, site, kind](bool allow) {
            auto held = std::move(fHeldDownloads[kind][site]);
            fHeldDownloads[kind].erase(site);
            // The question may go with its window, the last of its kind.
            if (!kindOpen(kind))
                return;
            fDownloadSites[kind][site] = allow;
            if (!allow)
                return;
            for (const auto& file : held)
                startFile(file->following());
        });
    return true;
}

void Browser::updateScheduledConnections()
{
    // Without a window it stays as it was: the last one may have been Tor's.
    if (fWindows.empty())
        return;
    const bool only = std::all_of(fWindows.begin(), fWindows.end(), [](auto& w) { return w->isTor(); });
    const bool waited = summit::ScheduledConnectionsWait();
    summit::SetOnlyTorWindows(only);
    if (only || !waited || fQuitting)
        return;
    // Their timers are hours apart; each looks whether it is due. The lists
    // look by themselves.
    g_timeout_add_seconds_once(summit::kScheduledConnectionWait / 2, [](gpointer) {
        if (!sShared || summit::ScheduledConnectionsWait())
            return;
        sShared->checkForUpdates();
        if (sShared->fExtensions)
            sShared->fExtensions->scheduledChecks();
    }, nullptr);
}

void Browser::scheduleUpdateCheck(bool first)
{
    // Re-read the preference and daily stamp when the timer fires. The user
    // might have disabled automatic updates or checked manually meanwhile.
    fUpdateSource = g_timeout_add_seconds(summit::UpdateCheckDelaySeconds(first), [](gpointer data) -> gboolean {
        auto& browser = *static_cast<Browser*>(data);
        browser.scheduleUpdateCheck(false);
        browser.checkForUpdates();
        return G_SOURCE_REMOVE;
    }, this);
}

void Browser::checkForUpdates(bool now, Window* asker)
{
    if (!now && (summit::ScheduledConnectionsWait() || fUpdateStatus.checking || !fProfile.checkForUpdates || !summit::UpdateCheckDue(fProfile.lastUpdateCheck, NowSeconds())))
        return;
    const uint64_t askerID = asker ? asker->id() : 0;
    // The asking window, if it is still open.
    auto tell = [](uint64_t id, const std::string& text) {
        if (!sShared || !id)
            return;
        for (auto& window : sShared->fWindows) {
            if (window->id() == id && window->delegate())
                window->delegate()->notice(text);
        }
    };
    // Summit's own connections (#625): off, or waiting for the user's answer.
    if (!summit::OwnConnectionAllowed("updates")) {
        fUpdateStatus.error = summit::OwnConnectionOffText("updates");
        tell(askerID, fUpdateStatus.error);
        return;
    }
    const std::string installed = InstalledPackageVersion();
    fUpdateStatus.installed = installed;
    if (installed.empty()) {
        fUpdateStatus.error = "not installed from a package: its updates come from where it was built";
        tell(askerID, "This Summit was not installed from a package: its updates come from where it was built");
        return;
    }
    fUpdateStatus.checking = true;
    if (askerID)
        tell(askerID, "Checking for updates…");
    CheckForLinuxUpdate(installed, [asker = askerID, installed](const std::string& version, const std::string& page, const std::string& error) {
        if (!sShared)
            return;
        auto& browser = *sShared;
        browser.fUpdateStatus = { false, installed, version, page, error, NowSeconds() };
        auto tell = [asker](const std::string& text) {
            for (auto& window : Browser::shared().fWindows) {
                if (asker && window->id() == asker && window->delegate())
                    window->delegate()->notice(text);
            }
        };
        if (!error.empty()) {
            g_message("Summit: update check: %s", log::Plain(error));
            tell("Could not check for updates: " + error);
            return;
        }
        browser.fProfile.lastUpdateCheck = NowSeconds();
        browser.saveSoon();
        if (version.empty()) {
            tell("Summit " + installed + " is the latest version");
            return;
        }
        g_message("Summit %s is out", log::Plain(version));
        Window* window = browser.fFocused;
        if (!window && !browser.fWindows.empty())
            window = browser.fWindows.front().get();
        if (window && window->delegate())
            window->delegate()->updateAvailable(version, page);
    });
}

// The VPN button and the network lock (#333, #419), as air/OS's.
void Browser::vpnSettingsChanged()
{
    if (!fVpn)
        return;
    const bool watch = fProfile.showVpnButton || fProfile.vpnNetworkLock || fProfile.fingerprintingBlendIn;
    fVpn->setWatching(watch);
    if (!watch)
        fVpnTimeZone.clear();
    if (!fProfile.vpnNetworkLock)
        setNetworkPaused({});
    for (auto& window : fWindows) {
        if (window->delegate())
            window->delegate()->vpnChanged(fVpn->state());
    }
}

void Browser::vpnChanged(bool exitChanged)
{
    const VpnState& state = fVpn->state();
    auto zone = state.up() && state.proton ? summit::network::ProtonServerTimeZone(state.server) : std::string();
    const bool zoneChanged = zone != fVpnTimeZone;
    fVpnTimeZone = std::move(zone);
    if (fProfile.vpnNetworkLock) {
        if (state.up()) {
            fNetworkLockWaived = false;
            setNetworkPaused({});
        } else if (exitChanged && !fNetworkLockWaived)
            setNetworkPaused(std::string(state.proton || state.name.empty() ? "Proton VPN" : "The VPN")
                + " is off: Summit paused loading pages until it is connected again.");
    }
    if (zoneChanged && fProfile.fingerprintingBlendIn)
        refreshNetworkSettings();
    std::string notice;
    if (exitChanged && state.up())
        // The network process sees the new route for new connections; a
        // page open before keeps what it loaded.
        notice = VpnSummary(state) + ". Pages now load through " + (state.proton ? "Proton VPN" : "the VPN")
            + "; reload a page to load it again that way.";
    else if (exitChanged && fNetworkPaused.empty())
        notice = "The VPN is off. Pages now load over your own connection, from your own address.";
    else if (exitChanged)
        notice = fNetworkPaused;
    if (!state.up() && exitChanged)
        g_message("Summit: the VPN went down");
    else if (exitChanged)
        g_message("Summit: the VPN is up (%s)", log::Private(state.name));
    for (auto& window : fWindows) {
        auto* delegate = window->delegate();
        if (!delegate)
            continue;
        delegate->vpnChanged(state);
        if (!notice.empty() && (fProfile.showVpnButton || !fNetworkPaused.empty()))
            delegate->notice(notice);
    }
}

void Browser::setNetworkPaused(const std::string& reason)
{
    if (reason == fNetworkPaused)
        return;
    fNetworkPaused = reason;
    g_message("Summit: network lock: %s", reason.empty() ? "loading again" : "paused");
    // Every session but Tor's: the profile's and containers', private and
    // off-the-record visits'.
    refreshNetworkSettings();
    if (reason.empty())
        retryOwnRequests();
    else if (fSync) {
        // One that runs has its way from before. The next is told why not.
        if (fSync->GetStatus().busy) {
            fSyncStopped = true;
            fSync->Cancel();
        }
    }
}

void Browser::continueWithoutVpn()
{
    fNetworkLockWaived = true;
    setNetworkPaused({});
}

} // namespace summit::desktop
