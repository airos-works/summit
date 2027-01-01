#include "Containers.h"
#include "Menu.h"
#include "Paint.h"
#include "Preferences.h"
#include "core/ContainerRules.h"
#include <cmath>
#include <commctrl.h>

// How containers show in a window (#1032): the menus, a dot on their tabs, and
// their name before the address. docs/windows.md.
namespace summit::win {
namespace {
// 1650 to 1699 in the main menu.
constexpr unsigned kTemporary = ContainerTab, kNone = ContainerTab + 1, kManage = ContainerTab + 2, kFirst = ContainerTab + 3;

std::wstring nameOf(const Containers::Container& container) { return wide(DisplayText(container.name, 60)); }
}

std::vector<ContainerLook> containerColors()
{
    return { { "blue", L"Blue" }, { "turquoise", L"Turquoise" }, { "green", L"Green" }, { "yellow", L"Yellow" }, { "orange", L"Orange" },
        { "red", L"Red" }, { "pink", L"Pink" }, { "purple", L"Purple" }, { "toolbar", L"Grey" } };
}

std::vector<ContainerLook> containerIcons()
{
    return { { "fingerprint", L"Fingerprint" }, { "briefcase", L"Briefcase" }, { "dollar", L"Dollar" }, { "cart", L"Cart" }, { "circle", L"Circle" },
        { "gift", L"Gift" }, { "vacation", L"Vacation" }, { "food", L"Food" }, { "fruit", L"Fruit" }, { "pet", L"Pet" }, { "tree", L"Tree" },
        { "chill", L"Chill" }, { "fence", L"Fence" } };
}

COLORREF Containers::color(const std::string& name)
{
    static const std::map<std::string, COLORREF> all { { "blue", RGB(0x37, 0xad, 0xff) }, { "turquoise", RGB(0x00, 0xc7, 0x9a) },
        { "green", RGB(0x51, 0xcd, 0x00) }, { "yellow", RGB(0xff, 0xcb, 0x00) }, { "orange", RGB(0xff, 0x9f, 0x00) }, { "red", RGB(0xff, 0x61, 0x3d) },
        { "pink", RGB(0xff, 0x4b, 0xda) }, { "purple", RGB(0xaf, 0x51, 0xf5) } };
    const auto found = all.find(name);
    return found == all.end() ? RGB(0x7c, 0x7c, 0x7d) : found->second;
}

// Kept: menus and the strip ask for the same few again and again.
HBITMAP containerDot(const std::string& color, bool temporary, int side)
{
    static std::map<std::tuple<std::string, bool, int>, HBITMAP> made;
    auto& bitmap = made[{ color, temporary, side }];
    if (bitmap || side <= 0) return bitmap;
    BITMAPINFO info {};
    info.bmiHeader = { sizeof(BITMAPINFOHEADER), side, -side, 1, 32, BI_RGB };
    void* bits = nullptr;
    if (!(bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0))) return nullptr;
    auto* out = static_cast<uint8_t*>(bits);
    const auto ink = Containers::color(color);
    const double middle = side / 2.0, outer = middle - .5, inner = temporary ? outer - std::max(1.5, side / 5.0) : -1;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x, out += 4) {
            const double from = std::hypot(x + .5 - middle, y + .5 - middle);
            const double cover = std::clamp(outer + .5 - from, 0., 1.) * (inner > 0 ? std::clamp(from - inner + .5, 0., 1.) : 1);
            out[0] = uint8_t(GetBValue(ink) * cover);
            out[1] = uint8_t(GetGValue(ink) * cover);
            out[2] = uint8_t(GetRValue(ink) * cover);
            out[3] = uint8_t(255 * cover);
        }
    return bitmap;
}

// ---- Menus ----

void Containers::newTabMenu(PopupMenu& menu, Window& window)
{
    auto item = [&](const std::wstring& name, int64_t choice) {
        menu.add(name, [this, &window, choice] { open(window, choice); });
    };
    item(L"New &temporary container", kNewTabsTemporary);
    item(L"New tab without &container", kNewTabsNoContainer);
    menu.separator();
    for (const auto& one : list) {
        item(PopupMenu::plain(nameOf(one)), one.id);
        menu.icon(containerDot(one.color, temporary(one.id), window.px(12)));
    }
    if (!list.empty()) menu.separator();
    menu.add(L"&Manage containers…", [] { showPreferences("containers"); });
}

void Containers::tabMenu(PopupMenu& menu, Tab& tab)
{
    auto& window = tab.window;
    if (window.tor || tab.unrecorded()) return;
    // The menu's loop delivers messages: look the tab up again afterwards.
    auto on = [id = tab.id](auto action) {
        return [id, action] {
            auto* self = Application::shared ? Application::shared->containers.get() : nullptr;
            if (auto* chosen = tabWithID(id); chosen && self) action(*self, *chosen);
        };
    };
    const int side = window.px(12);
    auto again = menu.sub(L"Re&open in container", !tab.record.url.empty() && tab.record.url != "summit:home");
    if (tab.container) again.add(L"&No container", on([](Containers& self, Tab& t) { self.reopen(t, kNewTabsNoContainer); }));
    again.add(L"New &temporary container", on([](Containers& self, Tab& t) { self.reopen(t, kNewTabsTemporary); }));
    if (std::ranges::any_of(list, [&](const auto& one) { return one.id != tab.container; })) again.separator();
    for (const auto& one : list) {
        if (one.id == tab.container) continue;
        again.add(PopupMenu::plain(nameOf(one)), on([to = one.id](Containers& self, Tab& t) { self.reopen(t, to); }));
        again.icon(containerDot(one.color, temporary(one.id), side));
    }
    // A temporary container can have no rule: it would not last.
    auto always = menu.sub(L"Al&ways open this site in", !site(tab).empty());
    const auto rule = ruleOf(tab);
    always.add(L"&Any container", on([](Containers& self, Tab& t) { self.alwaysOpenIn(t, 0); }), true, !rule, true);
    always.separator();
    for (const auto& one : list)
        if (!temporary(one.id))
            always.add(PopupMenu::plain(nameOf(one)), on([to = one.id](Containers& self, Tab& t) { self.alwaysOpenIn(t, to); }), true, rule == one.id, true);
}

// The main menu's New container tab.
void Window::containerMenu(HMENU root)
{
    containersShown.clear();
    if (!app.containers || privateMode) return;
    auto menu = CreatePopupMenu();
    auto add = [&](unsigned id, const std::wstring& name) { AppendMenuW(menu, MF_STRING, id, name.c_str()); };
    add(kTemporary, L"New &temporary container");
    add(kNone, L"New tab without &container");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (const auto& one : app.containers->all()) {
        const auto id = kFirst + unsigned(containersShown.size());
        if (id >= ContainerTab + ContainerTabLimit) break;
        containersShown.push_back(one.id);
        add(id, PopupMenu::plain(nameOf(one)));
        MENUITEMINFOW item { sizeof(item) };
        item.fMask = MIIM_BITMAP;
        item.hbmpItem = containerDot(one.color, app.containers->temporary(one.id), px(12));
        if (item.hbmpItem) SetMenuItemInfoW(menu, id, FALSE, &item);
    }
    if (!containersShown.empty()) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    add(kManage, L"&Manage containers…");
    AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), L"New container ta&b");
}

bool Window::containerCommand(unsigned id)
{
    if (id == ContainerChip) return containerButtonMenu(id);
    if (id < ContainerTab || id >= ContainerTab + ContainerTabLimit) return false;
    if (!app.containers || privateMode) return true;
    if (id == kManage) showPreferences("containers");
    else if (id == kTemporary) app.containers->open(*this, kNewTabsTemporary);
    else if (id == kNone) app.containers->open(*this, kNewTabsNoContainer);
    // It may have gone while the menu was open.
    else if (id - kFirst < containersShown.size() && app.containers->find(containersShown[id - kFirst])) app.containers->open(*this, containersShown[id - kFirst]);
    return true;
}

// The menu of the New tab button (a right click, or the menu key), and of the
// container's name in the address field.
bool Window::containerButtonMenu(unsigned id)
{
    if (!app.containers || privateMode || (id != NewTab && id != ContainerChip) || !tab()) return false;
    const auto button = std::ranges::find(buttons, id, &Button::id);
    if (button == buttons.end()) return false;
    POINT point { button->rect.left, button->rect.bottom };
    ClientToScreen(hwnd, &point);
    dismiss();
    PopupMenu menu;
    if (id == NewTab) app.containers->newTabMenu(menu, *this);
    else {
        app.containers->tabMenu(menu, *tab());
        menu.separator();
        menu.add(L"&Manage containers…", [] { showPreferences("containers"); });
    }
    menu.show(hwnd, point);
    return true;
}

// ---- In the address field ----

uint32_t Window::containerNow() const
{
    return app.containers && !privateMode && tab() && !tab()->offTheRecord ? app.containers->known(tab()->container) : 0;
}

// What it says besides its place: a change of name or colour shows too.
std::string Window::containerLook() const
{
    const auto* found = containerNow() ? app.containers->find(containerNow()) : nullptr;
    return found ? std::to_string(found->id) + found->color + (app.containers->temporary(found->id) ? "~" : "-") + found->name : std::string();
}

// Puts the container's name at `left` of the field; returns where the text
// goes on.
int Window::placeContainer(const Painter& painter, int left, int right)
{
    containerShown = containerLook();
    TOOLINFOW tool { sizeof(tool) };
    tool.hwnd = hwnd;
    tool.uFlags = TTF_SUBCLASS;
    tool.uId = ContainerChip;
    SendMessageW(tip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    std::erase_if(buttons, [](const Button& button) { return button.id == ContainerChip; });
    if (containerShown.empty()) return left;
    const auto& container = *app.containers->find(containerNow());
    containerName = nameOf(container);
    containerHelp = (app.containers->temporary(container.id) ? L"Temporary container “" : L"Container “") + containerName
        + (app.containers->temporary(container.id) ? L"”: it and its data go with its last tab" : L"”: its cookies and site data are its own");
    // The address keeps two thirds of the field; without room, the dot alone.
    const int text = std::min(painter.width(smallFont, containerName) + px(8), (right - left) / 3 - px(24));
    if (text < px(24)) containerName.clear();
    const RECT area { left + px(2), addressRect.top + px(5), left + px(2) + px(22) + (containerName.empty() ? 0 : text), addressRect.bottom - px(5) };
    tool.rect = area;
    tool.lpszText = containerHelp.data();
    SendMessageW(tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    const auto before = std::ranges::find_if(buttons, [](const Button& button) { return button.id == Star || button.id == KeepAbove || button.id == Menu; });
    buttons.insert(before, { ContainerChip, area, L"", containerHelp.c_str() });
    return area.right + px(6);
}

void Window::paintContainer(const Painter& painter, const Colors& color, const Button& button) const
{
    const auto* found = containerNow() ? app.containers->find(containerNow()) : nullptr;
    if (!found) return;
    painter.fill(button.rect, hover == button.id ? color.over : mix(color.input, Containers::color(found->color), dark ? 24 : 16), px(6));
    const int side = px(10);
    if (auto dot = containerDot(found->color, app.containers->temporary(found->id), side))
        painter.icon(dot, side, button.rect.left + px(6), (button.rect.top + button.rect.bottom - side) / 2);
    if (!containerName.empty())
        painter.text({ button.rect.left + px(21), button.rect.top, button.rect.right - px(4), button.rect.bottom }, smallFont, color.ink, containerName.c_str(), DT_LEFT);
}

// On a tab, at the corner of its icon.
void Window::paintContainerDot(const Painter& painter, uint32_t container, int x, int y, COLORREF back) const
{
    const auto* found = app.containers ? app.containers->find(container) : nullptr;
    if (!found) return;
    const int side = px(9), edge = px(1);
    painter.fill({ x - edge, y - edge, x + side + edge, y + side + edge }, back, px(6));
    if (auto dot = containerDot(found->color, app.containers->temporary(found->id), side)) painter.icon(dot, side, x, y);
}

std::wstring containerWords(const Tab& tab) { return tab.offTheRecord ? std::wstring() : containerWords(tab.container); }

std::wstring containerWords(uint32_t container)
{
    const auto* self = Application::shared->containers.get();
    const auto* found = self ? self->find(container) : nullptr;
    return found ? (self->temporary(found->id) ? L"temporary container " : L"container ") + nameOf(*found) : std::wstring();
}

} // namespace summit::win
