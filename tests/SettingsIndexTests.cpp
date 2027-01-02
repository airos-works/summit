// Search in Preferences (#727): the index's own rules, its lines against the
// front ends' sources, and the ranking.
#include "core/Commands.h"
#include "core/CloudSync.h"
#include "core/FilterListText.h"
#include "core/OwnConnections.h"
#include "core/SettingsIndex.h"
#include "core/Shortcuts.h"
#include "core/Wording.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <regex>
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
    Expect(Lists("Web Serial", si::kAirOS, "device-access"), "Web Serial device access switch");
    Expect(Lists("typos", si::kWindows, "spell-checking"), "Windows spelling switch");
    Expect(Lists("dictionary", si::kWindows, "spelling-language"), "Windows spelling languages");
    Expect(Lists("blend in", si::kWindows, "fingerprinting-blend-in"), "Windows Blend in");
    Expect(First("doh", si::kWindows) == "secure-dns", "Windows secure DNS choices");
    constexpr si::Platform kPlatforms[] = {si::kAirOS, si::kGNOME, si::kKDE, si::kWindows};
    std::set<std::string_view> ids;
    for (const auto& setting : si::All()) {
        const std::string id(setting.id);
        Expect(!id.empty() && ids.insert(setting.id).second, "unique id " + id);
        Expect(!setting.label.empty() && !(setting.platforms & ~15u), id + ": label and platforms");
        Expect(commands::Find("settings:" + std::string(setting.section)), id + ": section " + std::string(setting.section));
        Expect(setting.linuxSection.empty() || setting.linuxSection == "appearance" || setting.linuxSection == "tabs"
                || commands::Find("settings:" + std::string(setting.linuxSection)),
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
    const std::vector<std::string> kLinux{"ExtensionKeys", "main", "Preferences", "Shortcuts", "SearchEngines", "FilterLists", "PageWatches"};
    std::string airos = Sources(root / "src/ui", {"Preferences", "Profiles", "SafeBrowsing"});
    const std::string written = airos;
    // Its rows for Summit's own connections are made from their table.
    for (const auto& connection : kOwnConnections)
        airos += std::string("\"own-connection-") + connection.id + "\" \"" + connection.name + '"';
    // The switches core/FilterListText lists, where they are shown.
    const auto withSwitches = [](std::string all) {
        if (all.find("HidingSwitches()") != std::string::npos)
            for (const auto& entry : filterlists::HidingSwitches()) all += '"' + std::string(entry.name) + "\" \"" + entry.label + '"';
        return all;
    };
    const std::string sources[] = {withSwitches(airos),
        withSwitches(Sources(root / "linux/gnome", kLinux)), withSwitches(Sources(root / "linux/kde", kLinux)), Sources(root / "windows", {""})};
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

    // The other way round, for air/OS: every section, heading and row its
    // Preferences show is found by the name they show.
    for (const auto& command : commands::All()) {
        const std::string id(command.id);
        if (!id.starts_with("settings:")) continue;
        const auto section = std::string_view(id).substr(9);
        bool listed = false;
        for (const auto& found : si::Search(si::SectionName(section), si::kAirOS, 100))
            listed |= si::SectionOn(*found.setting, si::kAirOS) == section;
        Expect(listed, "air/OS: the section " + id + " is found by its name");
    }
    for (const auto& connection : kOwnConnections)
        Expect(connection.switchable ? Lists(connection.name, si::kAirOS, std::string("own-connection-") + connection.id)
            : !si::Search(connection.name, si::kAirOS).empty(), std::string("air/OS: own connection ") + connection.name);
    // Parts of a row, found with it.
    const std::map<std::string, std::string> parts{{"filter-list-address", "content-blocking-lists"},
        {"embeds", "content-blocking-embeds"},
        {"space-locks-saver", "space-locks"}, {"reader-theme", "reader-look"}, {"reader-font", "reader-look"}, {"reader-size", "reader-look"}, {"reader-width", "reader-look"},
        {"proxy-http", "proxy-manual"}, {"proxy-https", "proxy-manual"}, {"proxy-socks", "proxy-manual"}, {"proxy-exit", "proxy-check"}};
    // Fields of the editors for one container, profile, link rule, site name,
    // search engine, gesture or site; the menu of sections itself, and
    // the search in the list of shortcuts.
    const std::set<std::string> fields{"name", "color", "container-name", "container-colour", "container-icon", "rule-match", "rule-text",
        "rule-source", "rule-pages", "rule-target", "rule-container", "rule-space", "rule-profile", "rule-enabled", "rewrite-from",
        "rewrite-to", "engine-name", "engine-keyword", "engine-address", "mouse-command", "fingerprinting-site", "kept-site", "never-suggested-site", "section",
        "shortcuts-search"};
    const std::set<std::string> texts{"Hint", "hint", "wrapped", "BStringView", "BMessage", "GetString", "AddString", "BButton", "clearButton"};
    // Name("view-name", "Label": a control, or a helper that makes one.
    const std::regex control(R"re((\w+)\(\s*"([a-z0-9]+(?:-[a-z0-9]+)*)",\s*"([^"]+)")re");
    size_t rows = 0;
    for (std::sregex_iterator it(written.begin(), written.end(), control), end; it != end; ++it) {
        const std::string make = (*it)[1], id = (*it)[2];
        std::string label = (*it)[3];
        if (texts.contains(make) || fields.contains(id)) continue;
        ++rows;
        while (!label.empty() && label.back() == ':') label.pop_back();
        if (make == "Title" || make == "SectionTitle") {
            Expect(!si::Search(label, si::kAirOS).empty(), "air/OS: the heading \"" + label + "\" is found");
            continue;
        }
        const auto part = parts.find(id);
        Expect(Lists(label, si::kAirOS, part == parts.end() ? id : part->second), "air/OS: \"" + label + "\" (" + id + ") is found by its name");
    }
    Expect(rows > 100, "air/OS's rows are read from its sources");

    // And for the others: a row they show is in the index with their letter,
    // or named here. What the index lacks, the address field does not find.
    struct FrontEnd {
        size_t at;
        std::vector<std::regex> rows;
        // Parts of a list, an editor or another row, empty lists, and headings.
        std::set<std::string> parts;
    };
    // Sources() leaves "_" and "&" out.
    const FrontEnd frontEnds[] = {
        {1, {std::regex(R"re(adwpreferencesrowsettitle\(ADWPREFERENCESROW\(\w+\), "([^"]+)")re"),
                std::regex(R"re(\b(?:Add\w*(?:Switch|Row)|\w+Row)\((?:ADWPREFERENCESGROUP\()?[A-Za-z]\w*\)?, "([^"]+)")re")}, {
                "Name", "Color", "Icon", "Own history", "Website data", "Delete this container", "No containers", "Rules",
                "Address of another list", "Add from a File…", "Also links from one site to another",
                "The first rule that applies decides", "No site has a saved answer", "No certificate accepted",
                "No website is installed as an app", "No address is saved", "Expiry month (0: none)", "Expiry year (0: none)",
                "tor", "Status", "Check the exit time zone", "None", "HTTP proxy (host:port)", "HTTP proxy for all pages (host:port)", "HTTPS proxy (host:port)",
                "SOCKS 5 proxy (host:port)", "None yet", "No site is muted"
            }},
        {2, {std::regex(R"re(new Q(?:CheckBox|PushButton|RadioButton)\(QStringLiteral\("([^"]+)")re"),
                std::regex(R"re((?:addRow|Toggle)\(QStringLiteral\("([^"]+)")re"), std::regex(R"re(flagBox\(\w+, "([^"]+)")re")}, {
                "Save", "Clear Website Data", "Delete…", "Remove", "Name:", "Color:", "Icon:", "History:", "Own history",
                "Also links from one site to another", "Test a link:", "Links to:", "Address:", "Open in:", "Container:",
                "Space:", "Profile:", "Install…", "Help", "Edit My Filters…", "Copy Client Configuration", "Stop Tracking", "Stop", "Look:", "Tell me of:",
                "Open", "Remove Card", "Remove All", "Check with Proton", "Status:", "tor:", "Name on card:", "Card number:",
                "Expiry month:", "Expiry year:", "In use:", "Clear:", "Add Search Engine…", "Edit…", "Keyword:", "Set", "No Keys",
                "Reset", "Unmute", "Make Summit the Default Browser", "Add", "Remove…", "Close", "Choose…", "Use Downloads",
                "Always translate:", "Never translate:"
            }},
    };
    for (const auto& frontEnd : frontEnds) {
        const auto platform = kPlatforms[frontEnd.at];
        size_t count = 0;
        std::set<std::string> unused = frontEnd.parts;
        for (const auto& row : frontEnd.rows)
            for (std::sregex_iterator it(sources[frontEnd.at].begin(), sources[frontEnd.at].end(), row), end; it != end; ++it) {
                const std::string title = (*it)[1];
                ++count;
                if (frontEnd.parts.contains(title)) {
                    unused.erase(title);
                    continue;
                }
                const bool listed = std::any_of(si::All().begin(), si::All().end(), [&](const auto& setting) {
                    return (setting.platforms & platform) && si::RowMatch(title, si::RowOn(setting, platform));
                });
                Expect(listed, std::string(kNames[frontEnd.at]) + ": the row \"" + title + "\" has no line with this platform in SettingsIndex.cpp");
            }
        Expect(count > 80, std::string(kNames[frontEnd.at]) + "'s rows are read from its sources");
        for (const auto& title : unused) Expect(false, std::string(kNames[frontEnd.at]) + " has no \"" + title + "\" any more: take it out of this test");
    }
    // Windows names its rows by the index's ids; Preferences goes to them by that.
    {
        const std::set<std::string> parts{"check-now", "mcp-status", "proxy-script", "proxy-server", "run-setup", "spaces", "sync-settings", "translation-never", "translation-never-sites"};
        Expect(Lists("press again", si::kWindows, "shortcuts-policy"), "Windows finds page shortcut preferences");
        const auto rowsSource = Sources(root / "windows", {"PreferencePages", "ContainerPreferences"});
        std::set<std::string> made;
        const std::regex row(R"re(\b(?:toggle|choice|text|action|list|names|rules|quits|minutes|option)\((?:app, )?"([a-z0-9-]+)", L"([^"]+)")re");
        for (std::sregex_iterator it(rowsSource.begin(), rowsSource.end(), row), end; it != end; ++it) {
            const std::string id = (*it)[1];
            made.insert(id);
            const auto* setting = si::Find(id);
            Expect(parts.contains(id) || (setting && (setting->platforms & si::kWindows)), "Windows: the row " + id + " \"" + std::string((*it)[2])
                + "\" has no line with this platform in SettingsIndex.cpp");
        }
        const std::regex byID(R"re(\w\.id = "([a-z0-9-]+)")re");
        for (std::sregex_iterator it(rowsSource.begin(), rowsSource.end(), byID), end; it != end; ++it) made.insert((*it)[1]);
        Expect(made.size() > 60, "Windows' rows are read from its sources");
        // Shown by another row (rowOf in windows/Preferences.cpp).
        const std::set<std::string_view> others{"shortcuts-reset-all", "shortcuts-arc", "proxy-none", "proxy-system"};
        for (const auto& setting : si::All()) {
            const std::string id(setting.id);
            Expect(!(setting.platforms & si::kWindows) || id.starts_with("sync:") || others.contains(setting.id) || made.contains(id),
                "Windows: no row has the id " + id);
        }
    }
    Expect(First("live folders", si::kAirOS) == "own-connection-live-folders", "live folders: " + First("live folders", si::kAirOS));

    // air/OS writes names in sentence case (Wording.h): both ways find the row.
    for (const auto platform : kPlatforms) {
        for (const auto* typed : {"energy saver", "Energy saver", "Energy Saver"})
            Expect(First(typed, platform) == "energy-saver", std::string(typed) + ": " + First(typed, platform));
        for (const auto* typed : {"memory saver", "Memory saver", "Memory Saver"})
            Expect(First(typed, platform) == "memory-saver", std::string(typed) + ": " + First(typed, platform));
    }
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
        Expect(Lists("passkey", platform, "saved-passwords"), "passkeys are listed with the passwords");
        Expect(si::Search("xqzw", platform).empty() && si::Search("  ", platform).empty(), "nothing for nothing");
        Expect(si::Search("e", platform, 4).size() == 4, "limit");
    }
    // The commands below them (#1275).
    auto first = [](std::string_view typed, const std::function<bool(std::string_view)>& shown = {}) {
        const auto found = si::SearchCommands(typed, 10, shown);
        return found.empty() ? std::string("(nothing)") : std::string(found.front().command->id);
    };
    for (const auto& [typed, id] : std::initializer_list<std::pair<std::string_view, std::string_view>>{
             {"next space", "next-space"}, {" Next Space ", "next-space"}, {"space next", "next-space"}, {"workspace", "next-space"},
             {"pip", "picture-in-picture"}, {"new priv", "new-private-window"}, {"print", "print"}})
        Expect(first(typed) == id, "command for \"" + std::string(typed) + "\": " + first(typed));
    for (const auto* command : summit::shortcuts::Editable())
        Expect(first(command->label) == command->id, "command by its name: " + std::string(command->label) + " gave " + first(command->label));
    Expect(first("next space", [](std::string_view id) { return id != "next-space"; }) != "next-space", "a command without a row is left out");
    Expect(first("xqzw") == "(nothing)" && first("  ") == "(nothing)" && first(std::string(300, 'a')) == "(nothing)", "no command for nothing");
    Expect(si::SearchCommands("e", 4).size() == 4, "limit of commands");
    for (const auto& found : si::SearchCommands("settings", 100))
        Expect(!summit::commands::OpensPreferences(*found.command), "a row of Preferences is no command: " + std::string(found.command->id));
    Expect(si::FoundText(0, 0) == "Nothing found" && si::FoundText(1, 0) == "1 setting found" && si::FoundText(0, 2) == "2 commands found"
        && si::FoundText(2, 1) == "2 settings and 1 command found", "what is found, in words");
    Expect(First("adblock", si::kWindows) == "content-blocking", "Windows: adblock");
    Expect(Lists("filter lists", si::kGNOME, "content-blocking-lists") && !Lists("chat widgets", si::kWindows, "content-blocking-chat"), "only the platform's own settings");
    Expect(si::Search("proxy", si::kGNOME, 20, [](const si::Setting& setting) { return setting.id != "proxy-manual"; }).front().setting->id
        != "proxy-manual", "a hidden row is left out");
    const auto* passwords = si::Find("save-passwords");
    Expect(si::SectionOn(*passwords, si::kAirOS) == "browsing" && si::SectionOn(*passwords, si::kKDE) == "autofill",
        "the page a platform has it on");
    Expect(si::SectionName("data") == PlatformCase("History and Data") && si::SectionName("sites") == PlatformCase("Site Permissions")
        && si::SectionName("privacy") == "Privacy" && si::SectionName("nothing").empty(), "section names");
    Expect(si::RowMatch("&Import\u2026", "Import") == 2 && si::RowMatch("Search engine:", "Search engine") == 2, "row text");
    Expect(si::RowMatch("Search engines", "Search engine") == 1 && si::RowMatch("Port", "Import") == 0
        && si::RowMatch("Port", "") == 0, "another row's text");
    if (!failures) std::cout << "settings index: " << si::All().size() << " settings checked\n";
    return failures ? 1 : 0;
}
