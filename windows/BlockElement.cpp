#include "Browser.h"
#include "MainThread.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "Script.h"
#include "core/BlockElement.h"
#include "core/ContentBlockerService.h"
#include <commctrl.h>
#include <uxtheme.h>
#include <windowsx.h>

// Block Element… of the page's menu (#907): the picker outlines what is under
// the pointer, a dialog asks for the rule. The rules of it are
// src/core/BlockElement.h. docs/windows.md.
namespace summit::win {
namespace {
constexpr const wchar_t* kWorld = L"summit-picker";

class RuleDialog;

// One pick at a time, for all windows.
struct Picking {
    int64_t tab = 0;
    uint64_t session = 0;
    std::string url;
    bool waiting = false;
    int looks = 0;
    UINT_PTR timer = 0;
    RuleDialog* dialog = nullptr;
    HWND hint = nullptr;
    POINT hintAt { };
} picking;
uint64_t sessions = 0;

// The tab that is picked in, while it still shows that page.
Tab* pickedTab()
{
    auto* tab = picking.tab ? tabWithID(picking.tab) : nullptr;
    return tab && tab->page && !tab->failed && tab->arrivedURL() == picking.url ? tab : nullptr;
}

void ask(Tab& tab, const std::string& script, std::function<void(const std::string&)> done)
{
    askWorld(tab, kWorld, script, [session = picking.session, done = std::move(done)](Tab&, std::optional<std::string> answer) {
        if (picking.session == session && picking.tab && done) done(answer.value_or(std::string()));
    });
}

// What to do, over the page's lower edge for as long as the person picks. (A bar
// of the window would move the page, and with it what is under the pointer.)
void showHint(Tab& tab)
{
    auto& window = tab.window;
    if (!picking.hint) {
        picking.hint = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX | TTS_NOFADE | TTS_NOANIMATE,
            0, 0, 0, 0, window.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!picking.hint) return;
        SetWindowTheme(picking.hint, window.dark ? L"DarkMode_Explorer" : nullptr, nullptr);
        SendMessageW(picking.hint, WM_SETFONT, reinterpret_cast<WPARAM>(window.font), 0);
    }
    auto text = wide(blockelement::kHint);
    TTTOOLINFOW tool { UINT(TTTOOLINFOW_V1_SIZE), TTF_TRACK | TTF_ABSOLUTE | TTF_TRANSPARENT, window.hwnd, 1, { }, nullptr, text.data() };
    RECT page { };
    GetWindowRect(tab.child, &page);
    // Not over another program's window.
    const bool shown = GetForegroundWindow() == window.hwnd && IsWindowVisible(tab.child);
    if (!SendMessageW(picking.hint, TTM_GETTOOLCOUNT, 0, 0)) {
        SendMessageW(picking.hint, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
    // Once the menu is gone and the page has the focus: a screen reader drops
    // what comes before that.
    if (++picking.looks == 5) window.announce(text);
    SendMessageW(picking.hint, TTM_SETMAXTIPWIDTH, 0, std::max<LONG>(window.px(120), page.right - page.left - window.px(40)));
    const auto size = SendMessageW(picking.hint, TTM_GETBUBBLESIZE, 0, reinterpret_cast<LPARAM>(&tool));
    const POINT at { (page.left + page.right - GET_X_LPARAM(size)) / 2, page.bottom - GET_Y_LPARAM(size) - window.px(12) };
    if (at.x != picking.hintAt.x || at.y != picking.hintAt.y) SendMessageW(picking.hint, TTM_TRACKPOSITION, 0, MAKELPARAM(at.x, at.y));
    picking.hintAt = at;
    if (shown != !!IsWindowVisible(picking.hint)) SendMessageW(picking.hint, TTM_TRACKACTIVATE, shown, reinterpret_cast<LPARAM>(&tool));
}

void hideHint()
{
    if (picking.hint) DestroyWindow(std::exchange(picking.hint, nullptr));
}

class RuleDialog final : public PanelDialog {
public:
    RuleDialog(std::string host, blockelement::State state) : host(std::move(host)), state(std::move(state)) { }
    ~RuleDialog() override { if (picking.dialog == this) picking.dialog = nullptr; }
    // The page went away.
    void gone() { finish(IDCANCEL); }
    std::string rule;

private:
    enum { Text = 10, Rules, Rule, Preview, Note };

    HWND create() override
    {
        picking.dialog = this;
        add(L"STATIC", L"Choose what the rule matches, or edit it. It goes to My filters (Preferences, Privacy), and can be taken out there.", SS_NOPREFIX, Text);
        add(L"STATIC", L"&Matches", 0, -1);
        const auto list = add(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_USETABSTOPS, Rules);
        for (const auto& [selector, count] : state.candidates)
            ListBox_AddString(list, (wide(DisplayText(selector, 200)) + L"  (" + wide(blockelement::CountText(count)) + L")").c_str());
        add(L"STATIC", L"&Rule", 0, -1);
        const auto field = add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, Rule, WS_EX_CLIENTEDGE);
        SendMessageW(field, EM_SETLIMITTEXT, 4000, 0);
        add(L"BUTTON", L"&Hide it on the page now", WS_TABSTOP | BS_AUTOCHECKBOX, Preview);
        add(L"STATIC", L"", SS_NOPREFIX, Note);
        add(L"BUTTON", L"&Create rule", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        ListBox_SetCurSel(list, 0);
        choose();
        EnableWindow(list, !state.candidates.empty());
        return state.candidates.empty() ? field : list;
    }
    void choose()
    {
        const int at = ListBox_GetCurSel(item(Rules));
        const auto selector = at >= 0 && at < int(state.candidates.size()) ? state.candidates[size_t(at)].first : std::string();
        SetWindowTextW(item(Rule), wide(blockelement::Rule(host, selector)).c_str());
    }
    std::string typed() const { return Trim(utf8(windowText(item(Rule)))); }

    void note(const std::string& text)
    {
        if (windowText(item(Note)) == wide(text)) return;
        SetWindowTextW(item(Note), wide(text).c_str());
        if (!text.empty()) sayProblem(item(Note), wide(text));
    }
    void changed()
    {
        const auto now = typed();
        const auto wrong = blockelement::Problem(now);
        EnableWindow(item(IDOK), wrong.empty());
        const auto selector = wrong.empty() && Button_GetCheck(item(Preview)) == BST_CHECKED ? blockelement::Selector(now) : std::string();
        auto idle = ContentBlockerService::Shared().CurrentLevel() == contentblocker::Level::Off
            ? std::string("Blocking is off (Preferences, Privacy): the rule counts once it is on.") : std::string();
        if (selector.empty()) note(!wrong.empty() ? wrong : idle);
        if (selector == shown) return;
        shown = selector;
        if (auto* tab = pickedTab()) ask(*tab, blockelement::PreviewScript(selector), [selector](const std::string& answer) {
            if (picking.dialog && !selector.empty() && picking.dialog->shown == selector) picking.dialog->note(blockelement::PreviewText(blockelement::ParsePreview(answer)));
        });
    }
    void command(int id, int code) override
    {
        if (id == Rules && code == LBN_SELCHANGE) choose();
        else if ((id == Rule && code == EN_CHANGE) || (id == Preview && code == BN_CLICKED)) changed();
        else if (id == IDOK) {
            if (const auto wrong = blockelement::Problem(typed()); !wrong.empty()) {
                SetWindowTextW(item(Note), wide(wrong).c_str());
                sayProblem(item(Note), wide(wrong));
                MessageBeep(MB_ICONWARNING);
                return SetFocus(item(Rule)), void();
            }
            rule = typed();
            finish(IDOK);
        }
    }
    void layout(int width, int height) override
    {
        const int margin = px(16), inside = width - 2 * margin, bottom = height - margin - px(30);
        const int intro = textHeight(font, windowText(item(Text)), inside);
        int y = margin;
        place(Text, margin, y, inside, intro);
        y += intro + px(10);
        place(GetWindow(item(Rules), GW_HWNDPREV), margin, y, inside, px(20));
        y += px(20);
        const int below = px(16) + px(28) + px(20) + px(10) + px(24) + px(4) + px(40);
        const int list = std::max(px(40), bottom - below - y);
        place(Rules, margin, y, inside, list);
        ListBox_SetHorizontalExtent(item(Rules), 0);
        y += list + px(8);
        place(GetWindow(item(Rule), GW_HWNDPREV), margin, y, inside, px(20));
        y += px(20);
        place(Rule, margin, y, inside, px(28));
        y += px(28) + px(10);
        place(Preview, margin, y, inside, px(24));
        y += px(28);
        place(Note, margin, y, inside, std::max(0, bottom - px(6) - y));
        const int cancel = buttonWidth(IDCANCEL), ok = buttonWidth(IDOK);
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(30));
        place(IDOK, width - margin - cancel - px(8) - ok, bottom, ok, px(30));
    }

    std::string host, shown;
    blockelement::State state;
};

void stop(bool inPage, const std::string& keep = {})
{
    if (!picking.tab) return;
    auto* tab = pickedTab();
    if (inPage && tab) askWorld(*tab, kWorld, blockelement::FinishScript(keep), {});
    if (picking.timer) KillTimer(nullptr, picking.timer);
    hideHint();
    auto* dialog = picking.dialog;
    picking = {};
    if (dialog) dialog->gone();
}

void picked(Tab& tab, blockelement::State state)
{
    const auto session = picking.session;
    RuleDialog dialog(blockelement::RuleHost(picking.url), std::move(state));
    hideHint();
    const bool create = dialog.run(tab.window.hwnd, L"Block Element", 480, 380, true) == IDOK;
    if (picking.session != session || !picking.tab) return;
    std::string keep;
    if (create) {
        if (ContentBlockerService::Shared().AddMyFilter(dialog.rule)) {
            if (blockelement::AppliesTo(dialog.rule, blockelement::RuleHost(picking.url))) keep = blockelement::Selector(dialog.rule);
            if (auto* now = pickedTab()) now->window.showToast(L"The rule is in My filters");
        } else if (auto* now = pickedTab()) now->window.showToast(L"The rule could not be saved");
    }
    auto* shown = pickedTab();
    if (shown) askWorld(*shown, kWorld, blockelement::FinishScript(keep), {});
    if (picking.timer) KillTimer(nullptr, picking.timer);
    picking = {};
}

void look()
{
    auto* tab = pickedTab();
    // Another page, a closed or crashed tab.
    if (!tab) return stop(false);
    // Another tab was chosen while picking.
    if (!picking.dialog && tab->window.tab() != tab) return stop(true);
    if (!picking.dialog) showHint(*tab);
    if (picking.waiting) return;
    picking.waiting = true;
    ask(*tab, blockelement::StateScript(), [](const std::string& answer) {
        picking.waiting = false;
        auto state = blockelement::ParseState(answer);
        // Escape in the page.
        if (state.state == blockelement::State::Cancelled) return stop(false);
        if (state.state != blockelement::State::Picked || picking.dialog) return;
        // Not from inside the engine's call.
        onMain([session = picking.session, state = std::move(state)]() mutable {
            if (picking.session == session && picking.tab && !picking.dialog)
                if (auto* tab = pickedTab()) picked(*tab, std::move(state));
        });
    });
}
}

bool canBlockElement(const Tab& tab)
{
    // Never in the page's own world, where the page could answer.
    return tab.page && !tab.failed && ownWorlds() && (tab.arrivedURL().starts_with("https:") || tab.arrivedURL().starts_with("http:"));
}

// at: in the pixels of the page's window.
void blockElement(Tab& tab, POINT at)
{
    stop(true);
    static const auto source = ContentBlockerService::Shared().BuiltInText("picker");
    if (source.empty() || !canBlockElement(tab)) return;
    picking.tab = tab.id;
    picking.session = ++sessions;
    picking.url = tab.arrivedURL();
    picking.waiting = true;
    const double scale = (tab.window.app.profile.zoomTextOnly ? 1 : tab.zoom) * tab.window.dpi / 96.;
    SetFocus(tab.child);
    ask(tab, blockelement::StartScript(source, at.x / scale, at.y / scale), [](const std::string& answer) {
        picking.waiting = false;
        if (blockelement::Started(answer)) return;
        auto* tab = pickedTab();
        stop(false);
        if (tab) tab->window.showToast(wide(blockelement::kCannot));
    });
    showHint(tab);
    picking.timer = SetTimer(nullptr, 0, 150, [](HWND, UINT, UINT_PTR, DWORD) { look(); });
}
}
