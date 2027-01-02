#include "DeviceTabs.h"
#include "PanelDialog.h"
#include "Sync.h"
#include "core/CloudSync.h"
#include <commctrl.h>
#include <shellapi.h>
#include <windowsx.h>
#include <ctime>
#include <set>

namespace summit::win {
namespace {

std::vector<sync::DeviceTabs> devices(const Application& app)
{
    return syncsTabs(app) ? app.sync->service().Devices() : std::vector<sync::DeviceTabs>();
}

std::wstring lower(std::wstring text)
{
    if (!text.empty()) CharLowerBuffW(text.data(), DWORD(text.size()));
    return text;
}

std::wstring shown(const std::string& text, size_t limit = 300) { return wide(DisplayText(text, limit)); }

// ---- The window ----

class DeviceTabsDialog final : public PanelDialog {
public:
    explicit DeviceTabsDialog(Application& app) : app(app) { }
    std::string chosen;
    bool settings = false;

private:
    enum { Search = 10, List, Note, Remove, Settings };
    struct Row {
        std::string device, url; // no url: the device itself
        std::wstring title, detail;
    };

    HWND create() override
    {
        add(L"STATIC", L"&Search tabs", 0, -1);
        auto search = add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, Search, WS_EX_CLIENTEDGE);
        SendMessageW(search, EM_SETLIMITTEXT, 512, 0);
        SetWindowSubclass(search, searchProc, 1, reinterpret_cast<DWORD_PTR>(this));
        add(L"STATIC", L"", SS_NOPREFIX | SS_CENTER, Note);
        add(L"LISTBOX", L"Tabs from other devices", WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, List);
        add(L"BUTTON", L"&Remove from list", WS_TABSTOP, Remove);
        add(L"BUTTON", L"Sync se&ttings", WS_TABSTOP, Settings);
        add(L"BUTTON", L"&Open", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Close", WS_TABSTOP, IDCANCEL);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        restyled();
        fill(true);
        SetTimer(hwnd, 1, 1000, nullptr);
        return item(!syncsTabs(app) ? Settings : IsWindowEnabled(search) ? Search : IDCANCEL);
    }

    void restyled() override { SendMessageW(item(List), LB_SETITEMHEIGHT, 0, px(44)); }

    void layout(int width, int height) override
    {
        const int margin = px(14), line = px(28), bottom = height - margin - px(30);
        const int label = px(84);
        place(GetWindow(item(Search), GW_HWNDPREV), margin, margin + px(5), label, px(20));
        place(Search, margin + label, margin, width - 2 * margin - label, line);
        const int top = margin + line + px(12);
        place(List, margin, top, width - 2 * margin, bottom - px(12) - top);
        const auto note = windowText(item(Note));
        place(Note, margin + px(20), top + px(56), width - 2 * margin - px(40), textHeight(font, note, width - 2 * margin - px(40)) + px(2));
        const int close = buttonWidth(IDCANCEL), open = buttonWidth(IDOK);
        place(IDCANCEL, width - margin - close, bottom, close, px(30));
        place(IDOK, width - margin - close - px(8) - open, bottom, open, px(30));
        place(Remove, margin, bottom, buttonWidth(Remove), px(30));
        place(Settings, margin, bottom, buttonWidth(Settings), px(30));
    }

    void fill(bool always = false)
    {
        const bool on = syncsTabs(app);
        auto now = devices(app);
        const auto wanted = lower(windowText(item(Search)));
        const auto minute = std::time(nullptr) / 60;
        if (!always && on == wasOn && now == known && wanted == filter && minute == age) return;
        const auto kept = selected();
        const int top = ListBox_GetTopIndex(item(List));
        const bool same = wanted == filter;
        known = std::move(now);
        wasOn = on;
        filter = wanted;
        age = minute;
        rows.clear();
        for (const auto& device : known) {
            std::vector<Row> tabs;
            for (const auto& tab : device.tabs) {
                Row row { device.id, tab.url, shown(tab.title.empty() ? ShortAddress(tab.url) : tab.title), shown(ShortAddress(tab.url)) };
                if (filter.empty() || lower(row.title).find(filter) != std::wstring::npos || lower(shown(tab.url, 2048)).find(filter) != std::wstring::npos)
                    tabs.push_back(std::move(row));
            }
            if (!filter.empty() && tabs.empty()) continue;
            rows.push_back({ device.id, {}, shown(device.name, 80), wide(sync::DeviceDetail(device, std::time(nullptr)) + (device.tabs.empty() ? " · No open tabs" : "")) });
            rows.insert(rows.end(), std::make_move_iterator(tabs.begin()), std::make_move_iterator(tabs.end()));
        }
        auto list = item(List);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListBox_ResetContent(list);
        int choose = -1;
        for (size_t i = 0; i < rows.size(); ++i) {
            ListBox_AddString(list, (rows[i].title + L", " + rows[i].detail).c_str());
            if (choose < 0 && !rows[i].url.empty()) choose = int(i);
        }
        if (same && kept)
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].device == kept->device && rows[i].url == kept->url) {
                    choose = int(i);
                    break;
                }
        ListBox_SetCurSel(list, choose < 0 && !rows.empty() ? 0 : choose);
        if (same) ListBox_SetTopIndex(list, top);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);

        const std::wstring note = !on ? L"Open tabs are not synced.\n\nSet up or unlock Summit Sync and turn on “Open tabs” to see the tabs of your other devices and to send tabs to them."
            : known.empty() ? L"No other devices yet.\n\nTurn on “Open tabs” in Summit Sync on your other devices. Their tabs show here after both have synced."
            : rows.empty() ? L"No tabs found." : L"";
        SetWindowTextW(item(Note), note.c_str());
        auto show = [&](int id, bool visible) { ShowWindow(item(id), visible ? SW_SHOWNA : SW_HIDE); };
        // Never leave the focus on what is hidden or cannot be used.
        const int before = GetDlgCtrlID(GetFocus());
        show(Note, !note.empty());
        show(List, !rows.empty());
        show(Remove, on);
        show(Settings, !on);
        EnableWindow(item(Search), on && !known.empty());
        changed();
        const auto focus = GetFocus();
        if (before && (!focus || !IsWindowVisible(focus) || !IsWindowEnabled(focus)))
            SendMessageW(hwnd, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(item(!on ? Settings : IsWindowEnabled(item(Search)) ? Search : IDCANCEL)), TRUE);
        relayout();
    }

    const Row* selected() const
    {
        const int at = ListBox_GetCurSel(item(List));
        return at >= 0 && size_t(at) < rows.size() ? &rows[size_t(at)] : nullptr;
    }

    void changed()
    {
        const auto* row = selected();
        EnableWindow(item(IDOK), row && !row->url.empty());
        EnableWindow(item(Remove), row != nullptr);
    }

    void command(int id, int code) override
    {
        const auto* row = selected();
        if (id == Search && code == EN_CHANGE) fill();
        else if (id == List && code == LBN_SELCHANGE) changed();
        else if (id == Settings) {
            settings = true;
            finish(IDOK);
        } else if (id == Remove && row) {
            if (app.sync) app.sync->service().ForgetDevice(std::string(row->device));
            fill(true);
        } else if ((id == IDOK || (id == List && code == LBN_DBLCLK)) && row && !row->url.empty()) {
            chosen = row->url;
            finish(IDOK);
        }
    }

    void timer(UINT_PTR) override { fill(); }

    void draw(const DRAWITEMSTRUCT& item) override
    {
        const Painter painter { item.hDC };
        const bool picked = item.itemState & ODS_SELECTED;
        painter.fill(item.rcItem, picked ? color.chosen : color.field);
        if (item.itemID >= rows.size()) return;
        const auto& row = rows[item.itemID];
        const bool device = row.url.empty();
        const auto ink = picked ? color.chosenInk : color.ink, soft = picked ? color.chosenInk : color.soft;
        RECT text = item.rcItem;
        text.left += px(device ? 10 : 24);
        text.right -= px(10);
        SetBkMode(item.hDC, TRANSPARENT);
        painter.text({ text.left, text.top + px(4), text.right, text.top + px(23) }, device ? bold : font, ink, row.title.c_str(), DT_LEFT);
        painter.text({ text.left, text.top + px(22), text.right, text.top + px(40) }, small, soft, row.detail.c_str(), DT_LEFT);
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) DrawFocusRect(item.hDC, &item.rcItem);
    }

    // The arrow keys move in the list while one types.
    static LRESULT CALLBACK searchProc(HWND edit, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
    {
        auto& self = *reinterpret_cast<DeviceTabsDialog*>(data);
        if (message == WM_NCDESTROY) RemoveWindowSubclass(edit, searchProc, id);
        if (message == WM_KEYDOWN && (w == VK_UP || w == VK_DOWN || w == VK_PRIOR || w == VK_NEXT)) {
            SendMessageW(self.item(List), message, w, l);
            self.changed();
            return 0;
        }
        return DefSubclassProc(edit, message, w, l);
    }

    Application& app;
    std::vector<sync::DeviceTabs> known;
    std::vector<Row> rows;
    std::wstring filter;
    bool wasOn = false;
    int64_t age = 0;
};

// ---- A notification while no ordinary window is open ----

// Windows shows one for an icon in the notification area. The icon stays, for
// who was away, until it is clicked or what it says is no more.
constexpr UINT trayMessage = WM_APP + 1;
HWND tray = nullptr;
std::function<void()> trayClicked;
bool trayForTabs = false;

}

void removeNotification()
{
    if (!tray) return;
    NOTIFYICONDATAW icon { sizeof(icon) };
    icon.hWnd = tray;
    icon.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &icon);
    DestroyWindow(std::exchange(tray, nullptr));
    trayForTabs = false;
}

namespace {

LRESULT CALLBACK trayProc(HWND hwnd, UINT message, WPARAM w, LPARAM l)
{
    if (message != trayMessage) return DefWindowProcW(hwnd, message, w, l);
    const auto event = LOWORD(l);
    if (event == NIN_BALLOONUSERCLICK || event == WM_LBUTTONUP) {
        removeNotification();
        if (auto action = std::exchange(trayClicked, {}); action && Application::shared) action();
    }
    return 0;
}

}

void showNotification(const wchar_t* title, const std::wstring& text, std::function<void()> action)
{
    static bool registered = false;
    const auto instance = GetModuleHandleW(nullptr);
    if (!std::exchange(registered, true)) {
        WNDCLASSEXW type { sizeof(type) };
        type.hInstance = instance;
        type.lpfnWndProc = trayProc;
        type.lpszClassName = L"SummitNotification";
        RegisterClassExW(&type);
    }
    removeNotification();
    trayClicked = std::move(action);
    tray = CreateWindowExW(0, L"SummitNotification", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    NOTIFYICONDATAW icon { sizeof(icon) };
    icon.hWnd = tray;
    icon.uID = 1;
    icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_INFO;
    icon.uCallbackMessage = trayMessage;
    icon.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    lstrcpynW(icon.szTip, text.c_str(), int(std::size(icon.szTip)));
    lstrcpynW(icon.szInfoTitle, title, int(std::size(icon.szInfoTitle)));
    lstrcpynW(icon.szInfo, text.c_str(), int(std::size(icon.szInfo)));
    icon.dwInfoFlags = NIIF_USER;
    if (!Shell_NotifyIconW(NIM_ADD, &icon)) removeNotification();
}

namespace {

bool clicked = false; // the notification: the new window shows the tab

void notifyTabs(const wchar_t* title, const std::wstring& text)
{
    showNotification(title, text, [] {
        auto* app = Application::shared;
        if (app->profile.sentTabs.empty()) return;
        // A new ordinary window opens them itself.
        clicked = true;
        if (const auto* window = app->open(false)) SetForegroundWindow(window->hwnd);
        clicked = false;
    });
    trayForTabs = tray;
}

std::vector<std::string> sendTargets; // the main menu's, while it is open

} // namespace

std::vector<sync::SyncedTab> tabsForSync(const Application& app)
{
    std::vector<sync::SyncedTab> tabs;
    for (const auto& window : app.windows) {
        if (window->privateMode || window->tor || window->closing) continue;
        for (const auto& tab : window->tabs)
            if (const auto page = tab->answeredPage(); !page.url.empty() && !tab->containerMissing() && !app.hasOwnHistory(tab->container)) tabs.push_back({ page.url, page.title, tab->lastUsed });
    }
    return tabs;
}

bool syncsTabs(const Application& app)
{
    if (!app.sync) return false;
    const auto status = app.sync->service().GetStatus();
    return status.connected && !status.locked && (status.categories & sync::Tabs);
}

void showDeviceTabs(Window& window)
{
    auto& app = window.app;
    if (window.privateMode) {
        window.showToast(L"Not in private windows.");
        return;
    }
    DeviceTabsDialog dialog(app);
    const auto handle = window.hwnd;
    if (dialog.run(handle, L"Tabs from other devices", 520, 520, true) != IDOK) return;
    // The dialog's loop may have closed the window.
    for (const auto& one : app.windows) {
        if (one->hwnd != handle || one->closing) continue;
        if (dialog.settings) {
            if (app.sync) app.sync->settings(handle);
        } else if (sync::CanSendTab(dialog.chosen)) one->open({ dialog.chosen });
        return;
    }
}

bool canSendToDevice(const Window& window, const std::string& url)
{
    return !window.privateMode && !window.tor && sync::CanSendTab(url) && !devices(window.app).empty();
}

void sendMenu(PopupMenu& menu, Window& window, const std::string& label, const std::string& url, const std::string& title)
{
    if (!canSendToDevice(window, url)) return;
    auto sub = menu.sub(wide(label));
    for (const auto& device : devices(window.app))
        sub.add(PopupMenu::plain(shown(device.name)), [&window, id = device.id, url, title] { sendTab(window, id, url, title); });
}

void appendSendMenu(HMENU menu, Window& window)
{
    sendTargets.clear();
    const auto* tab = window.tab();
    auto sub = CreatePopupMenu();
    if (tab && canSendToDevice(window, tab->record.url))
        for (const auto& device : devices(window.app)) {
            if (sendTargets.size() >= SendToDeviceLimit) break;
            AppendMenuW(sub, MF_STRING, SendToDevice + sendTargets.size(), PopupMenu::plain(shown(device.name)).c_str());
            sendTargets.push_back(device.id);
        }
    AppendMenuW(menu, MF_POPUP | (sendTargets.empty() ? MF_GRAYED : 0), reinterpret_cast<UINT_PTR>(sub), L"&Send to device");
}

void sendChosen(Window& window, unsigned index)
{
    const auto targets = std::exchange(sendTargets, {});
    if (index < targets.size() && window.tab()) sendTab(window, targets[index], window.tab()->record.url, window.tab()->record.title);
}

void sendTab(Window& window, const std::string& device, const std::string& url, const std::string& title)
{
    if (!canSendToDevice(window, url)) return;
    std::string name;
    for (const auto& other : devices(window.app)) if (other.id == device) name = other.name;
    const auto wrong = window.app.sync->service().SendTab(device, url, title);
    window.app.setSyncTimer(USER_TIMER_MINIMUM);
    window.showToast(wrong.empty() ? L"Sending to " + shown(name, 60) + L"." : wide(wrong));
}

void takeSentTabs(Application& app)
{
    if (app.profile.sentTabs.empty() && trayForTabs) removeNotification();
    if (app.profile.sentTabs.empty() || openSentTabs(app)) return;
    // Only private windows are open. A click opens them, as does the next
    // window, also after a restart.
    static std::set<std::string> announced;
    bool fresh = false;
    for (const auto& sent : app.profile.sentTabs) fresh |= announced.insert(sent.id).second;
    if (fresh && app.writable) notifyTabs(app.profile.sentTabs.size() > 1 ? L"Tabs sent to this device" : L"Tab sent to this device",
        shown(sync::ArrivalText(app.profile.sentTabs), 200));
}

bool openSentTabs(Application& app, Window* target)
{
    const bool show = clicked;
    // Without a profile that can be saved they would open every time.
    if (app.profile.sentTabs.empty() || !app.writable || app.restoring) return false;
    auto ordinary = [](const Window& window) { return !window.privateMode && !window.tor && !window.closing; };
    // The one last in front.
    for (auto hwnd = GetTopWindow(nullptr); hwnd && !target; hwnd = GetWindow(hwnd, GW_HWNDNEXT))
        for (const auto& window : app.windows)
            if (window->hwnd == hwnd && ordinary(*window)) target = window.get();
    if (!target || !ordinary(*target)) return false;
    if (trayForTabs) removeNotification();
    const auto tabs = app.profile.sentTabs;
    int64_t first = 0;
    for (const auto& sent : tabs) {
        // Asked again here: what another device wrote is not trusted.
        if (!app.profile.SentTabOpened(sent.id) || !sync::CanSendTab(sent.url)) continue;
        PageRecord page;
        page.url = sent.url;
        page.title = sent.title;
        target->open(std::move(page), false);
        // The newest has the highest id, wherever it went in the strip.
        if (!first) first = (*std::ranges::max_element(target->tabs, {}, [](const auto& tab) { return tab->id; }))->id;
    }
    // The open tabs and that they no longer wait, in one save.
    app.save();
    if (!first) return true;
    if (show) {
        target->selectTab(first);
        if (tabs.size() > 1) target->showToast(shown(sync::ArrivalText(tabs), 200));
    } else target->showToast(shown(sync::ArrivalText(tabs), 200), tabs.size() > 1 ? L"Show first tab" : L"Show tab", [target, first] { target->selectTab(first); });
    return true;
}

} // namespace summit::win
