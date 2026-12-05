// The toolbar's VPN button, its menu and its notice (#333, Vpn.h).
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "NoticeBar.h"
#include "SharedProfile.h"
#include "Vpn.h"
#include "core/BuildTarget.h"
#include "core/Profile.h"
#include <MenuItem.h>
#include <Roster.h>
#include <cstdio>

namespace summit {
namespace {
// Proton's browser extension (GPL-3.0, ProtonVPN/proton-vpn-browser-extension)
// in the Chrome Web Store; Summit installs from there (#333 route 1).
constexpr const char* kExtensionStorePage = "https://chromewebstore.google.com/detail/proton-vpn-fast-secure/jplgfhpmjnbigmhklmmbgecoobifkmpa";
}

void BrowserWindow::SetUpVpnButton()
{
    if (!fVpnButton) return;
    const bool show = fShared->Read([](const Profile& profile) { return profile.showVpnButton; });
    if (show == fVpnButtonShown) return;
    fVpnButtonShown = show;
    if (show) {
        if (fVpnButton->IsHidden(fVpnButton)) fVpnButton->Show();
        VpnService::Default().AddListener(BMessenger(this));
    } else {
        if (!fVpnButton->IsHidden(fVpnButton)) fVpnButton->Hide();
        VpnService::Default().RemoveListener(BMessenger(this));
        if (!fVpnNotice.empty()) {
            fVpnNotice.clear();
            RefreshNoticeBar();
        }
    }
}

void BrowserWindow::VpnChanged(const BMessage& message)
{
    if (!fVpnButton || !fVpnButtonShown) return;
    const VpnState state = VpnService::Default().State();
    fVpnButton->SetState(state);
    if (!message.GetBool("exit_changed", false)) return;
    // Pages' traffic now leaves from another address. The network process
    // has seen the interfaces change: it no longer reuses connections or DNS
    // answers from before (NetworkStateNotifierHaiku.cpp), so new loads go
    // the new way; a page open before keeps what it loaded.
    if (state.Up())
        fVpnNotice = VpnSummary(state) + ". Pages now load through Proton VPN; reload a page to load it again that way.";
    else if (fShared->Read([](const Profile& profile) { return profile.vpnNetworkLock; }))
        // The network lock (#419) paused loading: the application's notice
        // says so and offers to go on without the VPN.
        fVpnNotice.clear();
    else
        fVpnNotice = "Proton VPN is off. Pages now load over your own connection, from your own address.";
    RefreshNoticeBar();
}

bool BrowserWindow::VpnNotice()
{
    if (fVpnNotice.empty()) return false;
    BMessage* dismiss = new BMessage(kVpnCommand);
    dismiss->AddString("action", "dismiss");
    fNoticeBar->SetNotice(fVpnNotice, {{"OK", dismiss}});
    return true;
}

void BrowserWindow::ShowVpnMenu(const BMessage& message)
{
    BPoint where;
    if (IsClosing() || message.FindPoint("where", &where) != B_OK) return;
    const VpnState state = VpnService::Default().State();
    // The countries come with the next answer, for the next opening.
    VpnService::Default().Refresh(true);
    auto* menu = new CancellableMenu("vpn", fMenusCancelled);
    auto command = [&](const char* label, const char* action, const std::string& code = { }) {
        auto* send = new BMessage(kVpnCommand);
        send->AddString("action", action);
        if (!code.empty()) send->AddString("code", code.c_str());
        auto* item = new BMenuItem(label, send);
        item->SetTarget(this);
        return item;
    };
    auto note = [&](const std::string& text) {
        auto* item = new BMenuItem(text.c_str(), nullptr);
        item->SetEnabled(false);
        menu->AddItem(item);
    };
    note(VpnSummary(state));
    if (state.Up() && !state.address.empty()) note("Address: " + state.address);
    menu->AddSeparatorItem();
    if (state.installed) {
        const bool signedIn = state.running && state.answered && state.loggedIn;
        if (state.Up() || state.Busy()) menu->AddItem(command("Disconnect", "disconnect"));
        else if (signedIn || !state.running) menu->AddItem(command("Connect", "connect"));
        // A country of the plan's (free plans connect to the fastest server).
        if (signedIn && state.countryChoice && !state.countries.empty()) {
            auto* countries = new BMenu("Connect to Country");
            for (const auto& [code, name] : state.countries) {
                auto* item = command(name.c_str(), "connect", code);
                item->SetMarked(state.Up() && code == state.exitCountry);
                countries->AddItem(item);
            }
            menu->AddItem(countries);
        }
        menu->AddItem(command(state.running && state.answered && !state.loggedIn ? "Sign In to Proton VPN…" : "Open Proton VPN",
            "show"));
        if (state.Up()) note("All of this computer's traffic goes through the VPN.");
    } else {
#if SUMMIT_AIROS
        // Part of air/OS, so it is in the system's package repository.
        menu->AddItem(command("Install the Proton VPN App…", "install"));
#endif
        menu->AddItem(command("Get the Proton VPN Extension…", "extension"));
    }
    menu->AddSeparatorItem();
    menu->AddItem(command("Hide VPN Button", "hide"));
    menu->SetAsyncAutoDestruct(true);
    BRect button;
    if (message.FindRect("button", &button) == B_OK) menu->Go(where, true, false, button, true);
    else menu->Go(where, true, false, true);
}

void BrowserWindow::VpnCommand(const BMessage& message)
{
    const std::string action = message.GetString("action", "");
    auto& service = VpnService::Default();
    if (action == "connect") service.Connect(message.GetString("code", ""));
    else if (action == "disconnect") service.Disconnect();
    else if (action == "show") service.ShowApp();
    else if (action == "extension") CreateTab(kExtensionStorePage);
    else if (action == "install") {
        // pkgman asks before it installs, in a Terminal the user can read.
        const char* argv[] = { "-t", "Install Proton VPN", "/bin/pkgman", "install", "proton_vpn" };
        if (status_t status = be_roster->Launch("application/x-vnd.Haiku-Terminal", 5, argv); status != B_OK)
            std::fprintf(stderr, "Summit: cannot start Terminal for pkgman (%s)\n", strerror(status));
    } else if (action == "hide") {
        // Hidden in every window; Preferences › General shows it again.
        fShared->Change([](Profile& profile) -> uint32 {
            if (!profile.showVpnButton) return 0;
            profile.showVpnButton = false;
            return SharedProfile::kSettingsChanged;
        }, BMessenger(this));
    } else if (action == "dismiss") {
        fVpnNotice.clear();
        RefreshNoticeBar();
    }
}

} // namespace summit
#endif
