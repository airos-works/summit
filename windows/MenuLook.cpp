#include "MenuLook.h"
#include "Browser.h"
#include "core/AccessKeys.h"
#include "core/Shortcuts.h"
#include <algorithm>
#include <set>

namespace summit::win {
void tidyMenu(HMENU menu)
{
    const int count = GetMenuItemCount(menu);
    if (count <= 0) return;
    std::vector<std::wstring> labels(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        if (const auto sub = GetSubMenu(menu, i)) tidyMenu(sub);
        auto& label = labels[size_t(i)];
        const int size = GetMenuStringW(menu, UINT(i), nullptr, 0, MF_BYPOSITION);
        if (size <= 0) continue;
        label.resize(size_t(size) + 1);
        label.resize(size_t(GetMenuStringW(menu, UINT(i), label.data(), size + 1, MF_BYPOSITION)));
    }
    const auto before = labels;
    UniqueAccessKeys(labels);
    for (int i = 0; i < count; ++i) {
        if (labels[size_t(i)] == before[size_t(i)]) continue;
        MENUITEMINFOW item { sizeof(item) };
        item.fMask = MIIM_STRING;
        item.dwTypeData = labels[size_t(i)].data();
        SetMenuItemInfoW(menu, UINT(i), TRUE, &item);
    }
}

unsigned trackAtButton(Window& window, HMENU menu, unsigned button)
{
    tidyMenu(menu);
    RECT at { window.tabRow.right - window.px(10), window.px(10), window.tabRow.right - window.px(10), window.px(10) };
    for (const auto id : { button, unsigned(Menu) }) {
        const auto found = std::ranges::find(window.buttons, id, &Button::id);
        if (found == window.buttons.end()) continue;
        at = found->rect;
        break;
    }
    RECT client {};
    GetClientRect(window.hwnd, &client);
    // Towards the middle of the window.
    const bool right = (at.left + at.right) / 2 > client.right / 2;
    MapWindowPoints(window.hwnd, nullptr, reinterpret_cast<POINT*>(&at), 2);
    TPMPARAMS beside { sizeof(beside), at };
    return unsigned(TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_VERTICAL | (right ? TPM_RIGHTALIGN : TPM_LEFTALIGN),
        right ? at.right : at.left, at.bottom, window.hwnd, &beside));
}

std::wstring keyed(std::wstring label, std::string_view command)
{
    if (const auto keys = shortcutFor(command); !keys.empty()) label += L"\t" + keys;
    return label;
}

const wchar_t* tipFor(const wchar_t* words, std::string_view command)
{
    // The buttons keep the pointer; there are only as many texts as keys tried.
    static std::set<std::wstring> kept;
    const auto keys = shortcutFor(command);
    return kept.insert(keys.empty() ? std::wstring(words) : words + (L" (" + keys + L")")).first->c_str();
}

std::wstring itemText(unsigned id, std::wstring label)
{
    const auto tab = label.find(L'\t');
    if (const auto command = commandName(id); !command.empty()) {
        // The window's own keys (Alt+Shift+N, F12) work as well, and need no
        // Ctrl+Alt, which is AltGr. Keys the person chose come first.
        if (tab != label.npos && label.compare(tab + 1, 5, L"Ctrl+") != 0 && !shortcuts::Customized(Application::shared->profile.shortcuts, command)) return label;
        return keyed(label.substr(0, tab), command);
    }
    // A key that is not in the registry, unless the person gave it to another.
    if (tab != label.npos && label.compare(tab + 1, 5, L"Ctrl+") == 0) {
        auto keys = "Mod+" + utf8(label.substr(tab + 6));
        for (const auto& [from, to] : { std::pair { "PgUp", "PageUp" }, { "PgDn", "PageDown" } })
            if (const auto at = keys.find(from); at != keys.npos) keys.replace(at, 4, to);
        if (!shortcuts::CommandWith(Application::shared->profile.shortcuts, keys).empty()) label.resize(tab);
    }
    return label;
}
} // namespace summit::win
