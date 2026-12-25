#include "Browser.h"
#include "DialogLook.h"
#include "core/InternalPages.h"
#include <commctrl.h>

namespace summit::win {
namespace {
constexpr UINT_PTR filterTimer = 1;
enum { Search = 310, Results, Count, Newer, Older };

std::string lower(const std::string& text)
{
    auto value = wide(text);
    if (!value.empty()) CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    return utf8(value);
}

// As the person writes dates and times.
std::wstring visitTime(int64_t seconds)
{
    const auto ticks = uint64_t(seconds + 11644473600) * 10000000;
    const FILETIME time { DWORD(ticks), DWORD(ticks >> 32) };
    SYSTEMTIME utc, here;
    if (!FileTimeToSystemTime(&time, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &here)) return {};
    wchar_t day[80] {}, clock[40] {};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &here, nullptr, day, int(std::size(day)), nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &here, nullptr, clock, int(std::size(clock)));
    return std::wstring(day) + L" " + clock;
}

struct History {
    Profile& profile;
    HistoryPage page;
    std::string chosen;
    bool filtering = false;

    void show(HWND dialog, size_t offset)
    {
        filtering = false;
        KillTimer(dialog, filterTimer);
        page = SelectHistoryPage(profile.history, {offset, utf8(windowText(GetDlgItem(dialog, Search)))}, lower);
        HWND list = GetDlgItem(dialog, Results);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list);
        int index = 0;
        for (const auto& row : page.rows) {
            auto when = row.visited > 0 ? visitTime(row.visited) : std::wstring();
            auto title = label(row);
            auto url = wide(DisplayText(row.url, 512));
            LVITEMW item {};
            item.mask = LVIF_TEXT;
            item.iItem = index;
            item.pszText = when.data();
            ListView_InsertItem(list, &item);
            ListView_SetItemText(list, index, 1, title.data());
            ListView_SetItemText(list, index, 2, url.data());
            ++index;
        }
        ListView_SetItemState(list, 0, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        auto end = page.start + page.rows.size();
        auto count = page.total ? std::to_wstring(page.start + 1) + L"–" + std::to_wstring(end)
            + L" of " + std::to_wstring(page.total) : L"No visits found";
        SetDlgItemTextW(dialog, Count, count.c_str());
        EnableWindow(GetDlgItem(dialog, Newer), page.start > 0);
        EnableWindow(GetDlgItem(dialog, Older), end < page.total);
        EnableWindow(GetDlgItem(dialog, IDOK), !page.rows.empty());
    }

    static INT_PTR CALLBACK proc(HWND dialog, UINT msg, WPARAM w, LPARAM l)
    {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(dialog, DWLP_USER, l);
            HWND list = GetDlgItem(dialog, Results);
            SendDlgItemMessageW(dialog, Search, EM_SETLIMITTEXT, 1024, 0);
            ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
            RECT r {};
            GetClientRect(list, &r);
            int width = r.right - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(list));
            auto column = [&](int index, const wchar_t* name, int percent) {
                LVCOLUMNW info {};
                info.mask = LVCF_WIDTH | LVCF_TEXT;
                info.cx = width * percent / 100;
                info.pszText = const_cast<wchar_t*>(name);
                ListView_InsertColumn(list, index, &info);
            };
            column(0, L"Visited", 22);
            column(1, L"Page", 34);
            column(2, L"Address", 44);
            followTheme(dialog);
            reinterpret_cast<History*>(l)->show(dialog, 0);
            return TRUE;
        }
        auto* data = reinterpret_cast<History*>(GetWindowLongPtrW(dialog, DWLP_USER));
        if (!data) return FALSE;
        if (msg == WM_TIMER && w == filterTimer) {
            data->show(dialog, 0);
            return TRUE;
        }
        if (msg == WM_NOTIFY && reinterpret_cast<NMHDR*>(l)->idFrom == Results
            && reinterpret_cast<NMHDR*>(l)->code == NM_DBLCLK) {
            if (reinterpret_cast<NMITEMACTIVATE*>(l)->iItem >= 0)
                SendMessageW(dialog, WM_COMMAND, IDOK, 0);
            return TRUE;
        }
        if (msg != WM_COMMAND) return FALSE;
        switch (LOWORD(w)) {
        case Search:
            // Don't rescan the entire profile for each keystroke. Enter
            // before the timer fires should always use the latest query.
            if (HIWORD(w) == EN_CHANGE) {
                EnableWindow(GetDlgItem(dialog, IDOK), TRUE);
                EnableWindow(GetDlgItem(dialog, Newer), FALSE);
                EnableWindow(GetDlgItem(dialog, Older), FALSE);
                data->filtering = true;
                if (!SetTimer(dialog, filterTimer, 150, nullptr)) data->show(dialog, 0);
            }
            break;
        case Newer: data->show(dialog, data->page.start >= kHistoryPageSize ? data->page.start - kHistoryPageSize : 0); break;
        case Older: data->show(dialog, data->page.start + kHistoryPageSize); break;
        case IDOK: {
            if (data->filtering) data->show(dialog, 0);
            int index = ListView_GetNextItem(GetDlgItem(dialog, Results), -1, LVNI_SELECTED);
            if (index < 0 || static_cast<size_t>(index) >= data->page.rows.size()) break;
            data->chosen = WebActionURL(data->page.rows[index].url);
            if (!data->chosen.empty()) EndDialog(dialog, IDOK);
            break;
        }
        case IDCANCEL: EndDialog(dialog, IDCANCEL); break;
        default: return FALSE;
        }
        return TRUE;
    }
};
}

void Window::showHistory()
{
    dismiss();
    History history {app.profile};
    if (DialogBoxParamW(nullptr, MAKEINTRESOURCEW(102), hwnd, History::proc, reinterpret_cast<LPARAM>(&history)) == IDOK)
        navigate(std::move(history.chosen));
}
} // namespace summit::win
