#include "FilterLists.h"
#include "Browser.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "Preferences.h"
#include "core/ContentBlockerService.h"
#include "core/FilterListText.h"
#include <commctrl.h>
#include <commdlg.h>
#include <windowsx.h>

namespace summit::win {
namespace {
using filterlists::ListState;

// The service answers from its own thread, whenever a list arrived or was
// compiled: the dialogs look at it.
constexpr UINT kLook = 500;

void setText(HWND control, const std::wstring& text)
{
    if (windowText(control) != text) SetWindowTextW(control, text.c_str());
}

std::wstring statusNow() { return wide(DisplayText(filterlists::StatusText(ContentBlockerService::Shared().CurrentStatus()), 400)); }

class ListsDialog final : public PanelDialog {
    enum { Hint = 10, Lists, About, Origin, Update, Remove, UpdateAll, Address, Add, AddFile, Status };
    enum Column { Name, Kind, Rules, Updated };

    HWND create() override
    {
        add(L"STATIC", L"Each list says what to block. The check box, or the space bar, turns it on and off.", SS_NOPREFIX, Hint);
        add(L"STATIC", L"&Lists", 0, -1);
        const auto list = add(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, Lists);
        ListView_SetExtendedListViewStyle(list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        LVCOLUMNW column { LVCF_TEXT | LVCF_FMT };
        for (const auto& [name, format] : { std::pair(L"List", LVCFMT_LEFT), std::pair(L"Kind", LVCFMT_LEFT), std::pair(L"Rules", LVCFMT_RIGHT), std::pair(L"Updated", LVCFMT_LEFT) }) {
            column.pszText = const_cast<wchar_t*>(name);
            column.fmt = format;
            ListView_InsertColumn(list, column.iSubItem, &column);
            ++column.iSubItem;
        }
        add(L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS, About);
        add(L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS, Origin);
        add(L"BUTTON", L"&Update", WS_TABSTOP, Update);
        add(L"BUTTON", L"&Remove…", WS_TABSTOP, Remove);
        add(L"BUTTON", L"Update a&ll now", WS_TABSTOP, UpdateAll);
        add(L"STATIC", L"&Address of another list", 0, -1);
        const auto address = add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, Address, WS_EX_CLIENTEDGE);
        SendMessageW(address, EM_SETLIMITTEXT, 2048, 0);
        setCue(address, L"https://example.com/list.txt");
        add(L"BUTTON", L"A&dd", WS_TABSTOP, Add);
        add(L"BUTTON", L"Add from a &file…", WS_TABSTOP, AddFile);
        add(L"STATIC", L"", SS_NOPREFIX, Status);
        add(L"BUTTON", L"Close", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0); // Return comes to command()
        look();
        if (!shown.empty()) ListView_SetItemState(list, 0, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
        SetTimer(hwnd, 1, kLook, nullptr);
        return list;
    }

    const ListState* chosen() const
    {
        const int at = ListView_GetNextItem(item(Lists), -1, LVNI_SELECTED);
        return at >= 0 && at < int(shown.size()) ? &shown[size_t(at)] : nullptr;
    }

    // What the service has now, into the rows; they are made again when a list came or went.
    void look()
    {
        const auto list = item(Lists);
        auto now = filterlists::ByGroup(ContentBlockerService::Shared().Lists());
        // Click to load: Windows has nothing to click in place of the player.
        std::erase_if(now, [](const auto& state) { return state.list.name == contentblocker::kEmbedsList; });
        const bool same = std::ranges::equal(now, shown, {}, [](const auto& state) { return state.list.name; }, [](const auto& state) { return state.list.name; });
        auto keep = !select.empty() ? std::exchange(select, {}) : chosen() ? chosen()->list.name : std::string();
        const int before = std::max(0, ListView_GetNextItem(list, -1, LVNI_SELECTED));
        filling = true;
        if (!same) {
            SetWindowRedraw(list, FALSE);
            ListView_DeleteAllItems(list);
        }
        shown = std::move(now);
        for (int row = 0; row < int(shown.size()); ++row) {
            const auto& state = shown[size_t(row)];
            if (!same) {
                auto title = wide(DisplayText(filterlists::Title(state), 120));
                LVITEMW made { LVIF_TEXT, row };
                made.pszText = title.data();
                ListView_InsertItem(list, &made);
            }
            put(row, Name, wide(DisplayText(filterlists::Title(state), 120)));
            put(row, Kind, wide(filterlists::GroupTitle(state.list.category)));
            put(row, Rules, wide(filterlists::RulesText(state)));
            put(row, Updated, wide(DisplayText(filterlists::UpdatedText(state), 200)));
            if (bool(ListView_GetCheckState(list, row)) != state.enabled) ListView_SetCheckState(list, row, state.enabled);
        }
        if (!same) {
            int at = std::min(before, int(shown.size()) - 1);
            for (int row = 0; row < int(shown.size()); ++row) if (shown[size_t(row)].list.name == keep) at = row;
            if (at >= 0) {
                ListView_SetItemState(list, at, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
                ListView_EnsureVisible(list, at, FALSE);
            }
            SetWindowRedraw(list, TRUE);
            InvalidateRect(list, nullptr, TRUE);
        }
        filling = false;
        about();
    }
    void put(int row, int column, std::wstring text)
    {
        wchar_t old[256] {};
        ListView_GetItemText(item(Lists), row, column, old, int(std::size(old)));
        if (text.substr(0, 255) != old) ListView_SetItemText(item(Lists), row, column, text.data());
    }

    void about()
    {
        const auto status = ContentBlockerService::Shared().CurrentStatus();
        const auto* state = chosen();
        setText(item(About), state ? wide(DisplayText(filterlists::Details(*state), 400)) : L"");
        setText(item(Origin), state ? wide(DisplayText(filterlists::Origin(*state), 600)) : L"");
        setText(item(Status), problem.empty() ? statusNow() : problem);
        const bool busy = !status.activity.empty();
        enable(Update, !busy && state && filterlists::CanUpdate(*state));
        enable(UpdateAll, !busy);
        enable(Remove, state && filterlists::CanRemove(*state));
        enable(Add, !Trim(utf8(windowText(item(Address)))).empty());
    }
    // One that has the focus passes it on before it goes grey.
    void enable(int id, bool on)
    {
        if (bool(IsWindowEnabled(item(id))) == on) return;
        if (!on && GetFocus() == item(id)) SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(id == Add ? int(Address) : int(Lists))), TRUE);
        EnableWindow(item(id), on);
    }

    void timer(UINT_PTR) override { look(); }

    bool notify(const NMHDR& header) override
    {
        if (header.idFrom != Lists || header.code != LVN_ITEMCHANGED || filling) return false;
        const auto& change = reinterpret_cast<const NMLISTVIEW&>(header);
        if (!(change.uChanged & LVIF_STATE) || change.iItem < 0 || change.iItem >= int(shown.size())) return false;
        if ((change.uNewState ^ change.uOldState) & LVIS_STATEIMAGEMASK && change.uOldState & LVIS_STATEIMAGEMASK) {
            auto& state = shown[size_t(change.iItem)];
            state.enabled = ListView_GetCheckState(header.hwndFrom, change.iItem);
            problem.clear();
            ContentBlockerService::Shared().SetListEnabled(state.list.name, state.enabled);
        }
        about();
        return true;
    }

    void wrong(const std::string& text, HWND at)
    {
        problem = wide(text);
        about();
        sayProblem(item(Status), problem);
        MessageBeep(MB_ICONWARNING);
        SetFocus(at);
    }
    void added(const std::string& name)
    {
        select = name;
        problem.clear();
        look();
        SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(Lists)), TRUE);
    }

    void command(int id, int code) override
    {
        auto& service = ContentBlockerService::Shared();
        // Return in the address adds it.
        if (id == IDOK) id = GetFocus() == item(Address) ? int(Add) : 0;
        switch (id) {
        case Address:
            if (code != EN_CHANGE) return;
            problem.clear();
            about();
            break;
        case Add: {
            const auto address = Trim(utf8(windowText(item(Address))));
            if (address.empty()) return;
            std::string error;
            const auto name = service.AddList(address, error);
            if (name.empty()) return wrong(error.empty() ? "Summit cannot fetch a list from that address." : error, item(Address));
            SetWindowTextW(item(Address), L"");
            added(name);
            break;
        }
        case AddFile: {
            std::wstring path(32768, L'\0');
            OPENFILENAMEW panel { sizeof(panel) };
            panel.hwndOwner = hwnd;
            panel.lpstrTitle = L"Add a filter list or hosts file";
            panel.lpstrFilter = L"Text\0*.txt;hosts\0All files\0*.*\0";
            panel.lpstrFile = path.data();
            panel.nMaxFile = DWORD(path.size());
            panel.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_HIDEREADONLY;
            if (!GetOpenFileNameW(&panel)) return;
            std::string error;
            const auto name = service.AddListFile(fs::path(path.c_str()), error);
            if (name.empty()) return wrong(error.empty() ? "The file is not a filter list or hosts file." : error, item(AddFile));
            added(name);
            break;
        }
        case Update:
            if (const auto* state = chosen()) service.UpdateNow(state->list.name);
            problem.clear();
            look();
            break;
        case UpdateAll:
            service.UpdateNow();
            problem.clear();
            look();
            break;
        case Remove:
            if (const auto* state = chosen(); state && filterlists::CanRemove(*state)) {
                const auto name = state->list.name;
                if (!askQuestion(hwnd, L"Remove “" + wide(DisplayText(filterlists::Title(*state), 80)) + L"”?", L"Its rules no longer apply.", L"Remove")) return;
                service.RemoveList(name);
                problem.clear();
                look();
            }
            break;
        }
    }

    void layout(int width, int height) override
    {
        const int margin = px(16), gap = px(8), inside = width - 2 * margin, button = px(30), line = px(20);
        const auto list = item(Lists);
        const int close = height - margin - button, status = buttonWidth(IDCANCEL);
        place(IDCANCEL, width - margin - status, close, status, button);
        place(Status, margin, close, inside - status - gap, button);
        // Above it, from below.
        int y = close - px(14) - px(28);
        const int file = buttonWidth(AddFile), one = buttonWidth(Add);
        place(AddFile, width - margin - file, y - px(1), file, button);
        place(Add, width - margin - file - gap - one, y - px(1), one, button);
        place(Address, margin, y, inside - file - one - 2 * gap, px(28));
        y -= px(22);
        place(GetWindow(item(Address), GW_HWNDPREV), margin, y, inside, line);
        y -= px(12) + button;
        int x = margin;
        for (int id : { Update, Remove, UpdateAll }) {
            const int wide = buttonWidth(id);
            place(id, x, y, wide, button);
            x += wide + gap;
        }
        y -= px(6) + line;
        place(Origin, margin, y, inside, line);
        y -= line;
        place(About, margin, y, inside, line);
        y -= gap;
        const int label = px(40), hint = textHeight(font, windowText(item(Hint)), inside - label);
        place(GetWindow(list, GW_HWNDPREV), margin, margin, label, line);
        place(Hint, margin + label, margin, inside - label, hint);
        const int top = margin + std::max(line, hint) + px(4);
        place(Lists, margin, top, inside, y - top);
        // The rows came before it had a height.
        if (!std::exchange(placed, true)) ListView_EnsureVisible(list, 0, FALSE);
        const int room = inside - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi) - 2 * GetSystemMetricsForDpi(SM_CXBORDER, dpi), kind = px(110), rules = px(76), when = std::clamp(room / 4, px(90), px(200));
        ListView_SetColumnWidth(list, Name, std::max(px(140), room - kind - rules - when));
        ListView_SetColumnWidth(list, Kind, kind);
        ListView_SetColumnWidth(list, Rules, rules);
        ListView_SetColumnWidth(list, Updated, when);
    }

    std::vector<ListState> shown;
    std::string select; // the list to choose once it is there
    std::wstring problem;
    bool filling = false, placed = false;
};

// The field has Windows' ends of lines, the service one character.
std::wstring fielded(const std::string& text)
{
    std::wstring result;
    for (const auto unit : wide(text)) {
        if (unit == L'\r') continue;
        if (unit == L'\n') result += L'\r';
        result += unit;
    }
    return result;
}

class FiltersDialog final : public PanelDialog {
public:
    ~FiltersDialog() override
    {
        if (mono) DeleteObject(mono);
    }

private:
    enum { Text = 10, Count, Problems, Apply, Revert, Status };

    HWND create() override
    {
        add(L"STATIC", L"&Rules of your own, one per line, as in other blockers: ||ads.example^ or example.com##.banner", 0, -1);
        const auto text = add(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_NOHIDESEL, Text, WS_EX_CLIENTEDGE);
        SendMessageW(text, EM_SETLIMITTEXT, 0, 0);
        add(L"STATIC", L"", SS_NOPREFIX, Count);
        add(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, Problems);
        add(L"STATIC", L"", SS_NOPREFIX, Status);
        add(L"BUTTON", L"Re&vert", WS_TABSTOP, Revert);
        add(L"BUTTON", L"&Apply", WS_TABSTOP, Apply);
        add(L"BUTTON", L"Close", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        restyled();
        load();
        SetTimer(hwnd, 1, kLook, nullptr);
        return text;
    }
    void restyled() override
    {
        const auto old = mono;
        mono = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
        SendMessageW(item(Text), WM_SETFONT, reinterpret_cast<WPARAM>(mono), TRUE);
        if (old) DeleteObject(old);
    }

    std::string typed() const
    {
        auto text = utf8(windowText(item(Text)));
        std::erase(text, '\r');
        return text;
    }
    bool edited() const { return typed() != loaded; }

    void load()
    {
        loaded = ContentBlockerService::Shared().MyFilters();
        std::erase(loaded, '\r');
        SetWindowTextW(item(Text), fielded(loaded).c_str());
        check();
        state();
    }
    void check()
    {
        KillTimer(hwnd, 2);
        const auto text = typed();
        const auto found = ContentBlockerService::Problems(text);
        setText(item(Count), wide(filterlists::ProblemsTitle(text, found.size())));
        const auto list = item(Problems);
        const int was = ListBox_GetCurSel(list);
        SetWindowRedraw(list, FALSE);
        ListBox_ResetContent(list);
        lines.clear();
        for (const auto& [line, reason] : found) {
            ListBox_AddString(list, wide(DisplayText(filterlists::ProblemText(line, reason), 300)).c_str());
            lines.push_back(line);
        }
        if (was >= 0 && was < int(lines.size())) ListBox_SetCurSel(list, was);
        SetWindowRedraw(list, TRUE);
        InvalidateRect(list, nullptr, TRUE);
        if (lines.empty() && GetFocus() == list) SetFocus(item(Text));
        EnableWindow(list, !lines.empty());
    }
    void state()
    {
        const bool changed = edited();
        for (int id : { Apply, Revert }) {
            if (!changed && GetFocus() == item(id)) SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(Text)), TRUE);
            EnableWindow(item(id), changed);
        }
        setText(item(Status), changed ? L"Not applied yet." : statusNow());
    }
    void timer(UINT_PTR id) override
    {
        if (id == 2) return check();
        // A rule that came from elsewhere, while nothing was typed here.
        if (!edited()) {
            auto now = ContentBlockerService::Shared().MyFilters();
            std::erase(now, '\r');
            if (now != loaded) return load();
        }
        state();
    }
    void command(int id, int code) override
    {
        if (id == Text && code == EN_CHANGE) {
            SetTimer(hwnd, 2, 400, nullptr);
            state();
        } else if (id == Apply && edited()) {
            const auto text = typed();
            ContentBlockerService::Shared().SetMyFilters(text);
            loaded = text;
            check();
            state();
            sayProblem(item(Status), L"Applied. Pages use the rules from their next load.");
        } else if (id == Revert) load();
        else if (id == Problems && (code == LBN_SELCHANGE || code == LBN_DBLCLK)) show(code == LBN_DBLCLK);
        else if (id == IDOK && GetFocus() == item(Problems)) show(true);
    }
    // The line a problem is about.
    void show(bool go)
    {
        const int at = ListBox_GetCurSel(item(Problems));
        if (at < 0 || at >= int(lines.size())) return;
        const auto edit = item(Text);
        const auto start = SendMessageW(edit, EM_LINEINDEX, lines[size_t(at)] - 1, 0);
        if (start < 0) return;
        SendMessageW(edit, EM_SETSEL, start, start + SendMessageW(edit, EM_LINELENGTH, start, 0));
        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
        if (go) SetFocus(edit);
    }
    bool closing() override
    {
        return !edited() || askQuestion(hwnd, L"Discard your changes?", L"Your changes to My filters are not applied yet.", L"Discard");
    }

    void layout(int width, int height) override
    {
        const int margin = px(16), gap = px(8), inside = width - 2 * margin, button = px(30), line = px(20);
        int x = width - margin;
        const int close = height - margin - button;
        for (int id : { IDCANCEL, int(Apply), int(Revert) }) {
            const int wide = buttonWidth(id);
            place(id, x - wide, close, wide, button);
            x -= wide + gap;
        }
        place(Status, margin, close, x - margin, button);
        const int problems = std::clamp(height / 5, px(48), px(110)), below = close - px(12) - problems;
        place(Problems, margin, below, inside, problems);
        place(Count, margin, below - px(22), inside, line);
        const auto label = GetWindow(item(Text), GW_HWNDPREV);
        const int tall = textHeight(font, windowText(label), inside);
        place(label, margin, margin, inside, tall);
        const int top = margin + tall + px(4);
        place(Text, margin, top, inside, below - px(32) - top);
    }

    HFONT mono = nullptr;
    std::string loaded;
    std::vector<size_t> lines;
};

std::wstring lastStatus;
}

void showFilterLists(HWND over)
{
    ListsDialog().run(over, L"Filter lists", 760, 560, true);
    refreshPreferences();
}

void showMyFilters(HWND over)
{
    FiltersDialog().run(over, L"My filters", 700, 520, true);
    refreshPreferences();
}

std::optional<TranslationNotice> regionalNotice(const Window& window)
{
    auto& service = ContentBlockerService::Shared();
    static bool settled = false;
    if (settled || window.privateMode || !window.app.blockerStarted || !service.ListsReady() || service.CurrentLevel() == contentblocker::Level::Off) return std::nullopt;
    const auto lists = service.RegionalOffer();
    if (settled = lists.empty(); settled) return std::nullopt;
    wchar_t locale[LOCALE_NAME_MAX_LENGTH] {}, name[80] {};
    if (GetUserDefaultLocaleName(locale, int(std::size(locale)))) GetLocaleInfoEx(locale, LOCALE_SENGLISHLANGUAGENAME, name, int(std::size(name)));
    return TranslationNotice { filterlists::RegionalOfferText(lists, utf8(name)), { { filterlists::kRegionalYes, kRegionalOn }, { filterlists::kRegionalNo, kRegionalOff } } };
}

void regionalAnswer(bool accept)
{
    ContentBlockerService::Shared().AnswerRegionalOffer(accept);
    if (auto* app = Application::shared) for (auto& window : app->windows) {
        window->layout();
        window->invalidate();
    }
    refreshPreferences();
}

std::wstring blockerStatus()
{
    static UINT_PTR looking = 0;
    lastStatus = statusNow();
    if (!looking) looking = SetTimer(nullptr, 0, 1000, [](HWND, UINT, UINT_PTR id, DWORD) {
        const auto window = preferencesWindow();
        if (!window) {
            KillTimer(nullptr, id);
            looking = 0;
        } else if (IsWindowEnabled(window) && statusNow() != lastStatus) refreshPreferences();
    });
    return lastStatus;
}
}
