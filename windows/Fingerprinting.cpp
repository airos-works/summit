// Fingerprinting protection (#949, docs/fingerprinting.md): which sites the
// engine protects in each session. Private and Tor windows and off-the-record
// visits protect every site, whatever Preferences say.
#include "Browser.h"
#include "Containers.h"
#include "OffTheRecord.h"
#include "core/Fingerprinting.h"
#include "core/UserAgent.h"

#include <WebKit/WKArray.h>

// engine/windows/fingerprinting.patch
extern "C" __declspec(dllimport) void WKSummitSetFingerprintingSite(WKWebsiteDataStoreRef, WKStringRef site, int value);
extern "C" __declspec(dllimport) void WKSummitSetFingerprintingScriptHosts(WKArrayRef);

extern "C" __declspec(dllimport) void WKSummitSetBlendIn(WKWebsiteDataStoreRef, WKStringRef userAgent);
extern "C" __declspec(dllimport) void WKSummitSetBlendInLanguage(WKContextRef, bool);

namespace summit::win {
void Application::applyFingerprinting()
{
    if (!fingerprintingScriptsGiven) {
        fingerprintingScriptsGiven = true;
        std::vector<Owned<WKStringRef>> hosts;
        std::vector<WKTypeRef> values;
        for (const auto& site : fingerprinting::ParseScriptSites(builtIn(L"FINGERPRINTINGSCRIPTS"))) {
            hosts.push_back(wkString(wide(site)));
            values.push_back(hosts.back().get());
        }
        WKSummitSetFingerprintingScriptHosts(adopt(WKArrayCreate(values.data(), values.size())).get());
    }
    std::map<std::string, int> given;
    for (const auto& [site, value] : fingerprinting::SitePolicies(profile)) given[site] = value;
    const auto give = [&](uint32_t container, WKWebsiteDataStoreRef data) {
        auto& last = fingerprintingGiven[container];
        for (const auto& [site, value] : last)
            if (!given.contains(site)) WKSummitSetFingerprintingSite(data, wkString(wide(site)).get(), -1);
        // The exceptions first: a site that is one never counts as protected.
        for (auto each = given.rbegin(); each != given.rend(); ++each)
            if (const auto old = last.find(each->first); old == last.end() || old->second != each->second)
                WKSummitSetFingerprintingSite(data, wkString(wide(each->first)).get(), each->second);
        last = given;
    };
    if (store) give(0, store.get());
    if (containers) containers->each(give);
    const auto everywhere = wkString(L"*");
    for (auto* data : { privateStore.get(), torStore.get() })
        if (data) WKSummitSetFingerprintingSite(data, everywhere.get(), 1);
    // Tor already has its own identity. An explicit compatibility preset
    // takes precedence, as on Linux.
    const bool blend = profile.fingerprintingBlendIn && profile.fingerprintingProtection;
    const auto agent = wkString(wide(blend && !*FindUserAgentPreset(profile.userAgent).agent ? FindUserAgentPreset("safari-macos").agent : ""));
    for (auto* data : ordinaryStores()) WKSummitSetBlendIn(data, agent.get());
    if (privateStore) WKSummitSetBlendIn(privateStore.get(), agent.get());
    for (const auto& visit : openVisits()) {
        WKSummitSetFingerprintingSite(visit->store.get(), everywhere.get(), 1);
        WKSummitSetBlendIn(visit->store.get(), agent.get());
    }
    if (context && blend != blendInLanguage) {
        WKSummitSetBlendInLanguage(context.get(), blend);
        blendInLanguage = blend;
    }
}

void Application::setFingerprintingOff(const std::string& site, bool off)
{
    if (fingerprinting::SetSiteOff(profile, "https://" + site + "/", off).first.empty()) return;
    applyFingerprinting();
    schedule();
}
}
