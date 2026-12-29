// The publishing job uses the same catalogue and parsers as the browser.
#include "core/CertificateRevocations.h"
#include "core/ContentBlocker.h"
#include "core/ExtensionBlocklist.h"
#include "core/LinkPrivacy.h"
#include "core/ListsManifest.h"
#include "core/SafeBrowsing.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace summit;

std::string Read(const char* path)
{
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

int main(int argc, char** argv)
{
    const bool previous = argc == 4 && std::string_view(argv[1]) == "--verify-previous";
    if (argc == 4 && (previous || std::string_view(argv[1]) == "--verify")) {
        std::string error;
        auto manifest = ListsManifest::Verify(Read(argv[2]), Read(argv[3]), ListSigningKeys(), std::time(nullptr), 0, error, previous);
        if (!manifest) std::cerr << (error.empty() ? "Expired manifest" : error) << '\n';
        return manifest ? 0 : 1;
    }
    if (argc == 1) {
        nlohmann::json lists = nlohmann::json::array();
        auto add = [&](std::string name, std::vector<std::string> urls, std::string licence, std::string home, size_t limit) {
            lists.push_back({{"name", name}, {"urls", urls}, {"licence", licence}, {"homepage", home}, {"limit", limit}});
        };
        for (const auto& list : contentblocker::Catalogue()) {
            if (list.urls.empty()) continue;
            // URLhaus also supplies safe-malware. Both copies can exceed 32 MiB.
            add(list.name, list.urls, list.licence, list.homepage, list.name == "urlhaus" ? 96u << 20 : 32u << 20);
        }
        add("extensions", {kExtensionBlocklistURL}, "CC BY 4.0", "https://github.com/The-Privacy-Commons-Institute/chrome-mal-ids", 8u << 20);
        for (const char* file : {"query-filter.json", "clean-urls.json", "debounce.json"})
            add(file, {std::string("https://raw.githubusercontent.com/brave/adblock-lists/master/brave-lists/") + file},
                "MPL-2.0", "https://github.com/brave/adblock-lists", 8u << 20);
        for (const auto& feed : safebrowsing::Feeds())
            add(std::string("safe-") + feed.name, feed.urls, feed.licence, feed.homepage, 96u << 20);
        add("crlset", { "https://clients2.google.com/service/update2/crx?tag=force_full&x=id%3Dhfnkpimlhhgieaddgfemjhofmfblmnib%26v%3D%26uc%26acceptformat%3Dcrx3" },
            "BSD-3-Clause, The Chromium Authors", "https://www.chromium.org/Home/chromium-security/crlsets/", 32u << 20);
        std::cout << lists.dump(2) << '\n';
        return 0;
    }
    if (argc != 3) return 2;
    const std::string name = argv[1], body = Read(argv[2]);
    if (body.empty()) return 1;
    if (name == "crlset") {
        auto index = revocations::Verify(body, std::time(nullptr));
        if (!index) return 1;
        std::cout << index->sequence << '\n';
        return 0;
    }
    linkprivacy::Rules rules;
    if (name == "query-filter.json") return !rules.AddQueryFilter(body) || !rules.QueryRuleCount();
    if (name == "clean-urls.json") return !rules.AddCleanURLs(body) || !rules.CleanRuleCount();
    if (name == "debounce.json") return !rules.AddDebounce(body) || !rules.DebounceRuleCount();
    if (name == "extensions") return ParseExtensionBlocklist(body).size() < 1000;
    for (const auto& feed : safebrowsing::Feeds())
        if (name == std::string("safe-") + feed.name)
            return safebrowsing::HashList(safebrowsing::ParseList(body, feed.list)).Size() < 1000;
    for (const auto& list : contentblocker::Catalogue()) {
        if (list.name != name || !contentblocker::LooksLikeFilterList(body, !list.bundled)) continue;
        const auto stats = contentblocker::Convert({body}, contentblocker::OptionsForLevel(contentblocker::Level::Aggressive), {list.trusted}).stats;
        return !(stats.blocks || stats.exceptions || stats.hiding || stats.genericKeyed || stats.procedural || stats.pageExceptions
            || stats.styles || stats.csp || stats.redirects || stats.scriptlets);
    }
    return 1;
}
