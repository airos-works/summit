// Tor windows (#330): the page of new tabs while tor connects, the
// application's tor state, and New Tor Connection for This Site.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Messages.h"
#include "SharedProfile.h"
#include "TorService.h"
#include "core/Address.h"
#include "core/LinkPrivacy.h"
#include "core/Tor.h"
#include <Application.h>
#include <Screen.h>
#include <StringView.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <openssl/rand.h>
#include <strings.h>

namespace summit {
namespace {
// The page's links carry this run's secret: no other page can press its buttons.
const std::string& TorPageSecret()
{
    static std::once_flag once;
    static std::string secret;
    std::call_once(once, [] { secret = tor::NewSecret(); });
    return secret;
}
}

bool BrowserWindow::TorReady() const
{
    return fTorState.is_object() && fTorState.value("phase", std::string()) == "ready";
}

std::string BrowserWindow::TorPageURL(const std::string& next)
{
    tor::TorPage page;
    if (fTorState.is_object()) {
        page.phase = fTorState.value("phase", std::string("starting"));
        page.progress = fTorState.value("progress", 0);
        page.summary = fTorState.value("summary", std::string());
        page.warning = fTorState.value("warning", std::string());
        page.error = fTorState.value("error", std::string());
        page.missing = fTorState.value("missing", false);
        page.connection = fTorState.value("connection", std::string());
        page.installing = fTorState.value("installing", std::string());
        page.installError = fTorState.value("installError", std::string());
    }
    if (page.phase == "stopped") page.phase = "starting";
    page.token = TorPageSecret();
    const auto path = fShared->PagesDirectory() / "tor.html";
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << tor::RenderTorPage(page);
        if (!file.flush()) error = std::make_error_code(std::errc::io_error);
    }
    if (error || std::rename(temporary.c_str(), path.c_str()) != 0) std::remove(temporary.c_str());
    auto url = FileURL(path.string());
    if (!next.empty()) url += "#next=" + PercentEncode(next);
    return url;
}

void BrowserWindow::RoundTorWindowSize()
{
    auto* tab = ActiveTab();
    if (fTorSized || !tab || !tab->view || fFullScreenTab || fMobile) return;
    fTorSized = true;
    const BRect page = tab->view->Bounds(), frame = Frame();
    const float chromeWidth = frame.Width() - page.Width(), chromeHeight = frame.Height() - page.Height();
    const BRect screen = BScreen(this).Frame();
    const auto size = tor::RoundedContentSize({ int(page.Width() + 1), int(page.Height() + 1) },
        { int(screen.Width() + 1 - chromeWidth - 10), int(screen.Height() + 1 - chromeHeight - 40) });
    // Already rounded: nothing changes (and no resize comes back).
    if (size.width == int(page.Width() + 1) && size.height == int(page.Height() + 1)) return;
    ResizeTo(size.width - 1 + chromeWidth, size.height - 1 + chromeHeight);
    // Still on the screen, title bar and all.
    const BRect moved = Frame();
    MoveTo(std::clamp(moved.left, screen.left + 5, std::max(screen.left + 5, screen.right - moved.Width() - 5)),
        std::clamp(moved.top, screen.top + 30, std::max(screen.top + 30, screen.bottom - moved.Height() - 5)));
}

void BrowserWindow::TorStateChanged(const BMessage& message)
{
    if (!fTor) return;
    RoundTorWindowSize();
    auto state = nlohmann::json::parse(message.GetString("state", "{}"), nullptr, false);
    if (!state.is_object()) return;
    const bool changed = state != fTorState;
    fTorState = std::move(state);
    if (!changed) return;
    // The page of every tab that shows it, brought up to date; once tor is
    // connected, a tab that waited goes on to its address.
    bool written = false;
    for (auto& tab : fTabs) {
        if (tab.url != "summit:tor" || !tab.view) continue;
        if (!written) {
            TorPageURL();
            written = true;
        }
        tab.view->Reload();
    }
    const auto phase = fTorState.value("phase", std::string());
    if (phase == "ready") fStatus->SetText(("Connected to Tor through " + fTorState.value("connection", std::string("the Tor network"))).c_str());
    else if (phase == "connecting" || phase == "starting")
        fStatus->SetText(("Connecting to Tor… " + std::to_string(fTorState.value("progress", 0)) + "%").c_str());
    else if (phase == "failed") fStatus->SetText("Tor is not connected");
}

void BrowserWindow::NewTorCircuit(const BMessage& message)
{
    if (!fTor) return;
    // The application's answer: the site has new circuits, so its page loads again through them.
    if (int64 reload = 0; message.FindInt64("reload_tab", &reload) == B_OK) {
        auto* tab = FindTabByID(reload);
        if (!tab || !tab->view) return;
        fStatus->SetText("New Tor circuits for this site");
        if (!PrepareTabNavigation(*tab)) return;
        LoadStarts(*tab, LoadStart::Summit);
        tab->view->Reload();
        return;
    }
    // From the tab menu: its tab ("id"); from the File menu: the active one.
    int64 id = 0;
    auto* tab = message.FindInt64("id", &id) == B_OK ? FindTabByID(id) : ActiveTab();
    if (!tab) return;
    if (tab->url.rfind("http://", 0) != 0 && tab->url.rfind("https://", 0) != 0) {
        ShowError("New Tor connections are made for web pages.");
        return;
    }
    BMessage request(kNewTorCircuitOnApp);
    request.AddString("url", tab->url.c_str());
    request.AddMessenger("window", BMessenger(this));
    request.AddInt64("tab", tab->id);
    be_app->PostMessage(&request);
}

bool BrowserWindow::TorPageRequest(Tab& tab, const std::string& source, const std::string& url)
{
    const std::string scheme = std::string(tor::kTorPageScheme) + ":";
    if (url.size() < scheme.size() || strncasecmp(url.c_str(), scheme.c_str(), scheme.size()) != 0) return false;
    // Only the page's own links, which carry this run's secret.
    const auto link = tor::ParseTorPageLink(url);
    if (!link || link->token != TorPageSecret() || tab.url != "summit:tor" || StoredURL(BString(source.c_str())) != "summit:tor")
        return true;
    if (link->action == "settings") {
        BMessage show(kShowPreferences);
        show.AddString("tab", "tor");
        be_app->PostMessage(&show);
        return true;
    }
    BMessage action(kTorPageAction);
    action.AddString("action", link->action.c_str());
    be_app->PostMessage(&action);
    return true;
}

// A site's Onion-Location (#331), from the engine as its https page's
// response arrives: the address field offers the onion site; a Tor window
// opens it at once when Preferences › Privacy › Tor say so.
void BrowserWindow::OnionLocationReceived(const BMessage& message)
{
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK) return;
    auto* tab = FindTab(view);
    if (!tab) return;
    const std::string page = message.GetString("url", "");
    const auto offer = tor::OnionLocationOffer(page, message.GetString("onion", ""));
    if (!offer) return;
    tab->onionPage = page;
    tab->onionAddress = *offer;
    const bool automatic = fTor && TorReady() && fTorState.contains("settings")
        && tor::FromJSON(fTorState["settings"]).openOnionAutomatically;
    if (automatic && PrepareTabNavigation(*tab)) {
        tab->onionAddress.clear();
        if (tab->id == fSelected) fStatus->SetText("Opening this site's .onion address");
        LoadForPage(*tab, LoadableURL(*offer));
        return;
    }
    if (tab->id == fSelected) RefreshChrome();
}

void BrowserWindow::OpenOnionLocation()
{
    auto* tab = ActiveTab();
    if (!tab || tab->onionAddress.empty() || tab->url != tab->onionPage) return;
    const std::string onion = tab->onionAddress;
    if (fTor) Navigate(onion);
    else RequestNewWindow({ onion }, true, true);
}

std::string BrowserWindow::TorSearchURL(const std::string& text) const
{
    return std::string(tor::kTorSearchPrefix) + PercentEncode(Trim(text));
}
}
#endif
