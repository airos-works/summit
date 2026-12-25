#include "Browser.h"
#include "Import.h"
#include "MainThread.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "core/ContentBlockerService.h"
#include "core/FirstRun.h"
#include "core/OwnConnections.h"
#include "core/SafeBrowsingUpdater.h"
#include <fstream>
#include <shellapi.h>
#include <shlwapi.h>
#include <windowsx.h>

// The setup at the first start (#647, #945; docs/first-run.md), and the list
// of what Summit fetches by itself, which is its second page.
namespace summit::win {
namespace {
// Those that Summit for Windows makes. The others of the table are for the
// other platforms, or have a setting of their own.
constexpr std::string_view kMade[] = { "updates", "extension-updates", "extension-blocklist", "site-warnings", "filter-lists",
    "translation-models", "feeds", "live-folders", "password-check" };

bool isDefaultBrowser()
{
    wchar_t name[128] {};
    DWORD size = DWORD(std::size(name));
    return SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_PROGID, L"https", L"open", name, &size)) && !_wcsicmp(name, L"SummitHTML");
}

std::string_view blurb(const firstrun::Level& level)
{
    if constexpr (!kFingerprintingProtection) {
        if (level.id == "standard") return "Blocks trackers and ads from other sites and hides cookie notices. Recommended.";
        if (level.id == "off") return "No blocking. Pages load everything they ask for.";
    }
    return level.blurb;
}

class SetupDialog final : public PanelDialog {
public:
    enum class Kind { First, Again, Connections };
    SetupDialog(Kind kind, firstrun::Choices choices, std::vector<std::pair<std::string, std::string>> engines)
        : choices(std::move(choices)), kind(kind), engines(std::move(engines)) { }
    firstrun::Choices choices;
    bool keep = false; // the first page's answer: all as it is
    bool importing = false;

private:
    enum { Title = 10, Intro, More, Customise, Lead, Master, Details, Import, Default, Step, BackButton, Connection = 100, Engine = 200, EngineText = 300, Level = 400, LevelText = 450, Manager = 500 };
    enum Page { Welcome, Connections, Search, Protection, Rest, Pages };

    HWND on(Page page, HWND control)
    {
        controls[page].push_back(control);
        return control;
    }
    void lead(Page page, const wchar_t* title, const wchar_t* text)
    {
        SendMessageW(on(page, add(L"STATIC", title, SS_NOPREFIX, Title)), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        on(page, add(L"STATIC", text, SS_NOPREFIX, Lead));
    }
    void radio(Page page, int id, const std::string& text, const std::string& about, int aboutID, bool first, bool chosen)
    {
        const auto button = on(page, add(L"BUTTON", wide(text), WS_TABSTOP | BS_AUTORADIOBUTTON | (first ? WS_GROUP : 0), id));
        Button_SetCheck(button, chosen);
        if (!about.empty()) on(page, add(L"STATIC", wide(about), SS_NOPREFIX, aboutID));
    }
    HWND create() override
    {
        const bool first = kind == Kind::First;
        if (kind != Kind::Connections) {
            SendMessageW(on(Welcome, add(L"STATIC", first ? L"Welcome to Summit" : L"Set up Summit", SS_NOPREFIX, Title)), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
            on(Welcome, add(L"STATIC", L"Summit is set up to protect your privacy: it blocks trackers and ads from other sites"
                + std::wstring(kFingerprintingProtection ? L", adds noise to fingerprinting" : L"") + L" and searches with DuckDuckGo. "
                L"It makes a few connections of its own (updates, filter lists, safety lists)" + std::wstring(first ? L"; none is made before you choose here." : L"."), SS_NOPREFIX, Intro));
            on(Welcome, add(L"STATIC", first
                ? L"Use recommended settings keeps exactly these defaults. Customise lets you choose the connections, the search engine, the protection level, importing, passwords and the default browser. "
                  L"You can change everything later in Preferences, or with Run setup again in the Summit menu."
                : L"Keep current settings leaves everything as it is. Customise shows your current choices for the connections, the search engine, the protection level, passwords and the default browser, to change them.", SS_NOPREFIX, More));
        }
        lead(Connections, L"Summit’s own connections", L"Requests Summit makes by itself, not for a page you open.");
        Button_SetCheck(on(Connections, add(L"BUTTON", L"&Let Summit make its own connections", WS_TABSTOP | BS_AUTOCHECKBOX, Master)), choices.ownConnections);
        for (int n = 0; n < int(std::size(kMade)); ++n)
            Button_SetCheck(on(Connections, add(L"BUTTON", wide(FindOwnConnection(kMade[n])->name), WS_TABSTOP | BS_AUTOCHECKBOX | BS_NOTIFY, Connection + n)), !choices.ownConnectionsOff.contains(std::string(kMade[n])));
        on(Connections, add(L"STATIC", L"", SS_NOPREFIX, Details));
        if (kind != Kind::Connections) {
            lead(Search, L"Search engine", L"For what you type in the address field that is not an address.");
            for (int n = 0; n < int(engines.size()); ++n)
                radio(Search, Engine + n, engines[n].second, std::string(firstrun::EngineBlurb(engines[n].first)), EngineText + n, !n, engines[n].first == choices.searchEngine);
            lead(Protection, L"Protection", kFingerprintingProtection ? L"Against trackers, ads and fingerprinting, on every site." : L"Against trackers and ads, on every site.");
            for (int n = 0; const auto& level : firstrun::Levels()) {
                radio(Protection, Level + n, std::string(level.label), std::string(blurb(level)), LevelText + n, !n, level.id == choices.contentBlocking);
                ++n;
            }
            lead(Rest, L"Bookmarks, passwords and links", L"What you have in another browser, who keeps your passwords, and where links from other programs open.");
            on(Rest, add(L"BUTTON", L"&Import from another browser next", WS_TABSTOP | BS_AUTOCHECKBOX, Import));
            managers = { { "summit", "Summit saves passwords (encrypted, on this computer)" } };
            for (const auto& manager : firstrun::PasswordManagers())
                managers.emplace_back(std::string(manager.id), "Use " + std::string(manager.name) + " (opens its page to add the extension)");
            managers.emplace_back("none", "Do not save passwords");
            for (int n = 0; n < int(managers.size()); ++n) radio(Rest, Manager + n, managers[n].second, {}, 0, !n, managers[n].first == choices.passwords);
            const bool already = isDefaultBrowser();
            Button_SetCheck(on(Rest, add(L"BUTTON", already ? L"Summit is the default browser" : L"&Make Summit the default browser (opens Windows’ settings)",
                WS_TABSTOP | WS_GROUP | BS_AUTOCHECKBOX | (already ? WS_DISABLED : 0), Default)), already);
            add(L"STATIC", L"", SS_NOPREFIX, Step);
            add(L"BUTTON", L"&Customise…", WS_TABSTOP, Customise);
            add(L"BUTTON", L"&Back", WS_TABSTOP, BackButton);
        }
        add(L"BUTTON", L"", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        if (kind != Kind::First) add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        switched();
        show(kind == Kind::Connections ? Connections : Welcome);
        return kind == Kind::Connections ? item(Master) : item(IDOK);
    }
    void restyled() override
    {
        for (const auto& page : controls)
            for (const auto control : page) if (GetDlgCtrlID(control) == Title) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
    }
    // Before the first answer nothing is decided: there is no way around it.
    bool closing() override { return kind != Kind::First; }

    void show(Page now)
    {
        page = now;
        for (int n = 0; n < Pages; ++n)
            for (const auto control : controls[n]) ShowWindow(control, n == now ? SW_SHOWNA : SW_HIDE);
        const bool welcome = now == Welcome;
        SetWindowTextW(item(IDOK), welcome ? kind == Kind::First ? L"&Use recommended settings" : L"&Keep current settings" : kind == Kind::Connections ? L"&Save" : now == Rest ? L"&Done" : L"&Next");
        if (kind != Kind::Connections) {
            ShowWindow(item(Customise), welcome ? SW_SHOWNA : SW_HIDE);
            ShowWindow(item(BackButton), welcome ? SW_HIDE : SW_SHOWNA);
            SetWindowTextW(item(Step), welcome ? L"" : (L"Step " + std::to_wstring(now) + L" of " + std::to_wstring(Pages - 1)).c_str());
        }
        relayout();
    }
    // Its first control, and for a screen reader the page's name.
    void enter(Page now)
    {
        show(now);
        HWND to = item(IDOK);
        for (const auto control : controls[now])
            if (const auto style = GetWindowLongW(control, GWL_STYLE); style & WS_TABSTOP && !(style & WS_DISABLED)) {
                const auto type = style & BS_TYPEMASK;
                if (type == BS_AUTORADIOBUTTON && !Button_GetCheck(control)) continue;
                to = control;
                break;
            }
        SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(to), TRUE);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
    }
    void switched()
    {
        const bool some = Button_GetCheck(item(Master));
        for (int n = 0; n < int(std::size(kMade)); ++n) EnableWindow(item(Connection + n), some);
    }

    void layout(int width, int height) override
    {
        const int margin = px(20), inside = width - 2 * margin, button = px(30), row = px(24);
        int y = margin;
        const auto text = [&](HWND control, HFONT face, int x, int after) {
            const int tall = textHeight(face, windowText(control), width - margin - x);
            place(control, x, y, width - margin - x, tall);
            y += tall + after;
        };
        for (const auto control : controls[page]) {
            const int id = GetDlgCtrlID(control);
            if (id == Title) text(control, bold, margin, px(6));
            else if (id == Lead || id == Intro || id == More) text(control, font, margin, px(12));
            else if (id == Details) {
                y += px(6);
                place(control, margin, y, inside, std::max(0, height - margin - button - px(10) - y));
            } else if ((id >= EngineText && id < Level) || (id >= LevelText && id < Manager)) {
                y -= px(2);
                text(control, font, margin + px(20), px(8));
            } else {
                const int in = id >= Connection && id < Engine ? px(20) : 0;
                if (id == Default || id == Manager) y += px(10);
                place(control, margin + in, y, inside - in, row);
                y += row + px(2);
            }
        }
        int right = width - margin;
        const int bottom = height - margin - button;
        const auto put = [&](int id) {
            const auto control = item(id);
            if (!control || !(GetWindowLongW(control, GWL_STYLE) & WS_VISIBLE)) return;
            const int wide = buttonWidth(id);
            place(id, right - wide, bottom, wide, button);
            right -= wide + px(8);
        };
        if (kind != Kind::First) put(IDCANCEL);
        put(IDOK);
        put(BackButton);
        put(Customise);
        if (item(Step)) place(Step, margin, bottom + px(6), std::max(0, right - margin), px(20));
    }

    void command(int id, int code) override
    {
        if (id >= Connection && id < Connection + int(std::size(kMade))) {
            const auto* about = FindOwnConnection(kMade[id - Connection]);
            if (code == BN_SETFOCUS || code == BN_CLICKED)
                SetWindowTextW(item(Details), wide(std::string("To ") + about->destination + ", " + about->when + ".\nOff: " + about->whenOff + ".").c_str());
            return;
        }
        if (code != BN_CLICKED) return;
        if (id == Master) switched();
        else if (id == Customise) enter(Connections);
        else if (id == BackButton) enter(Page(page - 1));
        else if (id == IDOK) {
            if (page == Welcome) keep = true;
            else if (kind != Kind::Connections && page != Rest) return enter(Page(page + 1));
            else take();
            finish(IDOK);
        }
    }
    void take()
    {
        choices.ownConnections = Button_GetCheck(item(Master));
        for (int n = 0; n < int(std::size(kMade)); ++n) {
            if (Button_GetCheck(item(Connection + n))) choices.ownConnectionsOff.erase(std::string(kMade[n]));
            else choices.ownConnectionsOff.insert(std::string(kMade[n]));
        }
        if (kind == Kind::Connections) return;
        for (int n = 0; n < int(engines.size()); ++n) if (Button_GetCheck(item(Engine + n))) choices.searchEngine = engines[n].first;
        const auto before = choices.contentBlocking;
        for (int n = 0; const auto& level : firstrun::Levels()) if (Button_GetCheck(item(Level + n++))) choices.contentBlocking = level.id;
        // It goes with the level.
        if (choices.contentBlocking != before) choices.fingerprintingProtection = choices.contentBlocking != "off";
        for (int n = 0; n < int(managers.size()); ++n) if (Button_GetCheck(item(Manager + n))) choices.passwords = managers[n].first;
        importing = Button_GetCheck(item(Import));
        choices.makeDefaultBrowser = IsWindowEnabled(item(Default)) && Button_GetCheck(item(Default));
    }

    const Kind kind;
    Page page = Welcome;
    std::vector<HWND> controls[Pages];
    std::vector<std::pair<std::string, std::string>> engines, managers;
};

std::vector<std::pair<std::string, std::string>> searchEngines()
{
    std::vector<std::string> ids;
    std::map<std::string, std::string> names;
    for (const auto& engine : SearchEngines())
        if (!engine.id.starts_with("extension:")) {
            ids.push_back(engine.id);
            names[engine.id] = engine.name;
        }
    std::vector<std::pair<std::string, std::string>> result;
    for (const auto& id : firstrun::EngineOrder(ids)) result.emplace_back(id, names[id]);
    return result;
}

Window* still(Application& app, int64_t id)
{
    for (auto& window : app.windows) if (window->id == id && !window->closing) return window.get();
    return nullptr;
}

// What waited or was off starts, those that are allowed now.
void connectNow(Application& app)
{
    SetOwnConnectionChoices(app.profile.services);
    ContentBlockerService::Shared().UpdateNow();
    if (app.siteWarnings) app.siteWarnings->UpdateNow();
}
}

// At the start, before anything connects. The mark tells a new profile whose
// setup was not finished from one of a Summit that had no setup yet.
void Application::startFirstRun(bool fresh)
{
    SetOwnConnectionChoices(profile.services);
    if (!writable || profile.setupDone) return;
    const auto mark = path.parent_path() / L"setup-pending";
    std::error_code ignored;
    if (fresh) std::ofstream(mark).put('1');
    else if (!fs::exists(mark, ignored)) {
        profile.setupDone = true;
        return;
    }
    int count = 0;
    std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    firstrun::Start start;
    for (int n = 1; n < count; ++n) {
        start.noFirstRun |= !lstrcmpW(arguments.get()[n], L"--no-first-run");
        start.privateOnly |= !lstrcmpW(arguments.get()[n], L"--private-window");
    }
    firstRun = firstrun::SkipReason(profile, start).empty();
    HoldOwnConnections(firstRun);
}

void Application::runSetup(Window& window)
{
    const bool first = firstRun;
    SetupDialog dialog(first ? SetupDialog::Kind::First : SetupDialog::Kind::Again, firstrun::Recommended(profile), searchEngines());
    const auto id = window.id;
    if (dialog.run(window.hwnd, L"Set up Summit", 540, 470) != IDOK) return;
    if (dialog.keep) dialog.choices = firstrun::Recommended(profile);
    const bool changed = firstrun::Apply(profile, dialog.choices);
    if (first) {
        firstRun = false;
        HoldOwnConnections(false);
        DeleteFileW((path.parent_path() / L"setup-pending").c_str());
    }
    if (changed || first) {
        applySearch();
        redrawWindows(); // the empty page names the search engine
        applyBlocker();
        schedule();
        connectNow(*this);
        if (sync) setSyncTimer(USER_TIMER_MINIMUM);
    }
    auto* opened = still(*this, id);
    if (dialog.keep || !opened) return;
    for (const auto& manager : firstrun::PasswordManagers())
        if (manager.id == dialog.choices.passwords) opened->open({ std::string(manager.storeURL) });
    if (dialog.choices.makeDefaultBrowser) opened->command(DefaultBrowser);
    if (dialog.importing) showImport(*opened);
}

void showOwnConnections(Window& window)
{
    auto& app = window.app;
    SetupDialog dialog(SetupDialog::Kind::Connections, firstrun::Recommended(app.profile), {});
    if (dialog.run(window.hwnd, L"Summit’s own connections", 540, 470) != IDOK) return;
    auto& services = app.profile.services;
    const auto before = services;
    services.enabled = dialog.choices.ownConnections;
    services.off = dialog.choices.ownConnectionsOff;
    if (services == before) return;
    app.schedule();
    connectNow(app);
}
}
