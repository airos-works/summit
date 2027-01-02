#include "PageTweaks.h"
#include "PageTools.h"
#include "PanelDialog.h"
#include "Script.h"
#include "core/ContentBlockerService.h"
#include "core/PageTweaks.h"
#include "FileDialogs.h"
#include "Menu.h"
#include <commctrl.h>
#include <fstream>
#include <set>
#include <sstream>
#include <windowsx.h>

namespace summit::win {
namespace {
constexpr const wchar_t* kWorld = L"summit-page-tweaks";
constexpr int kSizes[] = { 80, 90, 100, 110, 125, 150, 175, 200 };
constexpr int kColors[] = { 50, 75, 90, 100, 110, 125, 150, 200 }, kSaturations[] = { 0, 25, 50, 75, 100, 125, 150, 200 }, kStrengths[] = { 10, 20, 30, 40, 50, 60, 80 };
constexpr std::pair<const wchar_t*, const char*> kTints[] = { { L"None", "" }, { L"Yellow", "#ffe08a" }, { L"Orange", "#ffb066" }, { L"Red", "#ff8080" }, { L"Pink", "#ff99cc" },
    { L"Purple", "#b399ff" }, { L"Blue", "#80b3ff" }, { L"Green", "#8fd694" }, { L"Gray", "#808080" } };
constexpr std::pair<const wchar_t*, const char*> kCases[] = { { L"As the page has them", "" }, { L"UPPER CASE", "upper" }, { L"lower case", "lower" } };

PageTweak tweakOf(const Application& app, const std::string& host)
{
    const auto found = app.profile.pageTweaks.find(host);
    return found == app.profile.pageTweaks.end() ? PageTweak() : found->second;
}

void run(Tab& tab, const PageTweakScriptParts& scripts)
{
    if (!tab.page || tab.failed) return;
    if (!scripts.own.empty()) askWorld(tab, kWorld, scripts.own, {});
    // Only a script of the page's can change what its events do.
    if (!scripts.page.empty()) callPage(tab, scripts.page, {}, {});
}

// False when it is not kept: a private window, too many sites.
bool change(Application& app, const std::string& host, const std::function<void(PageTweak&)>& how)
{
    auto& tweaks = app.profile.pageTweaks;
    const auto before = tweakOf(app, host);
    auto now = before;
    how(now);
    now = SanitizedTweak(std::move(now));
    if (now == before) return true;
    if (now.Empty()) tweaks.erase(host);
    else if (tweaks.size() < kMaximumPageTweaks || tweaks.contains(host)) tweaks[host] = now;
    else return false;
    app.schedule();
    if (app.tools) app.tools->changed();
    // What was turned on now also runs in the site's open pages; what was
    // turned off leaves them when they load again.
    auto scripts = PageTweakScripts(now);
    const auto old = PageTweakScripts(before);
    if (scripts.own == old.own) scripts.own.clear();
    if (scripts.page == old.page) scripts.page.clear();
    for (const auto& window : app.windows) {
        if (window->tor) continue;
        for (const auto& tab : window->tabs) {
            if (!tab->page || PageTweakHost(tab->record.url) != host) continue;
            if (now.TextSize() != before.TextSize()) tab->setZoom(tab->zoom);
            if (!tab->unrecorded()) run(*tab, scripts);
        }
    }
    return true;
}

std::vector<std::wstring> fontFamilies()
{
    std::set<std::wstring> names;
    LOGFONTW every {};
    every.lfCharSet = DEFAULT_CHARSET;
    const auto screen = GetDC(nullptr);
    EnumFontFamiliesExW(screen, &every, [](const LOGFONTW* font, const TEXTMETRICW*, DWORD, LPARAM out) -> int {
        // Turned ones (@) are for vertical text; a name must stay as it is.
        const std::wstring name = font->lfFaceName;
        if (!name.empty() && name.front() != L'@' && wide(TweakFontFamily(utf8(name))) == name) reinterpret_cast<std::set<std::wstring>*>(out)->insert(name);
        return 1;
    }, reinterpret_cast<LPARAM>(&names), 0);
    ReleaseDC(nullptr, screen);
    return { names.begin(), names.end() };
}

class TweaksPanel;
TweaksPanel* shown = nullptr;

class TweaksPanel final : public PanelDialog {
public:
    TweaksPanel(Application& app, Tab& tab) : app(app), tabID(tab.id), host(PageTweakHost(tab.record.url)), kept(!tab.unrecorded()) { }
    void toFront() const
    {
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
    }
    void close() { finish(IDCANCEL); }
    bool shows(const Tab& tab) const { return tab.id == tabID && PageTweakHost(tab.record.url) == host; }
    bool of(const Tab& tab) const { return tab.id == tabID; }
    bool ofPrivate() const { return !kept; }
    void report(const std::string& error) { SetWindowTextW(item(Note), wide(error).c_str()); }

    // The page loaded again: nobody edits it, and its elements are others.
    void arrived()
    {
        editing = false;
        SetWindowTextW(item(Edit), L"&Edit text");
        count();
    }

private:
    enum { Head = 10, On, Dark, FontLabel, Font, SizeLabel, Size, CaseLabel, Case, TintLabel, Tint, StrengthLabel, Strength, ContrastLabel, Contrast, BrightLabel, Bright, SaturationLabel, Saturation, Import, Export, Sticky, Copy, Edit, EditNote, HiddenLabel, Hidden, Again, StyleLabel, Style, Reset, Apply, Note, ScriptLabel, ScriptBody, Enabled, PrivateScript, ApplyScript };

    HWND create() override
    {
        const auto tweak = tweakOf(app, host);
        const DWORD off = kept ? 0 : WS_DISABLED;
        SendMessageW(add(L"STATIC", wide(DisplayText(host, 200)), SS_NOPREFIX | SS_ENDELLIPSIS, Head), WM_SETFONT, reinterpret_cast<WPARAM>(bold), FALSE);
        const auto first = add(L"BUTTON", L"&Use the tweaks of this site", WS_TABSTOP | BS_AUTOCHECKBOX | off, On);
        add(L"BUTTON", L"&Dark", WS_TABSTOP | BS_AUTOCHECKBOX | off, Dark);
        add(L"STATIC", L"&Font", 0, FontLabel);
        const auto fonts = add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | off, Font);
        ComboBox_AddString(fonts, L"The page’s own");
        families = fontFamilies();
        // One of another computer stays, too (Sync).
        if (const auto own = wide(tweak.font); !own.empty() && std::ranges::find(families, own) == families.end()) families.insert(families.begin(), own);
        for (const auto& name : families) ComboBox_AddString(fonts, name.c_str());
        const auto chosen = std::ranges::find(families, wide(tweak.font));
        ComboBox_SetCurSel(fonts, chosen == families.end() ? 0 : int(chosen - families.begin()) + 1);
        add(L"STATIC", L"&Text size", 0, SizeLabel);
        const auto box = [&](const wchar_t* label, int labelID, int id) {
            if (label) add(L"STATIC", label, 0, labelID);
            add(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | off, id);
        };
        box(nullptr, 0, Size);
        box(L"&Letters", CaseLabel, Case);
        box(L"T&int", TintLabel, Tint);
        box(L"Tint strengt&h", StrengthLabel, Strength);
        box(L"Co&ntrast", ContrastLabel, Contrast);
        box(L"&Brightness", BrightLabel, Bright);
        box(L"Satu&ration", SaturationLabel, Saturation);
        Button_SetCheck(add(L"BUTTON", L"Hide &sticky headers", WS_TABSTOP | BS_AUTOCHECKBOX | off, Sticky), tweak.hideSticky);
        Button_SetCheck(add(L"BUTTON", L"Allow &copy and paste", WS_TABSTOP | BS_AUTOCHECKBOX | off, Copy), tweak.allowCopy);
        add(L"BUTTON", L"&Edit text", WS_TABSTOP, Edit);
        add(L"STATIC", L"Changes the text of this page until it loads again.", SS_NOPREFIX, EditNote);
        add(L"STATIC", L"&Hidden elements", 0, HiddenLabel);
        add(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, Hidden);
        add(L"BUTTON", L"Show a&gain", WS_TABSTOP | WS_DISABLED, Again);
        add(L"STATIC", L"C&ustom CSS", 0, StyleLabel);
        std::wstring css;
        for (const auto letter : wide(tweak.css)) css += letter == L'\n' ? std::wstring(L"\r\n") : letter == L'\r' ? std::wstring() : std::wstring(1, letter);
        const auto style = add(L"EDIT", css, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | (kept ? 0 : ES_READONLY), Style, WS_EX_CLIENTEDGE);
        SendMessageW(style, EM_SETLIMITTEXT, kMaximumTweakCSS, 0);
        add(L"STATIC", L"JavaScript for this site (only use code you trust)", SS_NOPREFIX, ScriptLabel);
        std::wstring source;
        for (auto ch : wide(tweak.script)) {
            if (ch == L'\n') source += L'\r';
            if (ch != L'\r') source += ch;
        }
        auto* script = add(L"EDIT", source, WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL
            | (kept ? 0 : ES_READONLY), ScriptBody, WS_EX_CLIENTEDGE);
        // Leave room for CRLF and detect oversized input on Apply.
        SendMessageW(script, EM_SETLIMITTEXT, 2 * kMaximumTweakScript + 1, 0);
        Button_SetCheck(add(L"BUTTON", L"Run on this &device", WS_TABSTOP | BS_AUTOCHECKBOX | off, Enabled), tweak.runScript);
        Button_SetCheck(add(L"BUTTON", L"Also in &private", WS_TABSTOP | BS_AUTOCHECKBOX | off, PrivateScript), tweak.runInPrivate);
        add(L"BUTTON", L"Apply &script", WS_TABSTOP | off, ApplyScript);
        add(L"STATIC", kept ? L"" : L"Tweaks are not changed from private windows.", SS_NOPREFIX, Note);
        add(L"BUTTON", L"&Reset site", WS_TABSTOP | off, Reset);
        add(L"BUTTON", L"I&mport…", WS_TABSTOP | off, Import);
        add(L"BUTTON", L"E&xport…", WS_TABSTOP, Export);
        add(L"BUTTON", L"&Apply CSS", WS_TABSTOP | off, Apply);
        add(L"BUTTON", L"Close", WS_TABSTOP | BS_DEFPUSHBUTTON, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDCANCEL, 0);
        tell();
        if (auto* tab = tabWithID(tabID); tab && !tab->tweakError.empty()) report(tab->tweakError);
        count();
        return kept ? first : item(Edit);
    }

    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, line = px(26), gap = px(8), label = px(90);
        int y = margin;
        const auto row = [&](int id, int tall) { place(id, margin, y, inside, tall); y += tall; };
        row(Head, px(22));
        y += gap;
        row(On, px(22));
        row(Dark, px(22));
        y += gap;
        // Two beside each other.
        const int half = (inside - px(16)) / 2;
        int column = 0;
        for (const auto& [name, field] : { std::pair { FontLabel, Font }, { SizeLabel, Size }, { CaseLabel, Case }, { ContrastLabel, Contrast }, { TintLabel, Tint }, { BrightLabel, Bright }, { StrengthLabel, Strength }, { SaturationLabel, Saturation } }) {
            const int x = margin + column * (half + px(16));
            place(name, x, y + px(4), label, px(20));
            place(field, x + label, y, half - label, line);
            if (column) y += line + gap;
            column = !column;
        }
        row(Sticky, px(22));
        row(Copy, px(22));
        y += gap;
        const int edit = std::max(buttonWidth(Edit), px(110));
        place(Edit, margin, y, edit, px(28));
        place(EditNote, margin + edit + gap, y + px(5), inside - edit - gap, px(20));
        y += px(28) + gap;
        row(HiddenLabel, px(20));
        const int again = buttonWidth(Again);
        place(Hidden, margin, y, inside - again - gap, px(72));
        place(Again, margin + inside - again, y, again, px(28));
        y += px(72) + gap;
        row(StyleLabel, px(20));
        const int buttons = height - margin - px(28);
        const int editor = std::max(px(40), (buttons - y - px(110)) / 2);
        row(Style, editor);
        y += gap;
        row(ScriptLabel, px(22));
        row(ScriptBody, editor);
        const int run = buttonWidth(ApplyScript);
        place(Enabled, margin, y, px(152), px(28));
        place(PrivateScript, margin + px(156), y, px(130), px(28));
        place(ApplyScript, margin + inside - run, y, run, px(28));
        y += px(30);
        place(Note, margin, y, inside, std::max(px(24), buttons - y));
        const int close = buttonWidth(IDCANCEL), apply = buttonWidth(Apply);
        int x = margin;
        for (int id : { Reset, Import, Export }) {
            place(id, x, buttons, buttonWidth(id), px(28));
            x += buttonWidth(id) + gap;
        }
        place(IDCANCEL, width - margin - close, buttons, close, px(28));
        place(Apply, width - margin - close - gap - apply, buttons, apply, px(28));
    }

    void set(const std::function<void(PageTweak&)>& how)
    {
        if (kept && !change(app, host, how)) SetWindowTextW(item(Note), L"There are too many sites with tweaks.");
        EnableWindow(item(On), kept && !tweakOf(app, host).Empty());
    }

    void command(int id, int code) override
    {
        const auto checked = [this](int box) { return Button_GetCheck(item(box)) == BST_CHECKED; };
        switch (id) {
        case Dark: return set([on = checked(Dark)](PageTweak& tweak) { tweak.dark = on; });
        case Sticky: return set([on = checked(Sticky)](PageTweak& tweak) { tweak.hideSticky = on; });
        case Copy: return set([on = checked(Copy)](PageTweak& tweak) { tweak.allowCopy = on; });
        case Font:
            if (code == CBN_SELCHANGE)
                set([name = [&] { const int at = ComboBox_GetCurSel(item(Font)); return at > 0 && size_t(at) <= families.size() ? utf8(families[size_t(at) - 1]) : std::string(); }()](PageTweak& tweak) { tweak.font = name; });
            return;
        case On: return set([on = checked(On)](PageTweak& tweak) { tweak.off = !on; }), tell();
        case Size: if (code == CBN_SELCHANGE) number(Size, &PageTweak::textSize); return;
        case Strength: if (code == CBN_SELCHANGE) number(Strength, &PageTweak::tintStrength); return;
        case Contrast: if (code == CBN_SELCHANGE) number(Contrast, &PageTweak::contrast); return;
        case Bright: if (code == CBN_SELCHANGE) number(Bright, &PageTweak::brightness); return;
        case Saturation: if (code == CBN_SELCHANGE) number(Saturation, &PageTweak::saturation); return;
        case Case:
            if (const int at = ComboBox_GetCurSel(item(Case)); code == CBN_SELCHANGE && at >= 0) set([at](PageTweak& tweak) { tweak.letterCase = kCases[at].second; });
            return;
        case Tint:
            // One that another device chose is a last row, which changes nothing.
            if (const int at = ComboBox_GetCurSel(item(Tint)); code == CBN_SELCHANGE && at >= 0 && at < int(std::size(kTints))) {
                set([at](PageTweak& tweak) { tweak.tint = kTints[at].second; });
                EnableWindow(item(Strength), kept && at > 0);
            }
            return;
        case Import: return importFile();
        case Export: return exportFile();
        case Edit: return editText();
        case Hidden:
            if (code == LBN_SELCHANGE) enableAgain();
            return;
        case Again: return showAgain();
        case Apply: {
            std::wstring typed(size_t(GetWindowTextLengthW(item(Style))) + 1, 0);
            typed.resize(size_t(GetWindowTextW(item(Style), typed.data(), int(typed.size()))));
            std::erase(typed, L'\r');
            return set([css = utf8(typed)](PageTweak& tweak) { tweak.css = css; });
        }
        case ApplyScript: {
            auto* tab = tabWithID(tabID);
            if (!kept || !tab || !shows(*tab) || tab->unrecorded()) return;
            std::wstring typed(size_t(GetWindowTextLengthW(item(ScriptBody))) + 1, 0);
            typed.resize(size_t(GetWindowTextW(item(ScriptBody), typed.data(), int(typed.size()))));
            std::erase(typed, L'\r');
            const std::string source = utf8(typed);
            if (!ValidTweakScript(source)) return report("A script can be at most 32 KB.");
            if (!change(app, host, [&](PageTweak& tweak) {
                tweak.script = source;
                tweak.runScript = checked(Enabled);
                tweak.runInPrivate = checked(PrivateScript);
            })) return report("There are too many sites with tweaks.");
            const auto saved = tweakOf(app, host);
            Button_SetCheck(item(Enabled), saved.runScript);
            Button_SetCheck(item(PrivateScript), saved.runInPrivate);
            report({});
            runSiteScript(*tab);
            return;
        }
        case Reset:
            SetWindowTextW(item(ScriptBody), L"");
            Button_SetCheck(item(Enabled), BST_UNCHECKED);
            Button_SetCheck(item(PrivateScript), BST_UNCHECKED);
            report({});
            set([](PageTweak& tweak) { tweak = {}; });
            if (auto* tab = tabWithID(tabID); tab && shows(*tab)) {
                ++tab->tweakRequest;
                tab->tweakError.clear();
            }
            tell();
            return;
        case IDOK:
        case IDCANCEL: return finish(IDCANCEL);
        }
    }

    void number(int id, int PageTweak::* part)
    {
        const int percent = _wtoi(windowText(item(id)).c_str());
        set([=](PageTweak& tweak) { tweak.*part = percent; });
    }

    // The choices as they are kept.
    void tell()
    {
        const auto tweak = tweakOf(app, host);
        Button_SetCheck(item(On), !tweak.off);
        EnableWindow(item(On), kept && !tweak.Empty());
        Button_SetCheck(item(Dark), tweak.dark);
        Button_SetCheck(item(Sticky), tweak.hideSticky);
        Button_SetCheck(item(Copy), tweak.allowCopy);
        Button_SetCheck(item(Enabled), tweak.runScript);
        Button_SetCheck(item(PrivateScript), tweak.runInPrivate);
        const auto fonts = item(Font);
        const auto named = std::ranges::find(families, wide(tweak.font));
        ComboBox_SetCurSel(fonts, named == families.end() ? 0 : int(named - families.begin()) + 1);
        // With a value of another device among them.
        const auto numbers = [this](int id, std::set<int> all, int now) {
            all.insert(now);
            ComboBox_ResetContent(item(id));
            for (int each : all) {
                const int at = ComboBox_AddString(item(id), (std::to_wstring(each) + L" %").c_str());
                if (each == now) ComboBox_SetCurSel(item(id), at);
            }
        };
        numbers(Size, { std::begin(kSizes), std::end(kSizes) }, tweak.textSize);
        numbers(Strength, { std::begin(kStrengths), std::end(kStrengths) }, tweak.tintStrength);
        numbers(Contrast, { std::begin(kColors), std::end(kColors) }, tweak.contrast);
        numbers(Bright, { std::begin(kColors), std::end(kColors) }, tweak.brightness);
        numbers(Saturation, { std::begin(kSaturations), std::end(kSaturations) }, tweak.saturation);
        const auto names = [this](int id, const auto& all, const std::string& now) {
            ComboBox_ResetContent(item(id));
            for (const auto& [name, value] : all) {
                const int at = ComboBox_AddString(item(id), name);
                if (now == value) ComboBox_SetCurSel(item(id), at);
            }
            if (ComboBox_GetCurSel(item(id)) < 0) ComboBox_SetCurSel(item(id), ComboBox_AddString(item(id), wide(now).c_str()));
        };
        names(Case, kCases, tweak.letterCase);
        names(Tint, kTints, tweak.tint);
        EnableWindow(item(Strength), kept && !tweak.tint.empty());
        const auto lines = [](const std::string& text) {
            std::wstring out;
            for (const auto letter : wide(text)) out += letter == L'\n' ? std::wstring(L"\r\n") : letter == L'\r' ? std::wstring() : std::wstring(1, letter);
            return out;
        };
        SetWindowTextW(item(Style), lines(tweak.css).c_str());
        SetWindowTextW(item(ScriptBody), lines(tweak.script).c_str());
    }

    static std::wstring pathOf(const wchar_t* title, HWND owner, std::wstring name, Choose what, bool ownLists)
    {
        name.resize(32768);
        OPENFILENAMEW panel { sizeof(panel) };
        panel.hwndOwner = owner;
        panel.lpstrFile = name.data();
        panel.nMaxFile = DWORD(name.size());
        panel.lpstrTitle = title;
        panel.lpstrFilter = L"Page Tweaks (*.summit-tweaks.json)\0*.summit-tweaks.json;*.json\0All files\0*.*\0";
        panel.lpstrDefExt = L"json";
        panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | (what == Choose::Open ? OFN_FILEMUSTEXIST : 0);
        const auto paths = chooseFiles(panel, what, ownLists);
        return paths.empty() ? std::wstring() : paths.front().wstring();
    }

    void exportFile()
    {
        const auto tweak = tweakOf(app, host);
        if (tweak.Empty()) return report("This site has no tweaks.");
        const auto path = pathOf(L"Export Page Tweaks", hwnd, wide(host) + L".summit-tweaks.json", Choose::Save, !kept);
        if (path.empty() || shown != this) return;
        std::ofstream file(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
        file << WritePageTweakFile(host, tweak);
        file.close();
        report(file ? "Exported. The file holds the site’s name, its tweaks, CSS and script." : "The file could not be saved there.");
    }

    // For the site of this window. A script comes along switched off.
    void importFile()
    {
        if (!kept) return;
        const auto path = pathOf(L"Import Page Tweaks", hwnd, {}, Choose::Open, false);
        if (path.empty() || shown != this) return;
        std::ifstream stream(std::filesystem::path(path), std::ios::binary);
        std::string text(kMaximumPageTweakFile + 1, '\0');
        stream.read(text.data(), std::streamsize(text.size()));
        text.resize(size_t(stream.gcount()));
        const auto file = text.size() > kMaximumPageTweakFile ? std::nullopt : ReadPageTweakFile(text);
        if (!file) return report("This is no file of Page Tweaks. Nothing was changed.");
        const bool other = file->host != host;
        if (!tweakOf(app, host).Empty() || other) {
            const auto question = (other ? L"The file is for " + wide(DisplayText(file->host, 200)) + L". " : std::wstring())
                + (tweakOf(app, host).Empty() ? L"Use its tweaks for " : L"Replace the tweaks of ") + wide(DisplayText(host, 200)) + L"?";
            if (!askQuestion(hwnd, L"Import Page Tweaks", question, L"Import") || shown != this) return;
        }
        if (!change(app, host, [&](PageTweak& tweak) {
            tweak = file->tweak;
            tweak.runScript = tweak.runInPrivate = false;
        })) return report("There are too many sites with tweaks.");
        tell();
        report(file->tweak.script.empty() ? "Imported." : "Imported. Its script is off: read it, then tick Run on this device and apply it.");
    }

    void editText();
    void count();
    void fill(const std::vector<int>& counts);
    void enableAgain() { EnableWindow(item(Again), kept && ListBox_GetCurSel(item(Hidden)) >= 0 && !rules.empty()); }
    void showAgain()
    {
        const int at = ListBox_GetCurSel(item(Hidden));
        if (!kept || at < 0 || size_t(at) >= rules.size()) return;
        // My filters may have been edited since.
        auto& blocker = ContentBlockerService::Shared();
        const auto filters = blocker.MyFilters();
        for (const auto& rule : HiddenElementRules(filters, host)) {
            if (rule.line != rules[size_t(at)].line || rule.rule != rules[size_t(at)].rule) continue;
            blocker.SetMyFilters(RemoveFilterLine(filters, rule.line));
            break;
        }
        SetFocus(item(Hidden));
        count();
    }
    void ended() override;

    Application& app;
    const int64_t tabID;
    const std::string host;
    const bool kept;
    bool editing = false;
    std::vector<std::wstring> families;
    std::vector<HiddenElementRule> rules;
};

void TweaksPanel::ended()
{
    // Nothing on the page says that its text can be changed.
    if (editing)
        if (auto* tab = tabWithID(tabID); tab && tab->page && shows(*tab)) askWorld(*tab, kWorld, kPageTweakEditTextScript, {});
    shown = nullptr;
    delete this;
}

void TweaksPanel::editText()
{
    auto* tab = tabWithID(tabID);
    if (!tab || !tab->page || !shows(*tab)) return;
    askWorld(*tab, kWorld, kPageTweakEditTextScript, [](Tab& tab, std::optional<std::string> state) {
        if (!shown || !shown->shows(tab)) return;
        shown->editing = state == "on";
        SetWindowTextW(shown->item(Edit), shown->editing ? L"Stop &editing" : L"&Edit text");
        if (shown->editing) SetForegroundWindow(tab.window.hwnd);
    });
}

void TweaksPanel::count()
{
    fill({});
    auto* tab = tabWithID(tabID);
    if (rules.empty() || !tab || !tab->page || !shows(*tab)) return;
    std::vector<std::string> selectors;
    for (const auto& rule : rules) selectors.push_back(rule.selector);
    askWorld(*tab, kWorld, HiddenElementCountScript(selectors), [](Tab& tab, std::optional<std::string> said) {
        if (!shown || !shown->shows(tab) || !said || said->size() > 10000) return;
        std::vector<int> counts;
        std::istringstream numbers(*said);
        for (std::string number; std::getline(numbers, number, ',');) counts.push_back(std::atoi(number.c_str()));
        if (counts.size() == shown->rules.size()) shown->fill(counts);
    });
}

void TweaksPanel::fill(const std::vector<int>& counts)
{
    const auto list = item(Hidden);
    const int at = ListBox_GetCurSel(list);
    rules = HiddenElementRules(ContentBlockerService::Shared().MyFilters(), host);
    ListBox_ResetContent(list);
    for (size_t i = 0; i < rules.size(); ++i) {
        auto line = wide(DisplayText(rules[i].selector, 200));
        if (i < counts.size()) line += counts[i] < 0 ? L"  (not valid here)" : L"  (" + std::to_wstring(counts[i]) + (counts[i] == 1 ? L" element)" : L" elements)");
        ListBox_AddString(list, line.c_str());
    }
    if (rules.empty()) ListBox_AddString(list, L"None. Block Element… in the page’s menu hides one.");
    else ListBox_SetCurSel(list, std::clamp(at, -1, int(rules.size()) - 1));
    enableAgain();
}
}

void showPageTweaks(Tab& tab)
{
    if (tab.window.tor || PageTweakHost(tab.record.url).empty()) return;
    if (shown && shown->shows(tab)) return shown->toFront();
    if (shown) shown->close();
    auto* panel = shown = new TweaksPanel(tab.window.app, tab);
    if (panel->open(L"Page Tweaks", 540, 760, true) || shown != panel) return;
    shown = nullptr;
    delete panel;
}

void closePageTweaksOfPrivate() { if (shown && shown->ofPrivate()) shown->close(); }
void pageTweaksGone(const Tab& tab) { if (shown && shown->of(tab)) shown->close(); }

double tweakTextFactor(const Tab& tab)
{
    if (tab.window.tor || tab.window.app.profile.pageTweaks.empty()) return 1;
    return tweakOf(tab.window.app, PageTweakHost(tab.record.url)).TextSize() / 100.;
}

void runSiteScript(Tab& tab)
{
    const auto request = ++tab.tweakRequest;
    tab.tweakError.clear();
    const auto host = PageTweakHost(tab.record.url);
    const auto source = TweakProgram(tweakOf(tab.window.app, host), host, tab.window.privateMode,
        tab.window.tor || tab.offTheRecord || tab.failed || tab.readerActive);
    if (!tab.page || source.empty()) return;
    auto done = [host, request](Tab& tab, std::optional<std::string> error) {
        if (request != tab.tweakRequest || host != PageTweakHost(tab.record.url)) return;
        tab.tweakError = error.value_or("Could not run this script in an isolated world.");
        if (shown && shown->shows(tab)) shown->report(tab.tweakError);
    };
    // askWorld falls back to the page in older engines. Never do that here.
    if (!ownWorlds()) return done(tab, std::nullopt);
    askWorld(tab, L"summit-site-script", source, std::move(done));
}

void pageTweaksArrived(Tab& tab)
{
    ++tab.tweakRequest;
    tab.tweakError.clear();
    if (shown && shown->of(tab)) {
        if (shown->shows(tab)) shown->arrived();
        else shown->close();
    }
    if (tab.window.tor) return;
    if (const auto factor = tweakTextFactor(tab); factor != tab.textFactor) tab.setZoom(tab.zoom);
    if (const auto host = PageTweakHost(tab.record.url); tab.window.app.profile.pageTweaks.contains(host)) run(tab, PageTweakScripts(tweakOf(tab.window.app, host)));
}
}
