// Search in Preferences (#727): the index's own rules, its lines against the
// front ends' sources, and the ranking.
#include "core/Commands.h"
#include "core/CloudSync.h"
#include "core/SettingsIndex.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>

using namespace summit;
namespace si = summit::settings;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

// The sources that make a front end's Preferences (names with one of the
// parts), without menu mnemonics ("_Import", "&Tor").
std::string Sources(const std::filesystem::path& folder, const std::vector<std::string>& parts)
{
    std::string all;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        const auto name = entry.path().filename().string();
        if (entry.path().extension() != ".cpp"
            || std::none_of(parts.begin(), parts.end(), [&](const auto& part) { return name.find(part) != std::string::npos; })) continue;
        std::ifstream file(entry.path(), std::ios::binary);
        for (std::istreambuf_iterator<char> it(file), end; it != end; ++it)
            if (*it != '_' && *it != '&') all += *it;
    }
    return all;
}

// A literal that is the text, or starts with it ("Port" for "Port:").
bool Has(const std::string& sources, std::string_view text)
{
    return sources.find('"' + std::string(text)) != std::string::npos;
}

std::string First(std::string_view typed, si::Platform platform)
{
    const auto found = si::Search(typed, platform);
    return found.empty() ? std::string("(nothing)") : std::string(found.front().setting->id);
}

bool Lists(std::string_view typed, si::Platform platform, std::string_view id)
{
    for (const auto& found : si::Search(typed, platform))
        if (found.setting->id == id) return true;
    return false;
}
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::cerr << "usage: summit_settings_index_tests SOURCE_DIR [TEXT PLATFORM]\n";
        return 2;
    }
    if (argc > 3) {
        for (const auto& found : si::Search(argv[2], static_cast<si::Platform>(std::atoi(argv[3]))))
            std::cout << found.score << " " << found.setting->id << " \"" << found.setting->label << "\"\n";
        return 0;
    }
    constexpr si::Platform kPlatforms[] = {si::kAirOS, si::kGNOME, si::kKDE, si::kWindows};
    std::set<std::string_view> ids;
    for (const auto& setting : si::All()) {
        const std::string id(setting.id);
        Expect(!id.empty() && ids.insert(setting.id).second, "unique id " + id);
        Expect(!setting.label.empty() && setting.platforms && !(setting.platforms & ~15u), id + ": label and platforms");
        Expect(commands::Find("settings:" + std::string(setting.section)), id + ": section " + std::string(setting.section));
        Expect(setting.linuxSection.empty() || commands::Find("settings:" + std::string(setting.linuxSection)),
            id + ": Linux section " + std::string(setting.linuxSection));
        Expect(!si::SectionName(setting.section).empty(), id + ": section name");
        Expect(si::Find(setting.id) == &setting, id + ": Find");
        for (const auto platform : kPlatforms)
            if (setting.platforms & platform) {
                const auto found = si::Search(setting.label, platform, 3);
                bool listed = false;
                for (const auto& row : found) listed |= row.setting == &setting;
                Expect(listed, id + ": found by its own label");
            }
    }

    // Every line against the front ends: a row that was renamed or removed
    // needs its line in SettingsIndex.cpp changed too.
    const std::filesystem::path root(argv[1]);
    // The sync categories' names are in CloudSync.h (sync::kCategories).
    auto panel = Sources(root / "src/core", {"SyncPanel"});
    for (const auto& category : sync::kCategories) panel += std::string("\"") + category.label + '"';
    const std::vector<std::string> kLinux{"main", "Preferences", "Shortcuts", "SearchEngines"};
    const std::string sources[] = {Sources(root / "src/ui", {"Preferences", "Profiles", "SafeBrowsing"}),
        Sources(root / "linux/gnome", kLinux), Sources(root / "linux/kde", kLinux), Sources(root / "windows", {""})};
    constexpr const char* kNames[] = {"air/OS", "GNOME", "KDE", "Windows"};
    for (const auto& setting : si::All()) {
        const std::string id(setting.id);
        const bool sync = id.starts_with("sync:");
        for (size_t i = 0; i < std::size(kPlatforms); ++i) {
            if (!(setting.platforms & kPlatforms[i])) continue;
            Expect(Has(sync ? panel : sources[i], si::RowOn(setting, kPlatforms[i])),
                id + ": " + kNames[i] + " has no row \"" + std::string(si::RowOn(setting, kPlatforms[i])) + "\"");
        }
        if (sync || !(setting.platforms & si::kAirOS)) continue;
        // air/OS finds the row by its view's name; the blocker's switches
        // are named "content-blocking-" + their short name.
        constexpr std::string_view kSwitch = "content-blocking-";
        Expect(sources[0].find('"' + id + '"') != std::string::npos
            || (id.starts_with(kSwitch) && sources[0].find('"' + id.substr(kSwitch.size()) + '"') != std::string::npos),
            id + ": no air/OS view has this name");
    }
    for (const auto& category : sync::kCategories)
        Expect(si::Find("sync:data-" + std::to_string(category.bit)), std::string("sync category ") + category.label);

    for (const auto platform : {si::kAirOS, si::kGNOME, si::kKDE}) {
        Expect(First("adblock", platform) == "content-blocking", "adblock: " + First("adblock", platform));
        Expect(First("restore", platform) == "restore-session", "restore: " + First("restore", platform));
        const auto* darkPages = si::Find("dark-pages");
        Expect(First("dark", platform) == (darkPages && (darkPages->platforms & platform) ? "dark-pages" : "override-colors"),
            "dark: " + First("dark", platform));
        Expect(First("doh", platform) == "secure-dns", "doh: " + First("doh", platform));
        Expect(First("third-party cookies", platform) == "prevent-tracking", "third-party cookies: " + First("third-party cookies", platform));
        Expect(First("home page", platform) == "home-url", "home page: " + First("home page", platform));
        Expect(First("mcp", platform) == "mcp-enabled", "mcp: " + First("mcp", platform));
        Expect(Lists("tabs restore", platform, "restore-session"), "words in another order");
        Expect(Lists("fingrprinting", platform, "fingerprinting-protection"), "a missing letter");
        Expect(Lists("history and data", platform, "lock-private"), "a section's name lists its settings");
        Expect(si::Search("xqzw", platform).empty() && si::Search("  ", platform).empty(), "nothing for nothing");
        Expect(si::Search("e", platform, 4).size() == 4, "limit");
    }
    Expect(First("adblock", si::kWindows) == "content-blocking", "Windows: adblock");
    Expect(!Lists("filter lists", si::kGNOME, "content-blocking-lists"), "only the platform's own settings");
    Expect(si::Search("proxy", si::kGNOME, 20, [](const si::Setting& setting) { return setting.id != "proxy-manual"; }).front().setting->id
        != "proxy-manual", "a hidden row is left out");
    const auto* passwords = si::Find("save-passwords");
    Expect(si::SectionOn(*passwords, si::kAirOS) == "browsing" && si::SectionOn(*passwords, si::kKDE) == "autofill",
        "the page a platform has it on");
    Expect(si::SectionName("data") == "History and Data" && si::SectionName("sites") == "Site Permissions"
        && si::SectionName("privacy") == "Privacy" && si::SectionName("nothing").empty(), "section names");
    Expect(si::RowMatch("&Import\u2026", "Import") == 2 && si::RowMatch("Search engine:", "Search engine") == 2, "row text");
    Expect(si::RowMatch("Search engines", "Search engine") == 1 && si::RowMatch("Port", "Import") == 0
        && si::RowMatch("Port", "") == 0, "another row's text");
    if (!failures) std::cout << "settings index: " << si::All().size() << " settings checked\n";
    return failures ? 1 : 0;
}
