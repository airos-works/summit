// Spaces' themes on air/OS (#1035): the gradient and grain behind the tab
// sidebar, and the window that edits them. docs/spaces.md.
#include "SpaceThemes.h"
#include "Chrome.h"
#include "core/TabStrip.h"
#include <Bitmap.h>
#include <Button.h>
#include <ColorControl.h>
#include <ControlLook.h>
#include <GradientLinear.h>
#include <LayoutBuilder.h>
#include <Region.h>
#include <Slider.h>
#include <String.h>
#include <StringView.h>
#include <Window.h>
#if SUMMIT_MODERN_WEBKIT
#include <WebKit/WebKitView.h>
#endif
#include <algorithm>
#include <cmath>
#include <dlfcn.h>
#include <memory>
#include <mutex>

namespace summit {
namespace {
// Text and background this far apart are a high contrast setting's (black and
// white have 21, the light colours of air/OS 15 and the dark ones 9).
constexpr double kHighContrast = 18;

uint32_t Packed(rgb_color color) { return uint32_t(color.red) << 16 | uint32_t(color.green) << 8 | color.blue; }
rgb_color Unpacked(uint32_t color) { return { uint8(color >> 16), uint8(color >> 8), uint8(color), 255 }; }
rgb_color Between(rgb_color a, rgb_color b, double amount)
{
    auto channel = [amount](uint8 x, uint8 y) { return uint8(std::lround(x + (y - x) * amount)); };
    return { channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue), 255 };
}

// The grain with its opacity in it.
std::shared_ptr<const BBitmap> Grain(double opacity)
{
    static std::mutex lock;
    static std::shared_ptr<const BBitmap> kept;
    static double keptOpacity = -1;
    std::lock_guard guard(lock);
    if (kept && keptOpacity == opacity) return kept;
    auto bitmap = std::make_shared<BBitmap>(BRect(0, 0, kGrainSize - 1, kGrainSize - 1), B_RGBA32);
    if (bitmap->InitCheck() != B_OK) return nullptr;
    const auto& tile = GrainTile();
    for (int y = 0; y < kGrainSize; ++y) {
        auto* row = static_cast<uint8*>(bitmap->Bits()) + y * bitmap->BytesPerRow();
        for (int x = 0; x < kGrainSize; ++x, row += 4) {
            const size_t at = 2 * (size_t(y) * kGrainSize + x);
            row[0] = row[1] = row[2] = tile[at];
            row[3] = uint8(std::lround(tile[at + 1] * std::clamp(opacity, 0., 1.)));
        }
    }
    kept = bitmap;
    keptOpacity = opacity;
    return kept;
}

// air/OS draws a bitmap given this flag one to one in the screen's pixels.
constexpr uint32 kDevicePixelBitmap = 0x00001000;
bool DevicePixelBitmaps()
{
    static const bool available = dlsym(RTLD_DEFAULT, "_ZN7BScreen11DeviceScaleEv") != nullptr;
    return available;
}
}

SidebarPaint PaintSidebar(const SpaceTheme& theme, const SidebarColors& colors)
{
    SidebarPaint result;
    result.theme = theme;
    if (ColorContrast(Packed(colors.background), Packed(colors.text)) >= kHighContrast) return result;
    if (colors.text.Brightness() > colors.background.Brightness()) result.text = { 255, 255, 255, 255 };
    const uint32_t text = Packed(result.text), selected = colors.selectedRow.alpha ? Packed(colors.selectedText) : text, accent = Packed(colors.accent);
    // A tab that is not on show lies on the background, on the accent colour
    // while it is marked, and on a little of the text's colour in a tiling.
    ThemeSurface surface { Packed(colors.background), {
        { text }, { text, 1, text, 0.13 }, { selected, 1, accent, kSelectedRow + 0.07 },
        { text, kOpenTitle }, { text, kOpenTitle, accent, kMarkedRow }, { text, kOpenTitle, text, 0.05 },
        { text, kOpenTitle * kSleepingFade }, { text, kOpenTitle * kSleepingFade, accent, kMarkedRow }, { text, kOpenTitle * kSleepingFade, text, 0.05 },
        { selected, kSleepingFade, accent, kSelectedRow + 0.07 },
        { text, kBookmarkTitle }, { text, kBookmarkTitle, text, 0.16 },
        { text, kSpaceMark },
    } };
    // As faded as without a theme (TitleColor): a theme keeps what a text has.
    for (auto& title : surface.texts) title.alpha = ReadableFade(title, surface.background);
    result.paint = PaintTheme(theme, surface);
    const auto& alphas = result.paint.alphas;
    if (alphas.size() != surface.texts.size()) {
        result.paint = {};
        return result;
    }
    result.open = std::max({ alphas[3], alphas[4], alphas[5] });
    result.sleeping = std::max({ alphas[6], alphas[7], alphas[8] });
    result.selectedSleeping = alphas[9];
    result.bookmark = std::max(alphas[10], alphas[11]);
    result.mark = alphas[12];
    return result;
}

rgb_color SidebarPaintAt(BRect area, const SidebarPaint& paint, BPoint where)
{
    const auto& stops = paint.paint.stops;
    if (stops.size() < 2) return stops.empty() ? rgb_color { 0, 0, 0, 255 } : Unpacked(stops[0]);
    const auto line = ThemeLine(paint.theme.angle, area.Width() + 1, area.Height() + 1);
    const double dx = line[2] - line[0], dy = line[3] - line[1], length = dx * dx + dy * dy;
    const double along = length > 0 ? ((where.x - area.left - line[0]) * dx + (where.y - area.top - line[1]) * dy) / length : 0;
    const double at = std::clamp(along, 0., 1.) * double(stops.size() - 1);
    const size_t first = std::min(size_t(at), stops.size() - 2);
    return Between(Unpacked(stops[first]), Unpacked(stops[first + 1]), at - double(first));
}

void DrawSidebarPaint(BView* view, BRect area, const SidebarPaint& paint)
{
    const auto& stops = paint.paint.stops;
    if (stops.empty() || !area.IsValid()) return;
    if (stops.size() == 1) {
        view->SetHighColor(Unpacked(stops[0]));
        view->FillRect(area);
    } else {
        const auto line = ThemeLine(paint.theme.angle, area.Width() + 1, area.Height() + 1);
        BGradientLinear gradient(area.LeftTop() + BPoint(line[0], line[1]), area.LeftTop() + BPoint(line[2], line[3]));
        for (size_t i = 0; i < stops.size(); ++i) gradient.AddColor(Unpacked(stops[i]), 255.f * i / (stops.size() - 1));
        view->FillRect(area, gradient);
    }
    if (paint.paint.grain <= 0) return;
    const auto grain = Grain(paint.paint.grain);
    if (!grain) return;
    view->PushState();
    BRegion inside(area);
    view->ConstrainClippingRegion(&inside);
    view->SetDrawingMode(B_OP_ALPHA);
    view->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
    // One of its pixels for each of the screen's.
    float scale = 1;
#if SUMMIT_MODERN_WEBKIT
    scale = std::max(1.f, float(BWebKitDisplayScale()));
#endif
    const float step = kGrainSize / scale;
    for (float y = area.top; y <= area.bottom; y += step)
        for (float x = area.left; x <= area.right; x += step) {
            const BRect place(x, y, x + step - 1, y + step - 1);
            view->DrawBitmap(grain.get(), grain->Bounds(), place, DevicePixelBitmaps() ? kDevicePixelBitmap : 0);
        }
    view->PopState();
}

namespace {
constexpr uint32 kColorPicked = 'thpk', kColorShown = 'thsh', kColorAdded = 'thad', kColorRemoved = 'thrm', kSliderMoved = 'thsl',
    kDone = 'thdn', kNoTheme = 'thno';
const char* const kOrdinals[] = { "First color", "Second color", "Third color" };

// What comes of the theme, in air/OS's light and dark colours beside each other.
class ThemePreview final : public BView {
public:
    ThemePreview() : BView("theme-preview", B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE)
    {
        SetViewColor(B_TRANSPARENT_COLOR);
        SetToolTip("The sidebar in light and in dark colors");
    }
    void Show(const SpaceTheme& theme)
    {
        for (const bool dark : { false, true }) fPaint[dark] = PaintSidebar(theme, Colors(dark));
        Invalidate();
    }
    // Whether it is weaker than chosen.
    bool Lowered(bool dark) const { return fPaint[dark].paint.lowered; }
    BSize MinSize() override { return BSize(std::ceil(24 * be_plain_font->Size()), 4 * Row() + 12); }
    BSize PreferredSize() override { return MinSize(); }
    BSize MaxSize() override { return BSize(B_SIZE_UNLIMITED, MinSize().height); }
    void Draw(BRect) override
    {
        const float middle = std::floor(Bounds().Width() / 2);
        Side(BRect(0, 0, middle, Bounds().bottom), false);
        Side(BRect(middle + 1, 0, Bounds().right, Bounds().bottom), true);
    }
private:
    static SidebarColors Colors(bool dark)
    {
        return dark ? SidebarColors { {53, 53, 53, 255}, {216, 216, 216, 255}, {216, 216, 216, 255}, {75, 124, 168, 255} }
            : SidebarColors { {216, 216, 216, 255}, {0, 0, 0, 255}, {0, 0, 0, 255}, {102, 152, 203, 255} };
    }
    static float Row()
    {
        font_height metrics;
        be_plain_font->GetHeight(&metrics);
        return std::ceil(metrics.ascent + metrics.descent) + 10;
    }
    void Side(BRect area, bool dark)
    {
        const auto& paint = fPaint[dark];
        const auto colors = Colors(dark);
        DrawSidebarPaint(this, area, paint);
        SetDrawingMode(B_OP_ALPHA);
        SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
        font_height metrics;
        be_plain_font->GetHeight(&metrics);
        float top = area.top + 6;
        auto line = [&](const char* words, bool selected, double alpha) {
            const BRect row(area.left + 6, top, area.right - 6, top + Row() - 3);
            if (selected) {
                rgb_color over = colors.accent;
                over.alpha = uint8(255 * kSelectedRow);
                SetHighColor(over);
                FillRoundRect(row, 5, 5);
                SetDrawingMode(B_OP_COPY);
                SetHighColor(colors.accent);
                StrokeRoundRect(row, 5, 5);
                SetDrawingMode(B_OP_ALPHA);
            }
            SetFont(top == area.top + 6 ? be_bold_font : be_plain_font);
            rgb_color ink = paint.Shown() ? paint.text : colors.text;
            ink.alpha = uint8(std::lround(255 * alpha));
            SetHighColor(ink);
            BString shown(words);
            TruncateString(&shown, B_TRUNCATE_END, row.Width() - 16);
            DrawString(shown.String(), BPoint(row.left + 8, std::floor((row.top + row.bottom + metrics.ascent - metrics.descent) / 2)));
            top += Row();
        };
        line(dark ? "Dark" : "Light", false, 1);
        line("Selected tab", true, 1);
        line("Open tab", false, paint.open);
        line("Sleeping tab", false, paint.sleeping);
        SetDrawingMode(B_OP_COPY);
    }
    SidebarPaint fPaint[2];
};

// A slider that says its value: "Angle: 160°".
class ThemeSlider final : public BSlider {
public:
    ThemeSlider(const char* name, const char* label, const char* unit, int32 maximum, int32 step, int32 value)
        : BSlider(name, label, new BMessage(kSliderMoved), 0, maximum, B_HORIZONTAL, B_TRIANGLE_THUMB), fUnit(unit)
    {
        SetModificationMessage(new BMessage(kSliderMoved));
        SetKeyIncrementValue(step);
        SetValue(value);
    }
    const char* UpdateText() const override
    {
        fText.SetToFormat("%" B_PRId32 "%s", Value(), fUnit);
        return fText.String();
    }
private:
    const char* fUnit;
    mutable BString fText;
};

// The space bar in a BColorControl makes the colour black, as in a check box.
class ThemePicker final : public BColorControl {
public:
    ThemePicker() : BColorControl(B_ORIGIN, B_CELLS_32x8, 7, "theme-picker", new BMessage(kColorPicked)) {}
    void KeyDown(const char* bytes, int32 count) override
    {
        if (count != 1 || bytes[0] != B_SPACE) BColorControl::KeyDown(bytes, count);
    }
};

class SpaceThemeWindow final : public BWindow {
public:
    SpaceThemeWindow(BWindow* owner, const std::string& space, const std::string& name, SpaceTheme theme, bool themed)
        : BWindow(BRect(0, 0, 360, 300), (std::string("Theme of “") + name + "”").c_str(), B_MODAL_WINDOW_LOOK, B_MODAL_SUBSET_WINDOW_FEEL,
            B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fOwner(owner), fSpace(space), fTheme(std::move(theme))
    {
        AddToSubset(owner);
        auto* heading = new BStringView("theme-heading", Title());
        heading->SetFont(be_bold_font);
        heading->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        heading->SetTruncation(B_TRUNCATE_END);
        fPreview = new ThemePreview;
        // Its place stays when it is empty, so that nothing jumps.
        fNote = new BStringView("theme-note", "");
        const char* longest = "Shown weaker than chosen in light colors, so that text stays readable.";
        fNote->SetExplicitMinSize(BSize(std::ceil(be_plain_font->StringWidth(longest)) + 4, B_SIZE_UNSET));
        fNote->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        auto* swatches = new BGroupView("theme-colours", B_HORIZONTAL, B_USE_SMALL_SPACING);
        for (size_t i = 0; i < kMaxThemeColors; ++i) {
            BMessage* show = new BMessage(kColorShown);
            show->AddInt32("index", int32(i));
            fSwatches[i] = new BButton(kOrdinals[i], "", show);
            fSwatches[i]->SetBehavior(BButton::B_TOGGLE_BEHAVIOR);
            swatches->GroupLayout()->AddView(fSwatches[i]);
        }
        fAdd = new BButton("theme-add", "Add color", new BMessage(kColorAdded));
        fRemove = new BButton("theme-remove", "Remove", new BMessage(kColorRemoved));
        fPicker = new ThemePicker;
        fAngle = new ThemeSlider("theme-angle", "Angle:", "°", 359, 15, fTheme.angle);
        fAngle->SetToolTip("0° runs up, 90° to the right, 180° down");
        fStrength = new ThemeSlider("theme-strength", "Strength:", " %", 100, 5, fTheme.strength);
        fGrain = new ThemeSlider("theme-grain", "Grain:", " %", 100, 5, fTheme.grain);
        auto* done = new BButton("done", "Done", new BMessage(kDone));
        auto* none = new BButton("none", "No theme", new BMessage(kNoTheme));
        none->SetToolTip("The space keeps the nearest color");
        none->SetEnabled(themed);
        BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_DEFAULT_SPACING)
            .SetInsets(B_USE_WINDOW_SPACING)
            .Add(heading)
            .AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
                .Add(fPreview)
                .Add(fNote)
            .End()
            .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
                .Add(swatches)
                .AddGlue()
                .Add(fAdd)
                .Add(fRemove)
            .End()
            .AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
                .Add(fPicker)
                .AddGlue()
            .End()
            .AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING)
                .Add(fAngle, 5)
                .Add(fStrength, 3)
                .Add(fGrain, 3)
            .End()
            .AddGroup(B_HORIZONTAL)
                .Add(none)
                .AddGlue()
                .Add(new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(done)
            .End();
        SetDefaultButton(done);
        ShowTheme();
        fSwatches[0]->MakeFocus();
        CenterIn(owner->Frame());
    }
    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
            case kColorShown:
                fShown = std::clamp<size_t>(message->GetInt32("index", 0), 0, fTheme.colors.size() - 1);
                break;
            case kColorPicked: fTheme.colors[fShown] = Packed(fPicker->ValueAsColor()); break;
            case kColorAdded:
                if (fTheme.colors.size() >= kMaxThemeColors) return;
                // Not one that is there already.
                for (const char* name : { "pink", "yellow", "cyan", "blue" }) {
                    const uint32_t rgb = FindGroupColor(name).rgb;
                    if (std::find(fTheme.colors.begin(), fTheme.colors.end(), rgb) != fTheme.colors.end()) continue;
                    fTheme.colors.push_back(rgb);
                    break;
                }
                fShown = fTheme.colors.size() - 1;
                fSwatches[fShown]->MakeFocus();
                break;
            case kColorRemoved:
                if (fTheme.colors.size() < 2) return;
                fTheme.colors.erase(fTheme.colors.begin() + fShown);
                fShown = std::min(fShown, fTheme.colors.size() - 1);
                fSwatches[fShown]->MakeFocus();
                break;
            case kSliderMoved:
                fTheme.angle = fAngle->Value();
                fTheme.strength = fStrength->Value();
                fTheme.grain = fGrain->Value();
                break;
            case kNoTheme: fTheme.colors.clear(); [[fallthrough]];
            case kDone: {
                BMessage answer(kSpaceAction);
                answer.AddString("space", fSpace.c_str());
                answer.AddString("action", "theme");
                for (const uint32_t color : fTheme.colors) answer.AddString("colors", ThemeColorText(color).c_str());
                answer.AddInt32("angle", fTheme.angle);
                answer.AddInt32("strength", fTheme.strength);
                answer.AddInt32("grain", fTheme.grain);
                BMessenger(fOwner).SendMessage(&answer);
                Quit();
                return;
            }
            default: BWindow::MessageReceived(message); return;
        }
        ShowTheme();
    }
private:
    void ShowTheme()
    {
        for (size_t i = 0; i < kMaxThemeColors; ++i) {
            auto* swatch = fSwatches[i];
            const bool used = i < fTheme.colors.size();
            if (used == swatch->IsHidden(swatch)) used ? swatch->Show() : swatch->Hide();
            if (!used) continue;
            const rgb_color color = Unpacked(fTheme.colors[i]);
            const int32 size = int32(std::ceil(be_plain_font->Size() * 1.2f));
            BBitmap sample(BRect(0, 0, 2 * size - 1, size - 1), B_RGBA32);
            for (int32 y = 0; y < size; ++y) {
                auto* row = reinterpret_cast<uint8*>(sample.Bits()) + y * sample.BytesPerRow();
                for (int32 x = 0; x < 2 * size; ++x, row += 4) {
                    const bool edge = !x || !y || x == 2 * size - 1 || y == size - 1;
                    const rgb_color shown = edge ? Between(color, {128, 128, 128, 255}, 0.6) : color;
                    row[0] = shown.blue; row[1] = shown.green; row[2] = shown.red; row[3] = 255;
                }
            }
            swatch->SetIcon(&sample);
            // Not darkened while its button is down: this is the colour.
            swatch->SetIconBitmap(&sample, B_ACTIVE_ICON_BITMAP);
            // The colour by its name, for whoever cannot see it.
            swatch->SetLabel(FindGroupColor(NearestSpaceColor(fTheme.colors[i])).label);
            swatch->SetToolTip((std::string(kOrdinals[i]) + ", " + ThemeColorText(fTheme.colors[i])).c_str());
            swatch->SetValue(i == fShown ? B_CONTROL_ON : B_CONTROL_OFF);
        }
        if (Packed(fPicker->ValueAsColor()) != fTheme.colors[fShown]) fPicker->SetValue(Unpacked(fTheme.colors[fShown]));
        fAdd->SetEnabled(fTheme.colors.size() < kMaxThemeColors);
        fRemove->SetEnabled(fTheme.colors.size() > 1);
        fAngle->SetEnabled(fTheme.colors.size() > 1);
        fPreview->Show(fTheme);
        const bool light = fPreview->Lowered(false), dark = fPreview->Lowered(true);
        fNote->SetText(light && dark ? "Shown weaker than chosen, so that text stays readable."
            : light ? "Shown weaker than chosen in light colors, so that text stays readable."
            : dark ? "Shown weaker than chosen in dark colors, so that text stays readable." : "");
    }
    BWindow* fOwner;
    std::string fSpace;
    SpaceTheme fTheme;
    size_t fShown = 0;
    ThemePreview* fPreview;
    BStringView* fNote;
    BButton* fSwatches[kMaxThemeColors];
    BButton *fAdd, *fRemove;
    BColorControl* fPicker;
    ThemeSlider *fAngle, *fStrength, *fGrain;
};
}

void ShowSpaceThemeWindow(BWindow* owner, const std::string& space, const std::string& name, const std::string& color,
    const std::optional<SpaceTheme>& theme)
{
    SpaceTheme shown;
    if (theme) shown = *theme;
    else shown.colors = { FindGroupColor(color.empty() ? "blue" : color).rgb };
    (new SpaceThemeWindow(owner, space, name, shown, theme.has_value()))->Show();
}
}
