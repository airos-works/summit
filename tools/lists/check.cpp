// The publishing job uses the same catalogue and parsers as the browser.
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
        for (const auto& list : contentblocker::Catalogue())
            if (!list.urls.empty()) add(list.name, list.urls, list.licence, list.homepage, 32u << 20);
        add("extensions", {kExtensionBlocklistURL}, "CC BY 4.0", "https://github.com/The-Privacy-Commons-Institute/chrome-mal-ids", 8u << 20);
        for (const char* file : {"query-filter.json", "clean-urls.json", "debounce.json"})
            add(file, {std::string("https://raw.githubusercontent.com/brave/adblock-lists/master/brave-lists/") + file},
                "MPL-2.0", "https://github.com/brave/adblock-lists", 8u << 20);
        add("safe-phishing", {"https://phishing.army/download/phishing_army_blocklist.txt"},
            "Phishing Army and contributing feeds (see upstream terms)", "https://phishing.army/", 96u << 20);
        add("safe-malware", {"https://malware-filter.gitlab.io/malware-filter/urlhaus-filter-online.txt",
            "https://curbengh.github.io/malware-filter/urlhaus-filter-online.txt"}, "CC0 / MIT",
            "https://gitlab.com/malware-filter/urlhaus-filter", 96u << 20);
        std::cout << lists.dump(2) << '\n';
        return 0;
    }
    if (argc != 3) return 2;
    const std::string name = argv[1], body = Read(argv[2]);
    if (body.empty()) return 1;
    linkprivacy::Rules rules;
    if (name == "query-filter.json") return !rules.AddQueryFilter(body) || !rules.QueryRuleCount();
    if (name == "clean-urls.json") return !rules.AddCleanURLs(body) || !rules.CleanRuleCount();
    if (name == "debounce.json") return !rules.AddDebounce(body) || !rules.DebounceRuleCount();
    if (name == "extensions") return ParseExtensionBlocklist(body).size() < 1000;
    if (name == "safe-malware" || name == "safe-phishing") return safebrowsing::ParseList(body).size() < 1000;
    for (const auto& list : contentblocker::Catalogue()) {
        if (list.name != name || !contentblocker::LooksLikeFilterList(body, !list.bundled)) continue;
        const auto stats = contentblocker::Convert({body}, contentblocker::OptionsForLevel(contentblocker::Level::Aggressive), {list.trusted}).stats;
        return !(stats.blocks || stats.exceptions || stats.hiding || stats.genericKeyed || stats.procedural || stats.pageExceptions
            || stats.styles || stats.csp || stats.redirects || stats.scriptlets);
    }
    return 1;
}
