#include "core/Fingerprinting.h"
#include "core/Profile.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace summit::fingerprinting;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main(int argc, char** argv)
{
    auto sites = ParseScriptSites("# comment\n\nFPCDN.io\n  adsco.re  # trailing\nbad host\nlocalhost\n.lead\nfpcdn.io\na..b\nopenfpcdn.io");
    Expect(sites == std::vector<std::string>({ "fpcdn.io", "adsco.re", "openfpcdn.io" }), "parsed sites");
    Expect(ParseScriptSites("").empty() && ParseScriptSites("#only\n").empty(), "empty lists");
    Expect(ParseScriptSites("x.example\r\n").size() == 1, "CRLF line");

    // The engine's choices for a profile (#322, #350): "*" first, then the
    // sites where protection is off.
    using Policies = std::vector<std::pair<std::string, int32_t>>;
    {
        summit::Profile profile;
        Expect(SitePolicies(profile) == Policies({ { "*", 1 } }), "default: protected everywhere");
        profile.fingerprintingProtection = false;
        Expect(SitePolicies(profile) == Policies({ { "*", 0 } }), "turned off in Settings");
        profile.fingerprintingProtection = true;

        auto change = SetSiteOff(profile, "https://www.Example.com/page?q=1", true);
        Expect(change == std::pair<std::string, int32_t>("example.com", 0), "site off: its site and 0");
        Expect(profile.fingerprintingOff.count("example.com") == 1, "site off: saved in fingerprintingOff");
        Expect(SitePolicies(profile) == Policies({ { "*", 1 }, { "example.com", 0 } }), "site off: in the policies");
        Expect(SetSiteOff(profile, "https://example.com/", true).second == 0 && profile.fingerprintingOff.size() == 1, "site off twice");

        change = SetSiteOff(profile, "https://shop.example.com/", false);
        Expect(change == std::pair<std::string, int32_t>("shop.example.com", -1), "a subdomain is a site of its own");
        change = SetSiteOff(profile, "https://example.com:8443/", false);
        Expect(change == std::pair<std::string, int32_t>("example.com", -1), "site on again: -1 (the default)");
        Expect(profile.fingerprintingOff.empty() && SitePolicies(profile) == Policies({ { "*", 1 } }), "site on again: forgotten");

        // Shields down (#319) turn it off for the site too, whatever its own choice.
        profile.siteShields["down.example"].off = true;
        profile.siteShields["scripts.example"].scriptsOff = true;
        Expect(SitePolicies(profile) == Policies({ { "*", 1 }, { "down.example", 0 } }), "shields down: off; other choices: not listed");
        Expect(SetSiteOff(profile, "https://down.example/", false).second == 0, "shields down: still off");
        Expect(SetSiteOff(profile, "https://down.example/", true).second == 0 && profile.fingerprintingOff.count("down.example"), "shields down: own choice kept");

        Expect(SetSiteOff(profile, "about:blank", true).first.empty() && SetSiteOff(profile, "", true).first.empty(), "no site");
    }

    // The list Summit ships parses whole: every non-comment line is a site.
    if (argc > 1) {
        std::ifstream file(std::filesystem::path(argv[1]) / "script-sites.txt");
        std::stringstream text;
        text << file.rdbuf();
        Expect(file.good() || file.eof(), "script-sites.txt readable");
        size_t lines = 0;
        std::string line;
        while (std::getline(text, line))
            if (!line.empty() && line[0] != '#') ++lines;
        auto shipped = ParseScriptSites(text.str());
        Expect(std::find(shipped.begin(), shipped.end(), "fpjscdn.net") != shipped.end(),
            "Fingerprint's documented JavaScript agent CDN gets script tracking protection");
        Expect(!shipped.empty() && shipped.size() == lines, "every listed site parses (" + std::to_string(shipped.size()) + " of " + std::to_string(lines) + ")");
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "fingerprinting tests passed\n";
    return 0;
}
