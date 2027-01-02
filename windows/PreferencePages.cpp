#include "WindowsSpelling.h"
#include "PageTools.h"
#include "OffTheRecord.h"
#include "ExtensionAccess.h"
#include "Extensions.h"
#include "ExtensionCommands.h"
#include "DialogLook.h"
#include "AutoFillLists.h"
#include "Passwords.h"
#include "Preferences.h"
#include "SystemProxy.h"
#include "Browser.h"
#include "Clearing.h"
#include "Downloads.h"
#include "FileDialogs.h"
#include "LinkRules.h"
#include "MainThread.h"
#include "Mcp.h"
#include "Menu.h"
#include "SinceLastVisit.h"
#include "SiteWarnings.h"
#include "FilterLists.h"
#include "Sync.h"
#include "Translation.h"
#include "Palette.h"
#include "PageKeys.h"
#include "core/Commands.h"
#include "core/ContentBlockerService.h"
#include "core/EnergySaver.h"
#include "core/DownloadPlace.h"
#include "core/ExtensionPrivacy.h"
#include "core/OwnRequest.h"
#include "core/RequestRoute.h"
#include "core/SettingsIndex.h"
#include "core/Shortcuts.h"
#include "core/SinceLastVisit.h"
#include "core/SiteSearch.h"
#include "core/UserAgent.h"
#include "core/Zoom.h"
#include "core/SpaceLock.h"
#include "core/ReaderLook.h"
#include "PageWatches.h"
#include <map>
#include <mutex>
#include <shellapi.h>
#include <iphlpapi.h>
#include <ws2tcpip.h>

#include <sstream>
#include <tuple>
#include <WebKit/WKArray.h>
#include <WebKit/WKHTTPCookieStoreRef.h>
#include <WebKit/WKPreferencesRef.h>
#include <WebKit/WKPreferencesRefPrivate.h>
#include <WebKit/WKURL.h>
#include <WebKit/WKWebsiteDataStoreRefCurl.h>
#include <WebKit/WKWebsiteDataStoreRef.h>

extern "C" __declspec(dllimport) void WKSummitSetNetworkRoute(WKWebsiteDataStoreRef, WKURLRef proxy, WKStringRef bypass,
    bool system, WKStringRef provider, WKStringRef addresses, bool automatic, WKStringRef script);

// engine/windows/tor.patch.
extern "C" __declspec(dllimport) void WKSummitWebsiteDataStoreSetCrossSiteCookieSites(WKWebsiteDataStoreRef, WKArrayRef hosts);

// The rows of the Preferences window (Preferences.h). Ids and names are
// those of core/SettingsIndex, whose lines say which rows Windows has.
namespace summit::win {
namespace {
// The day of a time in seconds, as this computer writes dates; with the hour.
std::wstring dayText(int64_t seconds, bool hour = false)
{
    const auto ticks = uint64_t(seconds + 11644473600) * 10000000;
    const FILETIME time { DWORD(ticks), DWORD(ticks >> 32) };
    SYSTEMTIME utc, here;
    wchar_t day[80] {};
    if (FileTimeToSystemTime(&time, &utc) && SystemTimeToTzSpecificLocalTime(nullptr, &utc, &here))
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &here, nullptr, day, int(std::size(day)), nullptr);
    wchar_t clock[40] {};
    if (hour && *day) GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &here, nullptr, clock, int(std::size(clock)));
    return *clock ? std::wstring(day) + L", " + clock : day;
}
using Kind = PreferenceRow::Kind;
using Row = PreferenceRow;

Row heading(const wchar_t* title)
{
    Row row;
    row.kind = Kind::Heading;
    row.title = title;
    return row;
}

// Most switches are one field of the profile and what follows from it.
Row toggle(Application& app, const char* id, const wchar_t* title, bool& value, const wchar_t* detail = L"", void (Application::*applied)() = nullptr)
{
    Row row;
    row.kind = Kind::Toggle;
    row.id = id;
    row.title = title;
    row.detail = detail;
    row.on = value;
    row.toggle = [&app, &value, applied](bool on) {
        value = on;
        if (applied) (app.*applied)();
        app.schedule();
    };
    return row;
}

Row choice(const char* id, const wchar_t* title, std::vector<std::wstring> choices, int chosen, std::function<void(int)> choose, const wchar_t* detail = L"")
{
    Row row;
    row.kind = Kind::Choice;
    row.id = id;
    row.title = title;
    row.detail = detail;
    row.choices = std::move(choices);
    row.chosen = chosen;
    row.choose = std::move(choose);
    return row;
}

// A choice among names a string setting may have.
Row names(Application& app, const char* id, const wchar_t* title, std::string& value, std::vector<std::pair<const char*, const wchar_t*>> choices,
    const wchar_t* detail = L"", void (Application::*applied)() = nullptr)
{
    std::vector<std::wstring> labels;
    int chosen = -1;
    for (const auto& [name, label] : choices) {
        if (value == name) chosen = int(labels.size());
        labels.push_back(label);
    }
    return choice(id, title, std::move(labels), chosen, [&app, &value, choices, applied](int index) {
        value = choices[size_t(index)].first;
        if (applied) (app.*applied)();
        app.schedule();
    }, detail);
}

Row action(const char* id, const wchar_t* title, const std::wstring& detail, std::vector<Row::Button> buttons)
{
    Row row;
    row.kind = Kind::Action;
    row.id = id;
    row.title = title;
    row.detail = detail;
    row.buttons = std::move(buttons);
    return row;
}

Row text(const char* id, const wchar_t* title, const std::string& value, const wchar_t* hint, std::function<std::wstring(const std::wstring&)> commit, const wchar_t* detail = L"")
{
    Row row;
    row.kind = Kind::Text;
    row.id = id;
    row.title = title;
    row.detail = detail;
    row.text = wide(value);
    row.hint = hint;
    row.commit = std::move(commit);
    return row;
}

Row list(const char* id, const wchar_t* title, const wchar_t* detail, std::vector<std::wstring> items, std::vector<Row::Button> buttons)
{
    Row row;
    row.kind = Kind::List;
    row.id = id;
    row.title = title;
    row.detail = detail;
    row.items = std::move(items);
    row.buttons = std::move(buttons);
    return row;
}

HWND owner() { return preferencesWindow(); }

// An ordinary window, for what opens in one.
Window* ordinary(Application& app)
{
    for (auto window = app.windows.rbegin(); window != app.windows.rend(); ++window)
        if (!(*window)->privateMode && !(*window)->compact && !(*window)->closing) return window->get();
    return app.open(false);
}

void layoutWindows(Application& app)
{
    for (auto& window : app.windows) {
        window->revealSelected = true;
        window->layout();
        window->invalidate();
    }
}

// Adds or changes an engine; asks again while something is wrong.
} // namespace

void editEngine(Application& app, CustomEngine engine, HWND over)
{
    const bool added = engine.id.empty();
    const auto saved = askForm(over ? over : owner(), added ? L"Add search engine" : L"Edit search engine", {
        { L"Name", wide(engine.name), L"Wikipedia" },
        { L"Keyword (typed before the text to search for)", wide(engine.keyword), L"w" },
        { L"Address, with %s where the text goes", wide(engine.address), L"https://en.wikipedia.org/w/index.php?search=%s" },
        { L"Address for suggestions, with %s (optional)", wide(engine.suggestions), L"https://en.wikipedia.org/w/api.php?action=opensearch&search=%s" } }, added ? L"Add" : L"Save", {}, nullptr,
        [&](const std::vector<std::wstring>& values) -> FormProblem {
            engine.name = utf8(values[0]);
            engine.keyword = utf8(values[1]);
            engine.address = utf8(values[2]);
            engine.suggestions = utf8(values[3]);
            const auto reason = app.profile.SaveCustomEngine(engine);
            if (reason.empty()) return {};
            return { DisplayText(engine.name, kMaxEngineName).empty() ? size_t(0) : reason.find("keyword") != reason.npos ? 1 : reason.find("suggestions") != reason.npos ? 3 : 2, wide(reason) };
        });
    if (!saved) return;
    app.schedule();
    refreshPreferences();
}

namespace {
// Where links open (#715, core/LinkRouting.h).
void linkRows(Application& app, std::vector<Row>& rows)
{
    static constexpr routing::Target places[] = { routing::Target::Default, routing::Target::Window, routing::Target::PrivateWindow, routing::Target::SmallWindow };
    static int select = -1; // for the list after a change
    auto& rules = app.profile.linkRouting;
    rows.push_back(heading(L"Links"));
    rows.push_back(choice("links-outside", L"Open links from other applications in", { L"A tab", L"A new window", L"A private window", L"A small window" },
        int(std::max<ptrdiff_t>(0, std::ranges::find(places, rules.fallback.target) - places)) % int(std::size(places)), [&app](int index) {
            app.profile.linkRouting.fallback.target = places[index];
            app.schedule();
        }, L"Unless a rule below says otherwise."));
    std::vector<std::wstring> items;
    for (const auto& rule : rules.rules) items.push_back(linkRuleText(rule));
    auto move = [&app](int step) {
        return [&app, step](int item) {
            auto& list = app.profile.linkRouting.rules;
            const int to = item + step;
            if (item < 0 || to < 0 || to >= int(list.size())) return;
            std::swap(list[size_t(item)], list[size_t(to)]);
            select = to;
            app.schedule();
        };
    };
    auto edit = [&app](int item) {
        const bool added = item < 0;
        auto& list = app.profile.linkRouting.rules;
        if (added && list.size() >= routing::kMaxRules) {
            showMessage(owner(), L"There can be 100 rules.", L"Settings", MB_ICONINFORMATION);
            return;
        }
        auto rule = added ? routing::Rule {} : list[size_t(item)];
        if (!editLinkRule(owner(), rule, added)) return;
        if (added) list.push_back(std::move(rule));
        else if (size_t(item) < list.size()) list[size_t(item)] = std::move(rule);
        if (added) select = int(list.size()) - 1;
        app.schedule();
    };
    rows.push_back(list("link-rules", L"Link rules", L"The first rule that fits a link decides where it opens.", items, {
        { L"Add…", [edit](int) { edit(-1); } },
        { L"Edit…", edit, true },
        { L"Remove", [&app](int item) {
            auto& list = app.profile.linkRouting.rules;
            if (size_t(item) < list.size()) list.erase(list.begin() + item);
            app.schedule();
        }, true },
        { L"Move up", move(-1), true },
        { L"Move down", move(1), true },
        { L"Test…", [&app](int) { testLinkRules(owner(), app.profile.linkRouting); } } }));
    rows.back().empty = L"No rules";
    rows.back().select = std::exchange(select, -1);
    std::vector<std::wstring> sites;
    for (const auto& rewrite : rules.rewrites) sites.push_back(wide(rewrite.from) + L"\t" + wide(rewrite.to) + (rewrite.enabled ? L"" : L" (off)"));
    rows.push_back(list("link-rewrites", L"Sites to replace", L"Another site opens instead, with the rest of the address.", sites, {
        { L"Add…", [&app](int) {
            routing::HostRewrite rewrite;
            if (!askForm(owner(), L"Add site to replace", { { L"Instead of", {}, L"www.example.com" }, { L"Open", {}, L"old.example.com" } }, L"Add", {}, nullptr,
                    [&](const std::vector<std::wstring>& values) -> FormProblem {
                        rewrite = routing::Cleaned(routing::HostRewrite { true, utf8(values[0]), utf8(values[1]) });
                        if (const auto problem = routing::Problem(rewrite); !problem.empty())
                            return { routing::Problem(routing::HostRewrite { true, rewrite.from, "a.example" }).empty() ? size_t(1) : 0, wide(problem) };
                        return { 0, app.profile.linkRouting.rewrites.size() >= routing::kMaxRewrites ? L"There can be 100 sites." : L"" };
                    })) return;
            app.profile.linkRouting.rewrites.push_back(std::move(rewrite));
            app.schedule();
        } },
        { L"Remove", [&app](int item) {
            auto& list = app.profile.linkRouting.rewrites;
            if (size_t(item) < list.size()) list.erase(list.begin() + item);
            app.schedule();
        }, true } }));
    rows.back().empty = L"None";
    rows.back().words = L"rewrite, redirect, replace site, old reddit, alternative front end";
}

Row downloadFolder(Application& app)
{
    const auto usual = downloadsFolder();
    const auto& chosen = app.profile.downloadFolder;
    std::string problem;
    downloadsPlace(&problem);
    auto detail = chosen.empty() ? usual.wstring() : wide(chosen);
    if (!problem.empty()) detail += L" (it cannot be used now; files go to " + usual.wstring() + L")";
    std::vector<Row::Button> buttons { { L"Choose…", [&app](int) {
        std::vector<wchar_t> path(32768);
        const auto now = downloadsPlace();
        OPENFILENAMEW panel { sizeof(panel) };
        panel.hwndOwner = owner();
        panel.lpstrFile = path.data();
        panel.nMaxFile = DWORD(path.size());
        panel.lpstrInitialDir = now.c_str();
        panel.lpstrTitle = L"Folder for downloads";
        const auto folder = chooseFiles(panel, Choose::Folder, false);
        if (folder.empty() || !Application::shared) return;
        std::error_code ignored;
        const auto usual = downloadsFolder();
        if (fs::equivalent(folder.front(), usual, ignored)) app.profile.downloadFolder.clear();
        else if (const auto problem = downloads::FolderProblem(folder.front()); !problem.empty())
            showMessage(owner(), (L"Files cannot be saved there: the folder " + wide(problem) + L".").c_str(), L"Summit", MB_OK | MB_ICONWARNING);
        else app.profile.downloadFolder = utf8(folder.front().wstring());
        app.schedule();
        refreshPreferences();
    } } };
    if (!chosen.empty()) buttons.push_back({ L"Use Downloads", [&app](int) {
        app.profile.downloadFolder.clear();
        app.schedule();
        refreshPreferences();
    } });
    return action("download-folder", L"Folder for downloads", detail, std::move(buttons));
}

PreferencePage general(Application& app)
{
    auto& profile = app.profile;
    PreferencePage page { "general", L"General", L"\uE713" };
    auto& rows = page.rows;
    rows.push_back(heading(L"Start"));
    rows.push_back(choice("restore-session", L"When Summit starts",
        { L"Reopen windows and tabs from last time", L"Reopen them, but load no tab until it is selected", L"Open one new window" },
        !profile.restoreSession ? 2 : profile.startUnloaded ? 1 : 0, [&app](int index) {
            app.profile.restoreSession = index != 2;
            app.profile.startUnloaded = index == 1;
            app.schedule();
        }));
    rows.push_back(text("start-pages", L"Pages to open at every start", app.startPagesText(), L"example.com news.example.com", [&app](const std::wstring& typed) -> std::wstring {
        if (!app.setStartPages(utf8(typed))) return L"Enter addresses with spaces between them, 20 at most.";
        return {};
    }, L"Addresses, with spaces between them. They open after the tabs of last time."));
    {
        auto login = toggle(app, "open-at-login", L"Open Summit at login", profile.checkForUpdates, L"Summit is then in Windows’ list of startup apps.");
        login.on = opensAtLogin();
        login.toggle = [](bool on) {
            if (!setOpenAtLogin(on)) showMessage(owner(), L"Windows did not let Summit change its startup apps.", L"Summit", MB_ICONWARNING);
        };
        rows.push_back(std::move(login));
    }
    rows.push_back(text("home-url", L"Home page", profile.homeURL, L"Summit’s start page", [&app](const std::wstring& typed) -> std::wstring {
        const auto value = Trim(utf8(typed));
        if (value.empty()) app.profile.homeURL.clear();
        else {
            const auto address = ResolveAddress(value);
            if (!address.error.empty() || address.search) return L"Enter an address, such as https://example.com.";
            app.profile.homeURL = address.url;
        }
        app.schedule();
        return {};
    }, L"The Home button opens it. Leave it empty for the start page."));
    rows.push_back(action("make-default-browser", L"Default browser", L"Open links from other apps in Summit.",
        { { L"Choose default browser", [](int) { ShellExecuteW(owner(), L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOW); } } }));
    linkRows(app, rows);
    bool tabs = app.profile.PopUpsAsTabs(true);
    auto popUps = toggle(app, "pop-ups-tabs", L"Open pop-up windows as tabs", tabs, L"Otherwise a window that a page opens with a size of its own is a small window. In Tor windows they are always tabs.");
    popUps.toggle = [&app](bool on) {
        app.profile.popUps = on ? "tabs" : "windows";
        app.schedule();
    };
    rows.push_back(std::move(popUps));
    rows.push_back(toggle(app, "small-windows-above", L"Keep small windows above other windows", app.profile.smallWindowsAbove, L"For new ones. The pin in a small window’s bar does it for that window."));
    rows.push_back(heading(L"Downloads"));
    rows.push_back(downloadFolder(app));
    rows.push_back(toggle(app, "ask-download-place", L"Ask where to save each file", profile.askDownloadPlace));
    rows.push_back(heading(L"Ask before"));
    rows.push_back(toggle(app, "ask-close-window", L"Closing a window with several tabs", profile.closeWarnings.window, L"Not for the last window when its tabs come back at the next start."));
    rows.push_back(toggle(app, "ask-close-group", L"Closing a tab group", profile.closeWarnings.group));
    rows.push_back(toggle(app, "ask-quit-downloads", L"Quitting while files download", profile.closeWarnings.downloads));
    rows.push_back(heading(L"Updates"));
    rows.push_back(toggle(app, "check-for-updates", L"Automatically install updates", profile.checkForUpdates, L"Checked once a day while a window is open. Every update is signed."));
    rows.push_back(action("check-now", L"This version", L"Summit " SUMMIT_WVERSION, { { L"Check for updates", [](int) { update(owner(), false); } } }));
    rows.back().words = L"about summit, version, upgrade";
    rows.push_back(action("run-setup", L"First-run setup", L"Summit’s own connections, the search engine, protection, passwords and the default browser, one after the other.",
        { { L"Run setup again", [&app](int) {
            // It belongs to an ordinary window, as at the first start.
            const auto window = std::ranges::find_if(app.windows, [](const auto& one) { return !one->privateMode && !one->compact && !one->closing; });
            if (window != app.windows.end()) (*window)->command(RunSetup);
            else showMessage(owner(), L"Open an ordinary window first.", L"Settings", MB_ICONINFORMATION);
        } } }));
    rows.back().words = L"welcome, first start, onboarding";
    rows.push_back(heading(L"After a crash"));
    rows.push_back(toggle(app, "ask-after-crash", L"Ask to send a report after a crash", profile.askAfterCrash, L"The next start shows the report and asks. Nothing is sent without you."));
    return page;
}

PreferencePage searchPage(Application& app)
{
    auto& profile = app.profile;
    PreferencePage page { "search", L"Search", L"\uE721" };
    auto& rows = page.rows;
    const auto engines = SearchEngines();
    std::vector<std::wstring> labels, privateLabels { L"The same" };
    std::vector<std::string> ids, privateIDs { "" };
    int chosen = -1, privately = 0;
    for (const auto& engine : engines) {
        if (engine.id == profile.searchEngine) chosen = int(ids.size());
        ids.push_back(engine.id);
        labels.push_back(wide(engine.name));
        if (engine.id.starts_with("extension:")) continue;
        if (engine.id == profile.privateSearchEngine) privately = int(privateIDs.size());
        privateIDs.push_back(engine.id);
        privateLabels.push_back(wide(engine.name));
    }
    rows.push_back(heading(L"Address field"));
    rows.push_back(choice("search-engine", L"Search engine", labels, chosen, [&app, ids](int index) {
        if (app.profile.ChooseSearchEngine(ids[size_t(index)])) app.schedule();
    }));
    rows.push_back(choice("private-search-engine", L"Private windows", privateLabels, privately, [&app, privateIDs](int index) {
        app.profile.privateSearchEngine = privateIDs[size_t(index)];
        app.profile.ApplySearchSettings();
        app.schedule();
    }, L"Tor windows always use DuckDuckGo’s onion service."));
    rows.push_back(toggle(app, "open-tab-first", L"Enter goes to an open tab first", profile.openTabFirst, L"When the typed address is open in this window, Enter shows that tab instead of loading it again."));
    rows.back().words = L"switch to tab, open tab first";
    rows.push_back(toggle(app, "search-suggestions", L"Show suggestions from the search engine", profile.searchSuggestions, wide(SearchSuggestionsNote(SuggestionSearchEngine(false, false))).c_str()));
    rows.back().words = L"search suggestions, autocomplete, typed text";
    rows.push_back(heading(L"!Bangs"));
    rows.push_back(toggle(app, "bangs", L"Go straight to sites with !bangs", profile.bangs, L"“!w summit” searches Wikipedia. The list is part of Summit: nothing is sent to look one up.", &Application::applySearch));
    rows.push_back(toggle(app, "bangs-ai", L"Include AI answer services, such as !chatgpt", profile.bangsAI, L"", &Application::applySearch));
    rows.back().enabled = profile.bangs;
    std::vector<CustomEngine> own;
    std::vector<std::wstring> items;
    for (const auto& [id, engine] : profile.customEngines) own.push_back(engine);
    std::sort(own.begin(), own.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    for (const auto& engine : own) items.push_back(wide(engine.name) + L"\t" + wide(engine.keyword));
    rows.push_back(heading(L"Your own engines"));
    rows.push_back(list("own-search-engines", L"Search engines and site searches", L"Type the keyword and a space, or press Tab after it, to search with one.", items, {
        { L"Add…", [&app](int) { editEngine(app, {}); } },
        { L"Edit…", [&app, own](int item) { editEngine(app, own[size_t(item)]); }, true },
        { L"Make default", [&app, own](int item) { if (app.profile.ChooseSearchEngine(own[size_t(item)].id)) app.schedule(); }, true },
        { L"Remove", [&app, own](int item) { if (app.profile.RemoveCustomEngine(own[size_t(item)].id)) app.schedule(); }, true } }));
    rows.back().empty = L"None yet";
    rows.back().words = L"custom search engine, own engine, add search engine, keyword search, opensearch";
    return page;
}

PreferencePage tabs(Application& app)
{
    auto& profile = app.profile;
    auto& tabs = profile.tabPreferences;
    PreferencePage page { "tabs", L"Tabs", L"\uE7C4" };
    auto& rows = page.rows;
    rows.push_back(heading(L"Layout"));
    rows.push_back(toggle(app, "vertical-tabs", L"Show vertical tabs", profile.verticalTabs));
    rows.back().toggle = [&app](bool on) { ordinary(app)->setVertical(on); };
    rows.push_back(choice("sidebar-side", L"Side of the vertical tabs", { L"Left", L"Right" }, profile.sidebarSide == "right", [&app](int index) { ordinary(app)->setSideOnRight(index); }));
    rows.back().enabled = profile.verticalTabs;
    rows.push_back(toggle(app, "tab-icons-only", L"Show only icons in the vertical tabs", profile.verticalTabsCollapsed));
    rows.back().enabled = profile.verticalTabs;
    rows.back().words = L"collapse sidebar, narrow sidebar";
    rows.back().toggle = [&app](bool on) {
        app.profile.verticalTabsCollapsed = on;
        layoutWindows(app);
        app.schedule();
    };
    rows.push_back(toggle(app, "address-in-sidebar", L"Show the address field in the sidebar", profile.addressInSidebar));
    rows.back().enabled = profile.verticalTabs && !profile.verticalTabsCollapsed;
    rows.back().detail = L"With Back, Forward, Reload and the menu, above the vertical tabs. The page then has the window’s height.";
    rows.back().words = L"address bar, url field, location bar, hide toolbar";
    rows.back().toggle = [&app](bool on) {
        app.profile.addressInSidebar = on;
        layoutWindows(app);
        app.schedule();
    };
    std::wstring spaces;
    if (app.spaces().size() > 1)
        for (const auto& entry : app.spaces()) spaces += (spaces.empty() ? L" You have: " : L", ") + wide(DisplayText(entry.space.name, 60));
    rows.push_back(action("spaces", L"Spaces", L"Named sets of tabs, such as Work and Home. A window shows one at a time; their marks are at the foot of the vertical tabs." + (spaces.empty() ? spaces : spaces + L"."),
        { { L"New space…", [&app](int) {
            auto* window = ordinary(app);
            SetForegroundWindow(window->hwnd);
            window->command(NewSpace);
        } } }));
    rows.back().words = L"workspaces, sets of tabs, tab groups, profiles, new space";
    rows.push_back(toggle(app, "show-bookmarks-bar", L"Show the bookmarks bar under the toolbar", profile.showBookmarksBar, L"The folder Bookmarks Bar, once there is something in it."));
    rows.push_back(toggle(app, "website-colors", L"Use website colors for the toolbar and the selected tab", profile.useWebsiteColors, L"The page’s theme color, else its background. Not in private windows.", &Application::applyPageTools));
    rows.back().words = L"favorites bar, bookmark toolbar";
    rows.back().toggle = [&app](bool on) { app.showBookmarksBar(on); };
    rows.push_back(heading(L"Opening and closing"));
    rows.push_back(toggle(app, "tab-cards", L"Show a card with the page when pointing at a tab", tabs.hoverCards, L"Its address, memory use and, except in private windows, a picture of the page."));
    rows.push_back(toggle(app, "tab-switcher", L"Show cards of the tabs while Ctrl+Tab is held", tabs.switcherCards));
    rows.push_back(toggle(app, "recent-tabs", L"Cycle through recently used tabs with Ctrl+Tab", profile.recentTabOrder));
    rows.push_back(toggle(app, "tabs-shared", L"Show the same tabs in every window", tabs.shareAcrossWindows,
        L"Click a picture to take over the page. Private and Tor windows keep their own tabs.", &Application::sharingChanged));
    rows.push_back(choice("new-tab-place", L"Where new tabs open", { L"At the end", L"Next to the current tab", L"At the top, below the pinned tabs" }, int(tabs.NewTabPlace()), [&app](int index) {
        app.profile.tabPreferences.SetNewTabPlace(Profile::TabPreferences::Place(index));
        app.schedule();
    }, L"A link that opens in a tab of its own goes beside its page."));
    rows.push_back(toggle(app, "new-tabs-in-group", L"Open new tabs in the group of the current tab", tabs.newTabsInGroup));
    rows.push_back(toggle(app, "tabs-opener", L"Return to the opener when closing a tab", tabs.returnToOpener));
    std::vector<std::wstring> ages;
    int age = 0;
    for (size_t i = 0; i < std::size(kCloseUnusedChoices); ++i) {
        const int hours = kCloseUnusedChoices[i];
        if (hours == CloseUnusedHours(tabs.closeUnusedHours)) age = int(i);
        ages.push_back(!hours ? L"Never" : hours < 24 ? std::to_wstring(hours) + L" hours" : std::to_wstring(hours / 24) + (hours == 24 ? L" day" : L" days"));
    }
    rows.push_back(choice("close-unused-field", L"Close tabs not used for", ages, age, [&app](int index) {
        app.profile.tabPreferences.closeUnusedHours = kCloseUnusedChoices[index];
        for (auto& window : app.windows) window->scheduleCleanUp();
        app.schedule();
    }, L"Pinned tabs, tabs with sound and tabs with typed text stay. A message offers to bring the closed ones back."));
    std::vector<std::wstring> spans;
    for (int hours : kSmallWindowChoices) spans.push_back(hours ? std::to_wstring(hours) + L" hours" : L"Never");
    rows.push_back(choice("small-window-hours", L"Close small windows not used for", spans, int(std::ranges::find(kSmallWindowChoices, SmallWindowHours(profile.smallWindowHours)) - std::begin(kSmallWindowChoices)), [&app](int index) {
        app.profile.smallWindowHours = kSmallWindowChoices[index];
        app.watchSmallWindows();
        app.schedule();
    }, L"One that plays, captures or has typed text stays. The pages are then in Recently cleaned, in the menu History, but not those of private windows."));
    rows.push_back(names(app, "preview-click-field", L"Preview links with", tabs.linkPreviewClick,
        { { "shift", L"Shift+click" }, { "alt", L"Alt+click" }, { "off", L"Off" } }, L"The page opens over this one. Keep it as a tab, or close it with Esc."));
    rows.push_back(heading(L"Background tabs"));
    rows.push_back(toggle(app, "freeze-tabs", L"Freeze tabs left in the background for 5 minutes", profile.freezeHiddenTabs,
        L"Their pages stop working until you select them. Tabs that play sound, capture or may send notifications stay awake.", &Application::updateFreezing));
    rows.push_back(heading(L"Pinned tabs"));
    rows.push_back(names(app, "pinned-close-field", L"When closing a pinned tab", tabs.pinnedClose,
        { { "reset", L"Unload it and go back to its page" }, { "unload", L"Unload it" }, { "close", L"Close it" } }));
    rows.push_back(names(app, "switch-open-field", L"Go to the tab that already shows a link", tabs.switchToOpen,
        { { "off", L"Off" }, { "window", L"In this window" }, { "all", L"In all windows" } }, L"For links in pages and from other apps. A middle click still opens a copy."));
    rows.push_back(toggle(app, "tabs-unread", L"Show unread counts on pinned tabs", tabs.unreadBadges, L"The number a mail or chat page puts in its title.", &Application::redrawWindows));
    return page;
}

PreferencePage browsing(Application& app)
{
    auto& profile = app.profile;
    PreferencePage page { "browsing", L"Browsing", L"\uE774" };
    auto& rows = page.rows;
    rows.push_back(heading(L"Pages"));
    rows.push_back(toggle(app, "preload-pages", L"Preload pages and connect to sites ahead of time", profile.preloadPages, L"Never in private windows.", &Application::applyPreferences));
    rows.push_back(toggle(app, "scroll-toolbar", L"Hide the toolbar while scrolling down", profile.hideToolbarWhileScrolling, L"Scrolling up, or the pointer at the window’s top edge, brings it back.", &Application::applyPageTools));
    rows.push_back(toggle(app, "selection-search", L"Show a Search button at selected text", profile.selectionSearchButton, L"It searches with this window’s search engine, in a new tab.", &Application::applyPageTools));
    rows.push_back(toggle(app, "dark-pages", L"Dark pages", profile.darkPages.enabled, L"While Windows’ app mode is dark, sites without a dark version are shown dark. Pictures and video keep their colours.", &Application::applyPageTools));
    rows.push_back(toggle(app, "auto-picture", L"Move playing videos to Picture in Picture when leaving their tab", profile.autoPictureInPicture.enabled, L"Videos with sound and video calls. Showing the tab again puts them back.", &Application::applyPageTools));
    std::vector<std::string> ids;
    std::vector<std::wstring> installed;
    for (const auto& web : profile.webApps) {
        ids.push_back(web.id);
        installed.push_back(wide(DisplayText(web.name, 100)) + L"\t" + wide(DisplayText(AddressHost(web.startURL), 200)));
    }
    rows.push_back(list("web-apps", L"Web apps", L"Install as app, in the menu under Page, puts a site in the Start menu with a window of its own.", installed, {
        { L"Open", [&app, ids](int item) { app.webApps->open(ids[size_t(item)]); }, true },
        { L"Remove", [&app, ids](int item) { app.webApps->remove(ids[size_t(item)]); }, true } }));
    rows.back().empty = L"No site is installed as an app";
    rows.push_back(heading(L"Reader view"));
    const auto option = [&](const char* id, const wchar_t* title, const auto& all, std::string ReaderLook::* part, const wchar_t* detail = L"") {
        std::vector<std::wstring> labels;
        int at = 0;
        for (const auto& each : all) {
            if (profile.readerLook.*part == each.id) at = int(labels.size());
            labels.push_back(wide(each.label));
        }
        rows.push_back(choice(id, title, labels, at, [&app, &all, part](int index) { app.setReaderLook([&](ReaderLook& look) { look.*part = all[index].id; }); }, detail));
    };
    option("reader-look", L"Reader appearance", kReaderThemes, &ReaderLook::theme, L"For all articles in Reader view. Also in the menu of its button in the address field.");
    option("reader-font", L"Reader font", kReaderFonts, &ReaderLook::font);
    std::vector<std::wstring> readerSizes;
    for (int size : kReaderSizes) readerSizes.push_back(std::to_wstring(size) + L" %");
    rows.push_back(choice("reader-size", L"Reader text size", readerSizes, int(std::ranges::find(kReaderSizes, profile.readerLook.size) - std::begin(kReaderSizes)), [&app](int index) {
        app.setReaderLook([&](ReaderLook& look) { look.size = kReaderSizes[index]; });
    }));
    option("reader-width", L"Reader text width", kReaderWidths, &ReaderLook::width);
    if (app.pageWatches) {
        const auto watched = app.pageWatches->list();
        std::vector<std::wstring> items;
        for (const auto& watch : watched) {
            auto text = wide(DisplayText(watch.Address(), 200)) + L"\t" + wide(pagewatch::ResultText(watch));
            if (watch.checked && !watch.result.empty()) {
                const time_t at = watch.checked;
                tm local {};
                wchar_t when[80] {};
                if (!localtime_s(&local, &at) && std::wcsftime(when, std::size(when), L"%x %H:%M", &local)) text += L", " + std::wstring(when);
            }
            text += L". " + wide(pagewatch::HoursLabel(watch.hours)) + L", " + wide(pagewatch::ConditionLabel(watch.condition));
            items.push_back(std::move(text));
        }
        rows.push_back(list("page-watches", L"Pages you hear about when they change", L"Chosen in a page’s menu. Summit loads them out of sight at the chosen times.", items, {
            { L"Open", [&app, watched](int item) { app.pageWatches->open(watched[size_t(item)]); }, true },
            { L"Stop", [&app, watched](int item) { app.pageWatches->stop(watched[size_t(item)].key); }, true } }));
    }
    rows.push_back(heading(L"Spelling"));
    rows.push_back(toggle(app, "spell-checking", L"Check spelling while typing", profile.spellChecking,
        L"Windows checks words on this computer.", &Application::applyPreferences));
    auto languages = spellingLanguages();
    std::vector<std::wstring> spellingLabels { L"Windows default" };
    int selected = 0;
    for (const auto& language : languages) {
        if (language.id == profile.spellingLanguage) selected = int(spellingLabels.size());
        spellingLabels.push_back(language.name);
    }
    rows.push_back(choice("spelling-language", L"Spelling language", std::move(spellingLabels), selected, [&app, languages](int index) {
        app.profile.spellingLanguage = index ? languages[size_t(index - 1)].id : "";
        app.applyPreferences();
        app.schedule();
    }, languages.empty() ? L"Install a spelling language in Windows Settings." : L""));
    rows.push_back(heading(L"Energy and memory"));
    rows.push_back(names(app, "energy-saver", L"Energy Saver", profile.energySaver, { { "off", L"Off" }, { "battery", L"On battery" }, { "always", L"Always" } },
        L"Animations run at 30 frames a second, background work waits longer, and unused tabs are unloaded. On battery: also while Windows’ battery saver is on.", &Application::updateEnergySaver));
    std::vector<int> minutes = energy::UnloadChoices();
    // A value from elsewhere shows as itself.
    if (std::ranges::find(minutes, profile.unloadUnusedMinutes) == minutes.end()) minutes.push_back(profile.unloadUnusedMinutes);
    std::vector<std::wstring> waits;
    for (int wait : minutes) waits.push_back(wide(energy::UnloadLabel(wait)));
    rows.push_back(choice("unload-unused", L"While saving, unload tabs not used for", waits, int(std::ranges::find(minutes, profile.unloadUnusedMinutes) - minutes.begin()), [&app, minutes](int index) {
        app.profile.unloadUnusedMinutes = minutes[index];
        app.schedule();
    }, L"Not tabs with sound, a camera or microphone, a running download, typed text or a form’s answer. They load again when selected."));
    rows.push_back(names(app, "memory-saver", L"Memory Saver", profile.memorySaver,
        { { "off", L"Off" }, { "moderate", L"Moderate" }, { "balanced", L"Balanced" }, { "maximum", L"Maximum" } },
        L"Keeps as many tabs loaded as this computer’s memory allows, and unloads the heaviest unused ones first. They load again when selected.", &Application::startMemorySaver));
    std::string awake;
    for (const auto& site : profile.keepAwakeSites) awake += (awake.empty() ? "" : ", ") + site;
    rows.push_back(text("keep-awake", L"Keep these sites awake", awake, L"mail.example.com, example.org", [&app](const std::wstring& typed) -> std::wstring {
        std::vector<std::string> sites;
        std::string words = utf8(typed);
        std::ranges::replace_if(words, [](char c) { return c == ',' || c == ';'; }, ' ');
        std::istringstream list(words);
        for (std::string word; list >> word;) {
            auto site = energy::NormalizeSite(word);
            if (site.empty()) return L"“" + wide(DisplayText(word, 60)) + L"” is not a site.";
            if (std::ranges::find(sites, site) == sites.end()) sites.push_back(std::move(site));
        }
        app.profile.keepAwakeSites = std::move(sites);
        app.schedule();
        return {};
    }, L"Energy Saver and Memory Saver never unload them. A site covers its subdomains."));
    rows.push_back(toggle(app, "busy-tabs", L"Warn about background tabs that use a lot of power", profile.busyTabWarnings, L"When a tab you don’t see keeps the processor busy for two minutes. Never about private windows and the sites above.", &Application::applyBusyTabs));
    rows.push_back(heading(L"Text and accessibility"));
    constexpr int sizes[] = { 0, 9, 10, 11, 12, 14, 16, 18, 20, 24 };
    std::vector<std::wstring> labels;
    int chosen = 0;
    for (size_t i = 0; i < std::size(sizes); ++i) {
        labels.push_back(sizes[i] ? std::to_wstring(sizes[i]) + L" pixels" : L"As the page asks");
        if (sizes[i] == profile.minimumFontSize) chosen = int(i);
    }
    rows.push_back(choice("minimum-font-size", L"Smallest text size", labels, chosen, [&app](int index) {
        app.profile.minimumFontSize = sizes[index];
        app.applyPreferences();
        app.schedule();
    }));
    rows.push_back(toggle(app, "zoom-text-only", L"Zoom text only", profile.zoomTextOnly, L"Pictures and the layout keep their size.", &Application::applyZoom));
    rows.push_back(toggle(app, "caret-browsing", L"Move through pages with a text cursor", profile.caretBrowsing, L"", &Application::applyPreferences));
    rows.push_back(toggle(app, "reduce-motion", L"Ask sites to reduce motion and animation", profile.reduceMotion, L"", &Application::applyPreferences));
    rows.push_back(toggle(app, "increase-contrast", L"Ask sites for more contrast", profile.increaseContrast, L"", &Application::applyPreferences));
    return page;
}

// A site's name for a list, or "" when cancelled.
std::string askSite(const wchar_t* title)
{
    std::string site;
    askForm(owner(), title, { { L"Site", L"", L"example.com" } }, L"Add", {}, nullptr, [&](const std::vector<std::wstring>& values) -> FormProblem {
        site = CrossSiteCookieSite(utf8(values.front()));
        return { 0, site.empty() ? L"Enter a site’s name, such as example.com." : L"" };
    });
    return site;
}

// An extension's value counts, not the choice in this row (#1228): says which
// extension's, and what is so now.
void setByExtension(PreferenceRow& row, std::initializer_list<const char*> settings, const std::wstring& now)
{
    for (const auto* setting : settings) {
        const auto extension = ExtensionPrivacyController(setting, false);
        if (extension.empty()) continue;
        row.detail = now + L" now: set by the extension " + extensionLine(extension) + L". " + row.detail;
        return;
    }
}

PreferencePage privacy(Application& app)
{
    auto& profile = app.profile;
    PreferencePage page { "privacy", L"Privacy", L"\uE72E" };
    auto& rows = page.rows;
    rows.push_back(heading(L"Protection"));
    rows.push_back(names(app, "content-blocking", L"Block ads and trackers", profile.contentBlocking,
        { { "off", L"Off" }, { "standard", L"Standard" }, { "aggressive", L"Aggressive" } }, L"Private windows are always protected.", &Application::applyBlocker));
    const auto blocking = ContentBlockingInForce(profile, false);
    setByExtension(rows.back(), { "websites.trackingProtectionMode" }, blocking == "off" ? L"Off" : blocking == "aggressive" ? L"Aggressive" : L"Standard");
    std::vector<std::string> sites(profile.contentBlockingOff.begin(), profile.contentBlockingOff.end());
    std::vector<std::wstring> items;
    for (const auto& site : sites) items.push_back(wide(site));
    rows.push_back(list("content-blocking-sites", L"Do not block on these sites", L"A site includes its subdomains.", items, {
        { L"Add…", [&app](int) {
            if (const auto site = askSite(L"Do not block on a site"); !site.empty()) app.setBlockerOff(site, true);
        } },
        { L"Remove", [&app, sites](int item) { app.setBlockerOff(sites[size_t(item)], false); }, true } }));
    rows.back().words = L"allow ads, blocking exceptions, whitelist, ad blocker off";
    rows.push_back(action("content-blocking-lists", L"Filter lists", L"What is blocked comes from these lists. " + blockerStatus(),
        { { L"Choose…", [](int) { showFilterLists(preferencesWindow()); } } }));
    rows.push_back(action("my-filters", L"My filters", L"Your own rules for what to block and hide.",
        { { L"Edit…", [](int) { showMyFilters(preferencesWindow()); } } }));
    rows.push_back(toggle(app, "prevent-tracking", L"Prevent cross-site tracking", profile.preventCrossSiteTracking,
        L"Other sites inside a page get no cookies unless you allow it when they ask. Always on in private windows.", &Application::applyTracking));
    setByExtension(rows.back(), { "websites.thirdPartyCookiesAllowed" }, PreventCrossSiteTrackingInForce(profile, false) ? L"On" : L"Off");
    std::vector<std::string> cookieSites(profile.crossSiteCookieSites.begin(), profile.crossSiteCookieSites.end());
    items.clear();
    for (const auto& site : cookieSites) items.push_back(wide(site));
    rows.push_back(list("cross-site-cookie-site", L"Sites allowed cross-site cookies", L"For sites that do not work otherwise: what their pages embed keeps its cookies.", items, {
        { L"Add…", [&app](int) {
            const auto site = askSite(L"Allow cross-site cookies on a site");
            if (!site.empty() && app.profile.crossSiteCookieSites.insert(site).second) {
                app.applyTracking();
                app.schedule();
            }
        } },
        { L"Remove", [&app, cookieSites](int item) {
            if (!app.profile.crossSiteCookieSites.erase(cookieSites[size_t(item)])) return;
            app.applyTracking();
            app.schedule();
        }, true } }));
    rows.back().words = L"third-party cookies, cookie exceptions";
    std::vector<std::string> silent(profile.neverSuggest.begin(), profile.neverSuggest.end());
    items.clear();
    for (const auto& site : silent) items.push_back(wide(site));
    rows.push_back(list("never-suggest", L"Sites never suggested", L"The address field does not offer or complete them. Their history stays.", items, {
        { L"Add…", [&app](int) {
            if (const auto site = askSite(L"Never suggest a site"); !site.empty() && app.profile.NeverSuggest(site)) app.schedule();
        } },
        { L"Remove", [&app, silent](int item) {
            if (app.profile.neverSuggest.erase(silent[size_t(item)])) app.schedule();
        }, true } }));
    rows.back().words = L"address field, suggestions, hide site, autocomplete";
    rows.push_back(toggle(app, "fingerprinting-protection", L"Protect against fingerprinting", profile.fingerprintingProtection,
        L"Pages read canvas, WebGL and audio with a little noise, and see fewer details of this computer. Always on in private windows.", &Application::applyFingerprinting));
    rows.push_back(toggle(app, "fingerprinting-blend-in", L"Blend in: tell protected sites this is Safari on a Mac", profile.fingerprintingBlendIn,
        L"Pages use US English, including sites on the exceptions list. Reload open pages after changing this.", &Application::applyFingerprinting));
    rows.back().enabled = profile.fingerprintingProtection;
    std::vector<std::string> readable(profile.fingerprintingOff.begin(), profile.fingerprintingOff.end());
    items.clear();
    for (const auto& site : readable) items.push_back(wide(site));
    rows.push_back(list("fingerprinting-sites", L"Sites without fingerprinting protection", L"For sites that do not work with it. A site includes its subdomains; reload its pages.", items, {
        { L"Add…", [&app](int) {
            if (const auto site = askSite(L"No fingerprinting protection on a site"); !site.empty()) app.setFingerprintingOff(site, true);
        } },
        { L"Remove", [&app, readable](int item) { app.setFingerprintingOff(readable[size_t(item)], false); }, true } }));
    rows.back().words = L"canvas, webgl, fingerprinting exceptions, resist fingerprinting";
    rows.push_back(choice("hardened-field", L"Hardened mode", { L"Only sites I choose", L"Unfamiliar sites", L"Every site" },
        profile.hardenedEverywhere ? 2 : profile.hardenUnfamiliar ? 1 : 0, [&app](int mode) {
            app.profile.hardenedEverywhere = mode == 2;
            app.profile.hardenUnfamiliar = mode == 1;
            app.applyHardened();
            app.schedule();
        }, L"Limits scripts, graphics and fonts. Bookmark a site or visit it on two days to make it familiar. Private windows treat all sites as unfamiliar."));
    rows.back().words = L"lockdown, security, jit, webassembly, webgl";
    rows.push_back(toggle(app, "https-only", L"Always use HTTPS", profile.httpsOnly,
        L"Warn before loading a page over http. Always on in Tor windows.", nullptr));
    rows.push_back(toggle(app, "global-privacy-control", L"Tell websites not to sell or share my data", profile.network.gpc,
        L"Global Privacy Control, for the pages loaded from now on. Always on in private windows.", nullptr));
    if (app.siteWarnings) {
        const auto state = app.siteWarnings->Current();
        Row row;
        row.kind = Kind::Toggle;
        row.id = "safe-browsing";
        row.title = L"Warn about fraudulent and malicious websites";
        row.detail = L"Before the page opens. Addresses are compared with lists on this computer and never leave it.";
        row.on = state.enabled;
        row.toggle = [&app](bool on) { app.siteWarnings->SetEnabled(on); };
        rows.push_back(std::move(row));
        rows.push_back(action("safe-browsing-update", L"Lists of fraudulent and malicious websites",
            wide(safebrowsing::Updater::Describe(state, utf8(dayText(state.lastUpdate, true)))).c_str(),
            { { L"Update now", [&app](int) { app.siteWarnings->UpdateNow(); } } }));
    }
    rows.push_back(heading(L"Connections"));
    rows.push_back(names(app, "webrtc-ip-policy-field", L"WebRTC may use", profile.webrtcIPPolicy, {
        { "default", L"Every network" }, { "default_public_and_private_interfaces", L"The default network" },
        { "default_public_interface_only", L"The public address only" }, { "disable_non_proxied_udp", L"Relays only" } }, L"What calls in pages can learn about this computer’s addresses.", &Application::applyPreferences));
    static constexpr const wchar_t* allowed[] = { L"Every network", L"The default network", L"The public address only", L"Relays only" };
    setByExtension(rows.back(), { "network.webRTCIPHandlingPolicy" }, allowed[std::clamp(WebRTCIPPolicyInForce(profile, false), 0, 3)]);
    rows.push_back(action("own-connections-enabled", L"Summit’s own connections", L"Updates, filter lists and more: what Summit fetches by itself, with a switch for each.",
        { { L"Show", [&app](int) { ordinary(app)->command(OwnConnections); } } }));
    return page;
}

// Of Windows' proxy settings.
PreferencePage network(Application& app)
{
    auto& proxy = app.profile.network.proxy;
    PreferencePage page { "network", L"Network", L"\uE839" };
    auto& rows = page.rows;
    rows.push_back(names(app, "proxy-manual", L"Proxy", proxy.mode, { { "system", L"Windows’ proxy" }, { "none", L"No proxy" }, { "manual", L"This server" } },
        app.proxyApplied.mode == "pac" ? L"Windows chooses a proxy for each address. If its script fails, loading stops. Tor windows always use Tor."
            : L"For pages, sync, updates, filter lists and language files. Tor windows always use Tor.", &Application::applyProxy));
    if (proxy.mode == "system" && !proxy.withoutScript.empty() && app.proxyApplied.mode == "system" && (proxy.withoutScript == "wpad:" || proxy.withoutScript == InternetSetting(L"AutoConfigURL")))
        rows.push_back(action("proxy-script", L"Windows’ proxy script is not followed", wide(proxy.withoutScript) + L"\nPages load without a proxy.",
            { { L"Stop loading without it", [&app](int) {
                  app.profile.network.proxy.withoutScript.clear();
                  app.applyProxy();
                  app.schedule();
              } } }));
    const auto server = [](const network::ProxySettings& proxy) {
        return !proxy.socks.empty() ? "socks5://" + proxy.socks : !proxy.https.empty() ? proxy.https : proxy.http;
    };
    auto setServer = [&app](bool separate) {
        return [&app, separate](const std::wstring& typed) -> std::wstring {
            auto value = Trim(utf8(typed));
            bool socks = false;
            for (std::string_view scheme : { "socks5h://", "socks5://", "http://" })
                if (value.starts_with(scheme)) {
                    socks = scheme.starts_with("socks");
                    value.erase(0, scheme.size());
                    break;
                }
            while (value.ends_with("/")) value.pop_back();
            if (!value.empty() && !network::ValidHostPort(value)) return L"Enter the server’s name and port, such as proxy.example:8080 or socks5://proxy.example:1080.";
            auto& proxy = separate ? app.profile.privateProxy : app.profile.network.proxy;
            if (separate) {
                proxy = {};
                proxy.mode = value.empty() ? "system" : "manual";
                proxy.bypass.clear();
            }
            proxy.http = proxy.https = socks ? "" : value;
            proxy.socks = socks ? value : "";
            app.applyProxy();
            app.schedule();
            return {};
        };
    };
    rows.push_back(text("proxy-server", L"Proxy server", server(proxy), L"proxy.example:8080", setServer(false),
        L"An HTTP proxy, or socks5:// for a SOCKS proxy (it looks names up too)."));
    rows.back().enabled = proxy.mode == "manual";
    rows.push_back(text("proxy-bypass", L"No proxy for", proxy.bypass, L"localhost, .example.com", [&app](const std::wstring& typed) -> std::wstring {
        app.profile.network.proxy.bypass = Trim(utf8(typed));
        app.applyProxy();
        app.schedule();
        return {};
    }));
    rows.back().enabled = proxy.mode == "manual";
    rows.push_back(text("proxy-private", L"Another proxy for private windows", server(app.profile.privateProxy), L"proxy.example:8080", setServer(true),
        L"Leave blank to use the ordinary proxy. Otherwise use only this HTTP or socks5:// server in private windows, even if it fails. Tor always uses Tor."));
    auto& dns = app.profile.network.dns;
    std::vector<std::wstring> modes { L"Off", L"Automatic" };
    int selected = dns.mode == "automatic" ? 1 : 0;
    for (const auto& provider : network::SecureDNSProviders()) {
        if (dns.mode == "provider" && dns.provider == provider.id) selected = int(modes.size());
        modes.push_back(wide(provider.name));
    }
    if (dns.mode == "custom") selected = int(modes.size());
    modes.push_back(L"Custom address");
    rows.push_back(choice("secure-dns", L"Secure DNS", std::move(modes), selected, [&app](int index) {
        auto& chosen = app.profile.network.dns;
        const auto& providers = network::SecureDNSProviders();
        chosen.mode = !index ? "off" : index == 1 ? "automatic" : size_t(index - 2) < providers.size() ? "provider" : "custom";
        if (chosen.mode == "provider") chosen.provider = providers[size_t(index - 2)].id;
        app.applyProxy();
        app.schedule();
        refreshPreferences();
    }, (L"Automatic uses your name server over HTTPS when possible. Until you enter a valid NextDNS ID or custom address, Windows resolves names. Configured providers never fall back. Current resolver: "
        + wide(app.dnsApplied.description)).c_str()));
    rows.push_back(text("secure-dns-nextdns", L"NextDNS configuration ID", dns.nextDNSId, L"abcdef", [&app](const std::wstring& typed) -> std::wstring {
        const auto value = Trim(utf8(typed));
        if (value.empty() || value.find_first_not_of("0123456789abcdefABCDEF") != value.npos) return L"Enter the hexadecimal ID from NextDNS.";
        app.profile.network.dns.nextDNSId = value;
        app.applyProxy();
        app.schedule();
        return {};
    }));
    rows.back().enabled = dns.mode == "provider" && dns.provider == "nextdns";
    rows.push_back(text("secure-dns-custom", L"DNS over HTTPS address", dns.customURL, L"https://resolver.example/dns-query", [&app](const std::wstring& typed) -> std::wstring {
        const auto value = Trim(utf8(typed));
        if (!network::ValidDoHURL(value)) return L"Enter a DNS over HTTPS address starting with https://.";
        app.profile.network.dns.customURL = value;
        app.applyProxy();
        app.schedule();
        return {};
    }));
    rows.back().enabled = dns.mode == "custom";
    std::vector<std::wstring> bridges;
    std::vector<std::string> ids;
    int chosen = -1;
    for (const auto& item : tor::BridgeChoices()) {
        if (std::string_view(item.id) == "custom") continue;
        if (app.torBridges() == item.id) chosen = int(ids.size());
        ids.push_back(item.id);
        bridges.push_back(wide(item.label));
    }
    rows.push_back(heading(L"Tor windows"));
    rows.push_back(choice("tor-bridges", L"Bridges", bridges, chosen, [&app, ids](int index) { app.setTorBridges(ids[size_t(index)]); }, L"For networks that block Tor."));
    return page;
}

PreferencePage sites(Application& app)
{
    auto& profile = app.profile;
    PreferencePage page { "sites", L"Sites", L"\uE12B" };
    auto& rows = page.rows;
    rows.push_back(heading(L"Every site"));
    rows.push_back(names(app, "autoplay", L"Media that play by themselves", profile.autoplay,
        { { "allow", L"Allow" }, { "block-audio", L"Only without sound" }, { "block", L"Block" } }, L"For pages opened from now on. A site’s own answer, in its tab’s menu, goes first.", &Application::applyPreferences));
    rows.push_back(toggle(app, "block-notification-requests", L"Block requests to send notifications", profile.blockNotificationRequests, L"Sites that you allowed already may go on."));
    struct Answer { std::string permission, origin; bool allowed; };
    std::vector<Answer> answers;
    std::vector<std::wstring> items;
    // Storage access is for a site inside another: "top embedded".
    auto siteName = [](const Answer& one) {
        const auto space = one.origin.find(' ');
        if (one.permission != "storage-access" || space == std::string::npos) return one.origin;
        return one.origin.substr(space + 1) + " on " + one.origin.substr(0, space);
    };
    for (const auto& [permission, origins] : profile.sitePermissions)
        for (const auto& [origin, allowed] : origins) answers.push_back({ permission, origin, allowed });
    // Sites that may open links in other programs (#815), here with the rest.
    for (const auto& [scheme, origins] : profile.externalApplications)
        for (const auto& origin : origins) answers.push_back({ "opens:" + scheme, origin, true });
    std::stable_sort(answers.begin(), answers.end(), [](const auto& a, const auto& b) { return a.origin < b.origin; });
    for (const auto& one : answers) items.push_back(wide(DisplayText(siteName(one), 200)) + L"\t" + sitePermissionLabel(one.permission) + (one.allowed ? L": allowed" : L": blocked"));
    rows.push_back(list("site-permissions", L"Site permissions", L"What you answered when a site asked, or chose in its tab’s menu. Sites that are not here ask again.", items, {
        { L"Allow or block", [&app, answers](int item) {
            const auto& one = answers[size_t(item)];
            // Without the answer it asks: there is no lasting no.
            if (one.permission.starts_with("opens:") ? app.profile.AllowExternalApplication(one.permission.substr(6), one.origin, false)
                    : app.profile.SetSitePermission(one.permission, one.origin, !one.allowed)) app.schedule();
        }, true },
        { L"Remove", [&app, answers](int item) {
            const auto& one = answers[size_t(item)];
            if (one.permission.starts_with("opens:") ? app.profile.AllowExternalApplication(one.permission.substr(6), one.origin, false)
                    : app.profile.SetSitePermission(one.permission, one.origin, std::nullopt)) app.schedule();
        }, true } }));
    std::vector<std::string> zoomed;
    items.clear();
    for (const auto& [site, zoom] : profile.siteZoom) {
        zoomed.push_back(site);
        items.push_back(wide(site) + L"\t" + wide(ZoomLabel(zoom)));
    }
    std::vector<std::string> quiet(profile.mutedSites.begin(), profile.mutedSites.end());
    std::vector<std::wstring> quietItems;
    for (const auto& site : quiet) quietItems.push_back(wide(DisplayText(site, 200)));
    rows.push_back(list("muted-sites", L"Muted sites", L"Mute site in a tab’s menu turns a site’s sound off in every tab.", quietItems, { { L"Unmute", [&app, quiet](int item) {
        app.setSiteMuted("https://" + quiet[size_t(item)], false);
    }, true } }));
    rows.back().empty = L"No site is muted";
    rows.push_back(list("site-zoom", L"Zoom", L"Sites shown larger or smaller.", items, { { L"Reset", [&app, zoomed](int item) {
        app.profile.siteZoom.erase(zoomed[size_t(item)]);
        app.applyZoom();
        app.schedule();
    }, true } }));
    rows.back().words = L"zoom levels, page size, sites zoom";
    std::vector<std::string> badges(profile.tabPreferences.unreadBadgesOff.begin(), profile.tabPreferences.unreadBadgesOff.end());
    if (!badges.empty()) {
        items.clear();
        for (const auto& site : badges) items.push_back(wide(site));
        rows.push_back(list("unread-sites-off", L"No unread counts", L"Pinned tabs of these sites show no number.", items, { { L"Remove", [&app, badges](int item) {
            app.profile.tabPreferences.unreadBadgesOff.erase(badges[size_t(item)]);
            app.redrawWindows();
            app.schedule();
        }, true } }));
    }
    return page;
}

PreferencePage languagesPage(Application& app)
{
    auto& translation = app.profile.translation;
    PreferencePage page { "languages", L"Languages", L"\uE8C1" };
    auto& rows = page.rows;
    const auto codes = Translation::languages();
    std::vector<std::wstring> labels { L"The language of Windows" };
    int chosen = 0;
    for (const auto& code : codes) {
        labels.push_back(wide(TranslationLanguageName(code)));
        if (code == translation.target) chosen = int(labels.size()) - 1;
    }
    rows.push_back(choice("translation-target", L"Translate pages to", labels, chosen, [&app, codes](int index) {
        app.profile.translation.target = index > 0 ? codes[size_t(index) - 1] : std::string();
        app.schedule();
    }, L"Pages are translated on this computer. The language files come from Mozilla once, when they are first needed."));
    rows.push_back(toggle(app, "translation-offer", L"Offer to translate pages", translation.offer, L"When a page is in another language. The button in the address field is there either way."));
    // The rules set in the button's menu, to take back.
    auto rules = [&](const char* id, const wchar_t* title, const wchar_t* detail, std::set<std::string> TranslationPreferences::*set, bool sites) {
        std::vector<std::string> names((translation.*set).begin(), (translation.*set).end());
        if (names.empty()) return;
        std::vector<std::wstring> items;
        for (const auto& name : names) items.push_back(wide(sites ? DisplayText(name, 200) : TranslationLanguageName(name)));
        rows.push_back(list(id, title, detail, items, { { L"Remove", [&app, names, set](int item) {
            (app.profile.translation.*set).erase(names[size_t(item)]);
            app.schedule();
        }, true } }));
        rows.back().words = L"translation rules, always translate, never translate";
    };
    rules("add-rule", L"Always translated", L"Pages in these languages are translated without asking.", &TranslationPreferences::always, false);
    rules("translation-never", L"Never offered", L"Pages in these languages stay as they are.", &TranslationPreferences::never, false);
    rules("translation-never-sites", L"Sites never offered", L"Pages of these sites stay as they are.", &TranslationPreferences::neverSites, true);
    return page;
}

PreferencePage passwords(Application& app)
{
    PreferencePage page { "autofill", L"Autofill and sync", L"\uE8D7" };
    auto& rows = page.rows;
    const auto status = app.sync ? app.sync->service().GetStatus() : sync::Status {};
    const bool closed = app.sync && app.sync->store().Unopenable();
    rows.push_back(toggle(app, "save-passwords", L"Offer to save passwords", app.profile.savePasswords, status.connected && status.locked
        ? L"Not while Summit Sync is locked: unlock it to save and fill passwords." : L"After you sign in to a site. Never in private or Tor windows."));
    setByExtension(rows.back(), { "services.passwordSavingEnabled" }, SavePasswordsInForce(app.profile, false) ? L"On" : L"Off");
    rows.push_back(toggle(app, "suggest-passwords", L"Suggest strong passwords", app.profile.suggestPasswords, L"Under a field for a new password. The one you take is saved when the form is sent."));
    if (closed) rows.push_back(action("saved-passwords", L"Saved sign-ins", L"Windows cannot open them any more. They were saved for another Windows account, or its password was reset.",
        { { L"Start a new list…", [&app](int) { startNewSignIns(owner(), app); } } }));
    else rows.push_back(action("saved-passwords", L"Saved sign-ins", L"The passwords and passkeys on this computer. They are as safe as your Windows account: Windows protects them for it, and asks who you are before a password is shown or copied.",
        { { L"Open", [&app](int) { showSignIns(owner(), app); } } }));
    rows.back().enabled = !!app.sync;
    rows.push_back(action("check-passwords", L"Check passwords", L"Finds weak and reused ones and, if you want, those known from data breaches.",
        { { L"Check…", [&app](int) { checkPasswords(owner(), app); } } }));
    rows.back().enabled = app.sync && !closed;
    rows.push_back(action("import-passwords", L"Import passwords", L"From a CSV file that another browser or a password manager wrote.",
        { { L"Choose a file…", [&app](int) { importPasswords(owner(), app); } } }));
    rows.back().enabled = app.sync && !closed;
    rows.push_back(action("export-passwords", L"Export passwords", L"To a CSV file in clear text, for another browser.",
        { { L"Export…", [&app](int) { exportPasswords(owner(), app); } } }));
    rows.back().enabled = app.sync && !closed;
    const std::vector<std::string> never(app.profile.passwordNever.begin(), app.profile.passwordNever.end());
    std::vector<std::wstring> sites;
    for (const auto& origin : never) sites.push_back(wide(DisplayText(origin, 200)));
    rows.push_back(list("password-never", L"Sites never asked about", L"You chose “Never for this site” there.", sites, { { L"Ask again", [&app, never](int item) {
        app.profile.passwordNever.erase(never[size_t(item)]);
        app.schedule();
    }, true } }));
    rows.back().empty = L"None";
    rows.push_back(toggle(app, "autofill-enabled", L"Fill in addresses and cards", app.profile.autoFill, status.connected && status.locked
        ? L"Not while Summit Sync is locked." : L"Offers the saved ones in forms, and to save new ones. Never in private or Tor windows."));
    setByExtension(rows.back(), { "services.autofillEnabled", "services.autofillAddressEnabled", "services.autofillCreditCardEnabled" }, AutoFillInForce(app.profile, false) ? L"On" : L"Off");
    rows.push_back(action("add-address", L"Saved addresses", L"Kept in the profile, as bookmarks and settings are. Windows does not encrypt them.",
        { { L"Open", [&app](int) { showAddresses(owner(), app); } } }));
    rows.push_back(action("add-card", L"Saved cards", app.sync && app.sync->cards().Unopenable() ? L"Windows cannot open them any more. They were saved for another Windows account, or its password was reset."
            : L"Protected by Windows for your account, only on this computer, and filled in on secure pages only. The security code is never saved.",
        { { L"Open", [&app](int) { showCards(owner(), app); } } }));
    rows.back().enabled = !!app.sync;
    rows.push_back(toggle(app, "form-history-enabled", L"Remember what you type into forms", app.profile.formHistory, L"Names, searches and other text, offered under the same field again. Never in private or Tor windows."));
    const auto typed = app.formValues();
    rows.push_back(action("clear-form-history", L"Clear form history", typed ? (typed == 1 ? L"1 value is remembered." : std::to_wstring(typed) + L" values are remembered.") : std::wstring(L"Nothing is remembered."),
        { { L"Clear", [&app](int) {
            app.forgetForms();
            refreshPreferences();
        } } }));
    rows.back().enabled = typed > 0;
    rows.push_back(action("sync-settings", L"Summit Sync", L"Bookmarks, settings, open tabs and sign-ins on your devices, encrypted in cloud storage you choose.",
        { { L"Open", [&app](int) { app.sync->settings(owner()); } } }));
    rows.back().enabled = !!app.sync;
    rows.back().words = L"cloud, devices, vault";
    return page;
}

PreferencePage lastVisit(Application& app)
{
    auto& preferences = app.profile.sinceLastVisit;
    PreferencePage page { "since-last-visit", L"Since Last Visit", L"\uE823" };
    auto& rows = page.rows;
    rows.push_back(toggle(app, "since-last-visit", L"Offer Track Changes in the page menu", preferences.enabled, L"A tracked page shows what changed since you last read it."));
    std::vector<std::wstring> styles, keeps;
    int style = 0, keep = 0;
    for (size_t i = 0; i < std::size(sincelastvisit::kStyles); ++i) {
        if (preferences.style == sincelastvisit::kStyles[i].id) style = int(i);
        styles.push_back(wide(sincelastvisit::kStyles[i].label));
    }
    for (size_t i = 0; i < std::size(SinceLastVisitPreferences::kKeepChoices); ++i) {
        if (preferences.keepDays == SinceLastVisitPreferences::kKeepChoices[i]) keep = int(i);
        keeps.push_back(wide(sincelastvisit::KeepLabel(SinceLastVisitPreferences::kKeepChoices[i])));
    }
    rows.push_back(choice("since-last-visit-style", L"Show changes", styles, style, [&app](int index) { app.sinceLastVisit->command(SinceLastVisitStyle + unsigned(index), nullptr); }));
    rows.back().enabled = preferences.enabled;
    rows.push_back(choice("since-last-visit-keep", L"Stop tracking pages not visited for", keeps, keep, [&app](int index) { app.sinceLastVisit->command(SinceLastVisitKeep + unsigned(index), nullptr); }));
    auto tracked = app.sinceLastVisit->tracked();
    std::vector<std::wstring> items;
    for (const auto& key : tracked) items.push_back(wide(std::string(sincelastvisit::KeyPage(key))));
    rows.push_back(list("since-last-visit-stop-all", L"Tracked pages", L"", items, {
        { L"Stop tracking", [&app, tracked](int item) { app.sinceLastVisit->stop(tracked[size_t(item)]); }, true },
        { L"Stop tracking all pages", [&app](int) { app.sinceLastVisit->command(SinceLastVisitStopAll, nullptr); } } }));
    return page;
}

// The tips of the toolbar's buttons name the keys.
void keysChanged(Application& app)
{
    app.schedule();
    for (auto& window : app.windows) {
        window->layout();
        window->invalidate();
    }
}

} // namespace
int shortcutItem(std::string_view id)
{
    int at = 0;
    for (const auto* command : shortcuts::Editable()) {
        if (!commandNumber(command->id)) continue;
        if (command->id == id) return at;
        ++at;
    }
    return -1;
}
namespace {

PreferencePage shortcutsPage(Application& app)
{
    PreferencePage page { "shortcuts", L"Shortcuts", L"\uE765" };
    auto& rows = page.rows;
    std::vector<std::string> ids;
    std::vector<std::wstring> items;
    for (const auto* command : shortcuts::Editable()) {
        if (!commandNumber(command->id)) continue;
        ids.emplace_back(command->id);
        const auto keys = shortcutFor(command->id);
        items.push_back(wide(std::string(command->label)) + L"\t" + (keys.empty() ? L"None" : keys) + (shortcuts::Customized(app.profile.shortcuts, command->id) ? L" (changed)" : L""));
    }
    rows.push_back(list("shortcuts-search", L"Keyboard shortcuts", L"Choose a command and press Change, then the new keys. In the address field, Alt+Enter opens in a new tab, and Ctrl+Enter puts www. and .com around a word.", items, {
        { L"Change…", [&app, ids](int item) {
            const auto& id = ids[size_t(item)];
            const auto* command = commands::Find(id);
            for (;;) {
                const auto keys = askShortcut(owner(), wide(std::string(command->label)), [&app, id](const std::string& typed) {
                    // Not for a command Windows does not have.
                    const auto other = shortcuts::CommandWith(app.profile.shortcuts, typed, id);
                    return commandNumber(other) ? wide(shortcuts::ConflictText(app.profile.shortcuts, id, typed)) : std::wstring();
                });
                if (!keys) return;
                const auto result = shortcuts::Assign(app.profile.shortcuts, id, *keys);
                if (result.ok) break;
                showMessage(owner(), wide(result.error).c_str(), L"Settings", MB_ICONWARNING);
            }
            keysChanged(app);
        }, true },
        { L"Remove keys", [&app, ids](int item) { shortcuts::Assign(app.profile.shortcuts, ids[size_t(item)], ""); keysChanged(app); }, true },
        { L"Reset", [&app, ids](int item) { shortcuts::Reset(app.profile.shortcuts, ids[size_t(item)]); keysChanged(app); }, true },
        { L"Reset all", [&app](int) { shortcuts::ResetAll(app.profile.shortcuts); keysChanged(app); } },
        { L"Use Arc’s shortcuts…", [&app](int) { if (askArcShortcuts(app, owner())) keysChanged(app); } } }));
    if (auto* commands = app.extensions ? app.extensions->commands() : nullptr; commands && !commands->keys().empty()) {
        // As they are now: the list may change while a dialog is open.
        const auto keys = commands->keys();
        std::vector<std::wstring> texts;
        for (const auto& one : keys) {
            const auto note = ExtensionKeysNote(one, [](const auto& pressed) { return utf8(extensionKeysText(pressed)); });
            texts.push_back(wide(ExtensionDisplayText(one.extensionName) + ": " + ExtensionCommandLabel(one)) + L"\t" + (one.keys ? extensionKeysText(*one.keys) : L"None")
                + (note.empty() ? L"" : L" (" + wide(note) + L")"));
        }
        const auto change = [&app](const ExtensionCommandBinding& command, const std::optional<std::string>& wanted) {
            // The extension may be gone meanwhile.
            if (auto* commands = app.extensions ? app.extensions->commands() : nullptr)
                commands->setKeys(command, wanted, [](const std::wstring& error) {
                    if (!error.empty()) showMessage(owner(), error.c_str(), L"Settings", MB_ICONWARNING);
                    refreshPreferences();
                });
        };
        rows.push_back(list("shortcuts-extensions", L"Extension shortcuts", L"The keys of your extensions\u2019 commands, in ordinary windows. Summit\u2019s own keys come first.", texts, {
            { L"Change\u2026", [&app, keys, change](int item) {
                const auto& command = keys[size_t(item)];
                const auto problem = [&](const std::string& typed) {
                    const auto parsed = ParseExtensionShortcut(typed);
                    return parsed ? ExtensionKeysProblem(keys, command, *parsed, [&app](const auto& pressed) { return ExtensionCommands::usedBy(app, pressed); },
                        [](const auto& pressed) { return utf8(extensionKeysText(pressed)); }) : std::string("These keys cannot be a shortcut.");
                };
                for (;;) {
                    const auto typed = askShortcut(owner(), wide(ExtensionCommandLabel(command)), [&](const std::string& text) { return wide(problem(text)); },
                        [](const MSG& msg) -> std::pair<std::string, std::wstring> {
                            const auto pressed = extensionKeys(msg);
                            const auto text = pressed ? ExtensionShortcutText(*pressed) : std::string();
                            return { text, text.empty() ? std::wstring() : extensionKeysText(*pressed) };
                        });
                    if (!typed) return;
                    const auto why = problem(*typed);
                    if (why.empty()) return change(command, typed);
                    showMessage(owner(), wide(why).c_str(), L"Settings", MB_ICONWARNING);
                }
            }, true },
            { L"Remove keys", [keys, change](int item) { change(keys[size_t(item)], std::string()); }, true },
            { L"Reset", [keys, change](int item) { change(keys[size_t(item)], std::nullopt); }, true } }));
    }
    if (pageKeysAnswered()) {
        rows.push_back(heading(L"When a page uses the same keys"));
        // Search in Settings goes to the first.
        static constexpr const char* rowIds[] = { "", "shortcuts-policy-reload", "shortcuts-policy-zoom-in", "shortcuts-policy-zoom-out",
            "shortcuts-policy-actual-size", "shortcuts-policy-save-page", "shortcuts-policy-print" };
        static constexpr shortcuts::Policy policies[] = { shortcuts::Policy::Page, shortcuts::Policy::Ask, shortcuts::Policy::Browser };
        static_assert(std::size(rowIds) == pageKeyCount);
        const auto commands = pageKeyCommands();
        for (size_t i = 0; i < commands.size(); ++i) {
            const auto* command = commands::Find(commands[i]);
            const auto at = std::ranges::find(policies, shortcuts::PolicyFor(app.profile.shortcuts, commands[i])) - std::begin(policies);
            auto row = choice(rowIds[i], L"", { L"The page\u2019s", L"Press again for Summit\u2019s", L"Summit\u2019s command" }, int(at), [&app, id = commands[i]](int chosen) {
                shortcuts::SetPolicy(app.profile.shortcuts, id, policies[chosen]);
                app.schedule();
            }, i ? L"" : L"Online editors have their own Find, Save and Print. F3 and F5 are always Summit\u2019s.");
            if (!i) row.id = "shortcuts-policy";
            row.title = wide(std::string(command->label));
            rows.push_back(std::move(row));
        }
    }
    rows.push_back(heading(L"Mouse"));
    auto& settings = app.profile.mouse;
    rows.push_back(toggle(app, "history-swipe", L"Swipe with two fingers to go back or forward", settings.historySwipe, L"The page gets to scroll first."));
    rows.push_back(toggle(app, "mouse-gestures", L"Mouse gestures", settings.gestures, L"Drawn with the right button held: left goes back, right forward, up and down scroll."));
    rows.push_back(toggle(app, "wheel-zoom", L"Zoom with Ctrl and the wheel", settings.wheelZoom));
    // On unless turned off: the middle button does not paste on Windows (#718).
    Row scroll;
    scroll.kind = Kind::Toggle;
    scroll.id = "middle-scroll";
    scroll.title = L"Scroll by pressing the middle button on a page";
    scroll.detail = L"Then move the pointer away from the mark. A click, a key or the wheel ends it.";
    scroll.on = mouse::Autoscrolls(settings, false);
    scroll.toggle = [&app](bool on) {
        app.profile.mouse.autoscroll = on ? "default" : "off";
        app.applyPreferences();
        app.schedule();
    };
    rows.push_back(std::move(scroll));
    // Strokes, and the numbers of the two buttons Windows tells apart.
    std::vector<std::string> triggers = mouse::AllStrokes();
    triggers.insert(triggers.end(), { "4", "5" });
    std::vector<std::wstring> actions;
    for (const auto& trigger : triggers) {
        const bool button = trigger == "4" || trigger == "5";
        const auto id = button ? CommandForButton(settings, trigger[0] - '0') : CommandForStrokes(settings, trigger);
        const auto* command = commandNumber(id) ? commands::Find(id) : nullptr;
        actions.push_back((button ? trigger == "4" ? std::wstring(L"Button 4 (back)") : std::wstring(L"Button 5 (forward)")
            : wide(mouse::StrokeArrows(trigger) + "  " + mouse::StrokeWords(trigger))) + L"\t" + (command ? wide(std::string(command->label)) : L"Nothing"));
    }
    rows.push_back(list("mouse-buttons", L"What gestures and mouse buttons do", L"Gestures work over a page. A plain right click still opens its menu.", actions, {
        { L"Change…", [&app, triggers](int item) {
            const auto trigger = triggers[size_t(item)];
            auto set = [&app, trigger](const std::string& id) {
                if (trigger == "4" || trigger == "5") mouse::SetButton(app.profile.mouse, trigger[0] - '0', id);
                else mouse::SetStrokes(app.profile.mouse, trigger, id);
                app.schedule();
            };
            PopupMenu menu;
            menu.add(L"Nothing", [set] { set(""); });
            menu.separator();
            for (const auto* command : shortcuts::Editable())
                if (commandNumber(command->id)) menu.add(PopupMenu::plain(wide(std::string(command->label))), [set, id = std::string(command->id)] { set(id); });
            // Below its button, which has the focus.
            RECT button {};
            GetWindowRect(GetFocus() ? GetFocus() : owner(), &button);
            menu.show(owner(), { button.left, button.bottom });
        }, true },
        { L"Reset all", [&app](int) {
            app.profile.mouse.strokes.clear();
            app.profile.mouse.buttons.clear();
            app.schedule();
        } } }));
    return page;
}

PreferencePage data(Application& app)
{
    PreferencePage page { "data", L"History and data", L"\uE81C" };
    auto& rows = page.rows;
    rows.push_back(action("clear-history", L"Clear history", L"The pages you visited, recently closed tabs and what you typed into forms, of the last hour up to everything, and the downloads list. Bookmarks and files stay.", { { L"Clear history…", [&app](int) { ordinary(app)->command(ClearHistory); } } }));
    rows.push_back(action("clear-cache", L"Clear the cache", L"Files kept from sites to show them faster.", { { L"Clear cache…", [&app](int) { app.askToClearSiteData(owner(), false); } } }));
    rows.push_back(action("clear-site-data", L"Clear cookies and site data", L"Choose a time range. Clearing a site signs you out and removes its stored data, including offline pages.", { { L"Clear…", [&app](int) { app.askToClearSiteData(owner(), true); } } }));
    std::vector<TrustedCertificate> trusted;
    std::vector<std::wstring> trustedNames;
    for (const auto& one : app.profile.trustedCertificates) {
        if (TrustedCertificateExpired(one, std::time(nullptr))) continue;
        trusted.push_back(one);
        trustedNames.push_back(wide(DisplayText(one.host, 200)) + L"\t" + dayText(one.added + kTrustedCertificateLifetime));
    }
    rows.push_back(list("forget-certificates", L"Accepted certificates", L"Sites you went on to although Summit could not verify their certificate, and until when it is accepted.", trustedNames, {
        { L"Remove", [&app, trusted](int item) {
            const auto& one = trusted[size_t(item)];
            if (std::erase_if(app.profile.trustedCertificates, [&](const auto& saved) { return saved.host == one.host && saved.sha256 == one.sha256; })) app.schedule();
        }, true } }));
    rows.back().empty = L"No certificate is accepted";
    rows.back().words = L"certificate exceptions, self-signed, ssl, https";
    rows.push_back(heading(L"Private and Tor windows"));
    const auto minutes = [&](const char* id, const wchar_t* title, std::initializer_list<int> choices, int Profile::* value, const wchar_t* detail) {
        std::vector<int> times(choices);
        if (std::ranges::find(times, app.profile.*value) == times.end()) times.push_back(app.profile.*value);
        std::vector<std::wstring> names;
        for (int time : times)
            names.push_back(!time ? L"Never" : time < 60 ? L"After " + std::to_wstring(time) + (time == 1 ? L" minute" : L" minutes")
                : L"After " + std::to_wstring(time / 60) + (time == 60 ? L" hour" : L" hours"));
        rows.push_back(choice(id, title, names, int(std::ranges::find(times, app.profile.*value) - times.begin()), [&app, times, value](int index) {
            app.profile.*value = times[index];
            app.schedule();
        }, detail));
    };
    minutes("lock-private", L"Lock private and Tor windows", { 0, 1, 5, 15, 30, 60 }, &Profile::lockPrivateWindowsMinutes,
        L"Without input for this long, they are hidden until Windows Hello or your Windows password shows them again.");
    rows.push_back(toggle(app, "lock-private-saver", L"Also lock them with the screen", app.profile.lockPrivateWindowsOnScreenSaver, L"When Windows is locked or the screen saver starts."));
    minutes("close-private", L"Close private and Tor windows", { 0, 60, 120, 240, 480, 1440 }, &Profile::closePrivateWindowsMinutes,
        L"Without input for this long. Their pages, cookies and site data end with them.");
    rows.push_back(heading(L"Spaces"));
    std::vector<std::wstring> waits;
    int wait = 0;
    for (int each : spacelock::kMinutes) {
        if (each == app.profile.spaceLocks.minutes) wait = int(waits.size());
        waits.push_back(!each ? L"Only with the screen and at the start" : L"After " + std::to_wstring(each) + (each == 1 ? L" minute" : L" minutes"));
    }
    rows.push_back(choice("space-locks", L"Lock spaces", waits, wait, [&app](int index) {
        app.profile.spaceLocks.minutes = spacelock::kMinutes[index];
        app.schedule();
    }, L"Those that have a lock, without input for this long. The menu of a space gives it one."));
    rows.push_back(toggle(app, "space-locks-screen", L"Lock those spaces with the screen", app.profile.spaceLocks.withScreen, L"When Windows is locked or the screen saver starts."));
    rows.push_back(heading(L"When Summit quits, clear"));
    // After a crash or a kill at the next start (Clearing.cpp).
    const auto quits = [&](const char* id, const wchar_t* title, const char* what, const wchar_t* detail) {
        Row row;
        row.kind = Kind::Toggle;
        row.id = id;
        row.title = title;
        row.detail = detail;
        row.on = app.profile.clearOnQuit.contains(what);
        row.toggle = [&app, what](bool on) {
            if (on) app.profile.clearOnQuit.insert(what);
            else app.profile.clearOnQuit.erase(what);
            // At once: a crash would lose it.
            app.save();
        };
        rows.push_back(std::move(row));
    };
    quits("quit-history", L"History", "history", L"The pages you visited and recently closed tabs. The tabs that were open still come back when Summit restores them.");
    {
        // Their own choice, off at first (#1321).
        auto detail = std::wstring(L"What you typed into forms.");
        if (const auto synced = formsSyncedText(); !synced.empty()) detail += L" " + synced;
        Row row;
        row.kind = Kind::Toggle;
        row.id = "quit-forms";
        row.title = L"Form values";
        row.detail = detail;
        row.on = app.profile.clearFormsOnQuit;
        row.toggle = [&app](bool on) {
            app.profile.clearFormsOnQuit = on;
            app.save();
        };
        rows.push_back(std::move(row));
    }
    quits("quit-downloads", L"Downloads list", "downloads", L"The downloaded files stay.");
    quits("quit-cache", L"The cache", "cache", L"Files kept from sites to show them faster.");
    quits("quit-cookies", L"Cookies and site data", "cookies", L"Signs you out of every site. When Summit could not quit, all of this is cleared at its next start.");
    return page;
}

PreferencePage developer(Application& app)
{
    auto& profile = app.profile;
    PreferencePage page { "developer", L"Developer", L"\uE943" };
    auto& rows = page.rows;
    const auto applied = [&app] {
        app.schedule();
        if (app.mcp) app.mcp->apply();
    };
    const auto option = [&](const char* id, const wchar_t* title, bool& value, const wchar_t* detail) {
        auto row = toggle(app, id, title, value, detail);
        row.toggle = [&value, applied](bool on) {
            value = on;
            applied();
        };
        rows.push_back(std::move(row));
    };
    option("mcp-enabled", L"Let debugging tools connect to Summit", profile.mcpEnabled,
        L"An MCP server for tools such as Claude Code, and for summit-cli. Whoever has its access token can read every page and act in it.");
    rows.push_back(action("mcp-status", L"Status", app.mcp ? app.mcp->status() : L"Off.", { { L"Copy client configuration", [&app](int) {
        if (app.mcp) copyText(owner(), app.mcp->clientConfiguration());
    } } }));
    rows.back().enabled = app.mcp && !profile.mcpToken.empty();
    rows.push_back(text("mcp-port", L"Port", std::to_string(profile.mcpPort), L"7790", [&app, applied](const std::wstring& typed) -> std::wstring {
        const auto value = Trim(utf8(typed));
        const int port = value.empty() || value.size() > 5 || value.find_first_not_of("0123456789") != value.npos ? 0 : std::stoi(value);
        if (port < 1 || port > 65535) return L"Enter a number from 1 to 65535.";
        app.profile.mcpPort = port;
        applied();
        return {};
    }));
    option("mcp-local", L"Only from this computer", profile.mcpLocalOnly, L"Turned off, other computers can connect, without encryption: only on a network of your own.");
    option("mcp-private", L"Also in private and Tor windows", profile.mcpPrivateWindows, L"");
    option("mcp-ask", L"Ask before a new client acts", profile.mcpAskClients, L"Allow it once, for 30 minutes or always. Clients on other computers are asked about too.");
    // The first start turns it on (McpService::apply), so it is no choice before.
    if (profile.mcpToken.empty()) rows.back().on = true, rows.back().enabled = false;
    std::vector<std::wstring> allowed;
    for (const auto& client : profile.mcpApprovedClients) allowed.push_back(wide(DisplayText(client, 80)));
    rows.push_back(list("mcp-forget", L"Clients allowed always", L"", std::move(allowed), { { L"Forget all", [&app, applied](int) {
        app.profile.mcpApprovedClients.clear();
        applied();
    } } }));
    rows.back().empty = L"None.";
    rows.push_back(action("mcp-new-token", L"New access token", L"Clients that have the old one can no longer connect.", { { L"New token…", [&app](int) {
        if (app.mcp && askQuestion(owner(), L"New access token", L"Every client needs the new configuration afterwards.", L"New token")) app.mcp->newToken();
        refreshPreferences();
    } } }));
    return page;
}

PreferencePage compatibility(Application& app)
{
    PreferencePage page { "compatibility", L"Compatibility", L"\uE9F9" };
    std::vector<std::wstring> labels;
    int chosen = 0;
    for (const auto& preset : UserAgentPresets()) {
        if (app.profile.userAgent == preset.id) chosen = int(labels.size());
        labels.push_back(wide(preset.name));
    }
    page.rows.push_back(choice("user-agent", L"Compatibility (user agent)", labels, chosen, [&app](int index) { ordinary(app)->command(AgentProvider + unsigned(index)); },
        L"What Summit tells sites it is. Change it only when a site turns Summit away."));
    page.rows.push_back(action("manage-extensions", L"Manage extensions", L"Install, update and remove extensions, and their developer mode.", { { L"Manage extensions", [&app](int) { ordinary(app)->command(ManageExtensions); } } }));
    page.rows.back().enabled = !!app.extensions;
    return page;
}
}

std::vector<PreferencePage> preferencePages(Application& app)
{
    std::vector<PreferencePage> pages { general(app), searchPage(app), tabs(app), browsing(app), privacy(app), network(app), sites(app), languagesPage(app), passwords(app) };
    if (app.containers) pages.push_back(containersPage(app));
    if (app.sinceLastVisit) pages.push_back(lastVisit(app));
    pages.push_back(shortcutsPage(app));
    pages.push_back(data(app));
    pages.push_back(compatibility(app));
    pages.push_back(developer(app));
    PreferencePage experimental { "experimental", L"Experimental", L"\uE9D9" };
    experimental.rows.push_back(toggle(app, "page-minimap", L"Show a page minimap while scrolling", app.profile.pageMinimap,
        L"Highlights your position in a small overview of the page.", &Application::applyPageTools));
    pages.push_back(std::move(experimental));
    return pages;
}

std::string_view preferencePageFor(std::string_view section)
{
    if (section == "sync") return "autofill";
    if (section == "links") return "sites";
    if (section == "security") return "privacy";
    for (std::string_view page : { "general", "browsing", "autofill", "containers", "since-last-visit", "shortcuts", "compatibility", "developer", "experimental", "privacy", "network", "data", "sites", "languages" })
        if (page == section) return page;
    return {};
}

// ---- What the settings do ----

void Application::applySearch() { profile.ApplySearchSettings(); }

void Application::redrawWindows() { for (auto& window : windows) window->invalidate(); }

void Application::applyPageTools() { tools->changed(); }

void Application::applyPreferences()
{
    setSpelling(profile.spellChecking, profile.spellingLanguage);
    if (!privatePreferences) {
        privatePreferences = adopt(WKPreferencesCreateCopy(preferences.get()));
        // Windows may keep a copy of a shared file on disk (#816).
        WKPreferencesSetBoolValueForKeyForTesting(privatePreferences.get(), false, wkString(L"WebShareFileAPIEnabled").get());
    }
    // Tor windows (torPreferences) follow none of these: they are all alike.
    // How the mouse works is the same in Tor windows.
    const bool autoscroll = mouse::Autoscrolls(profile.mouse, false);
    for (auto* pages : { preferences.get(), privatePreferences.get(), torPreferences.get() })
        if (pages) WKPreferencesSetBoolValueForKeyForTesting(pages, autoscroll, wkString(L"MiddleClickAutoscrollSummit").get());
    for (auto* pages : { preferences.get(), privatePreferences.get() }) {
        auto set = [pages](const wchar_t* key, bool value) { WKPreferencesSetBoolValueForKeyForTesting(pages, value, wkString(key).get()); };
        auto number = [pages](const wchar_t* key, unsigned value) { WKPreferencesSetUInt32ValueForKeyForTesting(pages, value, wkString(key).get()); };
        const bool isPrivate = pages == privatePreferences.get();
        WKPreferencesSetVideoPlaybackRequiresUserGesture(pages, profile.autoplay == "block");
        WKPreferencesSetAudioPlaybackRequiresUserGesture(pages, profile.autoplay != "allow");
        const bool ahead = dnsApplied.mode == "system" && profile.preloadPages && !isPrivate && profile.contentBlocking != "aggressive";
        for (auto key : { L"LinkPrefetchEnabled", L"SpeculationRulesPrefetchEnabled", L"LinkPreconnect", L"LinkPreconnectEarlyHintsEnabled" }) set(key, ahead);
        WKPreferencesSetMinimumFontSize(pages, uint32_t(std::max(0, profile.minimumFontSize)));
        set(L"CaretBrowsingEnabled", profile.caretBrowsing);
        // Off means as Windows says (0), on is asked for (1).
        number(L"ForcedPrefersReducedMotionAccessibilityValue", profile.reduceMotion ? 1 : 0);
        number(L"ForcedPrefersContrastAccessibilityValue", profile.increaseContrast ? 1 : 0);
        number(L"WebRTCIPHandlingPolicySummit", unsigned(WebRTCIPPolicyInForce(profile, isPrivate)));
    }
}

void Application::applyZoom()
{
    for (auto& window : windows)
        for (auto& tab : window->tabs)
            if (tab->page) {
                const auto saved = profile.siteZoom.find(ZoomKey(tab->record.url));
                tab->setZoom(saved != profile.siteZoom.end() ? saved->second : window->privateMode ? tab->zoom : 1.);
            }
}

void Application::applyBlocker()
{
    setBlocker();
    applyPreferences();
}

void Application::setBlockerOff(const std::string& site, bool off)
{
    if (off ? !profile.contentBlockingOff.insert(site).second : !profile.contentBlockingOff.erase(site)) return;
    applySiteChoices(site);
    schedule();
}

namespace {
// What Summit's own requests go through: read on their threads.
std::mutex ownProxyLock;
network::ProxySettings ownProxy;
network::ResolvedDNS ownDNS;

// The active adapters in Windows' preferred order. Never send a probe to
// discover the provider. Automatic only upgrades a known resolver.
std::vector<std::string> nameServers()
{
    ULONG size = 16384;
    std::vector<BYTE> bytes;
    ULONG result = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; result == ERROR_BUFFER_OVERFLOW && tries < 4; ++tries) {
        bytes.resize(size);
        result = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_UNICAST | GAA_FLAG_SKIP_FRIENDLY_NAME,
            nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(bytes.data()), &size);
    }
    std::vector<std::string> addresses;
    if (result != NO_ERROR) return addresses;
    for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(bytes.data()); adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* dns = adapter->FirstDnsServerAddress; dns; dns = dns->Next) {
            auto* address = dns->Address.lpSockaddr;
            if (!address) continue;
            char host[INET6_ADDRSTRLEN];
            if (!getnameinfo(address, dns->Address.iSockaddrLength, host, sizeof(host), nullptr, 0, NI_NUMERICHOST))
                addresses.emplace_back(host);
        }
    }
    return addresses;
}

// The names and passwords typed for proxies in ordinary windows, by "host:port".
std::map<std::string, std::pair<std::string, std::string>> ownProxySignIns;

bool ownWay(CURL* curl, const std::string& url, bool& proxied)
{
    std::unique_lock lock(ownProxyLock);
    if (ownDNS.mode != "system") {
        if (curl_easy_setopt(curl, CURLOPT_DOH_URL, ownDNS.url.c_str()) != CURLE_OK) return false;
        if (auto entry = network::CurlResolveEntry(ownDNS); !entry.empty()) {
            // libcurl borrows this list through the transfer, including if
            // Preferences change meanwhile. Only preset providers have one.
            static std::map<std::string, std::shared_ptr<curl_slist>> lists;
            auto& list = lists[entry];
            if (!list) list.reset(curl_slist_append(nullptr, entry.c_str()), curl_slist_free_all);
            if (!list || curl_easy_setopt(curl, CURLOPT_RESOLVE, list.get()) != CURLE_OK) return false;
        }
    }
    // Of the environment, which null gives back to a handle that had another.
    if (ownProxy.mode == "system")
        return curl_easy_setopt(curl, CURLOPT_PROXY, nullptr) == CURLE_OK && curl_easy_setopt(curl, CURLOPT_NOPROXY, nullptr) == CURLE_OK;
    const auto proxy = ownProxy;
    lock.unlock();
    auto resolved = WindowsRequestRoute(proxy, url);
    lock.lock();
    if (!resolved || ownProxy != proxy) return false;
    const auto& route = *resolved;
    proxied = !route.proxy.empty();
    if (curl_easy_setopt(curl, CURLOPT_PROXY, route.proxy.c_str()) != CURLE_OK
        || curl_easy_setopt(curl, CURLOPT_NOPROXY, route.noProxy.c_str()) != CURLE_OK) return false;
    if (const auto known = ownProxySignIns.find(network::ProxyServer(route.proxy)); known != ownProxySignIns.end()) {
        curl_easy_setopt(curl, CURLOPT_PROXYAUTH, static_cast<long>(CURLAUTH_ANY));
        curl_easy_setopt(curl, CURLOPT_PROXYUSERNAME, known->second.first.c_str());
        curl_easy_setopt(curl, CURLOPT_PROXYPASSWORD, known->second.second.c_str());
    }
    return true;
}

}

// Give the same Windows settings to the engine and our own requests.
network::ProxySettings Application::proxyInForce() const
{
    return ProxyInForce(profile.network.proxy);
}

// Before anything can send: Summit's own requests, and sync's helper. Where
// the person follows Windows and it has none, the environment's counts, as in
// the engine. Direct connections follow the same resolver as pages.
void Application::takeProxy()
{
    proxyApplied = proxyInForce();
    const auto& dns = profile.network.dns;
    dnsApplied = network::ResolveSecureDNS(dns, dns.mode == "automatic" ? nameServers() : std::vector<std::string> { });
    {
        std::lock_guard lock(ownProxyLock);
        ownProxy = proxyApplied;
        ownDNS = dnsApplied;
    }
    network::SetProxyRefused([] {
        std::lock_guard lock(ownProxyLock);
        ownProxySignIns.clear();
    });
    network::SetOwnRequestWay(ownWay);
    sync::SetHelperNetworkSource([](const std::vector<std::string>& hosts) -> std::optional<sync::HelperNetwork> {
        std::unique_lock lock(ownProxyLock);
        if (ownProxy.mode == "system" && ownDNS.mode == "system") return std::nullopt;
        const auto proxy = ownProxy;
        const auto dns = ownDNS;
        lock.unlock();
        auto helper = WindowsSyncRoute(proxy, dns, hosts);
        lock.lock();
        if (ownProxy != proxy) {
            helper.refuse = "The proxy changed. Try syncing again.";
            return helper;
        }
        if (const auto known = ownProxySignIns.find(network::ProxyServer(helper.proxy)); known != ownProxySignIns.end())
            std::tie(helper.proxyUser, helper.proxyPassword) = known->second;
        return helper;
    });
}

void Application::signedInAtProxy(const std::string& server, std::optional<std::pair<std::string, std::string>> account)
{
    std::lock_guard lock(ownProxyLock);
    if (account) ownProxySignIns[server] = std::move(*account);
    else ownProxySignIns.erase(server);
}

void Application::checkProxy()
{
    if (proxyInForce() != proxyApplied) applyProxy();
}

// At once, also with no window in front.
void Application::watchProxy()
{
    WatchInternetSettings([] {
        onMain([] { if (shared) shared->checkProxy(); });
    });
}

// The notice of a script in Windows' settings, and its buttons (#879).
std::optional<TranslationNotice> Application::scriptNotice() const
{
    if (proxyApplied.mode != "pac") return std::nullopt;
    return TranslationNotice { "Windows couldn’t select a proxy for this address.",
        { { "Go on without a proxy", "proxy-none" }, { "Network settings…", "proxy-settings" } } };
}

void Application::scriptCommand(Window& window, const std::string& command)
{
    if (command == "proxy-settings") return showPreferences("network", "proxy-manual");
    if (command != "proxy-none") return;
    if (profile.network.proxy.mode == "system") profile.network.proxy.withoutScript = proxyApplied.pacURL;
    else profile.network.proxy.mode = "none";
    applyProxy();
    schedule();
    refreshPreferences();
    if (window.tab() && window.tab()->failed) window.command(Reload);
}

// Third-party cookies (#758), as air/OS: blocked unless the person allowed the
// site, or answered yes when a frame asked (StorageAccess.cpp).
void Application::applyTracking()
{
    std::vector<Owned<WKStringRef>> hosts;
    std::vector<WKTypeRef> values;
    // Shields that are down for a site allow them too.
    for (const auto& site : profile.ShieldSites()) {
        const auto policies = ShieldSitePolicies(profile.ShieldChoices(site));
        if (std::ranges::find(policies, std::pair<std::string, int32_t>("cross-site-cookies", 1)) == policies.end()) continue;
        hosts.push_back(wkString(wide(site)));
        values.push_back(hosts.back().get());
    }
    for (auto* data : ordinaryStores()) {
        WKWebsiteDataStoreSetResourceLoadStatisticsEnabled(data, PreventCrossSiteTrackingInForce(profile, false));
        WKSummitWebsiteDataStoreSetCrossSiteCookieSites(data, adopt(WKArrayCreate(values.data(), values.size())).get());
    }
    // Private and Tor windows: always on, without the normal windows' exceptions.
    for (auto* data : { privateStore.get(), torStore.get() })
        if (data) WKWebsiteDataStoreSetResourceLoadStatisticsEnabled(data, true);
    for (const auto& visit : openVisits()) WKWebsiteDataStoreSetResourceLoadStatisticsEnabled(visit->store.get(), true);
    applyFingerprinting(); // for a session that is new
    applyHardened();
}

void Application::applyProxy()
{
    const bool script = proxyApplied.mode == "pac";
    takeProxy();
    applyPreferences(); // proxy keeps WebRTC to relays, secure DNS disables speculative lookups
    if (script != (proxyApplied.mode == "pac")) {
        for (const auto& window : windows)
            if (auto* shown = window->tab()) window->translationChanged(*shown);
        refreshPreferences();
    }
    auto stores = ordinaryStores();
    stores.push_back(privateStore.get());
    const auto visits = openVisits();
    for (const auto& visit : visits) stores.push_back(visit->store.get());
    for (auto* data : stores) {
        if (!data) continue;
        // A separate private server overrides the ordinary proxy, including its
        // exceptions and PAC. Never silently fall back to the ordinary route.
        const bool separate = data == privateStore.get() && profile.OwnPrivateProxy();
        const auto& proxy = separate ? profile.privateProxy : proxyApplied;
        auto route = network::RouteFor(proxy, {}, "https:");
        if (route.proxy.empty()) route = network::RouteFor(proxy, {}, "http:");
        if (separate) {
            route.noProxy.clear();
            if (route.proxy.empty()) route.proxy = network::kNoRoute;
        }
        auto url = adopt(route.proxy.empty() ? nullptr : WKURLCreateWithUTF8CString(route.proxy.c_str()));
        WKSummitSetNetworkRoute(data, url.get(), wkString(wide(route.noProxy)).get(), proxy.mode != "none",
            wkString(wide(dnsApplied.url)).get(), wkString(wide(network::CurlResolveEntry(dnsApplied))).get(), dnsApplied.mode == "automatic",
            wkString(wide(proxy.mode == "pac" ? proxy.pacURL : std::string())).get());
    }
}
}
