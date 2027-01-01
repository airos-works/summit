#include "Commands.h"
#include "Calculator.h"
#include "SettingsIndex.h"
#include "Wording.h"
#include <algorithm>
#include <cmath>

namespace summit::commands {
namespace {
// Labels as the menus have them (without "…"); the front ends run their own
// menu command for each id they support. On air/OS All() has them in sentence
// case, as its menus are (#1049).
const std::vector<Command> kCommands {
    {"new-tab", "New Tab", "open tab", "Mod+T", 0},
    {"new-window", "New Window", "", "Mod+N", 0},
    {"new-private-window", "New Private Window", "incognito, private browsing", "Mod+Shift+N", 0},
    {"new-tor-window", "New Private Window with Tor", "tor, onion, anonymous", "Mod+Shift+Option+N", 0},
    {"new-tor-circuit", "New Tor Connection for This Site", "tor circuit, new identity", "Mod+Shift+U", kTor | kPage},
    {"reopen-closed-tab", "Reopen Closed Tab", "undo close tab, restore tab", "Mod+Shift+T", 0},
    {"close-tab", "Close Tab", "", "Mod+W", 0},
    {"duplicate-tab", "Duplicate Tab", "clone tab, copy tab", "", kPage},
    {"next-tab", "Next Tab", "", "", 0},
    {"previous-tab", "Previous Tab", "", "", 0},
    // Mod+Option+Right and Left on air/OS, where Linux desktops have keys of
    // their own (#685).
    {"next-space", "Next Space", "switch space, workspace", "Mod+Option+PageDown", kOrdinary},
    {"previous-space", "Previous Space", "switch space, workspace", "Mod+Option+PageUp", kOrdinary},
    {"new-space", "New Space", "add space, create workspace", "", kOrdinary},
    // By place in the list, for keys; Suggest offers them for their number
    // alone, as AddPlaces has the spaces by name.
    {"space-1", "Go to Space 1", "switch space, first space", "", kOrdinary},
    {"space-2", "Go to Space 2", "switch space, second space", "", kOrdinary},
    {"space-3", "Go to Space 3", "switch space, third space", "", kOrdinary},
    {"space-4", "Go to Space 4", "switch space", "", kOrdinary},
    {"space-5", "Go to Space 5", "switch space", "", kOrdinary},
    {"space-6", "Go to Space 6", "switch space", "", kOrdinary},
    {"space-7", "Go to Space 7", "switch space", "", kOrdinary},
    {"space-8", "Go to Space 8", "switch space", "", kOrdinary},
    {"space-9", "Go to Space 9", "switch space", "", kOrdinary},
    {"move-to-space", "Move Tab to Space", "send tab to space, other space", "", kOrdinary},
    {"lock-space", "Lock This Space", "hide space, password", "", kOrdinary},
    {"lock-spaces", "Lock All Spaces", "hide spaces, password", "", kOrdinary},
    {"clear-space", "Close Unpinned Tabs of This Space", "clear space, clear tabs, close all tabs, archive tabs", "", kOrdinary},
    {"copy-space-links", "Copy Links of This Space", "copy all links, markdown list, share space", "", kOrdinary},
    {"export-spaces", "Export Spaces", "export pins, export tabs, save spaces to a file, html bookmarks", "", kOrdinary},
    {"pin-tab", "Pin Tab", "unpin tab, keep tab", "", kOrdinary},
    {"favorite-tab", "Add Tab to Favorites", "favorite, favourite, remove from favorites", "", kOrdinary},
    {"back-to-pin", "Back to Pinned Page", "return to pinned page, reset pinned tab", "", kOrdinary},
    {"return-pins", "Return All Pinned Tabs to Their Pages", "reset pinned tabs, reset pins", "", kOrdinary},
    {"new-pin-folder", "New Pin Folder", "folder of pinned tabs, create folder", "", kOrdinary},
    {"close-other-tabs", "Close Other Tabs", "close all but this", "", 0},
    {"close-duplicate-tabs", "Close Duplicate Tabs", "duplicates, same page twice", "", 0},
    {"sort-tabs-site", "Sort Tabs by Site", "order tabs, arrange tabs", "", 0},
    {"sort-tabs-title", "Sort Tabs by Title", "order tabs, arrange tabs, alphabetical", "", 0},
    {"unload-tab", "Unload Tab", "sleep tab, discard tab, free memory", "", 0},
    {"show-archive", "Recently Cleaned", "archive, archived tabs, closed unused tabs, old tabs", "", kOrdinary},
    {"rename-tab", "Rename Tab", "name tab, tab title", "", 0},
    {"tab-icon", "Change Tab Icon", "tab emoji", "", 0},
    {"tidy-tabs", "Tidy Tabs", "organize tabs, group tabs by site, sort into groups", "", 0},
    {"import-browser", "Import from Another Browser", "passwords, cookies, open tabs, bookmarks, history, chrome, firefox, brave, edge, migrate, switch", "", 0},
    {"device-tabs", "Tabs from Other Devices", "synced tabs, open tabs on my phone, other computers, send to device", "", kOrdinary},
    {"new-live-folder", "New Live Folder", "github, gitlab, pull requests, merge requests, issues", "", kOrdinary},
    {"split-view", "Split View", "side by side, tile tabs, tile with previous tab, untile", "", 0},
    {"next-pane", "Next Pane", "next tile, split view", "", 0},
    {"previous-pane", "Previous Pane", "previous tile, split view", "", 0},
    {"pane-left", "Pane on the Left", "focus tile left, split view", "", 0},
    {"pane-right", "Pane on the Right", "focus tile right, split view", "", 0},
    {"pane-up", "Pane Above", "focus tile up, split view", "", 0},
    {"pane-down", "Pane Below", "focus tile down, split view", "", 0},
    {"undo-tabs", "Undo Tab Change", "undo close, undo move, undo group", "", 0},
    {"redo-tabs", "Redo Tab Change", "", "", 0},
    {"mute-site", "Mute Site", "unmute site, silence, sound off", "", kPage},
    {"mute-all-tabs", "Mute All Tabs", "unmute all tabs, silence everything, sound off", "", 0},
    {"pause-all-media", "Pause All Media", "stop all sound, pause music, pause videos", "", 0},
    {"merge-windows", "Merge All Windows", "combine windows, move all tabs here", "", kOrdinary},
    {"new-small-window", "New Small Window", "mini window, little window, quick search", "Mod+Option+N", 0},
    {"small-window", "Open in Small Window", "mini window, little window", "", kPage},
    {"back", "Back", "previous page", "", kPage},
    {"forward", "Forward", "next page", "", kPage},
    {"reload", "Reload", "refresh", "Mod+R", kPage},
    {"scroll-top", "Scroll to Top", "top of page", "", kPage},
    {"scroll-bottom", "Scroll to Bottom", "bottom of page, end of page", "", kPage},
    {"focus-address", "Focus Address", "address bar, location bar, url field, open location", "Mod+L", 0},
    {"reader", "Reader View", "reader mode, reading view, article view", "", kPage},
    {"picture-in-picture", "Picture in Picture", "pip, floating video, pop out video", "Mod+Shift+P", kPage},
    {"media-controls", "Media Controls", "now playing, music, pause audio, volume of a tab", "", 0},
    {"translate-page", "Translate Page", "translation, translate, language", "", kPage},
    {"find", "Find in Page", "search page, find text", "Mod+F", kPage},
    {"find-replace", "Find and Replace", "replace text, substitute", "", kPage},
    {"find-selection", "Use Selection for Find", "search selected text, find selected", "", kPage},
    {"jump-to-selection", "Jump to Selection", "scroll to selection, show selection", "", kPage},
    {"capture-visible", "Capture Visible Page", "screenshot, picture of page, snapshot", "", kPage},
    {"capture-page", "Capture Full Page", "full page screenshot, whole page, long screenshot", "", kPage},
    {"capture-area", "Capture Area", "screenshot area, picture of element, crop, region", "", kPage},
    {"print", "Print", "printer", "Mod+P", kPage},
    {"save-page", "Save Page As", "download page, save as", "Mod+S", kPage},
    {"save-pdf", "Save as PDF", "export pdf, pdf", "Mod+Shift+S", kPage},
    {"view-source", "View Page Source", "source code, html source", "Mod+U", kPage},
    {"developer-tools", "Developer Tools", "devtools, web inspector, inspector, console", "Mod+Shift+I", 0},
    {"responsive-design", "Responsive Design Mode", "mobile view, device mode", "Mod+Option+R", kPage},
    {"zoom-in", "Zoom In", "bigger, larger text", "Mod++", kPage},
    {"zoom-out", "Zoom Out", "smaller, smaller text", "Mod+-", kPage},
    {"actual-size", "Actual Size", "reset zoom, zoom 100%", "Mod+0", kPage},
    {"bookmark", "Bookmark This Page", "add bookmark, favorite, star", "Mod+D", kPage},
    {"show-bookmarks", "Show All Bookmarks", "bookmarks, bookmark manager", "Mod+B", 0},
    {"show-history", "Show History", "history, browsing history", "Mod+Y", 0},
    {"clear-history", "Clear History", "delete history, clear browsing data, erase history", "", 0},
    {"downloads", "Downloads", "downloaded files", "Mod+J", 0},
    {"extensions", "Extensions", "add-ons, addons, plugins", "", 0},
    {"add-reading-list", "Add to Reading List", "read later", "Mod+Option+D", kPage},
    {"show-reading-list", "Show Reading List", "reading list, read later", "", 0},
    {"feeds", "Show Feeds", "rss, atom, news feeds", "", 0},
    {"privacy-report", "Privacy Report", "trackers blocked, privacy statistics", "", 0},
    {"copy-clean-link", "Copy Clean Link", "copy link without tracking", "Mod+Shift+Option+L", kPage},
    // Mod+Shift+C on Linux; Mod+Option+C on air/OS, where Mod+Shift+C
    // selects an element in the page (#644).
    {"copy-address", "Copy Address", "copy url, copy link", "Mod+Shift+C", kPage},
    {"copy-markdown", "Copy as Markdown", "markdown link, copy title and address", "Mod+Shift+Option+C", kPage},
    {"copy-highlight-link", "Copy Link with Highlight", "text fragment, quote link, link to selection", "", kPage},
    {"start-speaking", "Read Aloud", "speak, speech, text to speech", "", kPage},
    {"email-page", "E-mail Page Address", "email link, mail this page, send link", "", kPage},
    {"share", "Share", "send link", "", kPage},
    {"add-search-engine", "Add Search Engine", "opensearch, custom search engine, site search, search this site", "", kPage | kOrdinary},
    {"install-app", "Install as App", "web app, pwa", "", kPage | kNotTor},
    {"vertical-tabs", "Vertical Tabs", "tab sidebar, sidebar", "Mod+Option+V", 0},
    {"sidebar-side", "Move Sidebar to the Other Side", "sidebar on the right, sidebar on the left, vertical tabs on the right", "", 0},
    {"bookmarks-bar", "Bookmarks Bar", "show bookmarks bar, hide bookmarks bar, favorites bar", "Mod+Shift+B", 0},
    {"compact-mode", "Compact Mode", "hide toolbar, hide tabs, zen mode, auto-hide", "Mod+Option+S", 0},
    {"focus-mode", "Focus Mode", "distraction free, hide everything, frameless", "Mod+Shift+F", 0},
    {"task-manager", "Task Manager", "processes, memory, cpu, activity monitor", "", 0},
    {"watch-page", "Notify Me When This Page Changes", "watch page, monitor page, page alert, price alert, track changes", "", kPage | kOrdinary},
    {"page-tweaks", "Page Tweaks", "site look, custom css, font, dark, sticky header, allow copy, boosts", "", kPage | kNotTor},
    {"lock-private-windows", "Lock Private Windows", "lock private", "", 0},
    {"preferences", SUMMIT_SETTINGS, "preferences, settings, options", "Mod+,", 0},
    // Preferences sections (settings search), with what is in them.
    {"settings:general", "General Settings",
        "home page, search engine, default browser, restore session, startup, bookmarks bar, appearance, vertical tabs, updates, bangs", "", 0},
    {"settings:profiles", "Profile Settings", "profiles, other profile", "", 0},
    {"settings:sync", "Sync Settings", "sync, webdav, backup", "", 0},
    {"settings:browsing", "Browsing Settings",
        "autoplay, spell check, spelling, passwords, sign-ins, accounts, fonts, accessibility, reduce motion, contrast", "", 0},
    {"settings:autofill", "AutoFill Settings", "addresses, credit cards, payment cards, forms", "", 0},
    {"settings:languages", "Language Settings", "languages, translation settings", "", 0},
    {"settings:since-last-visit", "Since Last Visit Settings", "track changes, tracked pages, changed pages", "", 0},
    {"settings:shortcuts", "Shortcut Settings", "keyboard shortcuts, keys, hotkeys, key bindings, press again", "", 0},
    {"settings:compatibility", "Compatibility Settings", "user agent, website compatibility, browser identity", "", 0},
    {"settings:privacy", "Privacy Settings",
        "adblock, ad block, ads, trackers, content blocking, shields, fingerprinting, cookies, tor bridges, https only, "
        "clean links, link tracking, global privacy control, do not track", "", 0},
    {"settings:security", "Security Settings", "safe browsing, phishing, malware, fraudulent sites", "", 0},
    {"settings:network", "Network Settings", "proxy, secure dns, dns over https, doh, vpn", "", 0},
    {"settings:containers", "Container Settings", "containers, temporary containers, separate cookies", "", 0},
    {"settings:data", "History and Data Settings", "clear data, cache, site data, forget, storage", "", 0},
    {"settings:sites", "Site Permissions", "camera, microphone, location, notifications, pop-ups, permissions", "", 0},
    {"settings:links", "Link Handlers", "mailto, protocols, email links", "", 0},
    {"settings:developer", "Developer Settings", "mcp, automation, debugging server, webdriver, extension developer mode", "", 0},
    {"settings:experimental", "Experimental Settings", "experiments, minimap, page overview", "", 0},
    // Single settings (core/SettingsIndex) that are looked for as commands.
    {"setting:command-wheel-zoom", "Zoom with Command and the Mouse Wheel", "mouse wheel zoom, wheel zoom, scroll wheel zoom, ctrl scroll", "", 0},
    {"setting:wheel-zoom", "Zoom with Ctrl and the Mouse Wheel", "mouse wheel zoom, wheel zoom, scroll wheel zoom", "", 0},
    {"setting:pop-ups-tabs", "Open Pop-up Windows as Tabs", "pop-ups as tabs, popups as tabs, window.open", "", 0},
};

// Registered "*.new" sites (Google's .new domains).
const std::vector<QuickCreate> kQuickCreates {
    {"New Google Doc", "https://doc.new", "new doc, new document, new google doc"},
    {"New Google Sheet", "https://sheet.new", "new sheet, new spreadsheet, new google sheet"},
    {"New Google Slides", "https://slide.new", "new slides, new presentation, new deck"},
    {"New Google Form", "https://form.new", "new form, new survey"},
    {"New Google Meet", "https://meet.new", "new meeting, new meet, new video call"},
    {"New Calendar Event", "https://cal.new", "new event, new calendar event, new appointment"},
    {"New Google Site", "https://site.new", "new site, new website"},
    {"New Keep Note", "https://keep.new", "new note, new keep note"},
    {"New GitHub Repository", "https://repo.new", "new repo, new repository"},
    {"New GitHub Gist", "https://gist.new", "new gist, new snippet"},
    {"New Word Document", "https://word.new", "new word document, new word doc"},
    {"New Excel Workbook", "https://excel.new", "new excel, new workbook"},
    {"New PowerPoint Presentation", "https://powerpoint.new", "new powerpoint"},
    {"New Figma Design", "https://figma.new", "new figma, new design"},
    {"New Canva Design", "https://canva.new", "new canva"},
    {"New Notion Page", "https://notion.new", "new notion page, new notion"},
    {"New Linear Issue", "https://linear.new", "new linear issue, new issue"},
    {"New CodePen", "https://pen.new", "new pen, new codepen"},
    {"New Spotify Playlist", "https://playlist.new", "new playlist"},
};

constexpr double kHalfLife = 30 * 86400.0;
constexpr size_t kPrefixBytes = 24; // Profile::FromJSON's limit
constexpr size_t kPrefixesPerCommand = 16;
constexpr double kForgetBelow = 0.05;
// Below this a fuzzy match is noise (Zen's threshold for inline actions).
constexpr double kMinimumScore = 92;
// A match at a word's start (Score), a synonym's counting 0.9 of it.
constexpr double kWordStartScore = 4e4;
// Single settings among the commands: what their match counts, and how many.
constexpr double kSettingShare = 0.5;
constexpr size_t kSettingRows = 3;
// A pick within the last half-life: the command becomes Enter's.
constexpr double kPreferredWeight = 0.5;

std::string Lower(std::string_view text)
{
    std::string lower;
    bool space = false;
    for (char c : text) {
        if (c == ' ' || c == '\t') { space = !lower.empty(); continue; }
        if (space) { lower += ' '; space = false; }
        lower += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return lower;
}

bool WordStart(std::string_view text, size_t at)
{
    if (at == 0) return true;
    const char before = text[at - 1];
    return before == ' ' || before == '-' || before == '/' || before == '(';
}

std::string PickKey(std::string_view typed)
{
    auto key = Lower(typed);
    if (key.size() > kPrefixBytes) {
        size_t end = kPrefixBytes;
        while (end && (static_cast<unsigned char>(key[end]) & 0xc0) == 0x80) --end;
        key.resize(end);
    }
    return key;
}

double Weight(const Profile::CommandPick& pick, int64_t now)
{
    // A saved timestamp can be on either side of the current clock.
    if (now <= pick.last) return pick.count;
    const double age = static_cast<double>(now) - static_cast<double>(pick.last);
    return pick.count * std::exp2(-age / kHalfLife);
}

double RankingWeight(const Picks& picks, std::string_view query, std::string_view id, int64_t now)
{
    if (picks.empty() || query.empty()) return 0;
    const auto command = picks.find(std::string(id));
    if (command == picks.end()) return 0;
    // Typing and backspacing both keep a related choice in view. Use only
    // the strongest prefix so collecting many variants gives no advantage.
    double exact = 0, related = 0;
    for (const auto& [input, pick] : command->second) {
        if (query == input)
            exact = Weight(pick, now);
        else if (!input.empty() && (query.starts_with(input) || input.starts_with(query)))
            related = std::max(related, Weight(pick, now));
    }
    // One related pick can break a near tie between a name and a synonym.
    // Keep the boost below a recent exact pick, even for a frequent choice.
    return std::max(exact, related < kForgetBelow ? 0.0 : std::min(0.25, related * 0.2));
}

template<class Visit>
void EachSynonym(std::string_view synonyms, Visit visit)
{
    while (!synonyms.empty()) {
        const auto comma = synonyms.find(',');
        auto synonym = synonyms.substr(0, comma);
        while (!synonym.empty() && synonym.front() == ' ') synonym.remove_prefix(1);
        if (!synonym.empty()) visit(synonym);
        if (comma == std::string_view::npos) break;
        synonyms.remove_prefix(comma + 1);
    }
}

double Best(std::string_view typed, std::string_view label, std::string_view synonyms)
{
    // A synonym counts a little less than the name itself.
    double best = Score(typed, label);
    EachSynonym(synonyms, [&](std::string_view synonym) { best = std::max(best, Score(typed, synonym) * 0.9); });
    return best;
}
}

const std::vector<Command>& All()
{
#if defined(__HAIKU__)
    static const std::vector<std::string> labels = [] {
        std::vector<std::string> made;
        for (const auto& command : kCommands) made.push_back(SentenceCase(command.label));
        return made;
    }();
    static const std::vector<Command> commands = [] {
        auto made = kCommands;
        for (size_t i = 0; i < made.size(); ++i) made[i].label = labels[i];
        return made;
    }();
    return commands;
#else
    return kCommands;
#endif
}
const std::vector<QuickCreate>& QuickCreates() { return kQuickCreates; }

const std::vector<Command>& Settings()
{
    // The ids live as long as the program, as the registry's literals.
    static const std::vector<std::string> ids = [] {
        std::vector<std::string> made;
        for (const auto& setting : settings::All()) made.push_back("setting:" + std::string(setting.id));
        return made;
    }();
    static const std::vector<Command> rows = [] {
        std::vector<Command> made;
        for (size_t i = 0; i < ids.size(); ++i)
            if (std::none_of(kCommands.begin(), kCommands.end(), [&](const auto& command) { return command.id == ids[i]; }))
                made.push_back({ids[i], settings::All()[i].label, settings::All()[i].synonyms, "", 0});
        return made;
    }();
    return rows;
}

const Command* Find(std::string_view id)
{
    for (const auto* list : {&All(), id.starts_with("setting:") ? &Settings() : nullptr})
        if (list)
            for (const auto& command : *list)
                if (command.id == id) return &command;
    return nullptr;
}

bool AddedIn2027(std::string_view id)
{
    static constexpr std::string_view kIds[] = {"new-space", "move-to-space", "lock-space", "lock-spaces", "clear-space", "copy-space-links",
        "export-spaces", "pin-tab", "favorite-tab", "back-to-pin", "return-pins", "new-pin-folder", "close-other-tabs", "close-duplicate-tabs",
        "sort-tabs-site", "sort-tabs-title", "unload-tab", "show-archive", "pane-left", "pane-right", "pane-up", "pane-down", "mute-all-tabs",
        "pause-all-media", "sidebar-side", "space-1", "space-2", "space-3", "space-4", "space-5", "space-6", "space-7", "space-8", "space-9", "watch-page"};
    return std::find(std::begin(kIds), std::end(kIds), id) != std::end(kIds);
}

bool Available(const Command& command, const Where& where)
{
    if ((command.needs & kPage) && !where.page) return false;
    if ((command.needs & kOrdinary) && (where.privateWindow || where.tor)) return false;
    if ((command.needs & kTor) && !where.tor) return false;
    if ((command.needs & kNotTor) && where.tor) return false;
    return true;
}

double Score(std::string_view typedText, std::string_view nameText)
{
    const auto typed = Lower(typedText), name = Lower(nameText);
    if (typed.empty() || name.empty() || typed.size() > name.size()) return 0;
    if (typed == name) return 1e6;
    if (name.starts_with(typed)) return 1e5 - static_cast<double>(name.size());
    for (size_t at = name.find(typed); at != std::string::npos; at = name.find(typed, at + 1))
        if (WordStart(name, at)) return 5e4 - static_cast<double>(name.size());
    double score = 0;
    size_t from = 0, run = 0, last = std::string::npos;
    for (char c : typed) {
        if (c == ' ') continue;
        const auto at = name.find(c, from);
        if (at == std::string::npos) return 0;
        score += 10;
        if (WordStart(name, at)) score += 15;
        if (last != std::string::npos && at == last + 1) {
            ++run;
            score += 20.0 * run;
        } else {
            run = 0;
            if (last != std::string::npos) score -= std::min<double>(10, at - last - 1);
        }
        last = at;
        from = at + 1;
    }
    return std::max(0.0, score);
}

void RecordPick(Picks& picks, std::string_view typed, std::string_view id, int64_t now)
{
    auto prefix = PickKey(typed);
    if (prefix.empty() || id.empty() || id.size() > 64) return;
    auto& prefixes = picks[std::string(id)];
    auto& pick = prefixes[prefix];
    pick.count = Weight(pick, now) + 1;
    pick.last = now;
    // Keep the strongest few prefixes per command.
    std::erase_if(prefixes, [now](const auto& entry) { return Weight(entry.second, now) < kForgetBelow; });
    while (prefixes.size() > kPrefixesPerCommand) {
        auto weakest = std::min_element(prefixes.begin(), prefixes.end(), [&](const auto& a, const auto& b) {
            return Weight(a.second, now) < Weight(b.second, now);
        });
        prefixes.erase(weakest);
    }
}

double PickWeight(const Picks& picks, std::string_view typed, std::string_view id, int64_t now)
{
    const auto command = picks.find(std::string(id));
    if (command == picks.end()) return 0;
    const auto pick = command->second.find(PickKey(typed));
    return pick == command->second.end() ? 0 : Weight(pick->second, now);
}

std::vector<Suggestion> Suggest(std::string_view typedText, const Where& where, const Picks& picks, int64_t now, size_t limit,
    const std::function<bool(std::string_view)>& supported, const std::function<std::string(std::string_view)>& shortcut)
{
    std::vector<Suggestion> rows;
    std::string_view typed = typedText;
    while (!typed.empty() && typed.front() == ' ') typed.remove_prefix(1);
    while (!typed.empty() && typed.back() == ' ') typed.remove_suffix(1);
    if (typed.empty() || typed.size() > 256) return rows;
    auto result = Calculate(typed);
    if (!result) result = ConvertUnits(typed);
    if (result) {
        Suggestion row{*result, "= " + *result, Suggestion::Kind::Calculator};
        rows.push_back(std::move(row));
    }
    // Words, not addresses: "github.com/x" or "a:b" is not a command.
    if (typed.size() < 2 || typed.find_first_of("/:.?#@") != std::string_view::npos) return rows;
    std::vector<Suggestion> found;
    const auto lower = Lower(typed);
    // Quick create only for a name's or a word's start ("new doc", "new
    // spread"), not letters scattered through "new video call".
    if (lower.starts_with("new "))
        for (const auto& create : kQuickCreates) {
            const double score = Best(typed, create.label, create.aliases);
            if (score >= kWordStartScore)
                found.push_back({std::string(create.url), std::string(create.label), Suggestion::Kind::QuickCreate, score});
        }
    for (const auto& command : All()) {
        if (!Available(command, where) || (supported && !supported(command.id))) continue;
        if (const auto at = command.id.starts_with("space-") ? command.id.back() : 0; at && lower.find(at) == std::string::npos) continue;
        double score = Best(typed, command.label, command.synonyms);
        if (score < kMinimumScore) continue;
        score *= 1 + RankingWeight(picks, lower, command.id, now);
        Suggestion row{{}, std::string(command.label), Suggestion::Kind::Command, score};
        row.command = command.id;
        row.label = shortcut ? shortcut(command.id) : std::string();
        found.push_back(std::move(row));
    }
    // Every other setting this front end has, by the start of its name or of
    // a word in it; behind the commands that match as well, and a few only.
    if (supported && typed.size() >= 3) {
        std::vector<Suggestion> settings;
        for (const auto& setting : Settings()) {
            const double match = Best(typed, setting.label, setting.synonyms);
            if (match < kWordStartScore || !supported(setting.id)) continue;
            Suggestion row{{}, std::string(setting.label), Suggestion::Kind::Command,
                match * kSettingShare * (1 + RankingWeight(picks, lower, setting.id, now))};
            row.command = setting.id;
            settings.push_back(std::move(row));
        }
        std::stable_sort(settings.begin(), settings.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
        if (settings.size() > kSettingRows) settings.resize(kSettingRows);
        for (auto& row : settings) found.push_back(std::move(row));
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.score > b.score; });
    // A page of Preferences and a setting on it can have one name ("Site
    // permissions"): once, the better match (#1330).
    for (size_t i = 0; i < found.size(); ++i)
        found.erase(std::remove_if(found.begin() + i + 1, found.end(), [name = Lower(found[i].title)](const auto& row) { return Lower(row.title) == name; }), found.end());
    if (found.size() > limit) found.resize(limit);
    // Chosen for this text at least once lately (a weight of one: one pick
    // within the half-life): the front ends put it first, where Enter runs it.
    // A longer query can only match a truncated key. Never let that
    // approximation select a command on Enter.
    if (lower.size() <= kPrefixBytes) {
        for (auto& row : found)
            if (row.kind == Suggestion::Kind::Command && PickWeight(picks, typed, row.command, now) >= kPreferredWeight) {
                row.preferred = true;
                break;
            }
    }
    for (auto& row : found) rows.push_back(std::move(row));
    return rows;
}
}
