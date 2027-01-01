#include "Browser.h"
#include "Downloads.h"
#include "Extensions.h"
#include "MenuLook.h"
#include <commctrl.h>

// The address field at the top of the sidebar (docs/windows.md, #1036): Back,
// Forward, Reload and the menu, the field below them, and what else the
// toolbar has in the free room of the first row and in rows below the field.
// The page then has the window's height, but for notices, the bookmarks bar
// and Find. Without titles in the tabs, in Focus Mode and in a window too
// narrow for it the toolbar is there as usual.
namespace summit::win {

bool Window::addressInside() const
{
    if (!app.profile.addressInSidebar || !vertical() || app.profile.verticalTabsCollapsed || focusMode) return false;
    RECT client {};
    GetClientRect(hwnd, &client);
    return client.right / 2 >= px(150); // as sideWidth()
}

void Window::invalidateBars()
{
    InvalidateRect(hwnd, &tabRow, FALSE);
    if (addressInside()) {
        const RECT head { sideRect.left, 0, sideRect.right, stripRect.top };
        InvalidateRect(hwnd, &head, FALSE);
    }
}

// Returns where the tabs begin.
int Window::layoutInside(const PlaceButton& button)
{
    std::vector<PageButton> rest;
    if (!privateMode && app.extensions) rest.push_back({ ExtensionMenu, L"\uEA86", L"Extensions (Alt+X)" });
    rest.push_back({ Star, L"\uE734", tipFor(L"Bookmark this page", "bookmark") });
    if (!app.downloads->items().empty()) rest.push_back({ Downloads, L"\uE896", tipFor(L"Downloads", "downloads") });
    if (hasMedia()) rest.push_back({ MediaMenu, L"\uE8D6", L"Media controls" });
    for (const auto& each : pageButtons()) rest.push_back(each);

    const int step = px(34), size = px(32), top = px(6), begin = sideRect.left + px(9), end = sideRect.right - px(9);
    button(Back, begin, top, L"\uE72B", L"Back (Alt+Left)");
    button(Forward, begin + step, top, L"\uE72A", L"Forward (Alt+Right)");
    button(Reload, begin + 2 * step, top, L"\uE72C", tipFor(L"Reload or stop", "reload"));
    size_t shown = 0;
    for (int x = begin + 3 * step; shown < rest.size() && x + step + size <= end; x += step, ++shown)
        button(rest[shown].id, x, top, rest[shown].glyph, rest[shown].help);
    button(Menu, end - size, top, L"\uE712", L"Summit menu (Alt+F)");

    addressRect = { begin - px(1), top + px(36), end, top + px(72) };
    addressEnd = addressRect.right - px(12);
    fieldMarks(button);

    int x = begin, y = addressRect.bottom + px(6);
    if (tor) {
        button(TorMenu, x, y, L"", L"Tor connection");
        auto& badge = buttons.back().rect;
        badge = { x, y + px(4), std::min(x + px(116), end), y + px(28) };
        TOOLINFOW tool { sizeof(tool) };
        tool.hwnd = hwnd;
        tool.uId = TorMenu;
        tool.rect = badge;
        SendMessageW(tip, TTM_NEWTOOLRECTW, 0, reinterpret_cast<LPARAM>(&tool));
        x = badge.right + px(6);
    }
    for (; shown < rest.size(); ++shown, x += step) {
        if (x + size > end) x = begin, y += step;
        button(rest[shown].id, x, y, rest[shown].glyph, rest[shown].help);
    }
    return x == begin ? y : y + size;
}
}
