#include "Browser.h"
#include "DialogLook.h"
#include "Menu.h"
#include "PanelDialog.h"
#include "SpaceThemes.h"
#include <commctrl.h>
#include <commdlg.h>
#include <cmath>

// Spaces' themes on Windows (#1035): the gradient and grain behind the tab
// sidebar, and the dialog that edits them. docs/spaces.md.
namespace summit::win {
namespace {
uint32_t rgbOf(COLORREF color) { return uint32_t(GetRValue(color) << 16 | GetGValue(color) << 8 | GetBValue(color)); }
COLORREF colorOf(uint32_t rgb) { return RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255); }

// The titles in a sidebar of these colors, as faded as they are without a
// theme: a tab, the same in a split view, and both while they aren't loaded.
ThemePaint paintOf(const SpaceTheme& theme, const Colors& color)
{
    const auto back = rgbOf(color.strip), ink = rgbOf(color.ink), bar = rgbOf(color.bar);
    const double soft = ThemeFade(ink, rgbOf(color.soft), back), asleep = soft * ReadableFade({ rgbOf(color.soft), .6 }, back);
    return PaintTheme(theme, { back, { { ink }, { ink, soft }, { ink, soft, bar, .6 }, { ink, asleep }, { ink, asleep, bar, .6 } } });
}

// Its color between the stops: 0 is the first, 1 the last.
std::array<double, 3> between(const std::vector<uint32_t>& stops, double along)
{
    const double place = std::clamp(along, 0., 1.) * double(stops.size() - 1);
    const size_t first = std::min(size_t(place), stops.size() - std::min<size_t>(stops.size(), 2));
    const auto a = stops[first], b = stops[std::min(first + 1, stops.size() - 1)];
    const double share = place - double(first);
    const auto part = [&](int shift) { return (a >> shift & 255) + (double(b >> shift & 255) - double(a >> shift & 255)) * share; };
    return { part(16), part(8), part(0) };
}

double alongOf(const std::array<double, 4>& line, double x, double y)
{
    const double dx = line[2] - line[0], dy = line[3] - line[1], length = dx * dx + dy * dy;
    return length > 0 ? ((x - line[0]) * dx + (y - line[1]) * dy) / length : 0;
}
}

SideTheme::SideTheme(const SpaceTheme& theme, const Colors& color)
    : theme(theme), strip(color.strip), ink(color.ink), paint(paintOf(theme, color)) { }
SideTheme::~SideTheme() { if (picture) DeleteObject(picture); }

int SideTheme::title() const { return int(std::ceil(100 * std::max(paint.alphas[1], paint.alphas[2]))); }
int SideTheme::sleeping() const { return int(std::ceil(100 * std::max(paint.alphas[3], paint.alphas[4]))); }

COLORREF SideTheme::at(const RECT& side, POINT point) const
{
    const auto line = ThemeLine(theme.angle, side.right - side.left, side.bottom - side.top);
    const auto [r, g, b] = between(paint.stops, alongOf(line, point.x - side.left + .5, point.y - side.top + .5));
    return RGB(std::lround(r), std::lround(g), std::lround(b));
}

void SideTheme::draw(HDC dc, const RECT& side, RECT area, POINT shift)
{
    const int width = side.right - side.left, height = side.bottom - side.top;
    if (!shown() || width <= 0 || height <= 0 || !IntersectRect(&area, &area, &side)) return;
    if (!picture || size.cx != width || size.cy != height) {
        if (picture) DeleteObject(std::exchange(picture, nullptr));
        BITMAPINFO info {};
        info.bmiHeader = { sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB };
        void* bits = nullptr;
        if (!(picture = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0))) return;
        size = { width, height };
        const auto line = ThemeLine(theme.angle, width, height);
        const auto& grain = GrainTile();
        auto* out = static_cast<uint8_t*>(bits);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x, out += 4) {
                const auto color = between(paint.stops, alongOf(line, x + .5, y + .5));
                const size_t tile = 2 * (size_t(y % kGrainSize) * kGrainSize + size_t(x % kGrainSize));
                const double cover = paint.grain * grain[tile + 1] / 255;
                for (int part = 0; part < 3; ++part) out[2 - part] = uint8_t(std::lround(color[part] + (grain[tile] - color[part]) * cover));
                out[3] = 255;
            }
    }
    auto from = CreateCompatibleDC(dc);
    auto old = SelectObject(from, picture);
    BitBlt(dc, area.left + shift.x, area.top + shift.y, area.right - area.left, area.bottom - area.top, from, area.left - side.left, area.top - side.top, SRCCOPY);
    SelectObject(from, old);
    DeleteDC(from);
}

// The theme of the space on show; none in high contrast.
SideTheme* Window::sideTheme() const
{
    if (highContrast || !vertical() || !spacesOn()) return nullptr;
    const auto& theme = activeSpace().space.theme;
    if (!theme) return nullptr;
    const auto color = colors();
    if (!themeShown || themeShown->theme != *theme || themeShown->strip != color.strip || themeShown->ink != color.ink)
        themeShown = std::make_shared<SideTheme>(*theme, color);
    return themeShown->shown() ? themeShown.get() : nullptr;
}

void Window::paintSide(const Painter& paint, const RECT& area, POINT shift) const
{
    if (auto* theme = sideTheme()) return theme->draw(paint.dc, sideRect, area, shift);
    auto place = area;
    OffsetRect(&place, shift.x, shift.y);
    paint.fill(place, sideColors().strip);
}

namespace {
class ThemeDialog final : public PanelDialog {
public:
    ThemeDialog(SpaceTheme theme, bool themed, COLORREF accent) : theme(std::move(theme)), themed(themed), accent(accent) { }
    bool ask(HWND owner, const std::wstring& name) { return run(owner, L"Theme of “" + name + L"”", kWidth, kHeight) == IDOK; }
    SpaceTheme theme;

private:
    enum { kWidth = 460, kHeight = 408, kMargin = 16, kButton = 30, kRow = 26 };
    enum { Preview = 10, Lowered, First, Second, Third, More, Fewer, AngleName, Angle, StrengthName, Strength, GrainName, Grain, NoTheme };

    HWND create() override
    {
        add(L"STATIC", L"The sidebar in light and in dark colors", SS_OWNERDRAW, Preview);
        add(L"STATIC", L"", SS_NOPREFIX, Lowered);
        const auto first = add(L"BUTTON", L"", WS_TABSTOP | BS_PUSHBUTTON, First);
        for (int id : { Second, Third }) add(L"BUTTON", L"", WS_TABSTOP | BS_PUSHBUTTON, id);
        add(L"BUTTON", L"A&dd color", WS_TABSTOP | BS_PUSHBUTTON, More);
        add(L"BUTTON", L"&Remove last", WS_TABSTOP | BS_PUSHBUTTON, Fewer);
        for (const auto& [name, id, most, step, value] : { std::tuple { AngleName, Angle, 359, 15, theme.angle }, { StrengthName, Strength, 100, 5, theme.strength }, { GrainName, Grain, 100, 5, theme.grain } }) {
            add(L"STATIC", L"", 0, name);
            const auto slider = add(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, id);
            SendMessageW(slider, TBM_SETRANGE, FALSE, MAKELPARAM(0, most));
            SendMessageW(slider, TBM_SETLINESIZE, 0, step);
            SendMessageW(slider, TBM_SETPAGESIZE, 0, 3 * step);
            SendMessageW(slider, TBM_SETPOS, TRUE, value);
        }
        add(L"BUTTON", L"&No theme", WS_TABSTOP | BS_PUSHBUTTON | (themed ? 0 : WS_DISABLED), NoTheme);
        add(L"BUTTON", L"&Save", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        add(L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
        keepAccent(hwnd);
        show();
        return first;
    }

    void layout(int width, int height) override
    {
        const int margin = px(kMargin), inside = width - 2 * margin, gap = px(8);
        int y = margin;
        place(Preview, margin, y, inside, px(112));
        y += px(112) + px(6);
        place(Lowered, margin, y, inside, px(36));
        y += px(36) + px(4);
        const int third = (inside - 2 * gap) / 3;
        for (int i = 0; i < 3; ++i) place(First + i, margin + i * (third + gap), y, third, px(kButton));
        y += px(kButton) + gap;
        place(More, margin, y, buttonWidth(More), px(kButton));
        place(Fewer, margin + buttonWidth(More) + gap, y, buttonWidth(Fewer), px(kButton));
        y += px(kButton) + px(12);
        for (int id : { AngleName, StrengthName, GrainName }) {
            place(id, margin, y + px(3), px(120), px(kRow));
            place(id + 1, margin + px(120), y, inside - px(120), px(kRow));
            y += px(kRow) + px(4);
        }
        const int bottom = height - margin - px(kButton), cancel = buttonWidth(IDCANCEL), save = std::max(buttonWidth(IDOK), cancel);
        place(NoTheme, margin, bottom, buttonWidth(NoTheme), px(kButton));
        place(IDOK, width - margin - cancel - gap - save, bottom, save, px(kButton));
        place(IDCANCEL, width - margin - cancel, bottom, cancel, px(kButton));
    }

    void restyled() override { show(); }

    void scrolled() override
    {
        const auto at = [this](int id) { return int(SendMessageW(item(id), TBM_GETPOS, 0, 0)); };
        theme.angle = at(Angle);
        theme.strength = at(Strength);
        theme.grain = at(Grain);
        show();
    }

    void command(int id, int) override
    {
        if (id >= First && id <= Third && size_t(id - First) < theme.colors.size()) {
            auto& chosen = theme.colors[size_t(id - First)];
            // The nine colors of spaces and groups are there to choose from.
            static COLORREF own[16];
            for (size_t i = 0; i < 16; ++i) own[i] = i < GroupColors().size() ? colorOf(GroupColors()[i].rgb) : RGB(255, 255, 255);
            CHOOSECOLORW ask { sizeof(ask), hwnd, nullptr, colorOf(chosen), own, CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR };
            if (ChooseColorW(&ask)) chosen = rgbOf(ask.rgbResult);
        } else if (id == More && theme.colors.size() < kMaxThemeColors) {
            // Not one that is there already.
            for (const char* name : { "pink", "yellow", "cyan", "blue" }) {
                const auto rgb = FindGroupColor(name).rgb;
                if (std::ranges::find(theme.colors, rgb) != theme.colors.end()) continue;
                theme.colors.push_back(rgb);
                break;
            }
        } else if (id == Fewer && theme.colors.size() > 1) theme.colors.pop_back();
        else if (id == NoTheme) {
            theme.colors.clear();
            return finish(IDOK);
        } else if (id == IDOK) return finish(IDOK);
        else return;
        show();
        // A button that went or can't be pressed any more loses the focus.
        if (const auto focus = GetFocus(); !focus || !IsWindowEnabled(focus) || !IsWindowVisible(focus)) SetFocus(item(First + int(theme.colors.size()) - 1));
    }

    void show()
    {
        if (!item(Grain)) return;
        static const wchar_t* const places[] = { L" &1", L" &2", L" &3" };
        for (int i = 0; i < 3; ++i) {
            const bool used = size_t(i) < theme.colors.size();
            ShowWindow(item(First + i), used ? SW_SHOWNA : SW_HIDE);
            if (!used) continue;
            // The color by its name too, for whoever cannot see it.
            const auto shown = colorOf(theme.colors[size_t(i)]);
            const int least = std::min({ GetRValue(shown), GetGValue(shown), GetBValue(shown) }), most = std::max({ GetRValue(shown), GetGValue(shown), GetBValue(shown) });
            const auto name = least > 235 ? std::wstring(L"White") : most < 20 ? std::wstring(L"Black") : wide(FindGroupColor(NearestSpaceColor(theme.colors[size_t(i)])).label);
            SetWindowTextW(item(First + i), (std::wstring(places[i]) + L"  " + name + L"…").c_str());
            SendMessageW(item(First + i), BM_SETIMAGE, IMAGE_BITMAP, reinterpret_cast<LPARAM>(colorDot(colorOf(theme.colors[size_t(i)]), false, px(16), false, true)));
        }
        EnableWindow(item(More), theme.colors.size() < kMaxThemeColors);
        EnableWindow(item(Fewer), theme.colors.size() > 1);
        EnableWindow(item(Angle), theme.colors.size() > 1);
        const auto say = [this](int id, const std::wstring& text) { if (windowText(item(id)) != text) SetWindowTextW(item(id), text.c_str()); };
        say(AngleName, L"&Angle: " + std::to_wstring(theme.angle) + L"°");
        say(StrengthName, L"S&trength: " + std::to_wstring(theme.strength) + L" %");
        say(GrainName, L"&Grain: " + std::to_wstring(theme.grain) + L" %");
        for (const bool night : { false, true }) sides[night] = std::make_unique<SideTheme>(theme, usualColors(night, accent));
        const bool light = sides[0]->paint.lowered, night = sides[1]->paint.lowered;
        say(Lowered, light && night ? L"Shown weaker than chosen, so that text stays readable."
            : light ? L"Shown weaker than chosen in light colors, so that text stays readable."
            : night ? L"Shown weaker than chosen in dark colors, so that text stays readable." : L"");
        InvalidateRect(item(Preview), nullptr, FALSE);
    }

    void draw(const DRAWITEMSTRUCT& drawing) override
    {
        if (drawing.CtlID != Preview) return;
        const Painter paint { drawing.hDC };
        SetBkMode(paint.dc, TRANSPARENT);
        const auto& whole = drawing.rcItem;
        const int middle = (whole.left + whole.right) / 2;
        for (const bool night : { false, true }) {
            const auto usual = usualColors(night, accent);
            const RECT side { night ? middle : whole.left, whole.top, night ? whole.right : middle, whole.bottom };
            paint.fill(side, usual.strip);
            sides[night]->draw(paint.dc, side, side);
            int top = side.top + px(5);
            const auto line = [&](const wchar_t* words, bool chosen, int share, HFONT face) {
                const RECT row { side.left + px(6), top, side.right - px(6), top + px(24) };
                const auto behind = chosen ? usual.bar : sides[night]->shown() ? sides[night]->at(side, { (row.left + row.right) / 2, (row.top + row.bottom) / 2 }) : usual.strip;
                if (chosen) {
                    paint.fill(row, usual.bar, px(6));
                    paint.fill({ row.left, row.top + px(5), row.left + px(3), row.bottom - px(5) }, accent, px(1));
                }
                paint.text({ row.left + px(12), row.top, row.right - px(6), row.bottom }, face, mix(behind, usual.ink, share), words, DT_LEFT);
                top += px(26);
            };
            const bool shown = sides[night]->shown();
            line(night ? L"Dark" : L"Light", false, 100, bold);
            line(L"Selected tab", true, 100, font);
            line(L"Open tab", false, shown ? sides[night]->title() : 100, font);
            line(L"Sleeping tab", false, shown ? sides[night]->sleeping() : 100, font);
        }
    }

    const bool themed;
    const COLORREF accent;
    std::unique_ptr<SideTheme> sides[2];
};
}

std::optional<SpaceTheme> askSpaceTheme(HWND owner, const std::wstring& name, const std::string& color, const std::optional<SpaceTheme>& now, COLORREF accent)
{
    SpaceTheme shown;
    if (now) shown = *now;
    else shown.colors = { FindGroupColor(color.empty() ? "blue" : color).rgb };
    ThemeDialog dialog(shown, now.has_value(), accent);
    if (!dialog.ask(owner, name)) return std::nullopt;
    return std::move(dialog.theme);
}

void Window::themeSpace(const std::string& id)
{
    const auto entry = ResolveSpace(app.spaces(), id);
    const auto answer = askSpaceTheme(hwnd, wide(DisplayText(entry.space.name, 60)), entry.space.color, entry.space.theme, accentShown);
    // It may have gone, or become a real one, while the dialog was open.
    if (!answer) return;
    const auto key = SpaceAfterChange(app.spaces(), entry.id);
    if (key != entry.id && !entry.id.empty()) return;
    app.editSpace(key, [&](const std::string& found) { return SetSpaceTheme(app.profile.spaces, found, *answer); });
}
}
