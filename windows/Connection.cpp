#include "Browser.h"
#include "Paint.h"
#include "Palette.h"
#include "core/Connection.h"
#include <commctrl.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKPagePrivate.h>

extern "C" __declspec(dllimport) bool WKSummitHasSecureContent(WKPageRef);

// The connection of the page that is shown (#937): an icon at the start of the
// address field. A click on it opens the site panel (SitePanel.cpp). The words
// are those of src/core/Connection.h. docs/windows.md.
namespace summit::win {

// The engine's answer is about the load on its way, once there is one: it is
// asked when a page has arrived, and kept.
void Tab::noteConnection()
{
    if (page && urlString(adopt(WKPageCopyProvisionalURL(page)).get()).empty()) secure = WKSummitHasSecureContent(page) && !onAcceptedCertificate();
}

Connection Tab::connection() const
{
    if (failed) return unverified ? Connection::Faulty : Connection::None;
    // Beside an address that a person entered, nothing about the page before.
    if (!page || !asked.empty()) return Connection::None;
    return ConnectionOf(arrivedURL(), secure, window.tor);
}

Connection Window::connectionNow() const
{
    // Typed text has no connection.
    if (!tab() || palette->site.Active() || (editing && windowText(address) != addressShown)) return Connection::None;
    return tab()->connection();
}

void Window::connectionChanged()
{
    if (closing || IsRectEmpty(&addressRect) || (connectionNow() == connectionShown && containerLook() == containerShown)) return;
    layoutAddress();
    invalidate();
}

// Puts the icon at `left` of the field; returns where the text goes on.
int Window::placeConnection(const Painter& painter, int left, int right)
{
    connectionShown = connectionNow();
    TOOLINFOW tool { sizeof(tool) };
    tool.hwnd = hwnd;
    tool.uFlags = TTF_SUBCLASS;
    tool.uId = SiteInfo;
    SendMessageW(tip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    std::erase_if(buttons, [](const Button& button) { return button.id == SiteInfo; });
    connectionLabel.clear();
    const auto words = WordsFor(connectionShown);
    if (!*words.name) return left + px(32);
    connectionName = wide(words.name);
    int width = px(28);
    if (const auto label = wide(words.label); !label.empty())
        if (const int more = painter.width(smallFont, label) + px(6); (width + more) * 3 < right - left) {
            connectionLabel = label;
            width += more;
        }
    tool.rect = { left + px(2), addressRect.top + px(4), left + px(2) + width, addressRect.bottom - px(4) };
    tool.lpszText = connectionName.data();
    SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    // For the keyboard it is between the buttons before and after the field.
    const auto before = std::ranges::find_if(buttons, [](const Button& button) { return button.id == Star || button.id == KeepAbove || button.id == Menu; });
    if (before != buttons.end() && addressInside()) {
        // There the row with the menu is above the field.
        const auto menu = std::ranges::find(buttons, unsigned(Menu), &Button::id);
        buttons.insert(menu == buttons.end() ? menu : menu + 1, { SiteInfo, tool.rect, L"", connectionName.c_str() });
    } else buttons.insert(before, { SiteInfo, tool.rect, L"", connectionName.c_str() });
    return tool.rect.right + px(4);
}

void Window::paintConnection(const Painter& painter, const Colors& color, const Button& button) const
{
    const bool faulty = connectionShown == Connection::Faulty;
    if (hover == button.id) painter.fill(button.rect, color.over, px(6));
    const auto ink = faulty && !highContrast ? dark ? RGB(255, 138, 118) : RGB(178, 48, 32) : color.soft;
    auto rect = button.rect;
    rect.right = rect.left + px(28);
    painter.text(rect, icons, ink, faulty ? L"\uE7BA" : connectionShown == Connection::NotSecure ? L"\uE785" : L"\uE72E");
    if (!connectionLabel.empty()) painter.text({ rect.right, rect.top, button.rect.right, rect.bottom }, smallFont, ink, connectionLabel.c_str(), DT_LEFT);
}
}
