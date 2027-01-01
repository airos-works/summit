// Hardened mode for sites (#1297, docs/hardening.md): which sites the engine
// opens without the JIT, WebAssembly, WebGL and the rest. Tor windows have it
// everywhere (Application::configuration()).
#include "Browser.h"
#include "Containers.h"
#include "OffTheRecord.h"

// engine/windows/hardened-sites.patch
extern "C" __declspec(dllimport) void WKSummitSetHardenedSite(WKWebsiteDataStoreRef, WKStringRef site, int value);

namespace summit::win {
void Application::applyHardened()
{
    std::map<std::string, int> given;
    if (profile.hardenedEverywhere || profile.hardenUnfamiliar) given["*"] = 1;
    for (const auto& [site, shields] : profile.siteShields)
        if (shields.hardened || shields.hardenedOff) given[site] = shields.hardened;
    // Private windows and off-the-record visits use no history: every site
    // without a choice is unfamiliar there.
    auto known = given;
    for (const auto& host : profile.FamiliarHosts()) known["/" + host] = 0;
    // The exceptions first: a site that is one never counts as hardened.
    const auto give = [](WKWebsiteDataStoreRef data, const std::map<std::string, int>& next, const std::map<std::string, int>& last, bool all) {
        for (auto each = next.rbegin(); each != next.rend(); ++each)
            if (const auto old = last.find(each->first); all || old == last.end() || old->second != each->second)
                WKSummitSetHardenedSite(data, wkString(wide(each->first)).get(), each->second);
        for (const auto& [site, value] : last)
            if (!next.contains(site)) WKSummitSetHardenedSite(data, wkString(wide(site)).get(), -1);
    };
    // These sessions come and go: each is told everything.
    if (privateStore) give(privateStore.get(), given, hardenedChoices, true);
    for (const auto& visit : openVisits()) give(visit->store.get(), given, hardenedChoices, true);
    hardenedChoices = std::move(given);
    const auto ordinary = [&](uint32_t container, WKWebsiteDataStoreRef data) {
        auto& last = hardenedGiven[container];
        give(data, known, last, false);
        last = known;
    };
    if (store) ordinary(0, store.get());
    if (containers) containers->each(ordinary);
}

Profile::Hardening Application::hardeningFor(const Tab& tab) const
{
    static const std::set<std::string> none;
    return profile.HardeningFor(tab.record.url, tab.unrecorded() ? &none : nullptr);
}
}
