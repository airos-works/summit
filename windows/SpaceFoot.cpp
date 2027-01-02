#include "Browser.h"
#include "DialogLook.h"
#include "Menu.h"
#include "SpaceThemes.h"
#include "core/SpaceLock.h"
#include "core/SpaceSwipe.h"

// The spaces in the tab sidebar (#1033): their marks at its foot, its tint and
// the sideways swipe over it. docs/spaces.md.
namespace summit::win {
namespace {
constexpr int kMark = 30, kStep = 34;

COLORREF tintOf(const std::string& color)
{
    const auto rgb = FindGroupColor(color).rgb;
    return RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255);
}

uint32_t rgbOf(COLORREF color) { return uint32_t(GetRValue(color) << 16 | GetGValue(color) << 8 | GetBValue(color)); }

// As near to the color as an edge can be seen on what is behind it (3:1).
COLORREF edgeOf(COLORREF color, COLORREF ink, COLORREF behind)
{
    int share = 0;
    while (share < 100 && ColorContrast(rgbOf(mix(color, ink, share)), rgbOf(behind)) < 3) share += 5;
    return mix(color, ink, share);
}
}

int Window::spaceFoot() const { return spacesOn() && vertical() ? px(38) : 0; }

// The marks in a row of the sidebar's width; collapsed, the one on show.
void Window::layoutSpaces(RECT row, bool narrow, const std::function<void(Button)>& place)
{
    spaceTexts.clear();
    if (IsRectEmpty(&row)) return;
    const auto& all = app.spaces();
    const auto shown = activeSpace().id;
    const size_t at = size_t(std::ranges::find(all, shown, &SpaceEntry::id) - all.begin());
    const auto cell = [&](int left) { return RECT { left, row.top + px(4), left + px(kMark), row.top + px(4) + px(kMark) }; };
    // Kept in a list: the buttons point at the texts.
    const auto add = [&](unsigned id, int left, const wchar_t* glyph, std::wstring text) {
        spaceTexts.push_back(std::move(text));
        place({ id, cell(left), glyph, spaceTexts.back().c_str() });
    };
    const auto mark = [&](size_t i, int left) {
        add(SpaceButton + unsigned(i), left, nullptr, L"Space " + wide(DisplayText(all[i].space.name, 60)) + (i == at ? L", shown" : spacelock::MayShow(app.profile, all[i].id) ? L"" : L", locked"));
    };
    if (narrow) return mark(at, (row.left + row.right - px(kMark)) / 2);
    const int left = row.left + px(9), room = std::max(1, int(row.right - px(9) - left - px(kMark)) / px(kStep));
    size_t first = 0, count = all.size();
    if (count > size_t(room)) {
        // Those around the one on show, and a button for all.
        count = size_t(std::max(1, room - 1));
        first = std::min(at - std::min(at, count / 2), all.size() - count);
    }
    int x = left;
    for (size_t i = first; i < first + count; ++i, x += px(kStep)) mark(i, x);
    if (count < all.size()) add(MoreSpaces, x, L"\uE712", L"All spaces");
    add(AddSpaceButton, row.right - px(9) - px(kMark), L"\uE710", L"New space");
}

// In a ring of its color, filled for the one on show.
void Window::paintSpace(const Painter& paint, const Colors& color, const Button& button)
{
    const auto& all = app.spaces();
    const size_t i = button.id - SpaceButton;
    if (i >= all.size()) return;
    const auto& space = all[i].space;
    const bool here = all[i].id == activeSpace().id, drops = drag.mark == button.id, hot = drops || hover == button.id;
    const auto tint = highContrast ? color.ink : edgeOf(space.color.empty() ? color.soft : tintOf(space.color), color.ink, color.strip);
    // Its letter stays readable on a theme's colors too.
    int share = here ? 35 : hot ? 18 : 0;
    while (share > 0 && ColorContrast(rgbOf(color.ink), rgbOf(mix(color.strip, tint, share))) < 4.5) share -= 5;
    share = std::max(share, 0);
    const auto within = highContrast ? here ? color.accent : hot ? color.over : color.strip : mix(color.strip, tint, share);
    const int line = px(here || drops ? 2 : 1);
    paint.fill(button.rect, drops ? color.accent : tint, px(8));
    RECT inside = button.rect;
    InflateRect(&inside, -line, -line);
    paint.fill(inside, within, px(8) - line);
    if (!spacelock::MayShow(app.profile, all[i].id)) {
        // A small lock at the corner; its mark stays.
        const int size = px(13);
        const RECT corner { button.rect.right - size + px(2), button.rect.bottom - size + px(2), button.rect.right + px(2), button.rect.bottom + px(2) };
        paint.fill(corner, color.strip, px(4));
        paint.text(corner, tinyIcons, color.ink, L"\uE72E");
    }
    if (const int side = px(18); !space.icon.empty())
        if (auto bitmap = chosenIcon(space.icon, side)) {
            paint.icon(bitmap, side, (button.rect.left + button.rect.right - side) / 2, (button.rect.top + button.rect.bottom - side) / 2);
            return;
        }
    paint.text(button.rect, here ? boldFont : smallFont, highContrast && here ? inkOn(color.accent) : color.ink, wide(SpaceMark(space)).c_str());
}

// The colors of the sidebar, tinted with the space's.
Colors Window::sideColors(const RECT* where) const
{
    auto color = colors();
    if (const auto* theme = sideTheme()) {
        const auto& area = where ? *where : sideRect;
        color.strip = theme->at(sideRect, { (area.left + area.right) / 2, (area.top + area.bottom) / 2 });
        color.soft = mix(color.strip, color.ink, theme->title());
        return color;
    }
    if (highContrast || !vertical() || !spacesOn()) return color;
    const auto& space = activeSpace().space;
    if (space.color.empty()) return color;
    color.strip = mix(color.strip, tintOf(space.color), dark ? 18 : 14);
    // As readable on it as on the untinted one.
    if (!dark) color.soft = mix(color.soft, color.ink, 30);
    return color;
}

void Window::spaceButton(unsigned id)
{
    const auto& all = app.spaces();
    if (id == AddSpaceButton) return newSpace();
    if (id >= SpaceButton && id - SpaceButton < all.size() && !app.profile.verticalTabsCollapsed) return selectSpace(all[id - SpaceButton].id);
    // Collapsed there is one mark, for the list.
    const auto button = std::ranges::find(buttons, id, &Button::id);
    if (button == buttons.end()) return;
    POINT point { button->rect.left, button->rect.top };
    ClientToScreen(hwnd, &point);
    dismiss();
    PopupMenu menu;
    spacesMenu(menu);
    menu.show(hwnd, point, TPM_LEFTALIGN | TPM_BOTTOMALIGN);
}

// The menu of the mark under the pointer, or of the one with the focus.
bool Window::spaceContextMenu(POINT client, bool keyboard)
{
    const auto& all = app.spaces();
    for (const auto& button : buttons) {
        if (button.id < SpaceButton || button.id - SpaceButton >= all.size() || button.id >= MoreSpaces) continue;
        if (keyboard ? int64_t(button.id) != focusKey : !PtInRect(&button.rect, client)) continue;
        if (keyboard) client = { button.rect.left, button.rect.top };
        const auto id = all[button.id - SpaceButton].id;
        ClientToScreen(hwnd, &client);
        dismiss();
        PopupMenu menu;
        spaceMenu(menu, id);
        menu.show(hwnd, client, TPM_LEFTALIGN | TPM_BOTTOMALIGN);
        return true;
    }
    return false;
}

// A tab or a pin is dragged over a mark (#1360). Resting there shows the space.
bool Window::overSpace(POINT point)
{
    const auto& all = app.spaces();
    const auto* held = findTab(drag.key);
    unsigned mark = 0;
    if (spaceFoot() && (held ? pinAt(drag.key).empty() || mayPin(*held) : pinFolderAt(drag.key)))
        for (const auto& button : buttons)
            if (button.id >= SpaceButton && button.id - SpaceButton < all.size() && button.id < MoreSpaces && PtInRect(&button.rect, point)) mark = button.id;
    if (mark != drag.mark) {
        KillTimer(hwnd, joinTimer);
        drag.mark = mark;
        if (mark && all[mark - SpaceButton].id != activeSpace().id && spacelock::MayShow(app.profile, all[mark - SpaceButton].id)) SetTimer(hwnd, joinTimer, 600, nullptr);
    }
    return mark;
}

void Window::showMarkedSpace()
{
    if (const auto& all = app.spaces(); drag.mark && drag.mark - SpaceButton < all.size()) selectSpace(std::string(all[drag.mark - SpaceButton].id));
}

bool Window::dropOnSpace(int64_t key, unsigned mark)
{
    const auto& all = app.spaces();
    if (mark - SpaceButton >= all.size()) return false;
    const auto to = all[mark - SpaceButton];
    const auto pin = pinAt(key);
    if (pin.empty()) {
        auto* item = findTab(key);
        if (item) moveTabToSpace(*item, to.id);
        return item;
    }
    const auto* place = app.placeOfPin(pin);
    if (!place || place->space == to.id || !canPlacePin(pin, to.id, {})) return false;
    const bool folder = place->pin.folder;
    if (!pinCommand({ .what = PinCommand::Do::Space, .pin = pin, .space = to.id })) return false;
    showToast((folder ? L"Moved the folder to " : L"Moved the pinned tab to ") + wide(DisplayText(to.space.name, 60)) + L".", L"Undo", [this] { undoTabs(false); });
    return true;
}

// WM_MOUSEHWHEEL over the sidebar. Whole notches are a tilted wheel's, less is
// a touchpad's: a notch is 120 of its units, and about 100 pixels.
bool Window::swipeSpaces(int delta, POINT screen)
{
    ScreenToClient(hwnd, &screen);
    if (!spaceFoot() || !PtInRect(&sideRect, screen)) return false;
    const bool fingers = delta % WHEEL_DELTA;
    static SpaceSwipe swipe;
    if (const int by = swipe.Moved(fingers ? delta * 100. / WHEEL_DELTA : double(delta) / WHEEL_DELTA, 0, fingers, int64_t(GetTickCount64()))) switchSpace(by);
    return true;
}
}
