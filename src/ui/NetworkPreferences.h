#pragma once
#include <GroupView.h>
#include <Messenger.h>
#include <map>
#include <string>

class BButton;
class BCheckBox;
class BMenuField;
class BRadioButton;
class BStringView;
class BTextControl;

namespace summit {

// Preferences › Network (#329 proxy, #338 secure DNS). The proxy is the
// profile's, or a container's own ("Settings for"); an extension's proxy
// (chrome.proxy.settings) overrides them and is named here. Changes go to the
// application as kPreferencesChanged ("proxy_mode", "proxy_http",
// "proxy_https", "proxy_socks", "proxy_socks_resolves", "proxy_bypass",
// "proxy_exit" (Blend in's optional country or time zone), "proxy_pac"
// (a PAC script's address, #352), with
// "container_proxy_id" and "container_proxy_default" for a container;
// "secure_dns_mode", "secure_dns_provider", "secure_dns_nextdns",
// "secure_dns_custom"); ShowState() takes them back from kPreferencesState.
class NetworkPreferences : public BGroupView {
public:
    explicit NetworkPreferences(BMessenger owner);
    void AttachedToWindow() override;
    void MessageReceived(BMessage*) override;
    void ShowState(const BMessage& state);

private:
    struct Proxy {
        std::string mode = "system", http, https, socks, bypass = "localhost, 127.0.0.1, ::1", pac, exitLocation;
        bool socksResolves = true, useProfile = false;
        bool operator==(const Proxy&) const = default;
    };
    Proxy Fields() const;
    void ShowProxy();
    void SendProxy();
    void SendDNS();
    void UpdateEnabled();
    BMessenger fOwner;
    BMenuField* fScope = nullptr;
    BCheckBox* fUseProfile = nullptr;
    BRadioButton* fSystem = nullptr;
    BRadioButton* fNone = nullptr;
    BRadioButton* fManual = nullptr;
    BRadioButton* fPac = nullptr;
    BTextControl* fPacURL = nullptr;
    BTextControl* fHttp = nullptr;
    BTextControl* fHttps = nullptr;
    BTextControl* fSocks = nullptr;
    BCheckBox* fSocksResolves = nullptr;
    BTextControl* fBypass = nullptr;
    BTextControl* fExitLocation = nullptr;
    BButton* fCheckZone = nullptr;
    uint32 fGeneration = 0;
    bool fChecking = false;
    BButton* fApply = nullptr;
    BTextControl* fPrivateProxy = nullptr;
    BButton* fPrivateApply = nullptr;
    class EntryProblem* fPrivateProblem = nullptr;
    BStringView* fProxyNote = nullptr;
    BStringView* fExtension = nullptr;
    BMenuField* fDNS = nullptr;
    BTextControl* fNextDNS = nullptr;
    BTextControl* fCustom = nullptr;
    BStringView* fDNSStatus = nullptr;
    class EntryProblem *fProxyProblem = nullptr, *fPacProblem = nullptr, *fDNSProblem = nullptr;
    void ClearProxyProblems();
    // The proxies shown: 0 the profile's, else a container's.
    std::map<uint32, Proxy> fProxies;
    std::map<uint32, std::string> fContainers;
    uint32 fShown = 0;
    std::string fDNSChoice = "automatic";
    bool fControlledByExtension = false;
};

} // namespace summit
