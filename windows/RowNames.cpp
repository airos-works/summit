#include "Browser.h"
#include "MainThread.h"
#include "TabCards.h"
#include "core/TabOrganizer.h"
#include <commctrl.h>

// The name of a tab, a pin, a folder or a group is typed in its row (#1359):
// F2, or a double click on the name of one that is not an ordinary tab. Enter
// and leaving the field keep it, Escape does not, as in Explorer.
// docs/windows.md.
namespace summit::win {
namespace {
constexpr UINT kEnd = WM_APP + 1;

LRESULT CALLBACK nameProc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
{
    auto& window = *reinterpret_cast<Window*>(data);
    switch (message) {
    case WM_KILLFOCUS: PostMessageW(hwnd, kEnd, 0, 0); break; // not inside its own message
    case kEnd: window.endRowName(true); return 0;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, nameProc, 1);
        if (window.rowName == hwnd) window.rowName = nullptr;
        break;
    }
    return DefSubclassProc(hwnd, message, w, l);
}
}

// Where the name of a row is: empty where it has none, as an icon.
RECT Window::nameRect(const StripItem& item) const
{
    const auto* row = item.pin < 0 ? nullptr : &pinItems[size_t(item.pin)];
    const auto* entry = item.key > 0 ? strip.Find(item.key) : nullptr;
    const auto& area = item.rect;
    RECT name {};
    if ((vertical() && app.profile.verticalTabsCollapsed) || item.key == morePins) return {};
    if (row) {
        if (!vertical() || row->space == kFavorites) return {};
        name = { area.left + px(30), area.top, area.right - px(row->folder ? 30 : 8), area.bottom };
    } else if (item.group()) name = { area.left + px(vertical() ? 24 : 6), area.top, area.right - px(vertical() ? 4 : 3), area.bottom };
    else if (entry && !entry->pinned) name = { area.left + px(entry->group && vertical() ? 34 : 30), area.top, area.right - px(29), area.bottom };
    for (const auto& mark : { item.close, item.audio }) if (!IsRectEmpty(&mark)) name.right = std::min(name.right, mark.left);
    if (name.right - name.left < px(60)) return {};
    const int middle = (area.top + area.bottom) / 2;
    name.top = middle - px(12);
    name.bottom = middle + px(12);
    return name;
}

bool Window::nameRow(int64_t key, bool keyboard)
{
    endRowName(true);
    revealRow(key);
    const auto item = std::ranges::find(stripItems, key, &StripItem::key);
    if (fullscreen || item == stripItems.end()) return false;
    if (const auto area = nameRect(*item); IsRectEmpty(&area)) return false;
    std::wstring now;
    const auto* shown = findTab(key);
    if (const auto pin = pinAt(key); !pin.empty() && (!shown || mayPin(*shown))) now = wide(PinLabel(app.profile.pins.at(pin)));
    if (const auto* group = key < 0 ? strip.FindGroup(-key) : nullptr) now = wide(group->title);
    else if (shown) now = label(*shown);
    closeCard();
    dismiss();
    needBars();
    rowName = CreateWindowExW(0, L"EDIT", now.c_str(), WS_CHILD | WS_CLIPSIBLINGS | ES_AUTOHSCROLL, 0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!rowName) return false;
    rowNamed = key;
    rowNameKeys = keyboard;
    SetWindowSubclass(rowName, nameProc, 1, DWORD_PTR(this));
    SendMessageW(rowName, WM_SETFONT, WPARAM(smallFont), FALSE);
    SendMessageW(rowName, EM_SETLIMITTEXT, kMaxTabName, 0);
    accessibleName(rowName, key > 0 ? L"Tab name" : pinAt(key).empty() ? L"Group name" : L"Folder name");
    placeRowName();
    SendMessageW(rowName, EM_SETSEL, 0, -1); // with its size: it scrolls to the caret
    ShowWindow(rowName, SW_SHOW);
    SetFocus(rowName);
    invalidate();
    return true;
}

// The row moved. Where it is no longer in sight the name is kept.
void Window::placeRowName()
{
    if (!rowName) return;
    const auto item = std::ranges::find(stripItems, rowNamed, &StripItem::key);
    auto area = item == stripItems.end() ? RECT {} : nameRect(*item);
    if (IsRectEmpty(&area) || area.top < stripRect.top || area.bottom > stripRect.bottom || area.left < stripRect.left || area.right > stripRect.right) {
        PostMessageW(rowName, kEnd, 0, 0);
        return;
    }
    TEXTMETRICW metrics {};
    const auto dc = GetDC(rowName);
    const auto old = SelectObject(dc, smallFont);
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    ReleaseDC(rowName, dc);
    const int top = (area.top + area.bottom - metrics.tmHeight) / 2;
    MoveWindow(rowName, area.left + px(4), top, area.right - area.left - px(8), metrics.tmHeight, TRUE);
}

// Every key is the field's own: none is a command of the window meanwhile.
bool Window::rowNameKey(const MSG& msg)
{
    if (msg.message != WM_KEYDOWN) return false;
    if (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE || msg.wParam == VK_TAB) {
        endRowName(msg.wParam != VK_ESCAPE);
        return true;
    }
    if (msg.wParam == 'A' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
        SendMessageW(rowName, EM_SETSEL, 0, -1);
        return true;
    }
    return false;
}

void Window::endRowName(bool keep)
{
    const auto field = std::exchange(rowName, nullptr);
    if (!field) return;
    const auto typed = windowText(field);
    const auto key = std::exchange(rowNamed, 0);
    const bool focused = GetFocus() == field;
    if (focused && rowNameKeys) focusChrome(true, key);
    else if (focused && tab()) tab()->focus();
    DestroyWindow(field);
    if (keep && !closing) setRowName(key, typed);
    tidyPins();
    invalidate();
}

// An empty one gives the page's own title back; a folder keeps its name.
void Window::setRowName(int64_t key, const std::wstring& typed)
{
    auto name = CleanTabName(utf8(typed));
    auto* shown = findTab(key);
    const auto pin = pinAt(key);
    const auto& pins = app.profile.pins;
    const auto titled = [&](const std::string& title) { return name == title || name == ParseUnreadTitle(title).title || wide(name) == wide(DisplayText(title, 140)); };
    if (const auto* group = key < 0 ? strip.FindGroup(-key) : nullptr) {
        if (name == group->title) return;
        changing("Name group");
        strip.SetTitle(-key, name);
        follow();
    } else if (key < 0) {
        if (!name.empty() && pins.contains(pin) && name != pins.at(pin).title) pinCommand({ .what = PinCommand::Do::Name, .pin = pin, .text = name });
    } else if (!pin.empty() && (!shown || mayPin(*shown))) {
        const auto& now = pins.at(pin);
        if (titled(shown ? shown->record.title : now.pageTitle) || (now.title.empty() && name == PinLabel(now))) name.clear();
        if (name == now.title && (!shown || shown->record.tabName.empty())) return;
        changing("Rename pin");
        // A name that the tab itself has would hide the pin's.
        if (shown) shown->record.tabName.clear();
        changePins([&](auto& all, const auto&) { return all.at(pin).title = name, true; });
        app.pinsChanged();
        if (shown) shown->changed();
        layout();
        app.schedule();
    } else if (shown) {
        auto record = shown->record;
        record.tabName.clear();
        setTabName(*shown, titled(record.title) || wide(name) == label(record) ? std::string() : name);
    }
}
}
