#include "NetworkPreferences.h"
#include "core/EntryProblems.h"
#include "EntryProblem.h"

#include "Messages.h"
#include "core/NetworkSettings.h"
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <RadioButton.h>
#include <StringView.h>
#include <TextControl.h>

namespace summit {

namespace {
constexpr uint32 kModeChanged = 'npmd', kApply = 'npap', kPrivateApply = 'nppa', kEdited = 'nped', kScopeChosen = 'npsc', kUseProfile = 'npup',
    kDNSChosen = 'npdn', kDNSTyped = 'nptd', kDNSEdited = 'npde';

BStringView* Hint(const char* name, const char* text)
{
    auto* view = new BStringView(name, text);
    view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    return view;
}

// Show() and Hide() nest: only a view whose state differs is changed.
constexpr const char* kProxyNote = "host:port. Without an HTTPS proxy, secure sites go through the SOCKS5 host, else the HTTP proxy.";

void SetVisible(BView* view, bool visible)
{
    if (visible == view->IsHidden(view)) {
        if (visible) view->Show();
        else view->Hide();
    }
}

BStringView* Title(const char* name, const char* text)
{
    auto* view = new BStringView(name, text);
    view->SetFont(be_bold_font);
    return view;
}
}

NetworkPreferences::NetworkPreferences(BMessenger owner)
    : BGroupView("Network", B_VERTICAL, 8)
    , fOwner(owner)
{
    auto* scopeMenu = new BPopUpMenu("scope");
    auto* profileItem = new BMenuItem("All windows", new BMessage(kScopeChosen));
    profileItem->SetMarked(true);
    scopeMenu->AddItem(profileItem);
    fScope = new BMenuField("proxy-scope", "Settings for:", scopeMenu);
    fUseProfile = new BCheckBox("proxy-use-profile", "Use the proxy of all windows", new BMessage(kUseProfile));
    fSystem = new BRadioButton("proxy-system", "Use the system's proxy settings", new BMessage(kModeChanged));
    fNone = new BRadioButton("proxy-none", "No proxy", new BMessage(kModeChanged));
    fManual = new BRadioButton("proxy-manual", "Manual proxy:", new BMessage(kModeChanged));
    fPac = new BRadioButton("proxy-pac", "Automatic proxy configuration (PAC) address:", new BMessage(kModeChanged));
    fSystem->SetValue(B_CONTROL_ON);
    auto text = [](const char* name, const char* label) {
        auto* control = new BTextControl(name, label, "", new BMessage(kApply));
        control->SetModificationMessage(new BMessage(kEdited));
        return control;
    };
    fHttp = text("proxy-http", "HTTP proxy:");
    fHttps = text("proxy-https", "HTTPS proxy:");
    fSocks = text("proxy-socks", "SOCKS5 host:");
    fBypass = text("proxy-bypass", "No proxy for:");
    fExitLocation = text("proxy-exit", "Exit country or zone:");
    fExitLocation->SetToolTip("Optional for Blend in. Enter a country code like NL or a time zone like America/Chicago.");
    fCheckZone = new BButton("proxy-check", "Check with Proton", new BMessage(kCheckProxyTimeZone));
    fCheckZone->SetToolTip("Ask Proton for the exit time zone through the applied proxy. Only the zone is saved when you click Apply.");
    fPacURL = text("proxy-pac-url", "");
    fSocksResolves = new BCheckBox("proxy-socks-dns", "Proxy DNS lookups when using SOCKS5", new BMessage(kEdited));
    fSocksResolves->SetValue(B_CONTROL_ON);
    fApply = new BButton("proxy-apply", "Apply", new BMessage(kApply));
    fApply->SetEnabled(false);
    fPrivateProxy = new BTextControl("proxy-private", "Another proxy for private windows:", "", new BMessage(kPrivateApply));
    fPrivateApply = new BButton("proxy-private-apply", "Apply", new BMessage(kPrivateApply));
    fProxyNote = Hint("proxy-note", kProxyNote);
    fExtension = new BStringView("proxy-extension", "");
    fExtension->SetFont(be_bold_font);

    auto* dnsMenu = new BPopUpMenu("dns");
    auto addDNS = [&](const char* label, const std::string& choice) {
        auto* message = new BMessage(kDNSChosen);
        message->AddString("choice", choice.c_str());
        auto* item = new BMenuItem(label, message);
        dnsMenu->AddItem(item);
    };
    addDNS("Off (the system's resolver)", "off");
    addDNS("Automatic (when the system uses a provider that offers it)", "automatic");
    dnsMenu->AddSeparatorItem();
    for (const auto& provider : network::SecureDNSProviders()) addDNS(provider.name.c_str(), "provider:" + provider.id);
    dnsMenu->AddSeparatorItem();
    addDNS("Custom…", "custom");
    fDNS = new BMenuField("secure-dns", "Secure DNS:", dnsMenu);
    fNextDNS = new BTextControl("secure-dns-nextdns", "NextDNS ID:", "", new BMessage(kDNSEdited));
    fCustom = new BTextControl("secure-dns-custom", "Address:", "", new BMessage(kDNSEdited));
    for (auto* field : { fNextDNS, fCustom }) field->SetModificationMessage(new BMessage(kDNSTyped));
    fDNSStatus = Hint("secure-dns-status", "");

    BLayoutBuilder::Group<>(this).SetInsets(18)
        .Add(Title("proxy-title", "Proxy"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fExtension)
            .AddGroup(B_HORIZONTAL, 8)
                .Add(fScope)
                .Add(fUseProfile)
                .AddGlue()
            .End()
            .Add(fSystem)
            .Add(fNone)
            .Add(fManual)
            .AddGrid(8, 6).SetInsets(20, 0, 0, 0)
                .AddTextControl(fHttp, 0, 0)
                .AddTextControl(fHttps, 0, 1)
                .AddTextControl(fSocks, 0, 2)
                .Add(fSocksResolves, 1, 3)
                .AddTextControl(fBypass, 0, 4)
                .AddTextControl(fExitLocation, 0, 5)
                .Add(fCheckZone, 2, 5)
            .End()
            .AddGroup(B_VERTICAL, 0).SetInsets(20, 0, 0, 0)
                .Add(fProxyProblem = new EntryProblem("proxy-problem"))
            .End()
            .Add(fPac)
            .AddGroup(B_VERTICAL, 4).SetInsets(20, 0, 0, 0)
                .Add(fPacURL)
                .Add(fPacProblem = new EntryProblem("proxy-pac-problem"))
                .Add(Hint("proxy-pac-hint", "Fetched without a proxy. http://wpad/wpad.dat: the network's own (WPAD). "
                    "Sync can't follow a script."))
            .End()
            .AddGroup(B_HORIZONTAL, 8).SetInsets(20, 0, 0, 0)
                .Add(fProxyNote)
                .AddGlue()
                .Add(fApply)
            .End()
            .AddGroup(B_HORIZONTAL, 6)
                .Add(fPrivateProxy)
                .Add(fPrivateApply)
                .End()
            .Add(fPrivateProblem = new EntryProblem("proxy-private-problem"))
            .Add(Hint("proxy-private-note", "Use host:port or socks5://host:port. Leave blank to use the usual proxy."))
            .Add(Hint("proxy-all", "Everything Summit sends goes through it, its own update checks and downloads too; "
                "HTTP/3 is off while proxied."))
        .End()
        .AddStrut(6)
        .Add(Title("secure-dns-title", "Secure DNS"))
        .AddGroup(B_VERTICAL, 6).SetInsets(12, 0, 0, 0)
            .Add(fDNS)
            .Add(fNextDNS)
            .Add(fCustom)
            .Add(fDNSProblem = new EntryProblem("secure-dns-problem"))
            .Add(fDNSStatus)
            .Add(Hint("secure-dns-note", "Automatic uses the system's DNS when the provider doesn't answer."))
            .Add(Hint("secure-dns-hint", "Names are looked up over HTTPS. Local names (single words, .local, the hosts "
                "file) use the system's resolver,"))
            .Add(Hint("secure-dns-hint2", "and a proxy that resolves names gets them instead. A chosen provider has no "
                "fallback: pages say when it cannot be reached."))
        .End()
        .AddGlue();
    fProxies[0] = Proxy();
    ShowProxy();
}

void NetworkPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    for (BControl* control : { static_cast<BControl*>(fUseProfile), static_cast<BControl*>(fSystem), static_cast<BControl*>(fNone),
             static_cast<BControl*>(fManual), static_cast<BControl*>(fPac), static_cast<BControl*>(fPacURL), static_cast<BControl*>(fHttp), static_cast<BControl*>(fHttps),
             static_cast<BControl*>(fSocks), static_cast<BControl*>(fBypass), static_cast<BControl*>(fSocksResolves),
             static_cast<BControl*>(fExitLocation), static_cast<BControl*>(fCheckZone),
             static_cast<BControl*>(fApply), static_cast<BControl*>(fNextDNS), static_cast<BControl*>(fCustom) })
        control->SetTarget(this);
    fPrivateProxy->SetTarget(this);
    fPrivateApply->SetTarget(this);
    fScope->Menu()->SetTargetForItems(this);
    fDNS->Menu()->SetTargetForItems(this);
}

void NetworkPreferences::ShowProxy()
{
    ++fGeneration;
    fChecking = false;
    const Proxy& proxy = fProxies[fShown];
    (proxy.mode == "none" ? fNone : proxy.mode == "manual" ? fManual : proxy.mode == "pac" ? fPac : fSystem)->SetValue(B_CONTROL_ON);
    fPacURL->SetText(proxy.pac.c_str());
    fHttp->SetText(proxy.http.c_str());
    fHttps->SetText(proxy.https.c_str());
    fSocks->SetText(proxy.socks.c_str());
    fBypass->SetText(proxy.bypass.c_str());
    fExitLocation->SetText(proxy.exitLocation.c_str());
    fSocksResolves->SetValue(proxy.socksResolves ? B_CONTROL_ON : B_CONTROL_OFF);
    fUseProfile->SetValue(fShown && proxy.useProfile ? B_CONTROL_ON : B_CONTROL_OFF);
    SetVisible(fUseProfile, fShown != 0);
    fApply->SetEnabled(false);
    UpdateEnabled();
}

void NetworkPreferences::UpdateEnabled()
{
    const bool usesProfile = fShown && fUseProfile->Value() == B_CONTROL_ON;
    const bool editable = !fControlledByExtension && !usesProfile;
    for (BControl* control : { static_cast<BControl*>(fSystem), static_cast<BControl*>(fNone), static_cast<BControl*>(fManual), static_cast<BControl*>(fPac) })
        control->SetEnabled(editable);
    fPacURL->SetEnabled(editable && fPac->Value() == B_CONTROL_ON);
    const bool manual = editable && fManual->Value() == B_CONTROL_ON;
    for (BControl* control : { static_cast<BControl*>(fHttp), static_cast<BControl*>(fHttps), static_cast<BControl*>(fSocks),
             static_cast<BControl*>(fBypass), static_cast<BControl*>(fExitLocation), static_cast<BControl*>(fSocksResolves) })
        control->SetEnabled(manual);
    fCheckZone->SetEnabled(manual && !fChecking && !fApply->IsEnabled() && (*fHttp->Text() || *fHttps->Text() || *fSocks->Text()));
    fUseProfile->SetEnabled(!fControlledByExtension);
    fScope->SetEnabled(!fControlledByExtension && !fContainers.empty());
    const bool nextDNS = fDNSChoice == "provider:nextdns", custom = fDNSChoice == "custom";
    SetVisible(fNextDNS, nextDNS);
    SetVisible(fCustom, custom);
}

NetworkPreferences::Proxy NetworkPreferences::Fields() const
{
    Proxy proxy;
    proxy.mode = fNone->Value() == B_CONTROL_ON ? "none" : fManual->Value() == B_CONTROL_ON ? "manual" : fPac->Value() == B_CONTROL_ON ? "pac" : "system";
    proxy.pac = fPacURL->Text();
    proxy.http = fHttp->Text();
    proxy.https = fHttps->Text();
    proxy.socks = fSocks->Text();
    proxy.bypass = fBypass->Text();
    proxy.exitLocation = fExitLocation->Text();
    proxy.socksResolves = fSocksResolves->Value() == B_CONTROL_ON;
    proxy.useProfile = fShown && fUseProfile->Value() == B_CONTROL_ON;
    return proxy;
}

void NetworkPreferences::ClearProxyProblems()
{
    fProxyProblem->Clear(nullptr);
    fPacProblem->Clear(fPacURL);
    for (auto* field : { fHttp, fHttps, fSocks, fExitLocation }) field->MarkAsInvalid(false);
}

void NetworkPreferences::SendProxy()
{
    // Checked before it goes: what is not taken stays here.
    ClearProxyProblems();
    if (fManual->Value() == B_CONTROL_ON) {
        using Settings = network::ProxySettings;
        for (const auto& [field, which] : std::initializer_list<std::pair<BTextControl*, std::string Settings::*>> {
                { fHttp, &Settings::http }, { fHttps, &Settings::https }, { fSocks, &Settings::socks }, { fExitLocation, &Settings::exitLocation } }) {
            const auto why = desktop::ProxyProblem(which, field->Text());
            // They share a line: it says which one it is about.
            if (fProxyProblem->Refuse(field, why.empty() ? why : field->Label() + (" " + why))) return;
        }
    }
    fProxyNote->SetText(kProxyNote);
    Proxy& proxy = fProxies[fShown];
    const std::string pac = fPacURL->Text();
    if (fPacProblem->Refuse(fPacURL, fPac->Value() == B_CONTROL_ON && pac.rfind("http://", 0) != 0 && pac.rfind("https://", 0) != 0 && pac.rfind("file://", 0) != 0
            ? "Write the script's whole address, starting with http://, https:// or file://." : "")) return;
    proxy = Fields();
    BMessage changed(kPreferencesChanged);
    if (fShown) {
        changed.AddUInt32("container_proxy_id", fShown);
        changed.AddBool("container_proxy_default", proxy.useProfile);
    }
    changed.AddString("proxy_mode", proxy.mode.c_str());
    changed.AddString("proxy_http", proxy.http.c_str());
    changed.AddString("proxy_https", proxy.https.c_str());
    changed.AddString("proxy_socks", proxy.socks.c_str());
    changed.AddString("proxy_bypass", proxy.bypass.c_str());
    changed.AddString("proxy_exit", proxy.exitLocation.c_str());
    changed.AddBool("proxy_socks_resolves", proxy.socksResolves);
    changed.AddString("proxy_pac", proxy.pac.c_str());
    fOwner.SendMessage(&changed);
    fApply->SetEnabled(false);
    UpdateEnabled();
}

void NetworkPreferences::SendDNS()
{
    BMessage changed(kPreferencesChanged);
    if (fDNSChoice.rfind("provider:", 0) == 0) {
        changed.AddString("secure_dns_mode", "provider");
        changed.AddString("secure_dns_provider", fDNSChoice.substr(9).c_str());
    } else
        changed.AddString("secure_dns_mode", fDNSChoice.c_str());
    changed.AddString("secure_dns_nextdns", fNextDNS->Text());
    if (fDNSChoice == "custom" && *fCustom->Text() && fDNSProblem->Refuse(fCustom, desktop::SecureDNSProblem(fCustom->Text()))) return;
    if (fDNSChoice == "provider:nextdns" && *fNextDNS->Text() && fDNSProblem->Refuse(fNextDNS, desktop::NextDNSProblem(fNextDNS->Text()))) return;
    changed.AddString("secure_dns_custom", fCustom->Text());
    fOwner.SendMessage(&changed);
}

void NetworkPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kCheckProxyTimeZone: {
        if (message->HasString("zone")) {
            if (message->GetUInt32("generation", 0) != fGeneration || !fChecking) return;
            fChecking = false;
            const char* zone = message->GetString("zone", "");
            if (*zone) {
                fExitLocation->SetText(zone);
                fApply->SetEnabled(true);
                fProxyNote->SetText("Click Apply to use this time zone with Blend in.");
            } else
                fProxyNote->SetText("Could not check through this proxy. Enter a country code or time zone.");
        } else if (fCheckZone->IsEnabled()) {
            BMessage check(kCheckProxyTimeZone);
            check.AddMessenger("target", BMessenger(this));
            check.AddUInt32("container", fShown);
            check.AddUInt32("generation", ++fGeneration);
            fChecking = fOwner.SendMessage(&check) == B_OK;
            fProxyNote->SetText(fChecking ? "Checking with Proton through the proxy…" : "Could not check this proxy.");
        }
        UpdateEnabled();
        break;
    }
    case kModeChanged:
    case kEdited:
        ClearProxyProblems();
        // SetText posts modification messages too. Showing a saved proxy
        // must not make it look unapplied or cancel a pending lookup.
        if (message->what == kEdited && Fields() == fProxies[fShown]) {
            fApply->SetEnabled(false);
            UpdateEnabled();
            break;
        }
        ++fGeneration;
        fChecking = false;
        fApply->SetEnabled(true);
        UpdateEnabled();
        // Choosing system or none needs nothing else: applied at once.
        if (message->what == kModeChanged && fManual->Value() != B_CONTROL_ON && fPac->Value() != B_CONTROL_ON) SendProxy();
        break;
    case kUseProfile:
        UpdateEnabled();
        SendProxy();
        break;
    case kPrivateApply: {
        const char* address = fPrivateProxy->Text();
        if (fPrivateProblem->Refuse(fPrivateProxy, network::PrivateProxy(address) ? "" : "Enter host:port or socks5://host:port.")) return;
        BMessage changed(kPreferencesChanged);
        changed.AddString("private_proxy", address);
        fOwner.SendMessage(&changed);
        break;
    }
    case kApply:
        SendProxy();
        break;
    case kScopeChosen:
        fShown = message->GetUInt32("container", 0);
        ShowProxy();
        break;
    case kDNSChosen:
        fDNSChoice = message->GetString("choice", "automatic");
        fDNSProblem->Clear(fDNSChoice == "custom" ? fCustom : fNextDNS);
        UpdateEnabled();
        InvalidateLayout();
        if ((fDNSChoice != "custom" || *fCustom->Text()) && (fDNSChoice != "provider:nextdns" || *fNextDNS->Text())) SendDNS();
        break;
    case kDNSTyped:
        fDNSProblem->Clear(fNextDNS);
        fNextDNS->MarkAsInvalid(false);
        fCustom->MarkAsInvalid(false);
        break;
    case kDNSEdited:
        SendDNS();
        break;
    default:
        BGroupView::MessageReceived(message);
    }
}

void NetworkPreferences::ShowState(const BMessage& state)
{
    if (!fPrivateProxy->IsFocus()) fPrivateProxy->SetText(state.GetString("private_proxy", ""));
    if (!state.GetBool("has_network", false)) return;
    auto read = [](const BMessage& from, Proxy& proxy) {
        proxy.mode = from.GetString("proxy_mode", "system");
        proxy.http = from.GetString("proxy_http", "");
        proxy.https = from.GetString("proxy_https", "");
        proxy.socks = from.GetString("proxy_socks", "");
        proxy.bypass = from.GetString("proxy_bypass", "");
        proxy.exitLocation = from.GetString("proxy_exit", "");
        proxy.socksResolves = from.GetBool("proxy_socks_resolves", true);
        proxy.pac = from.GetString("proxy_pac", "");
    };
    read(state, fProxies[0]);
    // Containers: their own proxy, or the profile's.
    fContainers.clear();
    BMessage container;
    for (int32 i = 0; state.FindMessage("network_container", i, &container) == B_OK; ++i) {
        const uint32 id = container.GetUInt32("id", 0);
        if (!id) continue;
        fContainers[id] = container.GetString("name", "");
        Proxy proxy = fProxies[0];
        proxy.useProfile = !container.GetBool("own_proxy", false);
        if (!proxy.useProfile) read(container, proxy);
        fProxies[id] = proxy;
    }
    BMenu* menu = fScope->Menu();
    while (menu->CountItems() > 1) delete menu->RemoveItem(1);
    for (const auto& [id, name] : fContainers) {
        auto* choose = new BMessage(kScopeChosen);
        choose->AddUInt32("container", id);
        auto* item = new BMenuItem(("Container: " + name).c_str(), choose);
        item->SetTarget(this);
        item->SetMarked(id == fShown);
        menu->AddItem(item);
    }
    if (!fContainers.count(fShown)) {
        fShown = 0;
        menu->ItemAt(0)->SetMarked(true);
    }
    const std::string extension = state.GetString("extension_proxy", "");
    fControlledByExtension = !extension.empty();
    fExtension->SetText(fControlledByExtension ? (state.GetBool("extension_proxy_failed", false)
        ? extension + " could not be loaded; the proxy it set stays in use. Turn it off in Extensions to set your own."
        : "The proxy is controlled by the extension " + extension + ".").c_str() : "");
    SetVisible(fExtension, fControlledByExtension);
    if (!fApply->IsEnabled() && (!fChecking || fControlledByExtension || Fields() != fProxies[fShown])) ShowProxy();
    // Secure DNS.
    const std::string mode = state.GetString("secure_dns_mode", "automatic");
    fDNSChoice = mode == "provider" ? "provider:" + std::string(state.GetString("secure_dns_provider", "cloudflare")) : mode;
    for (int32 i = 0; BMenuItem* item = fDNS->Menu()->ItemAt(i); ++i)
        item->SetMarked(item->Message() && fDNSChoice == item->Message()->GetString("choice", ""));
    if (!fNextDNS->TextView()->IsFocus()) fNextDNS->SetText(state.GetString("secure_dns_nextdns", ""));
    if (!fCustom->TextView()->IsFocus()) fCustom->SetText(state.GetString("secure_dns_custom", ""));
    fDNSStatus->SetText(("In use: " + std::string(state.GetString("secure_dns_status", ""))).c_str());
    UpdateEnabled();
}

} // namespace summit
