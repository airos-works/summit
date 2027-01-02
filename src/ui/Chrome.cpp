#include "Chrome.h"
#include "FontSize.h"
#include "BookmarkImport.h"
#include "Messages.h"
#include "FeatureMessages.h"
#include <Cursor.h>
#include <PropertyInfo.h>
#include "core/Address.h"
#include "core/ExtensionPackage.h"
#include "core/KeyFocus.h"
#include "core/Pins.h"
#include "core/TabGroups.h"
#include <DataIO.h>
#include <TranslationUtils.h>
#include "core/Bookmarks.h"
#include "core/BookmarkQueries.h"
#include <TextControl.h>
#include <Window.h>
#include <Message.h>
#include <Bitmap.h>
#include <Application.h>
#include <Resources.h>
#include <IconUtils.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <ControlLook.h>
#include <MessageRunner.h>
#include <Entry.h>
#include <Path.h>
#include <Region.h>
#include <Shape.h>
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "ExtensionInstaller.h"
#include "TabCards.h"
#include "core/ExtensionPackage.h"
#include "Vpn.h"
#include <WebKit/WebKitView.h>
#include <cstring>
#include <dlfcn.h>
#endif
#include <algorithm>
#include <utility>
#include <atomic>
#include <map>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <set>

namespace summit {
static std::atomic<bool> sHaikuStyle { true };
void SetInterfaceStyle(bool haiku) { sHaikuStyle = haiku; }
bool HaikuInterfaceStyle() { return sHaikuStyle; }

static rgb_color Mix(rgb_color a, rgb_color b, float amount)
{
    auto channel = [amount](uint8 x, uint8 y) { return uint8(std::lround(x + (y - x) * amount)); };
    return { channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue), 255 };
}
static uint32_t Packed(rgb_color color) { return uint32_t(color.red) << 16 | uint32_t(color.green) << 8 | color.blue; }
// A title in the strip, faded to `alpha` where that can still be read on its
// background, and less where it can't (#1252).
static rgb_color TitleColor(rgb_color text, rgb_color background, double alpha)
{
    return Mix(background, text, float(ReadableFade({ Packed(text), alpha }, Packed(background))));
}

// A container's line under a tab: solid, or dashed for a temporary
// container (#634), in the view's high colour.
static void FillContainerLine(BView* view, BRect line, bool temporary)
{
    if (!temporary) {
        view->FillRect(line);
        return;
    }
    for (float left = line.left; left <= line.right; left += 6)
        view->FillRect(BRect(left, line.top, std::min(left + 3, line.right), line.bottom));
}

namespace {
std::mutex sPrivateWindowsLock;
std::set<const BWindow*> sPrivateWindows;
std::set<const BWindow*> sTorWindows;
}
void SetTorWindow(const BWindow* window, bool tor)
{
    std::lock_guard lock(sPrivateWindowsLock);
    if (tor) sTorWindows.insert(window);
    else sTorWindows.erase(window);
}
bool IsTorWindow(const BWindow* window)
{
    std::lock_guard lock(sPrivateWindowsLock);
    return window && sTorWindows.contains(window);
}
void SetPrivateWindow(const BWindow* window, bool privateBrowsing)
{
    std::lock_guard lock(sPrivateWindowsLock);
    if (privateBrowsing) sPrivateWindows.insert(window);
    else sPrivateWindows.erase(window);
}
bool IsPrivateWindow(const BWindow* window)
{
    std::lock_guard lock(sPrivateWindowsLock);
    return window && sPrivateWindows.contains(window);
}
ChromeColors ChromeColorsFor(bool privateBrowsing, bool tor)
{
    // Tor windows: a dark slate, so that they are told from private (purple)
    // ones at a glance.
    if (tor)
        return { {30, 36, 52, 255}, {236, 240, 248, 255}, {58, 68, 94, 255}, {246, 248, 252, 255}, true };
    if (privateBrowsing)
        return { {64, 42, 104, 255}, {243, 238, 252, 255}, {104, 76, 156, 255}, {250, 247, 255, 255}, true };
    return { ui_color(B_PANEL_BACKGROUND_COLOR), ui_color(B_PANEL_TEXT_COLOR),
        ui_color(B_CONTROL_BACKGROUND_COLOR), ui_color(B_CONTROL_TEXT_COLOR), false };
}
rgb_color ThemeColorFor(const BView* view, const char* key, rgb_color fallback)
{
#if SUMMIT_MODERN_WEBKIT && !defined(SUMMIT_BOOKMARK_TESTS)
    if (auto* window = view ? dynamic_cast<BrowserWindow*>(view->Window()) : nullptr)
        return window->ChromeColor(view, key, fallback);
#endif
    return fallback;
}

ChromeColors ChromeColorsFor(const BView* view)
{
    auto colors = ChromeColorsFor(view && IsPrivateWindow(view->Window()), view && IsTorWindow(view->Window()));
    colors.panel = ThemeColorFor(view, "toolbar", colors.panel);
    colors.text = ThemeColorFor(view, "toolbar_text", colors.text);
    colors.controlText = ThemeColorFor(view, "icons", ThemeColorFor(view, "toolbar_text", colors.controlText));
    // The buttons of the Haiku look have a face of their own.
    if (const auto* strip = ThemeBehind(view, &colors.panel)) {
        colors.text = strip->ThemeText();
        if (!HaikuInterfaceStyle()) colors.controlText = colors.text;
    }
    return colors;
}

const TabStripView* ThemeBehind(const BView* view, rgb_color* color)
{
    if (!view) return nullptr;
    const BRect bounds = view->Bounds();
    BPoint where((bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2);
    for (const BView* up = view->Parent(); up; view = up, up = up->Parent()) {
        // The address field's own buttons are on the field.
        if (dynamic_cast<const BTextControl*>(up)) return nullptr;
        where = view->ConvertToParent(where);
        const auto* top = dynamic_cast<const SidebarTop*>(up);
        if (!top) continue;
        if (!top->Strip()->ThemeShown()) return nullptr;
        if (color) *color = top->Strip()->ThemeAt(BPoint(where.x, where.y - top->Bounds().Height() - 1));
        return top->Strip();
    }
    return nullptr;
}

// A view's own ground, before what it draws.
static void FillGround(BView* view, rgb_color panel)
{
    if (ThemeBehind(view)) return;
    view->SetHighColor(panel);
    view->FillRect(view->Bounds());
}

// A real Haiku push button: frame and background from BControlLook.
static void DrawHaikuButton(BControl* control, BRect update, bool hover)
{
    BRect rect = control->Bounds();
    const auto colors = ChromeColorsFor(control);
    const rgb_color background = colors.panel;
    const rgb_color base = colors.control;
    uint32 flags = be_control_look->Flags(control);
    if (hover && control->IsEnabled()) flags |= BControlLook::B_HOVER;
    be_control_look->DrawButtonFrame(control, rect, update, base, background, flags);
    be_control_look->DrawButtonBackground(control, rect, update, base, flags);
}

static BSize ToolButtonSize()
{
    return HaikuInterfaceStyle() ? BSize(Scaled(30), Scaled(28)) : BSize(Scaled(34), Scaled(32));
}
float ToolIconSize() { return 4 * std::round(5 * FontScale()); }

void SidebarTop::Draw(BRect)
{
    // The line that TabStripView draws at its own edge.
    if (fStrip->ThemeShown()) {
        fStrip->DrawThemeOnTop();
        SetHighColor(Mix(fStrip->ThemeText(), fStrip->ThemeAt(BPoint(Bounds().right, -Bounds().Height() / 2)), 0.82f));
    } else SetHighColor(Mix(ThemeColorFor(this, "tab_background_text", ChromeColorsFor(this).text), ViewColor(), 0.82f));
    StrokeLine(Bounds().RightTop(), Bounds().RightBottom());
}
ToolButton::ToolButton(const char* name, const char* tooltip, Icon icon, uint32 message)
    : BButton(name, "", new BMessage(message)), fIcon(icon)
{
    SetToolTip(tooltip);
}
BSize ToolButton::MinSize() { return ToolButtonSize(); }
BSize ToolButton::MaxSize() { return ToolButtonSize(); }
BSize ToolButton::PreferredSize() { return ToolButtonSize(); }
static constexpr uint32 kToolButtonHeld = 'tbhd';
void ToolButton::MouseDown(BPoint where)
{
    fPressed = true;
    HideToolTip();
    fHoldTimer.reset();
    if (fMenuMessage.what && IsEnabled()) {
        int32 buttons = 0;
        if (Window() && Window()->CurrentMessage()) Window()->CurrentMessage()->FindInt32("buttons", &buttons);
        if (buttons & B_SECONDARY_MOUSE_BUTTON) {
            ShowMenu();
            return;
        }
        BMessage held(kToolButtonHeld);
        fHoldTimer = std::make_unique<BMessageRunner>(BMessenger(this), &held, 500000, 1);
    }
    if (int32 buttons = 0; fOpensTab && IsEnabled() && Window()->CurrentMessage()
        && Window()->CurrentMessage()->FindInt32("buttons", &buttons) == B_OK && (buttons & B_TERTIARY_MOUSE_BUTTON)) {
        fHoldTimer.reset();
        fMiddle = true;
        SetMouseEventMask(B_POINTER_EVENTS);
        SetValue(B_CONTROL_ON);
        return;
    }
    BButton::MouseDown(where);
}
void ToolButton::MouseUp(BPoint where)
{
    fHoldTimer.reset();
    if (fMiddle) {
        SetValue(B_CONTROL_OFF);
        if (Bounds().Contains(where)) Invoke();
        fMiddle = false;
        return;
    }
    BButton::MouseUp(where);
}
status_t ToolButton::Invoke(BMessage* message)
{
    if (!fOpensTab || message || !(fMiddle || (modifiers() & B_COMMAND_KEY))) return BButton::Invoke(message);
    BMessage open(*Message());
    open.AddBool("new_tab", true);
    open.AddBool("front", modifiers() & B_SHIFT_KEY);
    return BButton::Invoke(&open);
}
void ToolButton::MessageReceived(BMessage* message)
{
    if (message->what != kToolButtonHeld) {
        BButton::MessageReceived(message);
        return;
    }
    fHoldTimer.reset();
    BPoint where;
    uint32 buttons = 0;
    GetMouse(&where, &buttons, false);
    // Still pressed: the menu takes over the press, which no longer clicks.
    if (!IsTracking() || !(buttons & B_PRIMARY_MOUSE_BUTTON)) return;
    SetTracking(false);
    SetValue(B_CONTROL_OFF);
    ShowMenu();
}
void ToolButton::ShowMenu()
{
    if (!Window()) return;
    // The tooltip would cover the menu's first entry.
    HideToolTip();
    BMessage menu(fMenuMessage);
    menu.AddPoint("where", ConvertToScreen(BPoint(Bounds().left, Bounds().bottom + 1)));
    menu.AddRect("button", ConvertToScreen(Bounds()));
    Window()->PostMessage(&menu);
}
void ToolButton::MouseMoved(BPoint where, uint32 transit, const BMessage* drag)
{
    const bool hover = transit == B_ENTERED_VIEW || transit == B_INSIDE_VIEW;
    if (!hover) fPressed = false;
    if (hover != fHover) { fHover = hover; Invalidate(); }
    BButton::MouseMoved(where, transit, drag);
}
// The Safari-like look's flat button: a rounded highlight when pressed or focused.
static void DrawFlatButton(BView* view, bool pressed, bool focused, const ChromeColors& colors)
{
    FillGround(view, colors.panel);
    if (pressed || focused) {
        view->SetHighColor(Mix(colors.panel, colors.text, pressed ? 0.16f : 0.09f));
        view->FillRoundRect(view->Bounds().InsetByCopy(2, 2), 5, 5);
    }
}

// air/OS draws a bitmap given B_DEVICE_PIXEL_BITMAP (the value of air/OS's
// InterfaceDefs.h) one to one in frame buffer pixels, from the pixel its
// destination starts on. Releases that can have BScreen::DeviceScale(); Haiku
// R1/beta6 and older air/OS do not, so it is looked up at run time.
static constexpr uint32 kDevicePixelBitmap = 0x00001000;

static bool DevicePixelBitmaps()
{
    static const bool available = dlsym(RTLD_DEFAULT, "_ZN7BScreen11DeviceScaleEv") != nullptr;
    return available;
}

// Font Awesome silhouettes are native vectors, rasterized at the display's
// density and tinted with the control's current theme/state color. Keep their
// whole canvas: trimming would enlarge narrow glyphs and erase optical sizing.
ToolButton::~ToolButton() = default;
void ToolButton::UpdateIconBitmap(rgb_color ink)
{
    float scale = 1;
#if SUMMIT_MODERN_WEBKIT
    scale = BWebKitDisplayScale();
#endif
    const int size = std::max(1, int(std::ceil(ToolIconSize() * scale)));
    if (size == fBitmapSize && fBitmapIcon == fIcon && fBitmapInk == ink) return;
    fBitmapSize = size;
    fBitmapIcon = fIcon;
    fBitmapInk = ink;
    fBitmap.reset();
    // BResources is shared across window threads.
    static std::mutex lock;
    std::lock_guard guard(lock);
    auto* resources = BApplication::AppResources();
    size_t bytes = 0;
    auto* data = resources ? static_cast<const uint8*>(resources->LoadResource('VICN', 201 + int(fIcon), &bytes)) : nullptr;
    auto bitmap = std::make_unique<BBitmap>(BRect(0, 0, size - 1, size - 1), B_RGBA32);
    if (!data || bitmap->InitCheck() != B_OK || BIconUtils::GetVectorIcon(data, bytes, bitmap.get()) != B_OK)
        return;
    // B_RGBA32 stores BGRA on Haiku's supported little-endian architectures.
    // Preserve vector antialiasing in the alpha channel; RGB is straight alpha.
    for (int y = 0; y < size; ++y) {
        auto* pixel = static_cast<uint8*>(bitmap->Bits()) + y * bitmap->BytesPerRow();
        for (int x = 0; x < size; ++x, pixel += 4) {
            pixel[0] = ink.blue;
            pixel[1] = ink.green;
            pixel[2] = ink.red;
        }
    }
    fBitmap = std::move(bitmap);
}

void ToolButton::Draw(BRect update)
{
    rgb_color ink;
    const auto colors = ChromeColorsFor(this);
    if (fField) {
        SetHighColor(fField->back);
        FillRect(Bounds());
        if (Value() || IsFocus()) {
            SetHighColor(Mix(fField->back, fField->ink, Value() ? 0.16f : 0.09f));
            FillRoundRect(Bounds().InsetByCopy(1, 1), 5, 5);
        }
        ink = fField->ink;
    } else if (HaikuInterfaceStyle()) {
        DrawHaikuButton(this, update, fHover);
        ink = IsEnabled() ? colors.controlText : Mix(colors.controlText, colors.control, 0.6f);
    } else {
        DrawFlatButton(this, Value(), IsFocus() || (fHover && IsEnabled()), colors);
        ink = IsEnabled() ? colors.text : Mix(colors.text, colors.panel, 0.55f);
    }
    if (IsEnabled()) {
        const auto background = fField ? fField->back : HaikuInterfaceStyle() ? colors.control : colors.panel;
        const bool dark = int(background.red) + background.green + background.blue < 384;
        if (fIcon == Icon::BookmarkFilled || fIcon == Icon::LockWarning)
            ink = dark ? rgb_color{255, 208, 112, 255} : rgb_color{151, 96, 0, 255};
        else if (fIcon == Icon::ReaderActive || fIcon == Icon::TranslateActive)
            ink = dark ? rgb_color{131, 222, 191, 255} : rgb_color{30, 111, 85, 255};
        else if (fIcon == Icon::OffTheRecord)
            // The purple of private windows (#345).
            ink = dark ? rgb_color{196, 166, 255, 255} : rgb_color{104, 58, 168, 255};
        else if (fAlert)
            ink = dark ? rgb_color{255, 120, 110, 255} : rgb_color{200, 32, 32, 255};
    }
    UpdateIconBitmap(ink);
    if (fBitmap) {
        const float size = ToolIconSize();
        const float x = std::floor((Bounds().Width() + 1 - size) / 2) + (Value() ? 1 : 0);
        const float y = std::floor((Bounds().Height() + 1 - size) / 2) + (Value() ? 1 : 0);
        SetDrawingMode(B_OP_ALPHA);
        SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
        // The icon has the screen's density (its points are a whole number of
        // pixels at every air/OS scale): drawn one to one it stays sharp at
        // 125, 150 and 175 percent, where scaling it to fit blurred it.
        if (fBitmapSize > size && DevicePixelBitmaps())
            DrawBitmap(fBitmap.get(), fBitmap->Bounds(), BRect(x, y, x + size - 1, y + size - 1), kDevicePixelBitmap);
        else
            DrawBitmap(fBitmap.get(), fBitmap->Bounds(), BRect(x, y, x + size - 1, y + size - 1), B_FILTER_BITMAP_BILINEAR);
        SetDrawingMode(B_OP_COPY);
        return;
    }
    SetHighColor(ink);
    SetDrawingMode(B_OP_ALPHA);
    SetPenSize(1.6f);
    BPoint c(std::floor(Bounds().Width() / 2) + 0.5f, std::floor(Bounds().Height() / 2) + 0.5f);
    if (HaikuInterfaceStyle() && Value()) c += BPoint(1, 1);
    // Drawn for the 20-point canvas.
    PushState();
    BAffineTransform larger;
    larger.ScaleBy(c, ToolIconSize() / 20);
    SetTransform(larger);
    auto line = [&](float x1, float y1, float x2, float y2) {
        StrokeLine(c + BPoint(x1, y1), c + BPoint(x2, y2));
    };
    switch (fIcon) {
        case Icon::Reader: case Icon::ReaderActive:
            if (fIcon == Icon::ReaderActive) SetHighColor(rgb_color { 44, 125, 104, 255 });
            line(-8, -7, -8, 6); line(8, -7, 8, 6); line(0, -5, 0, 8);
            line(-8, -7, -3, -7); line(-3, -7, 0, -5); line(0, -5, 3, -7); line(3, -7, 8, -7);
            line(-8, 6, -3, 6); line(-3, 6, 0, 8); line(0, 8, 3, 6); line(3, 6, 8, 6);
            line(-6, -2, -2, -2); line(2, -2, 6, -2); line(-6, 1, -2, 1); line(2, 1, 6, 1);
            break;
        case Icon::More:
            for (float x : {-6.0f, 0.0f, 6.0f}) FillEllipse(c + BPoint(x, 0), 1.3f, 1.3f);
            break;
        case Icon::Back: line(3, -6, -3, 0); line(-3, 0, 3, 6); break;
        case Icon::Forward: line(-3, -6, 3, 0); line(3, 0, -3, 6); break;
        case Icon::Plus: line(-6, 0, 6, 0); line(0, -6, 0, 6); break;
        case Icon::Go: line(-6, 0, 5, 0); line(1, -5, 6, 0); line(6, 0, 1, 5); break;
        case Icon::Stop: line(-5, -5, 5, 5); line(5, -5, -5, 5); break;
        case Icon::Reload:
            StrokeArc(BRect(c.x - 6, c.y - 6, c.x + 6, c.y + 6), 40, 290);
            line(6, -7, 6, -1); line(6, -1, 1, -2); break;
        case Icon::Bookmark: case Icon::BookmarkFilled: {
            BPoint points[10];
            for (int i = 0; i < 10; ++i) {
                const float angle = -1.5707963f + i * 0.6283185f;
                const float radius = i % 2 ? 3.5f : 8.0f;
                points[i] = c + BPoint(std::cos(angle) * radius, std::sin(angle) * radius);
            }
            if (fIcon == Icon::BookmarkFilled && IsEnabled()) {
                // The current page is bookmarked: green here, gold in the Haiku look.
                SetHighColor(HaikuInterfaceStyle() ? rgb_color{255, 203, 0, 255} : rgb_color{44, 125, 104, 255});
                FillPolygon(points, 10);
                SetHighColor(ink);
            }
            StrokePolygon(points, 10); break;
        }
        case Icon::Downloads:
            line(0, -8, 0, 3); line(-4, -1, 0, 3); line(0, 3, 4, -1);
            line(-7, 3, -7, 7); line(-7, 7, 7, 7); line(7, 7, 7, 3); break;
        case Icon::Home:
            line(-8, 1, 0, -7); line(0, -7, 8, 1);
            line(-5, -1, -5, 7); line(-5, 7, 5, 7); line(5, 7, 5, -1); break;
        case Icon::Lock: case Icon::LockWarning:
            StrokeArc(BRect(c.x - 4, c.y - 8, c.x + 4, c.y), 0, 180);
            StrokeRoundRect(BRect(c.x - 6, c.y - 1, c.x + 6, c.y + 8), 2, 2); break;
        case Icon::Translate: case Icon::TranslateActive:
            // Without the vector resource: "A" beside a box, as Font Awesome's.
            StrokeRoundRect(BRect(c.x - 9, c.y - 7, c.x + 1, c.y + 7), 2, 2);
            line(3, 7, 6, -7); line(6, -7, 9, 7); line(4, 3, 8, 3); break;
        case Icon::Feed:
            // Without the vector resource: a dot and two arcs.
            FillEllipse(BPoint(c.x - 5, c.y + 5), 2, 2);
            StrokeArc(BPoint(c.x - 7, c.y + 7), 7, 7, 0, 90);
            StrokeArc(BPoint(c.x - 7, c.y + 7), 13, 13, 0, 90); break;
        case Icon::Onion:
            // Tor's onion: rings round a centre, a sprout on top (#331).
            StrokeEllipse(BPoint(c.x, c.y + 1), 7, 7);
            StrokeEllipse(BPoint(c.x, c.y + 1), 4, 4);
            FillEllipse(BPoint(c.x, c.y + 1), 1.5f, 1.5f);
            line(0, -6, 3, -9); break;
        case Icon::Screen:
            // A display on its stand.
            StrokeRoundRect(BRect(c.x - 8, c.y - 7, c.x + 8, c.y + 4), 1.5f, 1.5f);
            line(0, 4, 0, 7); line(-4, 7, 4, 7); break;
        case Icon::Camera:
            StrokeRoundRect(BRect(c.x - 8, c.y - 5, c.x + 3, c.y + 5), 2, 2);
            line(3, -1, 8, -4); line(8, -4, 8, 4); line(8, 4, 3, 1); break;
        case Icon::OffTheRecord: {
            // A masquerade mask: a band with two eye holes, as other
            // browsers mark what is not recorded.
            BPoint mask[] = { c + BPoint(-9, -4), c + BPoint(-3, -3), c + BPoint(0, -1), c + BPoint(3, -3), c + BPoint(9, -4),
                c + BPoint(8, 3), c + BPoint(4, 5), c + BPoint(0, 2), c + BPoint(-4, 5), c + BPoint(-8, 3) };
            StrokePolygon(mask, 10);
            FillEllipse(c + BPoint(-4.5f, 0.5f), 2.2f, 1.4f);
            FillEllipse(c + BPoint(4.5f, 0.5f), 2.2f, 1.4f);
            break;
        }
        case Icon::Media:
            // A pair of quavers.
            FillEllipse(BPoint(c.x - 5, c.y + 5), 3, 2.3f);
            FillEllipse(BPoint(c.x + 5, c.y + 3), 3, 2.3f);
            line(-2.5f, 5, -2.5f, -6); line(7.5f, 3, 7.5f, -8);
            SetPenSize(2.4f);
            line(-2.5f, -6, 7.5f, -8);
            break;
        case Icon::Tweaks: {
            // A paintbrush: the handle, the ferrule and the bristles.
            line(7, -8, 0, -1);
            SetPenSize(2.6f);
            line(1, -2, -1, 0);
            SetPenSize(1.4f);
            BPoint bristles[] = { c + BPoint(-1, 0), c + BPoint(-5, 2), c + BPoint(-8, 8), c + BPoint(-2, 5), c + BPoint(1, 1) };
            FillPolygon(bristles, 5);
            break;
        }
        // Vectors only.
        case Icon::Pin: case Icon::PinFilled: break;
        case Icon::Microphone:
            StrokeRoundRect(BRect(c.x - 3, c.y - 8, c.x + 3, c.y + 2), 3, 3);
            StrokeArc(BRect(c.x - 6, c.y - 4, c.x + 6, c.y + 5), 180, 180);
            line(0, 5, 0, 8); line(-3, 8, 3, 8); break;
    }
    PopState();
    SetPenSize(1);
    SetDrawingMode(B_OP_COPY);
}

ZoomButton::ZoomButton() : BButton("zoom", "100%", new BMessage(kZoomReset))
{
    SetToolTip("Reset the zoom to 100%");
}
void ZoomButton::SetZoom(double zoom)
{
    const std::string label = std::to_string(std::lround(zoom * 100)) + "%";
    if (label != Label()) { SetLabel(label.c_str()); Invalidate(); }
}
BSize ZoomButton::MinSize() { return BSize(std::ceil(StringWidth("888%")) + Scaled(18), ToolButtonSize().Height()); }
BSize ZoomButton::MaxSize() { return MinSize(); }
BSize ZoomButton::PreferredSize() { return MinSize(); }
void ZoomButton::MouseMoved(BPoint where, uint32 transit, const BMessage* drag)
{
    const bool hover = transit == B_ENTERED_VIEW || transit == B_INSIDE_VIEW;
    if (hover != fHover) { fHover = hover; Invalidate(); }
    BButton::MouseMoved(where, transit, drag);
}
void ZoomButton::Draw(BRect update)
{
    const auto colors = ChromeColorsFor(this);
    rgb_color ink;
    if (HaikuInterfaceStyle()) {
        DrawHaikuButton(this, update, fHover);
        ink = colors.controlText;
    } else {
        // A pill, like Firefox's zoom indicator in the address bar.
        FillGround(this, colors.panel);
        SetHighColor(colors.privateBrowsing ? Mix(colors.panel, colors.control, Value() ? 1.0f : 0.7f)
            : colors.Dark() ? Mix(colors.panel, colors.text, Value() ? 0.24f : fHover ? 0.18f : 0.12f)
            : Value() ? rgb_color{200, 216, 212, 255} : fHover ? rgb_color{212, 225, 222, 255} : rgb_color{225, 232, 230, 255});
        FillRoundRect(Bounds().InsetByCopy(2, 4), 8, 8);
        if (IsFocus()) {
            SetHighColor(colors.text);
            StrokeRoundRect(Bounds().InsetByCopy(2, 4), 8, 8);
        }
        ink = colors.Dark() ? colors.text : rgb_color{49, 69, 66, 255};
    }
    font_height metrics;
    GetFontHeight(&metrics);
    const float width = StringWidth(Label());
    BPoint origin(std::floor((Bounds().Width() - width) / 2) + 0.5f,
        std::floor((Bounds().Height() + metrics.ascent - metrics.descent) / 2));
    if (HaikuInterfaceStyle() && Value()) origin += BPoint(1, 1);
    SetHighColor(ink);
    SetDrawingMode(B_OP_OVER);
    DrawString(Label(), origin);
    SetDrawingMode(B_OP_COPY);
}

#if SUMMIT_MODERN_WEBKIT
// The VPN button (#333, Vpn.h).
VpnButton::VpnButton() : BButton("vpn", "VPN", new BMessage(kVpnMenu))
{
    SetToolTip("Proton VPN");
}
void VpnButton::SetState(const VpnState& state)
{
    // While connected, the exit country's code beside "VPN".
    const std::string text = state.Up() && !state.exitCountry.empty() ? "VPN " + state.exitCountry : "VPN";
    const auto connection = state.running && state.answered ? state.connection : VpnState::Disconnected;
    const std::string tip = VpnSummary(state);
    if (tip != fTip) { fTip = tip; SetToolTip(tip.c_str()); }
    if (text == fText && connection == fConnection) return;
    const bool resized = text.size() != fText.size();
    fText = text;
    fConnection = connection;
    if (resized) InvalidateLayout();
    Invalidate();
}
BSize VpnButton::MinSize()
{
    BFont font(be_bold_font);
    font.SetSize(std::round(be_plain_font->Size() * 0.85f));
    return BSize(std::ceil(font.StringWidth(fText.c_str())) + Scaled(22), ToolButtonSize().Height());
}
BSize VpnButton::MaxSize() { return MinSize(); }
BSize VpnButton::PreferredSize() { return MinSize(); }
void VpnButton::MouseMoved(BPoint where, uint32 transit, const BMessage* drag)
{
    const bool hover = transit == B_ENTERED_VIEW || transit == B_INSIDE_VIEW;
    if (hover != fHover) { fHover = hover; Invalidate(); }
    BButton::MouseMoved(where, transit, drag);
}
void VpnButton::MouseDown(BPoint)
{
    // The menu opens on the press, as the Back button's does when held.
    if (!Window()) return;
    HideToolTip();
    BMessage menu(kVpnMenu);
    menu.AddPoint("where", ConvertToScreen(BPoint(Bounds().left, Bounds().bottom + 1)));
    menu.AddRect("button", ConvertToScreen(Bounds()));
    Window()->PostMessage(&menu);
}
void VpnButton::Draw(BRect update)
{
    const auto colors = ChromeColorsFor(this);
    if (HaikuInterfaceStyle()) DrawHaikuButton(this, update, fHover);
    else DrawFlatButton(this, Value(), IsFocus(), colors);
    // A pill: outlined while off, amber while it connects, green when up.
    BRect pill = Bounds().InsetByCopy(4, HaikuInterfaceStyle() ? 6 : 7);
    pill.left = std::floor(pill.left) + 0.5f;
    pill.right = std::floor(pill.right) - 0.5f;
    const float radius = pill.Height() / 2;
    // Not a theme's colour on the Haiku look's button.
    const rgb_color face = HaikuInterfaceStyle() && ThemeBehind(this) ? colors.control : colors.panel;
    rgb_color fill, ink;
    switch (fConnection) {
    case VpnState::Connected: fill = { 46, 150, 92, 255 }; ink = { 255, 255, 255, 255 }; break;
    case VpnState::Connecting: case VpnState::Disconnecting: fill = { 222, 152, 30, 255 }; ink = { 255, 255, 255, 255 }; break;
    case VpnState::Error: fill = { 200, 60, 50, 255 }; ink = { 255, 255, 255, 255 }; break;
    default:
        fill = Mix(face, colors.controlText, fHover ? 0.16f : 0.08f);
        ink = Mix(face, colors.controlText, 0.8f);
        break;
    }
    if (fHover && fConnection != VpnState::Disconnected) fill = Mix(fill, rgb_color{ 0, 0, 0, 255 }, 0.12f);
    SetDrawingMode(B_OP_ALPHA);
    SetHighColor(fill);
    FillRoundRect(pill, radius, radius);
    if (fConnection == VpnState::Disconnected) {
        SetHighColor(Mix(face, colors.controlText, 0.45f));
        StrokeRoundRect(pill, radius, radius);
    }
    BFont font(be_bold_font);
    font.SetSize(std::round(be_plain_font->Size() * 0.85f));
    SetFont(&font);
    font_height metrics;
    font.GetHeight(&metrics);
    const float width = font.StringWidth(fText.c_str());
    BPoint origin(std::floor((Bounds().Width() - width) / 2) + 0.5f,
        std::floor((Bounds().Height() + metrics.ascent - metrics.descent) / 2));
    SetHighColor(ink);
    SetDrawingMode(B_OP_OVER);
    DrawString(fText.c_str(), origin);
    SetDrawingMode(B_OP_COPY);
}
#endif

PrivateBadge::PrivateBadge(bool tor) : BView(tor ? "tor-badge" : "private-badge", B_WILL_DRAW), fTor(tor)
{
    SetViewColor(B_TRANSPARENT_COLOR);
    SetToolTip(tor ? "Private window with Tor: its pages connect through the Tor network, and Summit forgets them, their "
                     "cookies and site data when the last Tor window closes."
                   : "Private window: Summit forgets its pages, cookies and site data when the last private window closes.");
}
BSize PrivateBadge::MinSize()
{
    BFont font(be_bold_font);
    return BSize(std::ceil(font.StringWidth(fTor ? "Tor" : "Private")) + 44, ToolButtonSize().Height());
}
BSize PrivateBadge::MaxSize() { return MinSize(); }
BSize PrivateBadge::PreferredSize() { return MinSize(); }
void PrivateBadge::Draw(BRect)
{
    const auto colors = ChromeColorsFor(this);
    SetHighColor(colors.panel);
    FillRect(Bounds());
    const BRect pill = Bounds().InsetByCopy(1, 3);
    // Tor's purple for Tor windows.
    const rgb_color fill = fTor ? rgb_color{125, 70, 152, 255}
        : colors.privateBrowsing ? rgb_color{132, 96, 196, 255} : rgb_color{110, 80, 170, 255};
    SetHighColor(fill);
    FillRoundRect(pill, pill.Height() / 2, pill.Height() / 2);
    const float cy = std::floor((pill.top + pill.bottom) / 2) + 0.5f;
    const float x = pill.left + 9;
    SetHighColor(255, 255, 255);
    if (fTor) {
        // An onion: rings round a centre, with a sprout on top.
        SetPenSize(1.4f);
        const BPoint centre(x + 9, cy + 1);
        StrokeEllipse(centre, 6.5f, 6.5f);
        StrokeEllipse(centre, 4.2f, 4.2f);
        FillEllipse(centre, 2, 2);
        StrokeLine(BPoint(centre.x, centre.y - 6.5f), BPoint(centre.x + 2.5f, centre.y - 9.5f));
        SetPenSize(1);
    } else {
        // A domino mask.
        FillRoundRect(BRect(x, cy - 4.5f, x + 18, cy + 4.5f), 4.5f, 4.5f);
        SetHighColor(fill);
        FillEllipse(BPoint(x + 5, cy), 2.8f, 2.1f);
        FillEllipse(BPoint(x + 13, cy), 2.8f, 2.1f);
    }
    BFont font(be_bold_font);
    SetFont(&font);
    font_height metrics;
    font.GetHeight(&metrics);
    SetHighColor(255, 255, 255);
    SetDrawingMode(B_OP_OVER);
    DrawString(fTor ? "Tor" : "Private", BPoint(x + 24, std::floor(cy + (metrics.ascent - metrics.descent) / 2)));
    SetDrawingMode(B_OP_COPY);
}

#if SUMMIT_MODERN_WEBKIT
ExtensionActionButton::ExtensionActionButton(const char* identifier, bool pageAction)
    : BButton((std::string(pageAction ? "page-action-" : "extension-action-") + identifier).c_str(), "", nullptr)
    , fIdentifier(identifier), fPageAction(pageAction)
{
}
status_t ExtensionActionButton::Invoke(BMessage* message)
{
    BMessage click(message ? *message : Message() ? *Message() : BMessage());
    click.RemoveName("modifiers");
    click.RemoveName("button");
    // The click's own modifiers (its mouse-down message), else the keyboard's.
    click.AddInt32("modifiers", fClickModifiers >= 0 ? fClickModifiers : static_cast<int32>(modifiers()));
    click.AddInt32("button", (fClickButtons & B_TERTIARY_MOUSE_BUTTON) ? 1 : 0);
    fClickButtons = 0;
    fClickModifiers = -1;
    return BButton::Invoke(&click);
}
BSize ExtensionActionButton::MinSize() { return ToolButtonSize(); }
BSize ExtensionActionButton::MaxSize() { return ToolButtonSize(); }
BSize ExtensionActionButton::PreferredSize() { return ToolButtonSize(); }
ExtensionActionButton::~ExtensionActionButton() = default;

void ExtensionActionButton::SetAction(const BMessage& action, uint64 snapshot)
{
    const char* title = "";
    action.FindString("title", &title);
    if (!*title) action.FindString("name", &title);
    auto label = ExtensionDisplayText(title);
    SetLabel(label.c_str());
    const char* badge = "";
    action.FindString("badge", &badge);
    fBadge = ExtensionDisplayText(badge);
    const auto unpack = [](uint32 color) {
        return rgb_color { uint8(color >> 24), uint8(color >> 16), uint8(color >> 8), uint8(color) };
    };
    fBadgeBackground = unpack(action.GetUInt32("badge_background_rgba", 0xD90000FF));
    fBadgeTextColor = unpack(action.GetUInt32("badge_text_rgba", 0xFFFFFFFF));
    SetToolTip((label + (fBadge.empty() ? "" : " — " + fBadge)).c_str());
    auto* message = new BMessage(action);
    message->what = kActivateExtensionAction;
    message->AddUInt64("snapshot", snapshot);
    SetMessage(message);
    fPreload = *message;
    // A page action's popup is not preloaded (the engine preloads the
    // toolbar action's).
    fPreload.what = fPageAction ? 0 : kPreloadExtensionAction;
    fBitmap.reset();
    const void* pixels = nullptr;
    ssize_t length = 0;
    // On a screen drawn at twice the density the 32 pixel icon fills the
    // same 16 point square pixel for pixel.
    int32 size = 16;
    if (BWebKitDisplayScale() > 1.25f && action.FindData("icon_bgra_32", B_RAW_TYPE, &pixels, &length) == B_OK
        && length == 32 * 32 * 4)
        size = 32;
    else if (action.FindData("icon_bgra", B_RAW_TYPE, &pixels, &length) != B_OK || length != 16 * 16 * 4)
        pixels = nullptr;
    if (pixels) {
        auto bitmap = std::make_unique<BBitmap>(BRect(0, 0, size - 1, size - 1), B_RGBA32);
        if (bitmap->InitCheck() == B_OK) {
            for (int row = 0; row < size; ++row)
                std::memcpy(static_cast<uint8*>(bitmap->Bits()) + row * bitmap->BytesPerRow(),
                    static_cast<const uint8*>(pixels) + row * size * 4, size * 4);
            fBitmap = std::move(bitmap);
        }
    }
    SetEnabled(action.GetBool("enabled", false));
    Invalidate();
}

// Loading a popup page takes longer than showing it, so the page starts
// loading as soon as the pointer reaches the button, as Firefox does; the
// click that follows only has to show the window.
void ExtensionActionButton::Preload()
{
    if (IsEnabled() && Window() && fPreload.what == kPreloadExtensionAction) Window()->PostMessage(&fPreload);
}

void ExtensionActionButton::MouseMoved(BPoint where, uint32 transit, const BMessage* drag)
{
    if (transit == B_EXITED_VIEW || transit == B_OUTSIDE_VIEW) fPressed = false;
    BButton::MouseMoved(where, transit, drag);
    if (transit == B_ENTERED_VIEW && !drag) Preload();
}

void ExtensionActionButton::MouseDown(BPoint where)
{
    fPressed = true;
    HideToolTip();
    int32 buttons = 0;
    if (Window() && Window()->CurrentMessage()) Window()->CurrentMessage()->FindInt32("buttons", &buttons);
    if (buttons & B_SECONDARY_MOUSE_BUTTON) {
        // The button's own menu (the extension's items, Options, Unpin from
        // Toolbar), not the action.
        BMessage menu(kExtensionActionMenu);
        menu.AddString("extension_identifier", fIdentifier.c_str());
        menu.AddBool("page_action", fPageAction);
        menu.AddPoint("where", ConvertToScreen(where));
        Window()->PostMessage(&menu);
        return;
    }
    fClickButtons = buttons;
    fClickModifiers = Window()->CurrentMessage() ? Window()->CurrentMessage()->GetInt32("modifiers", -1) : -1;
    Preload();
    BButton::MouseDown(where);
}

void ExtensionActionButton::Draw(BRect update)
{
    SetDrawingMode(B_OP_COPY);
    const auto colors = ChromeColorsFor(this);
    if (HaikuInterfaceStyle()) DrawHaikuButton(this, update, false);
    else DrawFlatButton(this, Value(), IsFocus(), colors);
    // The icon's 16 points, larger with the font.
    const float side = 4 * std::round(4 * FontScale()) - 1;
    const BPoint origin(std::floor((Bounds().Width() - side) / 2), std::floor((Bounds().Height() - side) / 2));
    const BRect icon(origin, origin + BPoint(side, side));
    if (fBitmap) {
        SetDrawingMode(B_OP_ALPHA);
        SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
        DrawBitmap(fBitmap.get(), fBitmap->Bounds(), icon, B_FILTER_BITMAP_BILINEAR);
        SetDrawingMode(B_OP_COPY);
    } else {
        SetHighColor(IsEnabled() ? colors.Dark() ? rgb_color{131, 222, 191, 255} : rgb_color{49, 99, 84, 255}
            : Mix(colors.text, colors.panel, 0.55f));
        SetPenSize(1.5f);
        StrokeRoundRect(icon, 3, 3);
        const float middle = side / 2, arm = std::floor(side * 0.23f);
        StrokeLine(origin + BPoint(middle - arm, middle), origin + BPoint(middle + arm, middle));
        StrokeLine(origin + BPoint(middle, middle - arm), origin + BPoint(middle, middle + arm));
        SetPenSize(1);
    }
    if (!IsEnabled() && fBitmap) {
        SetDrawingMode(B_OP_ALPHA);
        SetBlendingMode(B_CONSTANT_ALPHA, B_ALPHA_OVERLAY);
        auto color = HaikuInterfaceStyle() ? ui_color(B_CONTROL_BACKGROUND_COLOR) : colors.panel;
        color.alpha = 160;
        SetHighColor(color);
        FillRect(icon);
        SetDrawingMode(B_OP_COPY);
    }
    if (!fBadge.empty()) {
        BFont font(be_bold_font); font.SetSize(9 * FontScale());
        SetFont(&font);
        BString badge(fBadge.c_str());
        TruncateString(&badge, B_TRUNCATE_END, Scaled(21));
        float width = std::max(Scaled(12), StringWidth(badge.String()) + 4);
        BRect rect(Bounds().right - width, 1, Bounds().right, 1 + Scaled(12));
        auto background = fBadgeBackground;
        auto foreground = fBadgeTextColor;
        if (!IsEnabled()) {
            background.alpha = uint8(background.alpha * 0.55f);
            foreground.alpha = uint8(foreground.alpha * 0.55f);
        }
        SetDrawingMode(B_OP_ALPHA);
        SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
        SetHighColor(background);
        FillRoundRect(rect, 3, 3);
        SetHighColor(foreground);
        DrawString(badge.String(), BPoint(rect.left + 2, 10));
        SetDrawingMode(B_OP_COPY);
        SetFont(be_plain_font);
    }
}
#endif

CancellableMenu::CancellableMenu(const char* name, std::shared_ptr<std::atomic<bool>> cancelled)
    : BPopUpMenu(name, false, false), fCancelled(std::move(cancelled))
{
    SetAsyncAutoDestruct(true);
    SetTrackingHook([](BMenu*, void* state) {
        return static_cast<std::atomic<bool>*>(state)->load();
    }, fCancelled.get());
}
CancellableMenu::~CancellableMenu()
{
    if (fNoticeTarget.IsValid()) fNoticeTarget.SendMessage(&fClosedNotice);
}
void CancellableMenu::AttachedToWindow()
{
    BPopUpMenu::AttachedToWindow();
    BMessage tick('cmnt');
    fTimer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, 50000);
    if (fNoticeTarget.IsValid() && fOpenedNotice.what) {
        BMessage opened(fOpenedNotice);
        opened.AddMessenger("menu", BMessenger(this));
        fNoticeTarget.SendMessage(&opened);
    }
}
void CancellableMenu::DetachedFromWindow()
{
    fTimer.reset();
    BPopUpMenu::DetachedFromWindow();
}
void CancellableMenu::MessageReceived(BMessage* message)
{
    if (message->what == 'cmnt') {
        // The tracking hook is not consulted while the menu waits for the
        // mouse; Escape wakes it (as the extension actions menu does).
        if (fCancelled->load()) { const char escape = B_ESCAPE; KeyDown(&escape, 1); }
        return;
    }
    if (message->what == kMenuCancel) {
        const char escape = B_ESCAPE;
        KeyDown(&escape, 1);
        return;
    }
    if (message->what == kMenuRefresh) {
        if (fRefreshHook) fRefreshHook(this, *message);
        return;
    }
    BPopUpMenu::MessageReceived(message);
}

std::shared_ptr<const BBitmap> MakeFadedIcon(const BBitmap& icon)
{
    if (icon.ColorSpace() != B_RGBA32 && icon.ColorSpace() != B_RGB32) return nullptr;
    auto faded = std::make_shared<BBitmap>(icon.Bounds(), B_RGBA32);
    if (faded->InitCheck() != B_OK) return nullptr;
    const int32 rows = icon.Bounds().IntegerHeight() + 1, columns = icon.Bounds().IntegerWidth() + 1;
    const bool alpha = icon.ColorSpace() == B_RGBA32;
    for (int32 y = 0; y < rows; ++y) {
        const auto* from = static_cast<const uint8*>(icon.Bits()) + y * icon.BytesPerRow();
        auto* to = static_cast<uint8*>(faded->Bits()) + y * faded->BytesPerRow();
        for (int32 x = 0; x < columns; ++x, from += 4, to += 4) {
            // B_RGBA32 is BGRA in memory: mostly grey, at half opacity.
            const int grey = (from[0] * 11 + from[1] * 59 + from[2] * 30) / 100;
            for (int c = 0; c < 3; ++c) to[c] = uint8((from[c] + grey * 3) / 4);
            to[3] = uint8((alpha ? from[3] : 255) / 2);
        }
    }
    return faded;
}

std::shared_ptr<const BBitmap> MarkIcon(const std::string& mark)
{
    static std::mutex lock;
    static std::map<std::string, std::shared_ptr<const BBitmap>> drawn;
    std::lock_guard guard(lock);
    if (auto found = drawn.find(mark); found != drawn.end()) return found->second;
    if (drawn.size() >= 256) drawn.clear();
    auto& result = drawn[mark];
    // As site icons are kept: 32 pixels, for 16 points.
    const BRect bounds(0, 0, 31, 31);
    auto bitmap = std::make_shared<BBitmap>(bounds, B_BITMAP_ACCEPTS_VIEWS, B_RGBA32);
    if (mark.empty() || bitmap->InitCheck() != B_OK || !bitmap->Lock()) return nullptr;
    std::memset(bitmap->Bits(), 0, bitmap->BitsLength());
    auto* view = new BView(bounds, "mark", B_FOLLOW_NONE, B_WILL_DRAW);
    bitmap->AddChild(view);
    // Letters (up to the end of the alphabets that have them) are white on a
    // tile, as sites without an icon are elsewhere; emoji stand alone.
    const auto first = static_cast<unsigned char>(mark[0]);
    const bool letters = first < 0xE2 && mark.find("\xE2\x83\xA3") == std::string::npos && mark.find("\xEF\xB8\x8F") == std::string::npos
        && mark != "\xC2\xA9" && mark != "\xC2\xAE";
    view->SetDrawingMode(B_OP_ALPHA);
    view->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_COMPOSITE);
    BFont font(letters ? be_bold_font : be_plain_font);
    font.SetFlags(font.Flags() | B_FORCE_ANTIALIASING);
    font.SetSize(letters ? 20 : 26);
    if (letters) {
        view->SetHighColor(64, 104, 168, 255);
        view->FillRoundRect(BRect(1, 1, 30, 30), 7, 7);
    }
    const float width = font.StringWidth(mark.c_str());
    if (width > 27) font.SetSize(std::max(8.0f, font.Size() * 27 / width));
    view->SetFont(&font);
    view->SetHighColor(letters ? rgb_color { 255, 255, 255, 255 } : rgb_color { 128, 128, 128, 255 });
    font_height metrics;
    font.GetHeight(&metrics);
    view->DrawString(mark.c_str(), BPoint(std::floor((32 - font.StringWidth(mark.c_str())) / 2),
        std::floor((32 + metrics.ascent - metrics.descent) / 2)));
    view->Sync();
    view->RemoveSelf();
    delete view;
    bitmap->Unlock();
    result = bitmap;
    return result;
}

void DrawUnreadBadge(BView* view, BPoint leftTop, int count)
{
    if (!count) return;
    view->PushState();
    view->SetDrawingMode(B_OP_ALPHA);
    const rgb_color fill { 214, 48, 49, 255 };
    if (count < 0) {
        view->SetHighColor(view->LowColor());
        view->FillEllipse(leftTop + BPoint(15, 1), 4.5f, 4.5f);
        view->SetHighColor(fill);
        view->FillEllipse(leftTop + BPoint(15, 1), 3.5f, 3.5f);
        view->PopState();
        return;
    }
    BFont font(be_bold_font);
    font.SetSize(std::max(8.0f, be_plain_font->Size() * 0.7f));
    view->SetFont(&font);
    const BString text(count > 99 ? "99+" : std::to_string(count).c_str());
    font_height metrics;
    font.GetHeight(&metrics);
    const float height = std::ceil(metrics.ascent + metrics.descent) + 1;
    const float width = std::max(height, std::ceil(font.StringWidth(text)) + 5);
    // Over the icon's top right corner, inside the tile.
    BRect badge(0, 0, width - 1, height - 1);
    badge.OffsetTo(leftTop.x + 16 - width / 2 - 1, leftTop.y - 4);
    view->SetHighColor(255, 255, 255, 230);
    view->FillRoundRect(badge.InsetByCopy(-1, -1), height / 2 + 1, height / 2 + 1);
    view->SetHighColor(fill);
    view->FillRoundRect(badge, height / 2, height / 2);
    view->SetHighColor(255, 255, 255);
    view->SetLowColor(fill);
    view->SetDrawingMode(B_OP_OVER);
    view->DrawString(text, BPoint(std::floor(badge.left + (width - font.StringWidth(text)) / 2), std::floor(badge.top + metrics.ascent + 0.5f)));
    view->PopState();
}

void DrawSiteIcon(BView* view, const BBitmap* icon, BPoint leftTop, bool faded, const rgb_color* ink)
{
    if (icon) {
        view->PushState();
        view->SetDrawingMode(B_OP_ALPHA);
        view->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
        // Icons are kept at 32 pixels: exact on a 200% screen, filtered down otherwise.
        view->DrawBitmap(icon, icon->Bounds(), BRect(leftTop, leftTop + BPoint(15, 15)), B_FILTER_BITMAP_BILINEAR);
        view->PopState();
        return;
    }
    view->PushState();
    if (ink) view->SetHighColor(*ink);
    else view->SetHighColor(faded ? rgb_color { 128, 142, 135, 110 } : rgb_color { 128, 142, 135, 255 });
    if (faded && !ink) view->SetDrawingMode(B_OP_ALPHA);
    view->SetPenSize(1.2f);
    const BPoint centre = leftTop + BPoint(7.5f, 7.5f);
    view->StrokeEllipse(centre, 6.5f, 6.5f);
    view->StrokeEllipse(centre, 2.8f, 6.5f);
    view->StrokeLine(centre + BPoint(-6.5f, 0), centre + BPoint(6.5f, 0));
    view->PopState();
}

// The strip's own repeating tick: an arrow held down, or a tab dragged past an end.
static constexpr uint32 kTabStripRepeat = 'tsrp';
// The name in its row was typed, or left (#1359).
static constexpr uint32 kNameTyped = 'tsnt';
TabStripView::TabStripView() : BView("tabs", B_WILL_DRAW | B_FRAME_EVENTS | B_NAVIGABLE), fAccess(*this, *this, ItemAccess::List::Tabs, "Tabs")
{
    SetViewColor(B_TRANSPARENT_COLOR);
}
TabStripView::~TabStripView() = default;
float TabStripView::Height() const
{
    if (!HaikuInterfaceStyle()) return Scaled(36);
    font_height metrics;
    be_plain_font->GetHeight(&metrics);
    return std::max(26.0f, std::ceil(metrics.ascent + metrics.descent) + 14);
}
float TabStripView::Scale() const { return FontScale(); }
void TabStripView::SetVertical(bool vertical, bool collapsed)
{
    if (fVertical == vertical && fCollapsed == collapsed) return;
    fVertical = vertical;
    fCollapsed = vertical && collapsed;
    fHoverToggle = fHoverEdge = false;
    fHoverBookmark = fPressedBookmark = -1;
    fTitleTip.clear();
    SetToolTip(static_cast<const char*>(nullptr));
    StopRepeat();
    fScroll = 0;
    CloseEditor();
    if (const auto selected = IndexOf(fSelected); selected >= 0)
        fScroll = OffsetShowing(selected, fScroll);
    InvalidateLayout();
    Invalidate();
}
// The sidebar is as wide as it was made (its edge dragged); the window's
// split keeps it so as the window is resized.
BSize TabStripView::MinSize() { return fVertical ? BSize((fCollapsed ? CompactWidth() : SidebarWidth()) - 1, 4 * Height()) : BSize(200, Height()); }
BSize TabStripView::MaxSize() { return fVertical ? BSize((fCollapsed ? CompactWidth() : SidebarWidth()) - 1, B_SIZE_UNLIMITED) : BSize(B_SIZE_UNLIMITED, Height()); }
BSize TabStripView::PreferredSize() { return fVertical ? BSize((fCollapsed ? CompactWidth() : SidebarWidth()) - 1, 400) : BSize(400, Height()); }
float TabStripView::SidebarWidth() const
{
    const float width = fSidebarPoints > 0 ? std::ceil(fSidebarPoints * Scale()) : std::ceil(220 * Scale());
    return std::clamp(width, MinimumSidebarWidth(), MaximumSidebarWidth());
}
void TabStripView::SetSidebarWidth(int points)
{
    // Not while its edge is dragged: the drag's own width is the newer one.
    if (points == fSidebarPoints || fResizing) return;
    fSidebarPoints = points;
    if (fVertical && !fCollapsed) InvalidateLayout();
}
void TabStripView::SetRight(bool right)
{
    if (right == fRight) return;
    fRight = right;
    Invalidate();
}
void TabStripView::SetMinimumWidth(float width)
{
    if (width == fMinimumWidth) return;
    fMinimumWidth = width;
    if (fVertical && !fCollapsed) InvalidateLayout();
}
void TabStripView::SetSidebarBookmarks(std::shared_ptr<const BookmarkButton> bar)
{
    if (bar == fBookmarks) return;
    fBookmarks = std::move(bar);
    fHoverBookmark = fPressedBookmark = -1;
    if (fVertical) {
        fScroll = std::clamp(fScroll, 0.0f, MaxScroll());
        Invalidate();
    }
}
const std::vector<BookmarkButton>& TabStripView::SidebarBookmarks() const
{
    static const std::vector<BookmarkButton> none;
    return fVertical && fBookmarks ? fBookmarks->children : none;
}
BRect TabStripView::EdgeRect() const
{
    if (!fVertical) return BRect();
    const BRect bounds = Bounds();
    if (fRight) return BRect(bounds.left, bounds.top, bounds.left + 3, bounds.bottom);
    return BRect(bounds.right - 3, bounds.top, bounds.right, bounds.bottom);
}
void TabStripView::SetTabs(std::vector<StripTab> tabs, int64 selected, std::vector<TabGroupLabel> groups)
{
    // The window sends the whole list for every state change of any tab
    // (progress, audio, a title): when nothing shown changed, nothing is
    // drawn again (#217).
    if (fHadTabs && selected == fSelected && tabs == fTabs && groups == fGroups && !fFoldersChanged) return;
    fFoldersChanged = false;
    // A window being set up (a restored session) opens its tabs before it
    // shows; only tabs opened later draw attention.
    const bool shown = Window() && !Window()->IsHidden();
    std::vector<int64> opened;
    if (fHadTabs && shown)
        for (const auto& tab : tabs) if (IndexOf(tab.id) < 0) opened.push_back(tab.id);
    const bool selectionChanged = !fHadTabs || selected != fSelected;
    std::optional<StripTab> away;
    if (const auto* dragged = Dragged(); dragged && fDragging) away = *dragged;
    fTabs = std::move(tabs); fSelected = selected;
    fHeldWidth.Counted(fTabs.size());
    fGroups = std::move(groups);
    NestTabs();
    fHadTabs = fHadTabs || !fTabs.empty();
    if (fDragTab && IndexOf(fDragTab) >= 0) fDragAway.reset();
    else if (fDragTab && !fDragAway) {
        if (away && fDragShowed) fDragAway = std::move(away);
        else fDragTab = 0, fDragging = false, StopRepeat(), SetDropSpace(-1);
    }
    PlaceEditor();
    // The selected tab comes into sight; a tab opened behind it too, when
    // both fit, or else the arrow on its side lights until it is seen.
    if (selectionChanged) fAttention.clear();
    const int32 current = IndexOf(fSelected);
    float offset = std::clamp(fScroll, 0.0f, MaxScroll());
    if (selectionChanged && current >= 0) offset = OffsetShowing(current, offset);
    for (const int64 id : opened) {
        const int32 index = IndexOf(id);
        if (id == fSelected || index < 0 || FullyVisible(index, offset)) continue;
        const float showing = OffsetShowing(index, offset);
        if (current < 0 || FullyVisible(current, showing)) offset = showing;
        else fAttention.push_back(id);
    }
    fScroll = std::clamp(offset, 0.0f, MaxScroll());
    UpdateAttention();
    Invalidate();
    fAccess.Changed();
    // The tab with the keyboard is gone: the one in its place has it. One
    // that moved (pinned, sorted) stays in sight.
    if (IsFocus()) {
        const auto stops = Stops();
        if (const int32 at = FocusedStop(stops); at >= 0 && (stops[at].Key() != fFocusKey || at != fFocusIndex)) FocusStop(stops, at);
    }
}
void TabStripView::SetPinFolders(std::vector<PinFolderLabel> folders)
{
    if (folders == fPinFolders) return;
    fPinFolders = std::move(folders);
    fFoldersChanged = true;
}
void TabStripView::SetPinRows(std::vector<PinRowLabel> rows)
{
    fPinsOn = true;
    if (rows == fPinRows) return;
    fPinRows = std::move(rows);
    fFoldersChanged = true;
}
// Groups in groups (#736): core's rows, by tab.
void TabStripView::NestTabs()
{
    fNested.assign(fTabs.size(), {});
    fPinRowTab.clear();
    std::map<int64, int32> pins;
    if (!fPinRows.empty()) for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].pinRow) pins[fTabs[i].id] = int32(i);
    for (const auto& row : fPinRows) {
        const auto pin = row.folder ? pins.end() : pins.find(row.id);
        fPinRowTab.push_back(pin == pins.end() ? -1 : pin->second);
        // As a tab in that many groups is, for the indent.
        if (pin != pins.end()) fNested[pin->second].depth = row.depth + 1;
    }
    if (fGroups.empty()) return;
    std::vector<groups::Group> nested;
    for (const auto& group : fGroups) nested.push_back({ group.id, group.parent, group.title, group.collapsed });
    std::vector<groups::Tab> tabs;
    const size_t first = PinnedCount();
    for (size_t i = first; i < fTabs.size(); ++i) tabs.push_back({ fTabs[i].id, fTabs[i].group });
    const auto rows = groups::Rows(nested, tabs, fSelected);
    size_t row = 0;
    for (size_t i = first; i < fTabs.size(); ++i) {
        const auto path = groups::Path(nested, fTabs[i].group);
        auto& tab = fNested[i];
        tab.depth = int(path.size());
        for (; row < rows.size() && rows[row].header && std::find(path.begin(), path.end(), rows[row].id) != path.end(); ++row)
            tab.labels.push_back({ rows[row].id, rows[row].depth });
        tab.shown = row < rows.size() && !rows[row].header && rows[row].id == fTabs[i].id;
        if (tab.shown) ++row;
    }
}
bool TabStripView::GroupInside(int64 group, int64 around) const
{
    for (int depth = 0; group && around && depth <= groups::kMaxDepth; ++depth) {
        if (group == around) return true;
        const auto* label = Group(group);
        group = label ? label->parent : 0;
    }
    return false;
}
int64 TabStripView::CommonGroup(int64 a, int64 b) const
{
    for (int depth = 0; a && b && depth <= groups::kMaxDepth; ++depth) {
        if (GroupInside(b, a)) return a;
        const auto* label = Group(a);
        a = label ? label->parent : 0;
    }
    return 0;
}
BRect TabStripView::GroupFrame(int64 group, int64 folder) const
{
    const Layout layout = ComputeLayout();
    BRect frame;
    for (const auto& chip : layout.chips) if (group && chip.group == group) frame = ChipRect(layout, chip);
    for (const auto& tile : layout.folders) if (folder && tile.id == folder) frame = FolderRect(layout, tile);
    if (const int32 row = PinRowOf(folder); row >= 0 && size_t(row) < layout.pinRowTop.size()) frame = PinRowRect(layout, row);
    return frame.IsValid() ? frame & layout.area : frame;
}
BRect TabStripView::TabFrame(int64 id) const
{
    const int32 index = IndexOf(id);
    if (index < 0) return BRect();
    const Layout layout = ComputeLayout();
    for (auto i : VisibleTabs()) if (int32(i) == index) return TabRect(layout, i);
    return BRect();
}
int32 TabStripView::IndexOf(int64 id) const
{
    for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == id) return int32(i);
    return -1;
}
size_t TabStripView::PinnedCount() const
{
    size_t count = 0;
    while (count < fTabs.size() && fTabs[count].pinned) ++count;
    return count;
}
// Pinned tabs show only their icon (and the speaker of a tab with sound).
float TabStripView::PinnedWidth() const { return std::ceil((HaikuInterfaceStyle() ? 44 : 46) * Scale()); }
const TabGroupLabel* TabStripView::Group(int64 id) const
{
    for (const auto& group : fGroups) if (group.id == id) return &group;
    return nullptr;
}
// A label is its title (or a dot) on the group's colour.
float TabStripView::ChipWidth(const TabGroupLabel& group) const
{
    const float scale = Scale();
    if (group.title.empty()) return std::ceil(24 * scale);
    return std::ceil(std::min(160 * scale, StringWidth(group.title.c_str()) + 22 * scale));
}
TabStripView::Layout TabStripView::ComputeLayout() const
{
    Layout layout;
    const BRect bounds = Bounds();
    const bool haiku = HaikuInterfaceStyle();
    const float scale = Scale();
    const size_t pinned = FixedTabs();
    // Pinned tabs stay put at the start; the buttons sit at the end: New Tab,
    // then List All Tabs.
    float left, right, arrow;
    if (fVertical) {
        // The sidebar's header: its toggle, then New Tab and List All Tabs at
        // the far end, as plain icons; collapsed, the three side by side.
        // The rest scrolls under it, wheel and drags moving it (no arrows).
        const float height = Height() + 2;
        if (fCollapsed) {
            const float cell = std::floor((bounds.Width() - 5) / 3);
            layout.toggle = BRect(1, 0, cell, height - 1);
            layout.newTab = layout.toggle.OffsetByCopy(cell, 0);
            layout.list = layout.newTab.OffsetByCopy(cell, 0);
        } else {
            const float cell = std::ceil(30 * scale);
            layout.toggle = BRect(4, 0, 4 + cell - 1, height - 1);
            layout.list = BRect(bounds.right - 5 - cell, 0, bounds.right - 6, height - 1);
            layout.newTab = layout.list.OffsetByCopy(-cell, 0);
        }
        left = height;
        const BRect foot = FootRect(), cards = CardsRect();
        const float bottom = cards.IsValid() ? cards.top - 1 : foot.IsValid() ? foot.top - 1 : bounds.bottom;
        right = std::max(height, bottom - height + 1);
        arrow = 0;
    } else if (haiku) {
        layout.list = BRect(bounds.right - 5 - std::ceil(20 * scale), bounds.top + 3, bounds.right - 5, bounds.bottom - 3);
        layout.newTab = BRect(layout.list.left - 2 - std::ceil(23 * scale), bounds.top + 3, layout.list.left - 2, bounds.bottom - 3);
        left = pinned * PinnedWidth();
        right = layout.newTab.left - 7;
        arrow = std::ceil(18 * scale);
    } else {
        layout.list = BRect(bounds.right - 4 - std::ceil(28 * scale), bounds.top, bounds.right - 4, bounds.bottom);
        layout.newTab = BRect(layout.list.left - 1 - std::ceil(35 * scale), bounds.top, layout.list.left - 1, bounds.bottom);
        left = 8 + pinned * PinnedWidth();
        right = layout.newTab.left - 4;
        arrow = std::ceil(20 * scale);
    }
    // A group's label goes before its first tab; a collapsed group's other
    // tabs are not shown (its selected one is, as in Firefox).
    std::vector<bool> shown(fTabs.size(), false);
    // The width of the labels before each tab.
    std::vector<float> chip(fTabs.size(), 0);
    size_t count = 0;
    float chips = 0;
    // In the sidebar the pinned tabs are tiles before the bookmarks.
    const size_t tiles = fVertical ? PinnedCount() : 0;
    // But the space's own, which are rows after them (#1030).
    std::vector<size_t> tileTabs;
    for (size_t i = 0; i < tiles; ++i) if (!fTabs[i].pinRow) tileTabs.push_back(i);
    for (size_t i = pinned + tiles; i < fTabs.size(); ++i) {
        for (const auto& [id, depth] : fNested[i].labels)
            if (const auto* group = Group(id)) chip[i] += fVertical ? Height() : ChipWidth(*group);
        chips += chip[i];
        shown[i] = fNested[i].shown;
        if (shown[i]) ++count;
    }
    // Where each tab goes along the strip; the length of them all. In a
    // column a tiling's tabs make one entry (Split View): a map of the
    // tiling, its rows rows of the strip.
    auto place = [&]() {
        const size_t total = fTabs.size();
        layout.tabLeft.assign(total, 0);
        layout.tabWidth.assign(total, 0);
        layout.crossLeft.assign(total, 0);
        layout.crossRight.assign(total, 1);
        layout.chips.clear();
        layout.folders.clear();
        float x = 0;
        if (fVertical) {
            // Pinned tabs: a grid of icon tiles (Arc's favourites), one a
            // row in a collapsed sidebar.
            // A folder of pinned tabs is one tile (#736).
            std::vector<uint32_t> folderOf(tileTabs.size(), 0);
            for (size_t k = 0; k < tileTabs.size(); ++k)
                for (size_t f = 0; f < fPinFolders.size(); ++f)
                    if (fPinFolders[f].id == fTabs[tileTabs[k]].pinFolder) folderOf[k] = uint32_t(f) + 1;
            auto grid = groups::Tiles(folderOf, fPinFolders.size());
            // The profile's folders are there without a pin too (#1030).
            for (uint32_t f = 1; f <= fPinFolders.size(); ++f)
                if (std::none_of(grid.begin(), grid.end(), [&](const groups::Tile& tile) { return tile.folder == f; })) grid.push_back({ f, {} });
            if (!grid.empty()) {
                const float tile = layout.width + 4;
                // As many as fit a row, sharing it when there are fewer.
                const size_t columns = fCollapsed ? 1
                    : std::min(grid.size(), std::max<size_t>(1, size_t((bounds.Width() - 6) / std::ceil(50 * scale))));
                for (size_t k = 0; k < grid.size(); ++k) {
                    const float top = x + 2 + (k / columns) * tile, from = float(k % columns) / columns, to = float(k % columns + 1) / columns;
                    if (grid[k].folder) {
                        layout.folders.push_back({ fPinFolders[grid[k].folder - 1].id, top, tile, from, to, {} });
                        for (const auto each : grid[k].pins) {
                            layout.folders.back().pins.push_back(tileTabs[each]);
                            layout.tabLeft[tileTabs[each]] = top;
                        }
                        continue;
                    }
                    const auto pin = tileTabs[grid[k].pins.front()];
                    layout.tabLeft[pin] = top;
                    layout.tabWidth[pin] = tile;
                    layout.crossLeft[pin] = from;
                    layout.crossRight[pin] = to;
                }
                x += 2 + ((grid.size() + columns - 1) / columns) * tile + 2;
            }
            // The bookmarks bar's bookmarks, a row each.
            layout.bookmarksAt = x;
            layout.bookmarkHeight = std::max(20.0f, Height() - 2);
            x += SidebarBookmarks().size() * layout.bookmarkHeight;
            // The space's pins, a row each, those in a closed folder not.
            if (!fPinRows.empty() && !SidebarBookmarks().empty()) {
                layout.pinsDividerAt = x + 5;
                x += 11;
            }
            layout.pinRowTop.clear();
            for (size_t row = 0; row < fPinRows.size(); ++row) {
                layout.pinRowTop.push_back(x);
                if (const int32 pin = fPinRowTab[row]; pin >= 0) {
                    layout.tabLeft[pin] = x;
                    layout.tabWidth[pin] = layout.width;
                }
                x += layout.width;
            }
            // A line between them and the tabs.
            if (x > 0 && (tiles < total || !fPinRows.empty())) {
                layout.dividerAt = x + 5;
                x += 11;
            }
        }
        for (size_t i = pinned + tiles; i < total; ++i) {
            for (const auto& [id, depth] : fNested[i].labels) {
                const auto* group = Group(id);
                if (!group) continue;
                const float width = fVertical ? Height() : ChipWidth(*group);
                layout.chips.push_back({id, x, width, depth});
                x += width;
            }
            layout.tabLeft[i] = x;
            if (!shown[i]) continue;
            size_t end = i + 1;
            if (fVertical && fTabs[i].tiling)
                while (end < total && fTabs[end].tiling == fTabs[i].tiling && fTabs[end].group == fTabs[i].group && shown[end] && chip[end] == 0)
                    ++end;
            if (end - i < 2) {
                layout.tabWidth[i] = layout.width;
                x += layout.width;
                continue;
            }
            // A narrow column stacks the tiles, one a row.
            const int rows = fCollapsed ? int(end - i) : std::max(1, fTabs[i].cellRows);
            for (size_t k = i; k < end; ++k) {
                const int top = fCollapsed ? int(k - i) : std::clamp(fTabs[k].cellTop, 0, rows - 1);
                const int bottom = fCollapsed ? top + 1 : std::clamp(fTabs[k].cellBottom, top + 1, rows);
                layout.tabLeft[k] = x + top * layout.width;
                layout.tabWidth[k] = (bottom - top) * layout.width;
                layout.crossLeft[k] = fCollapsed ? 0 : std::clamp(fTabs[k].cellLeft, 0.0f, 1.0f);
                layout.crossRight[k] = fCollapsed ? 1 : std::clamp(fTabs[k].cellRight, layout.crossLeft[k], 1.0f);
            }
            x += rows * layout.width;
            i = end - 1;
        }
        return x;
    };
    // Tabs shrink to an icon and a few letters before they scroll.
    const float minimum = std::ceil((haiku ? 72 : 80) * scale), maximum = 250 * scale;
    float available = std::max(minimum, right - left);
    layout.width = count ? std::min(maximum, (available - chips) / count) : maximum;
    const bool overflows = count ? layout.width < minimum : chips > available;
    if (fVertical) {
        layout.width = Height() + 2;
        layout.overflow = place() > right;
    } else if (overflows || (fHeldWidth.Held() && fHeldOverflow)) {
        layout.overflow = true;
        layout.scrollLeft = BRect(left, bounds.top, left + arrow - 1, bounds.bottom);
        layout.scrollRight = BRect(right - arrow, bounds.top, right - 1, bounds.bottom);
        left += arrow;
        right -= arrow;
        available = std::max(minimum, right - left);
        // As many whole tabs as fit, so that an arrow steps by whole tabs.
        layout.width = available / std::max(1.0f, std::floor(available / minimum));
        // Only until the pointer leaves: once they fit, as below.
        if (const float each = count ? std::min(maximum, (available - chips) / count) : 0; !overflows && each > layout.width)
            layout.width = float(fHeldWidth.Width(each, chips, count));
    } else layout.width = std::max(minimum, float(fHeldWidth.Width(layout.width, chips, count)));
    const BRect foot = FootRect(), cards = CardsRect();
    layout.area = fVertical ? BRect(0, left, bounds.right, cards.IsValid() ? cards.top - 1 : foot.IsValid() ? foot.top - 1 : bounds.bottom)
        : BRect(left, bounds.top, left + available - 1, bounds.bottom);
    layout.contentWidth = place();
    return layout;
}
// Closing ends the tab of a pin and leaves the pin.
bool TabStripView::ClosesPin(size_t index) const
{
    return fVertical && !fCollapsed && index < fTabs.size() && fTabs[index].pinRow && !fTabs[index].unloaded;
}
bool TabStripView::CloseShown(size_t index) const
{
    if (index >= fTabs.size()) return false;
    // A collapsed sidebar shows only icons (a middle click or the menu closes).
    if (fCollapsed) return false;
    // A pin's row: only while its page is loaded, selected or under the pointer.
    if (fTabs[index].pinned) return ClosesPin(index) && (fTabs[index].id == fSelected || fTabs[index].id == fHoverTab);
    if (fTabs[index].id == fSelected) return true;
    const Layout layout = ComputeLayout();
    if (fVertical) {
        // A narrow cell of a tiling's entry: only the selected one.
        if (index >= layout.crossLeft.size() || (layout.crossLeft[index] <= 0 && layout.crossRight[index] >= 1)) return true;
        return TabRect(layout, index).Width() >= 90 * Scale();
    }
    return layout.width >= 100 * Scale();
}
std::vector<size_t> TabStripView::VisibleTabs() const
{
    std::vector<size_t> tabs;
    const size_t pinned = FixedTabs();
    for (size_t i = 0; i < pinned; ++i) tabs.push_back(i);
    const Layout layout = ComputeLayout();
    for (size_t i = pinned; i < fTabs.size(); ++i) {
        if (layout.tabWidth[i] <= 0) continue;
        const BRect rect = TabRect(layout, i);
        // (A tiling's cells in a column are not in order along it.)
        if (End(rect) < Start(layout.area) || Start(rect) > End(layout.area)) continue;
        tabs.push_back(i);
    }
    return tabs;
}
int32 TabStripView::TabAt(BPoint where) const
{
    const Layout layout = ComputeLayout();
    for (auto i : VisibleTabs()) {
        if (!TabRect(layout, i).Contains(where)) continue;
        // The scrolled tabs end at the arrows.
        if (i >= FixedTabs() && !layout.area.Contains(where)) continue;
        return int32(i);
    }
    return -1;
}
BRect TabStripView::ChipRect(const Layout& layout, const Layout::Chip& chip) const
{
    if (fVertical) {
        const float top = std::floor(layout.area.top + chip.left - fScroll);
        return BRect(3 + Indent(chip.depth), top, Bounds().right - 3, top + chip.width - 2);
    }
    const float position = layout.area.left + chip.left - fScroll;
    const float left = std::floor(position), next = std::floor(position + chip.width);
    if (HaikuInterfaceStyle()) return BRect(left, 0, next - 1, Bounds().bottom);
    return BRect(left, 3, next - 1, Bounds().bottom - 3);
}
int64 TabStripView::ChipAt(BPoint where) const
{
    const Layout layout = ComputeLayout();
    if (!layout.area.Contains(where)) return 0;
    for (const auto& chip : layout.chips) if (ChipRect(layout, chip).Contains(where)) return chip.group;
    return 0;
}
BRect TabStripView::FolderRect(const Layout& layout, const Layout::Folder& folder) const
{
    const float top = std::floor(layout.area.top + folder.top - fScroll), span = Bounds().right - 6;
    return BRect(std::floor(3 + folder.left * span) + (folder.left > 0 ? 1 : 0), top,
        std::floor(3 + folder.right * span) - (folder.right < 1 ? 1 : 0), top + folder.height - 2);
}
int64 TabStripView::FolderAt(BPoint where) const
{
    if (!fVertical || (fPinFolders.empty() && fPinRows.empty())) return 0;
    const Layout layout = ComputeLayout();
    if (!layout.area.Contains(where)) return 0;
    for (const auto& folder : layout.folders) if (FolderRect(layout, folder).Contains(where)) return folder.id;
    for (size_t row = 0; row < layout.pinRowTop.size(); ++row)
        if (fPinRows[row].folder && PinRowRect(layout, row).Contains(where)) return fPinRows[row].id;
    return 0;
}
BRect TabStripView::PinRowRect(const Layout& layout, size_t row) const
{
    const float top = std::floor(layout.area.top + layout.pinRowTop[row] - fScroll);
    return BRect(3 + Indent(fPinRows[row].depth), top, Bounds().right - 3, top + layout.width - 2);
}
int32 TabStripView::PinRowOf(int64 id) const
{
    for (size_t row = 0; row < fPinRows.size(); ++row) if (id && fPinRows[row].id == id) return int32(row);
    return -1;
}
int32 TabStripView::PinRowAround(int32 row) const
{
    for (int32 above = row; row >= 0 && above-- > 0;) if (fPinRows[above].folder && fPinRows[above].depth < fPinRows[row].depth) return above;
    return -1;
}
BRect TabStripView::TabRect(size_t index) const { return TabRect(ComputeLayout(), index); }
BRect TabStripView::TabRect(const Layout& layout, size_t index) const
{
    const size_t pinned = FixedTabs();
    const float pinnedWidth = PinnedWidth();
    const bool haiku = HaikuInterfaceStyle();
    if (index < pinned) {
        // Haiku look: adjacent tabs, as in BTabView and WebPositive.
        if (haiku) {
            const float left = index * pinnedWidth;
            return BRect(left, 0, left + pinnedWidth - 1, Bounds().bottom);
        }
        const float left = 8 + index * pinnedWidth;
        return BRect(left, 3, left + pinnedWidth - 3, Bounds().bottom - 3);
    }
    if (index >= layout.tabLeft.size()) return BRect();
    if (fVertical) {
        const float top = std::floor(layout.area.top + layout.tabLeft[index] - fScroll);
        // The tabs of an inner group are indented as its label is.
        float left = 3 + Indent(index < fNested.size() ? std::max(0, fNested[index].depth - 1) : 0), right = Bounds().right - 3;
        if (index < layout.crossLeft.size() && (layout.crossLeft[index] > 0 || layout.crossRight[index] < 1)) {
            // A tiling's cell, a pixel apart from its neighbours.
            const float span = right - left;
            const float from = std::floor(left + layout.crossLeft[index] * span), to = std::floor(left + layout.crossRight[index] * span);
            if (layout.crossLeft[index] > 0) left = from + 1;
            if (layout.crossRight[index] < 1) right = to - 1;
        }
        return BRect(left, top, right, top + layout.tabWidth[index] - 2);
    }
    const float position = layout.area.left + layout.tabLeft[index] - fScroll;
    const float left = std::floor(position), next = std::floor(position + layout.tabWidth[index]);
    if (haiku) return BRect(left, 0, next - 1, Bounds().bottom);
    return BRect(left, 3, next - 3, Bounds().bottom - 3);
}
float TabStripView::MaxScroll() const
{
    const Layout layout = ComputeLayout();
    if (!layout.overflow) return 0;
    return std::max({0.0f, layout.contentWidth - Span(layout.area), fHeldWidth.Held() ? fHeldScroll : 0.0f});
}
void TabStripView::ScrollTo(float offset)
{
    offset = std::clamp(offset, 0.0f, MaxScroll());
    if (offset == fScroll) return;
    fScroll = offset;
    UpdateAttention();
    PlaceEditor();
    Invalidate();
}
namespace {
// Where a tab is along the scrolled part and how wide: a tab of a collapsed
// group is where its group's label is.
std::pair<float, float> TabSpan(const std::vector<StripTab>& tabs, size_t index, const std::vector<float>& left,
    const std::vector<float>& width, const std::vector<std::tuple<int64, float, float>>& chips)
{
    if (width[index] > 0) return {left[index], width[index]};
    std::pair<float, float> span {left[index], 0};
    for (const auto& [group, chipLeft, chipWidth] : chips)
        if (group == tabs[index].group && chipLeft <= left[index]) span = {chipLeft, chipWidth};
    return span;
}
}
bool TabStripView::FullyVisible(size_t index, float offset) const
{
    const size_t pinned = FixedTabs();
    if (index < pinned || index >= fTabs.size()) return true;
    const Layout layout = ComputeLayout();
    std::vector<std::tuple<int64, float, float>> chips;
    for (const auto& chip : layout.chips) chips.emplace_back(chip.group, chip.left, chip.width);
    const auto [left, width] = TabSpan(fTabs, index, layout.tabLeft, layout.tabWidth, chips);
    return left - offset >= -0.5f && left + width - offset <= Span(layout.area) + 0.5f;
}
float TabStripView::OffsetShowing(size_t index, float from) const
{
    const size_t pinned = FixedTabs();
    if (index < pinned || index >= fTabs.size()) return from;
    const Layout layout = ComputeLayout();
    std::vector<std::tuple<int64, float, float>> chips;
    for (const auto& chip : layout.chips) chips.emplace_back(chip.group, chip.left, chip.width);
    auto [left, width] = TabSpan(fTabs, index, layout.tabLeft, layout.tabWidth, chips);
    // A group's first tab comes into sight with its label.
    for (const auto& chip : layout.chips)
        if (chip.group == fTabs[index].group && chip.left + chip.width == left) { width += chip.width; left = chip.left; }
    const float visible = Span(layout.area);
    float offset = from;
    if (left < offset) offset = left;
    else if (left + width > offset + visible) offset = left + width - visible;
    return std::clamp(offset, 0.0f, MaxScroll());
}
void TabStripView::StepScroll(int direction)
{
    // To the start of the next tab or label that way.
    const Layout layout = ComputeLayout();
    std::vector<float> stops;
    for (size_t i = FixedTabs(); i < fTabs.size(); ++i) if (layout.tabWidth[i] > 0) stops.push_back(layout.tabLeft[i]);
    for (const auto& chip : layout.chips) stops.push_back(chip.left);
    float target = direction < 0 ? 0 : MaxScroll();
    for (const float stop : stops) {
        if (direction < 0 && stop < fScroll - 0.5f) target = std::max(target, stop);
        if (direction > 0 && stop > fScroll + 0.5f) target = std::min(target, stop);
    }
    ScrollTo(target);
}
void TabStripView::StartRepeat(int direction, bigtime_t interval)
{
    fRepeatDirection = direction;
    fRepeatStarted = system_time();
    BMessage tick(kTabStripRepeat);
    fRepeat = std::make_unique<BMessageRunner>(BMessenger(this), &tick, interval);
}
void TabStripView::StopRepeat()
{
    fRepeat.reset();
    fRepeatDirection = 0;
}
void TabStripView::UpdateAttention()
{
    std::erase_if(fAttention, [this](int64 id) {
        const int32 index = IndexOf(id);
        return index < 0 || FullyVisible(index, fScroll);
    });
}
BRect TabStripView::CloseRect(size_t index) const
{
    if (!CloseShown(index)) return BRect();
    const BRect tab = TabRect(index);
    if (!fVertical && !HaikuInterfaceStyle()) return BRect(tab.right - std::ceil(24 * Scale()), tab.top, tab.right, tab.bottom);
    const float middle = std::floor((tab.top + (Raised(index) ? 2 : 4) + tab.bottom) / 2);
    const float half = std::round(7 * Scale());
    return BRect(tab.right - 7 - 2 * half, middle - half, tab.right - 7, middle + half);
}
// The speaker sits after the site icon, before the title.
BRect TabStripView::AudioRect(size_t index) const
{
    if (index >= fTabs.size() || fTabs[index].audio == TabAudio::None) return BRect();
    const BRect tab = TabRect(index);
    float middle;
    float left;
    if (fVertical && (fTabs[index].pinned || fCollapsed)) {
        // A tile's speaker, after its icon in the middle.
        middle = std::floor((tab.top + tab.bottom) / 2);
        left = std::floor((tab.left + tab.right) / 2) + 2;
    } else if (fVertical || HaikuInterfaceStyle()) {
        middle = std::floor((tab.top + (Raised(index) ? 2 : 4) + tab.bottom) / 2);
        left = tab.left + 8 + 19;
    } else {
        middle = std::floor((tab.top + tab.bottom) / 2);
        left = tab.left + 9 + 19;
    }
    return BRect(left, middle - 7, left + 14, middle + 7);
}
BRect TabStripView::NewTabRect() const { return ComputeLayout().newTab; }
bool TabStripView::Raised(size_t index) const
{
    if (index >= fTabs.size()) return false;
    if (fTabs[index].id == fSelected) return true;
    // A row's entry of the tiling on screen is the front tab as a whole.
    if (fVertical) return false;
    const auto [first, last] = EntryOf(index);
    if (last == first) return false;
    for (size_t k = first; k <= last; ++k) if (fTabs[k].id == fSelected) return true;
    return false;
}
namespace {
// A chevron around centre: direction -1 points left, 1 right, 0 down.
void StrokeChevron(BView* view, BPoint centre, int direction, float size)
{
    BPoint points[3];
    if (direction == 0) {
        points[0] = centre + BPoint(-size, -size / 2);
        points[1] = centre + BPoint(0, size / 2);
        points[2] = centre + BPoint(size, -size / 2);
    } else {
        const float d = direction;
        points[0] = centre + BPoint(-d * size / 2, -size);
        points[1] = centre + BPoint(d * size / 2, 0);
        points[2] = centre + BPoint(-d * size / 2, size);
    }
    view->SetLineMode(B_ROUND_CAP, B_ROUND_JOIN);
    view->StrokeLine(points[0], points[1]);
    view->StrokeLine(points[1], points[2]);
    view->SetLineMode(B_BUTT_CAP, B_MITER_JOIN);
}
}
void TabStripView::DrawButtons(const Layout& layout, rgb_color ink, rgb_color base, rgb_color attention)
{
    auto centre = [](BRect rect) { return BPoint(std::floor((rect.left + rect.right) / 2) + 0.5f,
        std::floor((rect.top + rect.bottom) / 2) + 0.5f); };
    // List All Tabs: a chevron, darker under the pointer, as the "+" is.
    SetHighColor(fHoverList ? ink : Mix(ink, base, 0.35f));
    SetPenSize(fHoverList ? 2.0f : 1.6f);
    StrokeChevron(this, centre(layout.list) + BPoint(0, 1), 0, 4 * Scale());
    if (layout.overflow && fVertical) {
        // No arrows: a tab opened out of sight lights the end it is past.
        SetPenSize(1);
        SetHighColor(attention);
        for (const int64 id : fAttention) {
            const int32 index = IndexOf(id);
            if (index < 0) continue;
            const float y = Start(TabRect(index)) < Start(layout.area) ? layout.area.top : layout.area.bottom - 1;
            FillRect(BRect(layout.area.left + 8, y, layout.area.right - 8, y + 1));
        }
    } else if (layout.overflow) {
        // The arrows: faint at an end, lit for a tab opened out of sight.
        bool attentionLeft = false, attentionRight = false;
        for (const int64 id : fAttention) {
            const int32 index = IndexOf(id);
            if (index < 0) continue;
            if (Start(TabRect(index)) < Start(layout.area)) attentionLeft = true;
            else attentionRight = true;
        }
        const float maxScroll = MaxScroll();
        for (const int direction : { -1, 1 }) {
            const bool end = direction < 0 ? fScroll <= 0.001f : fScroll >= maxScroll - 0.001f;
            const bool lit = direction < 0 ? attentionLeft : attentionRight;
            const bool hover = fHoverArrow == direction && !end;
            SetHighColor(end ? Mix(ink, base, 0.75f) : lit ? attention : hover ? ink : Mix(ink, base, 0.35f));
            SetPenSize(hover || lit ? 2.0f : 1.6f);
            const BPoint c = centre(direction < 0 ? layout.scrollLeft : layout.scrollRight);
            if (fVertical) {
                StrokeLine(c + BPoint(-4, -2 * direction), c + BPoint(0, 2 * direction));
                StrokeLine(c + BPoint(0, 2 * direction), c + BPoint(4, -2 * direction));
            } else StrokeChevron(this, c, direction, 4);
        }
    }
    SetPenSize(1);
}
void TabStripView::Draw(BRect update)
{
    if (fVertical || HaikuInterfaceStyle()) DrawHaiku(update);
    else DrawSafari(update);
    if (fDropOn) DrawDropTarget(ComputeLayout());
    if (fPageDrop >= 0) DrawPageDrop(ComputeLayout());
    if (fPinTarget.kind != PinTarget::Kind::None) DrawPinTarget();
    DrawFocus();
}
std::pair<size_t, size_t> TabStripView::EntryOf(size_t index) const
{
    // Pinned tabs are tabs (in a row) or tiles (in the sidebar) of their own.
    if (index >= fTabs.size() || !fTabs[index].tiling || fTabs[index].pinned) return {index, index};
    auto joins = [&](size_t other) {
        return fTabs[other].tiling == fTabs[index].tiling && fTabs[other].group == fTabs[index].group && !fTabs[other].pinned;
    };
    size_t first = index, last = index;
    while (first > 0 && joins(first - 1)) --first;
    while (last + 1 < fTabs.size() && joins(last + 1)) ++last;
    return {first, last};
}
BRect TabStripView::EntryRect(const Layout& layout, size_t first, size_t last) const
{
    BRect entry;
    for (size_t k = first; k <= last && k < fTabs.size(); ++k) {
        if (k >= FixedTabs() && (k >= layout.tabWidth.size() || layout.tabWidth[k] <= 0)) continue;
        const BRect rect = TabRect(layout, k);
        entry = entry.IsValid() ? entry | rect : rect;
    }
    return entry;
}
void TabStripView::DrawDropTarget(const Layout& layout)
{
    const int32 index = IndexOf(fDropOn);
    if (index < 0 || (size_t(index) >= FixedTabs() && layout.tabWidth[index] <= 0)) return;
    BRect rect = TabRect(layout, index);
    if (!fVertical && HaikuInterfaceStyle()) rect.InsetBy(3, 3);
    const rgb_color accent = ui_color(B_CONTROL_HIGHLIGHT_COLOR);
    PushState();
    BRegion scrolled(layout.area);
    ConstrainClippingRegion(&scrolled);
    // A wash of the accent colour with its edge: drop here to show the two together.
    SetDrawingMode(B_OP_ALPHA);
    SetBlendingMode(B_CONSTANT_ALPHA, B_ALPHA_OVERLAY);
    rgb_color wash = accent;
    wash.alpha = 70;
    SetHighColor(wash);
    FillRoundRect(rect, 5, 5);
    SetDrawingMode(B_OP_COPY);
    SetHighColor(accent);
    SetPenSize(2);
    StrokeRoundRect(rect.InsetByCopy(1, 1), 5, 5);
    PopState();
}
void TabStripView::DrawAudio(BRect rect, TabAudio audio, rgb_color color)
{
    if (audio == TabAudio::None || !rect.IsValid()) return;
    SetHighColor(color);
    // A speaker: a small box and its cone.
    const float y = std::floor((rect.top + rect.bottom) / 2) + 0.5f;
    const float x = rect.left + 1;
    BPoint cone[] = { BPoint(x, y - 2), BPoint(x + 2.5f, y - 2), BPoint(x + 6, y - 5.5f),
        BPoint(x + 6, y + 5.5f), BPoint(x + 2.5f, y + 2), BPoint(x, y + 2) };
    FillPolygon(cone, 6);
    SetPenSize(1.2f);
    if (audio == TabAudio::Muted) {
        StrokeLine(BPoint(x + 8.5f, y - 3), BPoint(x + 13, y + 3));
        StrokeLine(BPoint(x + 13, y - 3), BPoint(x + 8.5f, y + 3));
    } else {
        // The sound waves as shapes on the cone's own centre line: StrokeArc()
        // places an arc by its bounding rectangle, which put them a pixel or two
        // below the cone (#134).
        for (const float radius : { 3.5f, 6.5f }) {
            BShape wave;
            for (int step = 0; step <= 10; ++step) {
                const float angle = (-50 + step * 10) * float(M_PI) / 180;
                const BPoint point(x + 6 + radius * std::cos(angle), y + radius * std::sin(angle));
                if (step == 0) wave.MoveTo(point);
                else wave.LineTo(point);
            }
            MovePenTo(B_ORIGIN);
            StrokeShape(&wave);
        }
    }
    SetPenSize(1);
}
void TabStripView::DrawGroups(const Layout& layout, rgb_color base, bool haiku)
{
    if (layout.chips.empty()) return;
    font_height metrics;
    GetFontHeight(&metrics);
    const float scale = Scale();
    for (const auto& chip : layout.chips) {
        const TabGroupLabel* group = Group(chip.group);
        if (!group) continue;
        const BRect slot = ChipRect(layout, chip);
        // The label: a rounded patch of the group's colour with its title,
        // or a dot when it has none.
        const float middle = std::floor((slot.top + (haiku ? 2 : 0) + slot.bottom) / 2);
        const float half = std::ceil(9 * scale);
        // In a column a group is inside the one around it; across the top it
        // carries its name.
        const std::string& label = fVertical ? group->name : group->title;
        if (label.empty() || fCollapsed) {
            SetHighColor(group->color);
            FillEllipse(BPoint(std::floor((slot.left + slot.right) / 2) + 0.5f, middle + 0.5f), 5 * scale, 5 * scale);
        } else {
            BRect pill(slot.left + 4 * scale, middle - half, slot.right - 4 * scale, middle + half);
            SetHighColor(group->color);
            FillRoundRect(pill, 5 * scale, 5 * scale);
            // Light text on dark colours, dark text on the light ones (yellow, orange).
            const float luminance = (0.299f * group->color.red + 0.587f * group->color.green + 0.114f * group->color.blue) / 255;
            SetHighColor(luminance > 0.62f ? rgb_color{32, 33, 36, 255} : rgb_color{255, 255, 255, 255});
            SetLowColor(group->color);
            BString title(label.c_str());
            TruncateString(&title, B_TRUNCATE_END, std::max(0.0f, pill.Width() - 12 * scale));
            const float width = StringWidth(title.String());
            SetDrawingMode(B_OP_OVER);
            DrawString(title.String(), BPoint(std::floor((pill.left + pill.right - width) / 2),
                std::floor(middle + (metrics.ascent - metrics.descent) / 2)));
            SetDrawingMode(B_OP_COPY);
        }
        // A line of its colour under its tabs, from the label to its last tab shown.
        if (group->collapsed) continue;
        if (fVertical) {
            SetHighColor(group->color);
            for (size_t i = 0; i < fTabs.size(); ++i) {
                if (!layout.tabWidth[i] || !GroupInside(fTabs[i].group, group->id)) continue;
                const BRect rect = TabRect(layout, i);
                const float left = 3 + Indent(chip.depth);
                // Beside the groups inside it too, with their labels; those
                // indented no further have their own colour.
                if (fTabs[i].group != group->id && fCollapsed) continue;
                float top = rect.top;
                if (fTabs[i].group != group->id)
                    for (const auto& inner : layout.chips)
                        if (inner.depth > chip.depth && GroupInside(fTabs[i].group, inner.group)) top = std::min(top, ChipRect(layout, inner).top);
                FillRect(BRect(left, top, left + 2, rect.bottom));
            }
            continue;
        }
        float right = -1;
        for (size_t i = FixedTabs(); i < fTabs.size(); ++i)
            if (fTabs[i].group == group->id && layout.tabWidth[i] > 0) right = TabRect(layout, i).right;
        if (right < slot.left) continue;
        SetHighColor(group->color);
        const float bottom = haiku ? Bounds().bottom - 1 : Bounds().bottom - 1;
        FillRect(BRect(slot.left + 4 * scale, bottom - 2, right - (haiku ? 1 : 3), bottom));
    }
    SetLowColor(base);
}
// A folder of pinned tabs: a tile with the icons of its first four, lit with
// the selected tab in it, and a dot when one of them has something unread.
void TabStripView::DrawFolders(const Layout& layout, rgb_color stripColor, rgb_color text)
{
    const auto accent = ui_color(B_CONTROL_HIGHLIGHT_COLOR);
    for (const auto& folder : layout.folders) {
        const BRect rect = FolderRect(layout, folder);
        if (rect.bottom < layout.area.top || rect.top > layout.area.bottom) continue;
        const rgb_color base = Behind(rect, stripColor);
        bool selected = false, unread = false;
        for (const size_t pin : folder.pins) {
            selected |= fTabs[pin].id == fSelected;
            unread |= fTabs[pin].unread != 0;
        }
        SetHighColor(selected ? ThemeColorFor(this, "tab_selected", Mix(base, accent, 0.32f)) : Mix(base, text, 0.08f));
        FillRoundRect(rect, 5, 5);
        SetHighColor(selected || fDropFolder == folder.id ? accent : Mix(base, text, 0.22f));
        if (fDropFolder == folder.id) SetPenSize(2);
        StrokeRoundRect(rect, 5, 5);
        SetPenSize(1);
        const float size = std::floor(std::min(12 * Scale(), (rect.Height() - 6) / 2));
        const size_t shown = std::min<size_t>(4, folder.pins.size());
        if (shown == 1) {
            // One alone, as large as in a tile of its own.
            const auto& only = fTabs[folder.pins[0]];
            const rgb_color ink = Mix(text, base, only.unloaded ? 0.6f : 0.25f);
            DrawSiteIcon(this, only.icon.get(), BPoint(std::floor((rect.left + rect.right) / 2) - 8, std::floor((rect.top + rect.bottom) / 2) - 8),
                only.unloaded, Themed() ? &ink : nullptr);
        }
        // Two beside each other, more in two rows.
        const float left = std::floor((rect.left + rect.right) / 2 - size) - 1,
            top = std::floor((rect.top + rect.bottom) / 2 - (shown > 2 ? size + 1 : size / 2));
        for (size_t k = 0; shown > 1 && k < shown; ++k) {
            const BPoint at(left + (k % 2) * (size + 2), top + (k / 2) * (size + 2));
            const BRect cell(at.x, at.y, at.x + size - 1, at.y + size - 1);
            if (const auto& icon = fTabs[folder.pins[k]].icon) {
                SetDrawingMode(B_OP_ALPHA);
                DrawBitmap(icon.get(), icon->Bounds(), cell, B_FILTER_BITMAP_BILINEAR);
                SetDrawingMode(B_OP_COPY);
            } else {
                SetHighColor(Mix(text, base, 0.5f));
                StrokeEllipse(cell.InsetByCopy(1.5f, 1.5f));
            }
        }
        if (unread) {
            SetHighColor(accent);
            FillEllipse(BPoint(rect.right - 6, rect.top + 6), 3, 3);
        }
    }
}
static void DrawFolderIcon(BView* view, BPoint leftTop, rgb_color ink, bool haiku);
// The folders among the space's pins, as rows: the pins themselves are tabs.
void TabStripView::DrawPinRows(const Layout& layout, rgb_color stripColor, rgb_color text)
{
    font_height metrics;
    GetFontHeight(&metrics);
    const float scale = Scale();
    for (size_t row = 0; row < layout.pinRowTop.size(); ++row) {
        const auto& folder = fPinRows[row];
        const BRect rect = PinRowRect(layout, row);
        if (!folder.folder || rect.bottom < layout.area.top || rect.top > layout.area.bottom) continue;
        const rgb_color base = Behind(rect, stripColor);
        const float middle = std::floor((rect.top + rect.bottom) / 2);
        const BPoint icon(fCollapsed ? std::floor((rect.left + rect.right) / 2) - 8 : rect.left + 8, middle - 8);
        if (folder.icon) DrawSiteIcon(this, folder.icon.get(), icon);
        else DrawFolderIcon(this, icon, text, HaikuInterfaceStyle());
        const auto unread = [&](BPoint centre) {
            SetHighColor(ui_color(B_CONTROL_HIGHLIGHT_COLOR));
            FillEllipse(centre, 3 * scale, 3 * scale);
        };
        if (fCollapsed) {
            if (folder.unread) unread(icon + BPoint(15, 1));
            continue;
        }
        // Closed, the chevron points to the side; open, down.
        const BPoint chevron(rect.right - 10 * scale, middle + 0.5f);
        SetHighColor(Mix(text, base, 0.35f));
        SetPenSize(1.4f);
        StrokeChevron(this, chevron, folder.closed ? 1 : 0, 4 * scale);
        SetPenSize(1);
        float right = chevron.x - 8 * scale;
        if (folder.unread) {
            unread(BPoint(right - 3 * scale, middle + 0.5f));
            right -= 10 * scale;
        }
        const float left = icon.x + 22;
        BString title(folder.title.c_str());
        TruncateString(&title, B_TRUNCATE_END, std::max(0.0f, right - left));
        DrawTitle(title.String(), BPoint(left, std::floor(middle + (metrics.ascent - metrics.descent) / 2)), text, base, kOpenTitle, fPaint.open);
    }
    if (layout.pinsDividerAt < 0) return;
    const float y = std::floor(layout.area.top + layout.pinsDividerAt - fScroll);
    SetHighColor(Mix(text, Behind(BRect(0, y, Bounds().right, y), stripColor), 0.8f));
    StrokeLine(BPoint(10, y), BPoint(Bounds().right - 11, y));
}
void TabStripView::DrawTilings(const Layout& layout, rgb_color stripColor)
{
    // The tiling on screen in the accent colour, others dimmer; a tile next
    // to another of its tiling joins it, so that the tiling reads as one.
    const rgb_color accent = ui_color(B_CONTROL_HIGHLIGHT_COLOR);
    const float scale = Scale();
    const auto visible = VisibleTabs();
    for (size_t position = 0; position < visible.size(); ++position) {
        const size_t i = visible[position];
        if (!fTabs[i].tiling || (i >= FixedTabs() && layout.tabWidth[i] <= 0)) continue;
        BRect rect = TabRect(layout, i);
        const rgb_color base = Behind(rect, stripColor);
        const bool joined = position + 1 < visible.size() && fTabs[visible[position + 1]].tiling == fTabs[i].tiling;
        const auto [first, last] = EntryOf(i);
        // In an entry (Split View) the focused tile's part in the accent
        // colour, the others dimmer.
        const bool lit = last > first ? fTabs[i].id == fSelected : fTabs[i].tileShown;
        SetHighColor(lit ? accent : Mix(accent, base, 0.55f));
        if (fVertical) {
            // An entry has its own outline.
            if (last == first) FillRect(BRect(rect.right - 2, rect.top, rect.right, rect.bottom + (joined ? 1 : 0)));
            continue;
        }
        // Inside the tab's top edge: Haiku's tabs behind the selected one
        // start a few pixels lower.
        const float top = rect.top + std::floor((HaikuInterfaceStyle() ? 5 : 2) * scale);
        FillRect(BRect(rect.left + 4, top, joined ? TabRect(layout, visible[position + 1]).left + 4 : rect.right - 4,
            top + std::max(2.0f, std::floor(3 * scale)) - 1));
    }
}
BRect TabStripView::BookmarkRect(const Layout& layout, size_t index) const
{
    if (index >= SidebarBookmarks().size()) return BRect();
    const float top = std::floor(layout.area.top + layout.bookmarksAt + index * layout.bookmarkHeight - fScroll);
    return BRect(3, top, Bounds().right - 4, top + layout.bookmarkHeight - 2);
}
int32 TabStripView::BookmarkAt(BPoint where) const
{
    const auto& bookmarks = SidebarBookmarks();
    if (bookmarks.empty()) return -1;
    const Layout layout = ComputeLayout();
    if (!layout.area.Contains(where) || EdgeRect().Contains(where)) return -1;
    for (size_t i = 0; i < bookmarks.size(); ++i)
        if (BookmarkRect(layout, i).Contains(where)) return int32(i);
    return -1;
}
void TabStripView::ShowBookmarkFolder(size_t index)
{
    const auto& bookmarks = SidebarBookmarks();
    if (index >= bookmarks.size() || !Window()) return;
    HideToolTip();
    BPopUpMenu* menu;
    if (fMenusCancelled && *fMenusCancelled) menu = new CancellableMenu("bookmark-folder", *fMenusCancelled);
    else menu = new BPopUpMenu("bookmark-folder", false, false);
    AddBookmarkItems(menu, fBookmarks, bookmarks[index], BMessenger(Window()));
    menu->SetAsyncAutoDestruct(true);
    // Beside the row, over the page, as a submenu opens; a click keeps it open.
    const BRect row = BookmarkRect(ComputeLayout(), index);
    menu->Go(ConvertToScreen(BPoint(row.right + 1, row.top)), true, true, ConvertToScreen(row), true);
}
// The bookmarks and the divider (clipped to the scrolled part), then the
// header's toggle and the edge, over everything.
void TabStripView::DrawSidebar(const Layout& layout, rgb_color stripColor, rgb_color text)
{
    DrawFolders(layout, stripColor, text);
    DrawPinRows(layout, stripColor, text);
    font_height metrics;
    GetFontHeight(&metrics);
    const auto& bookmarks = SidebarBookmarks();
    const bool haiku = HaikuInterfaceStyle();
    for (size_t i = 0; i < bookmarks.size(); ++i) {
        const BRect row = BookmarkRect(layout, i);
        if (row.bottom < layout.area.top || row.top > layout.area.bottom) continue;
        const auto& item = bookmarks[i];
        const rgb_color base = Behind(row, stripColor);
        const float middle = std::floor((row.top + row.bottom) / 2);
        if (item.separator) {
            SetHighColor(Mix(text, base, 0.75f));
            StrokeLine(BPoint(row.left + 8, middle), BPoint(row.right - 8, middle));
            continue;
        }
        if (int32(i) == fHoverBookmark || int32(i) == fPressedBookmark)
            FillRow(row, 5, text, int32(i) == fPressedBookmark ? 0.16f : 0.09f, base);
        const BPoint icon(fCollapsed ? std::floor((row.left + row.right) / 2) - 8 : row.left + 8, middle - 8);
        if (item.folder) DrawFolderIcon(this, icon, text, haiku);
        else {
            const rgb_color ink = Mix(text, base, 0.25f);
            DrawSiteIcon(this, item.icon.get(), icon, false, Themed() ? &ink : nullptr);
        }
        if (fCollapsed) continue;
        BString title((item.title.empty() ? item.url : item.title).c_str());
        const float textLeft = row.left + 30;
        // A folder opens to the side: a chevron says so.
        const float textRight = item.folder ? row.right - 18 : row.right - 6;
        TruncateString(&title, B_TRUNCATE_END, std::max(0.0f, textRight - textLeft));
        DrawTitle(title.String(), BPoint(textLeft, std::floor(middle + (metrics.ascent - metrics.descent) / 2)), text, base, kBookmarkTitle, fPaint.bookmark);
        if (item.folder) {
            SetHighColor(Mix(text, base, 0.45f));
            SetPenSize(1.4f);
            StrokeChevron(this, BPoint(row.right - 9.5f, middle + 0.5f), 1, 3.5f);
            SetPenSize(1);
        }
    }
    if (layout.dividerAt >= 0) {
        const float y = std::floor(layout.area.top + layout.dividerAt - fScroll);
        SetHighColor(Mix(text, Behind(BRect(0, y, Bounds().right, y), stripColor), 0.8f));
        StrokeLine(BPoint(10, y), BPoint(Bounds().right - 11, y));
    }
    ConstrainClippingRegion(nullptr);
    const rgb_color base = Behind(BRect(0, 0, Bounds().right, layout.area.top), stripColor);
    // Content scrolled under the header: a line under it.
    if (fScroll > 0.5f) {
        SetHighColor(Mix(text, base, 0.85f));
        StrokeLine(BPoint(0, layout.area.top - 1), BPoint(Bounds().right, layout.area.top - 1));
    }
    // The toggle: a window with its sidebar, darker under the pointer, as
    // the "+" and the chevron are.
    const BRect toggle = layout.toggle;
    const BPoint c(std::floor((toggle.left + toggle.right) / 2) + 0.5f, std::floor((toggle.top + toggle.bottom) / 2) + 0.5f);
    const rgb_color ink = fHoverToggle ? text : Mix(text, base, 0.35f);
    SetHighColor(ink);
    SetPenSize(fHoverToggle ? 1.6f : 1.3f);
    const float half = std::round(8 * Scale()), high = std::round(6 * Scale()), pane = std::round(5 * Scale()) + 0.5f;
    const BRect frame(c.x - half, c.y - high, c.x + half, c.y + high);
    StrokeRoundRect(frame, 2.5f * Scale(), 2.5f * Scale());
    const float side = fRight ? frame.right - pane : frame.left + pane;
    StrokeLine(BPoint(side, frame.top + 1), BPoint(side, frame.bottom - 1));
    SetPenSize(1);
    // The edge to drag, lit while it is held or under the pointer.
    const BRect edge = EdgeRect();
    if (fResizing || fHoverEdge) {
        SetHighColor(ui_color(B_CONTROL_HIGHLIGHT_COLOR));
        FillRect(fRight ? BRect(edge.left, edge.top, edge.left + 1, edge.bottom) : BRect(edge.right - 1, edge.top, edge.right, edge.bottom));
    } else {
        SetHighColor(Mix(text, Behind(edge, stripColor), 0.82f));
        const float x = fRight ? edge.left : edge.right;
        StrokeLine(BPoint(x, edge.top), BPoint(x, edge.bottom));
    }
}
void TabStripView::SetSpaces(std::vector<SpaceLabel> spaces)
{
    if (spaces == fSpaces) return;
    const bool footChanged = spaces.empty() != fSpaces.empty();
    fSpaces = std::move(spaces);
    fHoverSpace = -1;
    if (footChanged) ScrollTo(fScroll);
    Invalidate();
}
BRect TabStripView::FootRect() const
{
    if (!fVertical || fSpaces.empty()) return BRect();
    const BRect bounds = Bounds();
    const float height = Height() + 4;
    // Never over the header.
    if (bounds.Height() < 3 * height) return BRect();
    return BRect(0, bounds.bottom - height + 1, bounds.right - 4, bounds.bottom);
}
BRect TabStripView::SpaceRect(size_t index) const
{
    const BRect foot = FootRect();
    if (!foot.IsValid()) return BRect();
    const float cell = foot.Height() + 1;
    // Collapsed: the window's space alone, in the middle.
    if (fCollapsed) {
        if (index != 0) return BRect();
        const float left = std::floor((foot.left + foot.right - cell) / 2);
        return BRect(left, foot.top, left + cell - 1, foot.bottom);
    }
    // The marks from the left, the + after them; as many as fit.
    const float left = foot.left + 6 + index * cell;
    if (left + cell - 1 > foot.right - 2) return BRect();
    return BRect(left, foot.top, left + cell - 1, foot.bottom);
}
int32 TabStripView::SpaceAt(BPoint where) const
{
    if (!FootRect().Contains(where)) return -1;
    if (fCollapsed) {
        if (!SpaceRect(0).Contains(where)) return -1;
        for (size_t i = 0; i < fSpaces.size(); ++i) if (fSpaces[i].active) return int32(i);
        return 0;
    }
    for (size_t i = 0; i <= fSpaces.size(); ++i)
        if (SpaceRect(i).Contains(where)) return int32(i);
    return -1;
}
void TabStripView::SetMediaCards(std::vector<MediaCardLabel> cards)
{
    if (cards == fCards) return;
    const bool layoutChanged = cards.size() != fCards.size() || cards.empty() != fCards.empty()
        || (cards.size() && fCards.size() && cards[0].call != fCards[0].call);
    const BRect before = CardsRect();
    fCards = std::move(cards);
    // The pointer stays on the same button while only the contents change
    // (the progress line, a title).
    if (layoutChanged) {
        fHoverCard = -1;
        fHoverCardButton.clear();
        ScrollTo(fScroll);
        Invalidate();
    } else if (before.IsValid()) Invalidate(before);
}
float TabStripView::CardHeight(const MediaCardLabel& card) const
{
    // A call: one row. Media: the picture and text, then the buttons.
    const float row = Height();
    return card.call ? row + 8 : 2 * row + 10;
}
BRect TabStripView::CardsRect() const
{
    if (!fVertical || fCollapsed || fCards.empty()) return BRect();
    const BRect bounds = Bounds();
    const BRect foot = FootRect();
    const float bottom = foot.IsValid() ? foot.top - 1 : bounds.bottom;
    float height = 0;
    for (const auto& card : fCards) height += CardHeight(card) + 4;
    // Never more than a third of the sidebar.
    if (height + 4 > (bottom - bounds.top) / 3) return BRect();
    return BRect(0, bottom - height - 3, bounds.right - 4, bottom);
}
BRect TabStripView::CardRect(size_t index) const
{
    const BRect cards = CardsRect();
    if (!cards.IsValid() || index >= fCards.size()) return BRect();
    float top = cards.top + 4;
    for (size_t i = 0; i < index; ++i) top += CardHeight(fCards[i]) + 4;
    return BRect(cards.left + 6, top, cards.right - 4, top + CardHeight(fCards[index]) - 1);
}
std::vector<std::pair<std::string, BRect>> TabStripView::CardButtons(size_t index) const
{
    std::vector<std::pair<std::string, BRect>> buttons;
    const BRect card = CardRect(index);
    if (!card.IsValid()) return buttons;
    const auto& shown = fCards[index];
    const float size = std::floor(Height() - 2);
    if (shown.call) {
        // The microphone and camera at the end.
        float right = card.right - 4;
        for (const char* command : { "camera", "microphone" }) {
            if ((!std::strcmp(command, "camera") && !shown.camera) || (!std::strcmp(command, "microphone") && !shown.microphone)) continue;
            const BRect rect(right - size + 1, card.top + 4, right, card.top + 4 + size - 1);
            buttons.emplace_back(command, rect);
            right -= size + 2;
        }
        return buttons;
    }
    buttons.emplace_back("close", BRect(card.right - 16, card.top + 3, card.right - 3, card.top + 16));
    std::vector<const char*> row;
    if (shown.session) row.push_back("previous");
    row.push_back("toggle");
    if (shown.session) row.push_back("next");
    row.push_back("mute");
    if (shown.video) row.push_back("pip");
    const float gap = 4, width = row.size() * size + (row.size() - 1) * gap;
    float left = std::floor((card.left + card.right - width) / 2);
    const float top = card.bottom - size - 3;
    for (const char* command : row) {
        buttons.emplace_back(command, BRect(left, top, left + size - 1, top + size - 1));
        left += size + gap;
    }
    return buttons;
}
std::pair<int32, std::string> TabStripView::CardAt(BPoint where) const
{
    if (!CardsRect().Contains(where)) return {-1, ""};
    for (size_t i = 0; i < fCards.size(); ++i) {
        if (!CardRect(i).Contains(where)) continue;
        for (const auto& [command, rect] : CardButtons(i))
            if (rect.InsetByCopy(-1, -1).Contains(where)) return {int32(i), command};
        return {int32(i), "show"};
    }
    return {-1, ""};
}
void TabStripView::DrawMediaCards(rgb_color stripColor, rgb_color text)
{
    const BRect cards = CardsRect();
    if (!cards.IsValid()) return;
    if (!Themed()) {
        SetHighColor(stripColor);
        FillRect(cards);
    }
    font_height metrics;
    GetFontHeight(&metrics);
    const float line = std::ceil(metrics.ascent + metrics.descent + metrics.leading);
    for (size_t i = 0; i < fCards.size(); ++i) {
        const auto& card = fCards[i];
        const BRect rect = CardRect(i);
        if (!rect.IsValid()) continue;
        const rgb_color base = Behind(rect, stripColor);
        const bool hover = fHoverCard == int32(i);
        const float raised = hover && fHoverCardButton == "show" ? 0.13f : 0.08f;
        FillRow(rect, 6, text, raised, base);
        SetHighColor(Mix(base, text, 0.2f));
        StrokeRoundRect(rect, 6, 6);
        // The picture: the page's artwork, else its site icon.
        const float picture = card.call ? 16 : std::floor(Height() - 2);
        const BRect art(rect.left + 6, rect.top + 4, rect.left + 6 + picture - 1, rect.top + 4 + picture - 1);
        if (card.artwork) {
            SetDrawingMode(B_OP_ALPHA);
            DrawBitmap(card.artwork.get(), card.artwork->Bounds(), art, B_FILTER_BITMAP_BILINEAR);
            SetDrawingMode(B_OP_COPY);
        } else DrawSiteIcon(this, card.icon.get(), BPoint(art.left + std::floor((picture - 16) / 2), art.top + std::floor((picture - 16) / 2)));
        // Title and artist (or the call's site), cut to fit.
        const auto buttons = CardButtons(i);
        float textRight = rect.right - 6;
        if (card.call)
            for (const auto& [command, button] : buttons) textRight = std::min(textRight, button.left - 4);
        else textRight = rect.right - 20;
        const float textLeft = art.right + 6;
        auto drawText = [&](std::string label, float baseline, bool faded) {
            BString shown(label.c_str());
            TruncateString(&shown, B_TRUNCATE_END, std::max(10.f, textRight - textLeft));
            DrawTitle(shown.String(), BPoint(textLeft, baseline), text, Mix(base, text, raised), faded ? 0.65 : 1, faded ? fPaint.bookmark : 1);
        };
        if (card.call) {
            drawText(card.title, std::floor((rect.top + rect.bottom + metrics.ascent - metrics.descent) / 2), false);
        } else {
            const float first = rect.top + 4 + std::floor((picture - 2 * line) / 2) + metrics.ascent;
            drawText(card.title, card.artist.empty() ? first + std::floor(line / 2) : first, false);
            if (!card.artist.empty()) drawText(card.artist, first + line, true);
        }
        // The progress line under the picture, only while it is known.
        if (!card.call && card.position >= 0) {
            const float y = art.bottom + 4;
            SetHighColor(Mix(base, text, 0.2f));
            StrokeLine(BPoint(rect.left + 8, y), BPoint(rect.right - 8, y));
            SetHighColor(ui_color(B_CONTROL_HIGHLIGHT_COLOR));
            SetPenSize(2);
            StrokeLine(BPoint(rect.left + 8, y), BPoint(rect.left + 8 + std::clamp(card.position, 0.f, 1.f) * (rect.Width() - 16), y));
            SetPenSize(1);
        }
        for (const auto& [command, button] : buttons) {
            const bool hot = hover && fHoverCardButton == command;
            if (hot) {
                SetHighColor(Mix(base, text, 0.2f));
                FillRoundRect(button, 4, 4);
            }
            const rgb_color ink = hot ? text : Mix(text, base, 0.2f);
            SetHighColor(ink);
            const BPoint c(std::floor((button.left + button.right) / 2) + 0.5f, std::floor((button.top + button.bottom) / 2) + 0.5f);
            const float r = std::max(3.f, std::floor(button.Height() / 2) - 4);
            if (command == "toggle" && card.playing) {
                FillRect(BRect(c.x - r * 0.7f, c.y - r, c.x - r * 0.2f, c.y + r));
                FillRect(BRect(c.x + r * 0.2f, c.y - r, c.x + r * 0.7f, c.y + r));
            } else if (command == "toggle") {
                FillTriangle(BPoint(c.x - r * 0.6f, c.y - r), BPoint(c.x - r * 0.6f, c.y + r), BPoint(c.x + r, c.y));
            } else if (command == "next" || command == "previous") {
                const float d = command == "next" ? 1 : -1;
                FillTriangle(BPoint(c.x - d * r * 0.8f, c.y - r * 0.8f), BPoint(c.x - d * r * 0.8f, c.y + r * 0.8f), BPoint(c.x + d * r * 0.4f, c.y));
                FillRect(BRect(std::min(c.x + d * r * 0.5f, c.x + d * r * 0.8f), c.y - r * 0.8f, std::max(c.x + d * r * 0.5f, c.x + d * r * 0.8f), c.y + r * 0.8f));
            } else if (command == "mute") {
                DrawAudio(button, card.muted ? TabAudio::Muted : TabAudio::Playing, ink);
            } else if (command == "pip") {
                StrokeRect(BRect(c.x - r, c.y - r * 0.75f, c.x + r, c.y + r * 0.75f));
                FillRect(BRect(c.x, c.y, c.x + r - 1, c.y + r * 0.75f - 1));
            } else if (command == "close") {
                SetPenSize(1.3f);
                StrokeLine(c + BPoint(-3, -3), c + BPoint(3, 3));
                StrokeLine(c + BPoint(3, -3), c + BPoint(-3, 3));
                SetPenSize(1);
            } else if (command == "microphone" || command == "camera") {
                const bool off = command == "microphone" ? card.microphoneMuted : card.cameraMuted;
                if (!off) {
                    SetHighColor(Mix(base, ui_color(B_FAILURE_COLOR), 0.25f));
                    FillRoundRect(button, 4, 4);
                    SetHighColor(ink);
                }
                SetPenSize(1.4f);
                if (command == "microphone") {
                    StrokeRoundRect(BRect(c.x - r * 0.35f, c.y - r, c.x + r * 0.35f, c.y + r * 0.3f), r * 0.35f, r * 0.35f);
                    StrokeArc(BPoint(c.x, c.y), r * 0.65f, r * 0.65f, 180, 180);
                    StrokeLine(BPoint(c.x, c.y + r * 0.65f), BPoint(c.x, c.y + r));
                } else {
                    StrokeRect(BRect(c.x - r, c.y - r * 0.6f, c.x + r * 0.3f, c.y + r * 0.6f));
                    FillTriangle(BPoint(c.x + r * 0.3f, c.y), BPoint(c.x + r, c.y - r * 0.5f), BPoint(c.x + r, c.y + r * 0.5f));
                }
                if (off) StrokeLine(BPoint(c.x - r, c.y + r), BPoint(c.x + r, c.y - r));
                SetPenSize(1);
            }
        }
    }
}
rgb_color TabStripView::SidebarTint(rgb_color base) const
{
    if (!fVertical) return base;
    for (const auto& space : fSpaces)
        if (space.active && space.color.alpha && !space.theme) return Mix(base, space.color, 0.13f);
    return base;
}
SidebarColors TabStripView::PlainColors() const
{
    const auto colors = ChromeColorsFor(this);
    const rgb_color frame = ThemeColorFor(this, "frame", colors.panel);
    // A selected tab of an extension's theme has that colour, not the accent.
    return { SidebarTint(Window() && !Window()->IsActive() ? ThemeColorFor(this, "frame_inactive", frame) : frame),
        ThemeColorFor(this, "tab_background_text", colors.text), ThemeColorFor(this, "tab_text", colors.text),
        ui_color(B_CONTROL_HIGHLIGHT_COLOR), ThemeColorFor(this, "tab_selected", rgb_color {0, 0, 0, 0}) };
}
BRect TabStripView::ThemeArea() const
{
    BRect area = Bounds();
    if (fTop && !fTop->IsHidden(fTop)) area.top -= fTop->Bounds().Height() + 1;
    return area;
}
rgb_color TabStripView::ThemeAt(BPoint where) const { return SidebarPaintAt(ThemeArea(), fPaint, where); }
void TabStripView::DrawThemeOnTop()
{
    DrawSidebarPaint(fTop, ThemeArea().OffsetByCopy(0, fTop->Bounds().Height() + 1), fPaint);
}
bool TabStripView::PrepareTheme()
{
    const auto colors = PlainColors();
    const auto active = std::find_if(fSpaces.begin(), fSpaces.end(), [](const SpaceLabel& space) { return space.active; });
    if (!fVertical || active == fSpaces.end() || !active->theme) {
        fPaint = {};
        return false;
    }
    if (fPaint.theme != *active->theme || !(fPaintColors == colors)) {
        fPaint = PaintSidebar(*active->theme, colors);
        fPaintColors = colors;
        ++fThemeSerial;
    }
    return fPaint.Shown();
}
rgb_color TabStripView::Behind(BRect rect, rgb_color base) const
{
    return Themed() ? ThemeAt(BPoint((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2)) : base;
}
void TabStripView::FillRow(BRect rect, float radius, rgb_color color, float amount, rgb_color base)
{
    if (!Themed()) {
        SetHighColor(Mix(base, color, amount));
        FillRoundRect(rect, radius, radius);
        return;
    }
    color.alpha = uint8(std::lround(255 * amount));
    SetHighColor(color);
    SetDrawingMode(B_OP_ALPHA);
    SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
    FillRoundRect(rect, radius, radius);
    SetDrawingMode(B_OP_COPY);
}
void TabStripView::DrawTitle(const char* title, BPoint at, rgb_color color, rgb_color row, double alpha, double themed)
{
    if (Themed()) {
        color.alpha = uint8(std::lround(255 * themed));
        SetHighColor(color);
        SetDrawingMode(B_OP_ALPHA);
        SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
    } else {
        SetHighColor(TitleColor(color, row, alpha));
        SetLowColor(row);
        SetDrawingMode(B_OP_OVER);
    }
    DrawString(title, at);
    SetDrawingMode(B_OP_COPY);
}
void TabStripView::DrawSpaces(rgb_color stripColor, rgb_color text)
{
    const BRect foot = FootRect();
    if (!foot.IsValid()) return;
    const rgb_color base = Behind(foot, stripColor);
    if (!Themed()) {
        SetHighColor(base);
        FillRect(foot);
    }
    SetHighColor(Mix(text, base, 0.82f));
    StrokeLine(BPoint(foot.left, foot.top), BPoint(foot.right, foot.top));
    font_height metrics;
    GetFontHeight(&metrics);
    auto mark = [&](const BRect& cell, const std::string& label, rgb_color color, bool active, bool hover) {
        const BPoint c(std::floor((cell.left + cell.right) / 2) + 0.5f, std::floor((cell.top + cell.bottom) / 2) + 1.5f);
        const float r = std::floor(cell.Height() / 2) - 4;
        const rgb_color fill = color.alpha ? color : Mix(text, base, 0.55f);
        if (active || hover) {
            SetHighColor(Mix(base, fill, active ? 0.35f : 0.18f));
            FillEllipse(c, r + 2, r + 2);
        }
        rgb_color ring = active ? fill : Mix(fill, base, 0.45f);
        // A theme may be close to it: more of the text's colour then, 3:1.
        for (int step = 0; Themed() && step < 9 && ColorContrast(Packed(ring), Packed(base)) < 3; ++step) ring = Mix(ring, text, 0.15f);
        SetHighColor(ring);
        SetPenSize(active ? 2 : 1.3f);
        StrokeEllipse(c, r, r);
        SetPenSize(1);
        BString shown(label.c_str());
        TruncateString(&shown, B_TRUNCATE_END, 2 * r);
        DrawTitle(shown.String(), BPoint(std::floor(c.x - StringWidth(shown.String()) / 2),
            std::floor(c.y + (metrics.ascent - metrics.descent) / 2)), text, base, active ? 1 : kSpaceMark, active ? 1 : fPaint.mark);
    };
    // What is dragged would go there.
    auto drop = [&](const BRect& cell) {
        SetHighColor(ui_color(B_CONTROL_HIGHLIGHT_COLOR));
        SetPenSize(2);
        StrokeRoundRect(cell.InsetByCopy(2, 2).OffsetByCopy(0, 1), 5, 5);
        SetPenSize(1);
    };
    if (fCollapsed) {
        for (const auto& space : fSpaces)
            if (space.active) mark(SpaceRect(0), space.mark, space.color, true, fHoverSpace >= 0);
        return;
    }
    for (size_t i = 0; i < fSpaces.size(); ++i) {
        const BRect cell = SpaceRect(i);
        if (!cell.IsValid()) break;
        mark(cell, fSpaces[i].mark, fSpaces[i].color, fSpaces[i].active, fHoverSpace == int32(i));
        if (fDropSpace == int32(i)) drop(cell);
    }
    // New Space: a plus.
    const BRect add = SpaceRect(fSpaces.size());
    if (add.IsValid()) {
        if (fDropSpace == int32(fSpaces.size())) drop(add);
        const BPoint c(std::floor((add.left + add.right) / 2) + 0.5f, std::floor((add.top + add.bottom) / 2) + 1.5f);
        SetHighColor(fHoverSpace == int32(fSpaces.size()) ? text : Mix(text, base, 0.35f));
        SetPenSize(1.4f);
        const float arm = 5 * Scale();
        StrokeLine(BPoint(c.x - arm, c.y), BPoint(c.x + arm, c.y));
        StrokeLine(BPoint(c.x, c.y - arm), BPoint(c.x, c.y + arm));
        SetPenSize(1);
    }
}
void TabStripView::ResizeTo(BPoint where, bool done)
{
    // Wider or narrower by as far as the pointer went; under the minimum
    // the sidebar collapses, and a collapsed one dragged out expands.
    const float moved = ConvertToScreen(where).x - fResizeFromX;
    const float width = fResizeFromWidth + (fRight ? -moved : moved);
    const bool collapse = width < CollapseWidth();
    if (collapse != fCollapsed) {
        BMessage message(kCollapseVerticalTabs);
        message.AddBool("collapsed", collapse);
        Window()->PostMessage(&message);
        SetVertical(true, collapse);
        fResizing = true;
    }
    if (!collapse) {
        const float scale = Scale();
        const int points = int(std::lround(std::clamp(width, MinimumSidebarWidth(), MaximumSidebarWidth()) / scale));
        if (points != fSidebarPoints) {
            fSidebarPoints = points;
            InvalidateLayout();
        }
    }
    if (done) {
        fResizing = false;
        if (!collapse) {
            BMessage message(kVerticalTabsWidth);
            message.AddInt32("width", fSidebarPoints);
            Window()->PostMessage(&message);
        }
        SetViewCursor(B_CURSOR_SYSTEM_DEFAULT);
    }
    Invalidate();
}
void TabStripView::SetThemeFrame(const char* package, const char* resource)
{
    fThemeFrame.reset();
    if (package && resource) {
        if (auto data = ReadExtensionPackageFile(package, resource)) {
            BMemoryIO stream(data->data(), data->size());
            fThemeFrame.reset(BTranslationUtils::GetBitmap(&stream));
        }
    }
    Invalidate();
}

void TabStripView::DrawThemeFrame()
{
    if (!fThemeFrame) return;
    PushState();
    SetDrawingMode(B_OP_ALPHA);
    SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
    DrawBitmap(fThemeFrame.get(), BPoint(Bounds().right - fThemeFrame->Bounds().right, Bounds().top));
    PopState();
}

void TabStripView::DrawHaiku(BRect update)
{
    const auto colors = ChromeColorsFor(this);
    const auto plain = PlainColors();
    const bool themed = PrepareTheme();
    const rgb_color stripColor = plain.background, selectedRow = plain.selectedRow;
    const rgb_color text = themed ? fPaint.text : plain.text;
    const rgb_color selectedText = themed && !selectedRow.alpha ? fPaint.text : plain.selectedText;
    const uint32 borders = BControlLook::B_TOP_BORDER | BControlLook::B_BOTTOM_BORDER;
    BRect frame = Bounds();
    if (themed) DrawSidebarPaint(this, ThemeArea(), fPaint);
    else if (fVertical) {
        SetHighColor(stripColor);
        FillRect(frame);
    } else be_control_look->DrawTabFrame(this, frame, update, stripColor, 0, borders, B_NO_BORDER);
    DrawThemeFrame();
    const Layout layout = ComputeLayout();
    const auto visible = VisibleTabs();
    // Scrolled tabs are cut off at the arrows.
    BRegion scrolled(layout.area);
    int32 selectedIndex = -1;
    for (auto i : visible) if (fTabs[i].id == fSelected) selectedIndex = int32(i);
    // The control look counts a tiling's entry as one tab (Split View).
    std::vector<int32> ordinal(fTabs.size(), 0);
    int32 items = -1;
    size_t previousEntry = fTabs.size();
    for (auto i : visible) {
        const size_t entry = EntryOf(i).first;
        if (items < 0 || entry != previousEntry) ++items;
        previousEntry = entry;
        ordinal[i] = items;
    }
    const int32 selectedItem = selectedIndex >= 0 ? ordinal[selectedIndex] : -1;
    const int32 firstItem = 0, lastItem = std::max(0, items);
    size_t drawnEntry = fTabs.size();
    font_height metrics;
    GetFontHeight(&metrics);
    for (size_t position = 0; position < visible.size(); ++position) {
        const size_t i = visible[position];
        const BRect rect = TabRect(i);
        const rgb_color base = Behind(rect, stripColor);
        const bool selected = int32(i) == selectedIndex;
        // As an icon alone; a pin of the space is a row, as a tab is.
        const bool pinned = fTabs[i].pinned && !IsPinRow(i);
        const auto [entryFirst, entryLast] = EntryOf(i);
        const bool inEntry = entryLast > entryFirst;
        BRect tab = rect;
        tab.right++;
        tab.bottom++;
        if (position + 1 == visible.size()) tab.right -= 2;
        ConstrainClippingRegion(pinned && !fVertical ? nullptr : &scrolled);
        if (fVertical && inEntry) {
            // Split View: the entry, outlined (in the accent colour while its
            // tiling is on screen), with lines between its cells; the
            // focused tile's cell lit.
            const auto accent = ui_color(B_CONTROL_HIGHLIGHT_COLOR);
            if (entryFirst != drawnEntry) {
                drawnEntry = entryFirst;
                const BRect entry = EntryRect(layout, entryFirst, entryLast);
                const bool onScreen = fTabs[i].tileShown;
                FillRow(entry, 6, onScreen ? accent : text, onScreen ? 0.10f : 0.05f, base);
                SetHighColor(onScreen ? accent : Mix(base, text, 0.22f));
                StrokeRoundRect(entry, 6, 6);
                SetHighColor(Mix(base, text, onScreen ? 0.28f : 0.18f));
                for (size_t k = entryFirst; k <= entryLast; ++k) {
                    if (layout.tabWidth[k] <= 0) continue;
                    const BRect cell = TabRect(layout, k);
                    if (cell.right < entry.right - 4) StrokeLine(BPoint(cell.right + 1, cell.top + 5), BPoint(cell.right + 1, cell.bottom - 5));
                    if (cell.bottom < entry.bottom - 4) StrokeLine(BPoint(cell.left + 5, cell.bottom + 1), BPoint(cell.right - 5, cell.bottom + 1));
                }
            }
            const BRect cell = rect.InsetByCopy(2, 2);
            if (selected && selectedRow.alpha) FillRow(cell, 4, selectedRow, 1, base);
            else if (selected || fTabs[i].highlighted) FillRow(cell, 4, accent, selected ? kSelectedRow : kMarkedRow, base);
        } else if (fVertical) {
            // A pinned tab is a tile, on a patch of its own.
            const auto accent = ui_color(B_CONTROL_HIGHLIGHT_COLOR);
            if (selected && selectedRow.alpha) FillRow(rect, 5, selectedRow, 1, base);
            else if (selected || fTabs[i].highlighted) FillRow(rect, 5, accent, selected ? kSelectedRow : kMarkedRow, base);
            else if (pinned) FillRow(rect, 5, text, 0.08f, base);
            if (selected) {
                SetHighColor(accent);
                StrokeRoundRect(rect, 5, 5);
            }
        } else if (inEntry) {
            // Split View: the entry is one tab, the front one while its
            // tiling is on screen, with a line between its tabs.
            if (entryFirst != drawnEntry) {
                drawnEntry = entryFirst;
                BRect entry = EntryRect(layout, entryFirst, entryLast);
                entry.right++;
                entry.bottom++;
                if (visible.back() <= entryLast) entry.right -= 2;
                if (Raised(i))
                    be_control_look->DrawActiveTab(this, entry, update, ThemeColorFor(this, "tab_selected", colors.panel), 0, borders,
                        BControlLook::B_TOP_BORDER, ordinal[i], selectedItem, firstItem, lastItem);
                else
                    be_control_look->DrawInactiveTab(this, entry, update, base, 0, borders, BControlLook::B_TOP_BORDER,
                        ordinal[i], selectedItem, firstItem, lastItem);
            }
            if (fTabs[i].highlighted && !selected) {
                SetHighColor(Mix(Raised(i) ? colors.panel : base, ui_color(B_CONTROL_HIGHLIGHT_COLOR), 0.3f));
                FillRect(BRect(rect.left + 3, rect.top + (Raised(i) ? 3 : 5), rect.right - 3, rect.bottom - 2));
            }
            if (i < entryLast) {
                SetHighColor(tint_color(Raised(i) ? colors.panel : base, B_DARKEN_2_TINT));
                StrokeLine(BPoint(rect.right, rect.top + 8), BPoint(rect.right, rect.bottom - 5));
            }
        } else if (selected)
            be_control_look->DrawActiveTab(this, tab, update, ThemeColorFor(this, "tab_selected", colors.panel), 0, borders, BControlLook::B_TOP_BORDER,
                ordinal[i], selectedItem, firstItem, lastItem);
        else
            be_control_look->DrawInactiveTab(this, tab, update, fTabs[i].highlighted ? Mix(base, ui_color(B_CONTROL_HIGHLIGHT_COLOR), 0.45f) : base, 0, borders, BControlLook::B_TOP_BORDER,
                ordinal[i], selectedItem, firstItem, lastItem);
        // A container's tab: a line of its colour along the bottom, as Firefox
        // draws it (above its group's line).
        if (fTabs[i].container) {
            const float lift = fTabs[i].group ? 3 : 0;
            SetHighColor(fTabs[i].containerColor);
            FillContainerLine(this, BRect(rect.left + 4, rect.bottom - 2 - lift, rect.right - 4, rect.bottom - lift), fTabs[i].containerTemporary);
        }
        // Contents sit lower on tabs behind the selected one, as BTabView draws them.
        BRect content = rect;
        content.top += Raised(i) ? 2 : 4;
        content.left += 8;
        // (A pin's title keeps its length when the pointer comes.)
        content.right = CloseShown(i) ? CloseRect(i).left - 4 : rect.right - (ClosesPin(i) ? 11 + 2 * std::round(7 * Scale()) : 4);
        const float middle = std::floor((content.top + content.bottom) / 2);
        BPoint icon(content.left, middle - 8);
        if (fVertical && (pinned || fCollapsed)) {
            // A tile, or a collapsed sidebar's row: its icon in the middle
            // (beside its speaker).
            const float centre = std::floor((rect.left + rect.right) / 2);
            icon = BPoint(centre - (fTabs[i].audio != TabAudio::None ? 17 : 8), std::floor((rect.top + rect.bottom) / 2) - 8);
        }
        if (fTabs[i].loading && !fTabs[i].icon) {
            SetHighColor(Mix(text, base, 0.35f));
            FillEllipse(icon + BPoint(7.5f, 7.5f), 2.5f, 2.5f);
        } else {
            // Over a theme the sign of a page without an icon has the text's colour.
            const rgb_color ink = Mix(text, base, fTabs[i].unloaded ? 0.6f : 0.25f);
            DrawSiteIcon(this, fTabs[i].icon.get(), icon, fTabs[i].unloaded, themed ? &ink : nullptr);
        }
        if (fTabs[i].loading && fTabs[i].icon) {
            SetHighColor(ui_color(B_CONTROL_HIGHLIGHT_COLOR));
            FillEllipse(icon + BPoint(15, 15), 2.5f, 2.5f);
        }
        if (fTabs[i].unread) {
            SetLowColor(Raised(i) ? colors.panel : base);
            DrawUnreadBadge(this, icon, fTabs[i].unread);
        }
        if (fTabs[i].capturing) {
            SetHighColor(214, 40, 40);
            FillEllipse(icon + BPoint(15, 1), 3, 3);
        }
        if (fTabs[i].agent) {
            // An MCP client drives it (#648): orange, as the toolbar's badge.
            SetHighColor(255, 159, 10);
            FillEllipse(icon + BPoint(1, 1), 3, 3);
        }
        if (fTabs[i].dialog) {
            // The page waits with a dialog: an amber dot on the lower left.
            SetHighColor(232, 150, 20);
            FillEllipse(icon + BPoint(1, 15), 3, 3);
        }
        DrawAudio(AudioRect(i), fTabs[i].audio, selected ? selectedText : Mix(text, base, 0.25f));
        if (fTabs[i].leftPin) {
            SetHighColor(selected ? selectedText : text);
            DrawString("/", BPoint(icon.x + 19, std::floor(icon.y + 8 + (metrics.ascent - metrics.descent) / 2)));
        }
        if (pinned) continue;
        BString title(fCollapsed ? "" : fTabs[i].title.empty() ? "New tab" : fTabs[i].title.c_str());
        const float textLeft = content.left + 22 + (fTabs[i].audio != TabAudio::None ? 18 : 0) + (fTabs[i].leftPin ? StringWidth("/") + 4 : 0);
        TruncateString(&title, B_TRUNCATE_END, std::max(0.0f, content.right - textLeft));
        // An unloaded tab's title is dimmed too (#632), as far as it stays readable.
        const auto accent = ui_color(B_CONTROL_HIGHLIGHT_COLOR);
        const bool unloaded = fTabs[i].unloaded;
        const rgb_color row = selected && selectedRow.alpha ? selectedRow
            : fVertical ? selected ? Mix(base, accent, kSelectedRow) : fTabs[i].highlighted ? Mix(base, accent, kMarkedRow) : base
            : selected || (inEntry && Raised(i)) ? colors.panel
            // BControlLook shades a tab behind the selected one.
            : tint_color(fTabs[i].highlighted ? Mix(base, accent, 0.45f) : base, base.IsDark() ? 0.95f : 1.12f);
        DrawTitle(title.String(), BPoint(textLeft, std::floor(middle + (metrics.ascent - metrics.descent) / 2)), selected ? selectedText : text, row,
            (selected ? 1 : kOpenTitle) * (unloaded ? kSleepingFade : 1),
            selected ? unloaded ? fPaint.selectedSleeping : 1 : unloaded ? fPaint.sleeping : fPaint.open);
        if (!CloseShown(i)) continue;
        // A small close cross, darker under the pointer (WebPositive's tab close box).
        const BRect close = CloseRect(i);
        const bool hover = fHoverClose == fTabs[i].id;
        if (hover) {
            SetHighColor(tint_color(base, colors.privateBrowsing ? B_LIGHTEN_1_TINT : B_DARKEN_2_TINT));
            FillRoundRect(close, 3, 3);
        }
        SetHighColor(hover ? text : Mix(text, base, 0.45f));
        SetPenSize(1.4f);
        const float arm = 3 * Scale();
        const BPoint c((close.left + close.right) / 2, (close.top + close.bottom) / 2);
        StrokeLine(c + BPoint(-arm, -arm), c + BPoint(arm, arm));
        StrokeLine(c + BPoint(arm, -arm), c + BPoint(-arm, arm));
        SetPenSize(1);
    }
    ConstrainClippingRegion(&scrolled);
    DrawGroups(layout, stripColor, true);
    DrawTilings(layout, stripColor);
    if (fVertical) {
        DrawSidebar(layout, stripColor, text);
        DrawSpaces(stripColor, text);
        DrawMediaCards(stripColor, text);
    }
    ConstrainClippingRegion(nullptr);
    if (!fVertical && layout.overflow) {
        // Where the scrolled tabs are cut off, a tab's edge between them and the arrows.
        SetHighColor(tint_color(stripColor, B_DARKEN_2_TINT));
        for (const float x : { layout.area.left - 1, layout.area.right + 1 })
            StrokeLine(BPoint(x, frame.top + 5), BPoint(x, frame.bottom - 2));
    }
    // The new-tab "+" at the end of the tabs: just the sign, darker under the pointer.
    const BRect plus = layout.newTab;
    const rgb_color base = Behind(plus, stripColor);
    SetHighColor(fHoverNewTab ? text : Mix(text, base, 0.35f));
    SetPenSize(fHoverNewTab ? 2.0f : 1.6f);
    const BPoint c(std::floor((plus.left + plus.right) / 2) + 0.5f, std::floor((plus.top + plus.bottom) / 2) + 0.5f);
    StrokeLine(c + BPoint(-5 * Scale(), 0), c + BPoint(5 * Scale(), 0));
    StrokeLine(c + BPoint(0, -5 * Scale()), c + BPoint(0, 5 * Scale()));
    SetPenSize(1);
    DrawButtons(layout, text, base, ui_color(B_CONTROL_HIGHLIGHT_COLOR));
}
void TabStripView::DrawSafari(BRect)
{
    const auto colors = ChromeColorsFor(this);
    const bool dark = colors.Dark();
    rgb_color strip = ThemeColorFor(this, "frame", dark ? tint_color(colors.panel, B_DARKEN_1_TINT) : rgb_color{230, 233, 232, 255});
    if (Window() && !Window()->IsActive()) strip = ThemeColorFor(this, "frame_inactive", strip);
    const rgb_color selectedTab = ThemeColorFor(this, "tab_selected", dark ? colors.control : rgb_color{252, 253, 252, 255});
    const rgb_color selectedText = ThemeColorFor(this, "tab_text", dark ? colors.controlText : rgb_color{30, 82, 72, 255});
    const rgb_color otherText = ThemeColorFor(this, "tab_background_text", dark ? Mix(colors.text, strip, 0.2f) : rgb_color{78, 86, 83, 255});
    SetHighColor(strip); FillRect(Bounds());
    DrawThemeFrame();
    const Layout layout = ComputeLayout();
    BRegion scrolled(layout.area);
    size_t drawnEntry = fTabs.size();
    font_height metrics;
    GetFontHeight(&metrics);
    const float middle = std::floor(Bounds().Height() / 2);
    const rgb_color green = dark ? rgb_color{131, 222, 191, 255} : rgb_color{44, 125, 104, 255};
    for (auto i : VisibleTabs()) {
        BRect rect = TabRect(i);
        const bool selected = fTabs[i].id == fSelected;
        const bool pinned = fTabs[i].pinned;
        ConstrainClippingRegion(pinned ? nullptr : &scrolled);
        const auto [entryFirst, entryLast] = EntryOf(i);
        if (entryLast > entryFirst) {
            // Split View: one rounded entry, lighter while its tiling is on
            // screen, the focused tile's part as a selected tab.
            if (entryFirst != drawnEntry) {
                drawnEntry = entryFirst;
                SetHighColor(Raised(i) ? Mix(strip, selectedTab, 0.5f) : Mix(strip, otherText, 0.08f));
                FillRoundRect(EntryRect(layout, entryFirst, entryLast), 6, 6);
            }
            if (selected || fTabs[i].highlighted) {
                SetHighColor(selected ? selectedTab : Mix(strip, ui_color(B_CONTROL_HIGHLIGHT_COLOR), 0.45f));
                FillRoundRect(rect.InsetByCopy(1, 1), 5, 5);
            }
            if (i < entryLast) {
                SetHighColor(Mix(strip, otherText, 0.35f));
                StrokeLine(BPoint(rect.right + 1, rect.top + 7), BPoint(rect.right + 1, rect.bottom - 7));
            }
        } else {
            SetHighColor(selected ? selectedTab : fTabs[i].highlighted ? Mix(strip, ui_color(B_CONTROL_HIGHLIGHT_COLOR), 0.45f) : strip);
            FillRoundRect(rect, 5, 5);
        }
        if (fTabs[i].container) {
            const float lift = fTabs[i].group ? 3 : 0;
            SetHighColor(fTabs[i].containerColor);
            FillContainerLine(this, BRect(rect.left + 6, rect.bottom - 2 - lift, rect.right - 6, rect.bottom - lift), fTabs[i].containerTemporary);
        }
        SetHighColor(selected ? selectedText : otherText);
        const float textLeft = rect.left + 31 + (fTabs[i].audio != TabAudio::None ? 18 : 0);
        BString text(fTabs[i].title.empty() ? "New tab" : fTabs[i].title.c_str());
        TruncateString(&text, B_TRUNCATE_END, std::max(0.0f, rect.right - (CloseShown(i) ? 30 : 8) - textLeft));
        const BPoint icon(rect.left + 9, rect.top + std::floor((rect.Height() - 15) / 2));
        if (fTabs[i].loading && !fTabs[i].icon) FillEllipse(icon + BPoint(7.5f, 7.5f), 2.5f, 2.5f);
        else DrawSiteIcon(this, fTabs[i].icon.get(), icon, fTabs[i].unloaded);
        if (fTabs[i].unread) {
            SetLowColor(selected ? selectedTab : strip);
            DrawUnreadBadge(this, icon, fTabs[i].unread);
            SetHighColor(selected ? selectedText : otherText);
        }
        if (fTabs[i].loading && fTabs[i].icon) {
            // A loading page keeps its icon, with a dot on its corner.
            SetHighColor(green);
            FillEllipse(icon + BPoint(15, 15), 2.5f, 2.5f);
            SetHighColor(selected ? selectedText : otherText);
        }
        if (fTabs[i].capturing) {
            // Camera, microphone or screen in use: a red dot on the other corner.
            SetHighColor(214, 40, 40);
            FillEllipse(icon + BPoint(15, 1), 3, 3);
            SetHighColor(selected ? selectedText : otherText);
        }
        if (fTabs[i].agent) {
            // An MCP client drives it (#648): orange, as the toolbar's badge.
            SetHighColor(255, 159, 10);
            FillEllipse(icon + BPoint(1, 1), 3, 3);
            SetHighColor(selected ? selectedText : otherText);
        }
        if (fTabs[i].dialog) {
            // The page waits with a dialog (#432): an amber dot on the lower left.
            SetHighColor(232, 150, 20);
            FillEllipse(icon + BPoint(1, 15), 3, 3);
            SetHighColor(selected ? selectedText : otherText);
        }
        DrawAudio(AudioRect(i), fTabs[i].audio, selected ? selectedText : otherText);
        SetHighColor(selected ? selectedText : otherText);
        if (pinned) continue;
        if (fTabs[i].unloaded)
            SetHighColor(TitleColor(selected ? selectedText : otherText, selected ? selectedTab
                : fTabs[i].highlighted ? Mix(strip, ui_color(B_CONTROL_HIGHLIGHT_COLOR), 0.45f) : strip, 0.6));
        DrawString(text, BPoint(textLeft, std::floor(middle + (metrics.ascent - metrics.descent) / 2)));
        SetHighColor(selected ? selectedText : otherText);
        if (!CloseShown(i)) continue;
        const float arm = 3 * Scale(), close = rect.right - 13 * Scale();
        StrokeLine(BPoint(close - arm, middle - arm), BPoint(close + arm, middle + arm));
        StrokeLine(BPoint(close + arm, middle - arm), BPoint(close - arm, middle + arm));
    }
    ConstrainClippingRegion(&scrolled);
    DrawGroups(layout, strip, false);
    DrawTilings(layout, strip);
    ConstrainClippingRegion(nullptr);
    const rgb_color ink = dark ? colors.text : rgb_color{63, 83, 76, 255};
    SetHighColor(ink);
    const float x = std::floor((layout.newTab.left + layout.newTab.right) / 2);
    const float arm = 5 * Scale();
    StrokeLine(BPoint(x - arm, middle), BPoint(x + arm, middle));
    StrokeLine(BPoint(x, middle - arm), BPoint(x, middle + arm));
    DrawButtons(layout, ink, strip, dark ? ui_color(B_CONTROL_HIGHLIGHT_COLOR) : green);
}
// A name edited in its row (#1359).
// Return, Tab and leaving it keep what was typed, Escape does not.
static constexpr char kEditorKey[] = "name-editor";
class TabStripView::NameEditor final : public BTextView {
public:
    NameEditor(const Stop& stop, bool keys)
        : BTextView(BRect(0, 0, 10, 10), "Name", BRect(0, 0, 10, 10), B_FOLLOW_NONE, B_WILL_DRAW | B_NAVIGABLE)
        , stop(stop)
        , keys(keys)
    {
        SetWordWrap(false);
        SetStylable(false);
        SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        SetLowUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        const rgb_color ink = ui_color(B_DOCUMENT_TEXT_COLOR);
        SetFontAndColor(be_plain_font, B_FONT_ALL, &ink);
        SetMaxBytes(1024);
    }
    void Place(BRect frame)
    {
        if (frame == Frame()) return;
        MoveTo(frame.LeftTop());
        ResizeTo(frame.Width(), frame.Height());
        const float line = std::ceil(LineHeight(0));
        SetTextRect(Bounds().InsetByCopy(4, std::max(1.0f, std::floor((frame.Height() - line) / 2))));
        ScrollToSelection();
    }
    void Draw(BRect update) override
    {
        BTextView::Draw(update);
        PushState();
        SetHighColor(ui_color(B_KEYBOARD_NAVIGATION_COLOR));
        StrokeRect(Bounds());
        PopState();
    }
    void KeyDown(const char* bytes, int32 count) override
    {
        if (bytes[0] == B_ENTER || bytes[0] == B_TAB) Finish(true, true);
        else if (bytes[0] == B_ESCAPE) Finish(false, true);
        else BTextView::KeyDown(bytes, count);
    }
    void MakeFocus(bool focus) override
    {
        BTextView::MakeFocus(focus);
        if (!focus && Window()) Finish(true, false);
    }
    void Finish(bool keep, bool key)
    {
        if (std::exchange(fFinished, true)) return;
        BMessage done(kNameTyped);
        done.AddBool("keep", keep);
        done.AddBool("key", key);
        done.AddPointer("editor", this);
        BMessenger(Parent()).SendMessage(&done);
    }
    // Taken away by the strip: it says nothing more.
    void Abandon() { fFinished = true; }
    const Stop stop;
    // F2 opened it: the strip has the keyboard again afterwards.
    const bool keys;
private:
    bool fFinished = false;
};
void TabStripView::MouseDown(BPoint point)
{
    HideToolTip();
    uint32 buttons = 0;
    int32 clicks = 1;
    if (auto* message = Window()->CurrentMessage()) {
        message->FindInt32("buttons", reinterpret_cast<int32*>(&buttons));
        message->FindInt32("clicks", &clicks);
    }
    if (fEditor) fEditor->Finish(true, false);
    const Layout layout = ComputeLayout();
    if (fVertical && (buttons & B_PRIMARY_MOUSE_BUTTON) && EdgeRect().Contains(point)) {
        // The sidebar's edge: dragged, it makes the sidebar narrower or wider.
        fResizing = true;
        fResizeFromX = ConvertToScreen(point).x;
        fResizeFromWidth = Bounds().Width() + 1;
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS | B_NO_POINTER_HISTORY);
        Invalidate();
        return;
    }
    if (layout.toggle.Contains(point)) { Window()->PostMessage(kCollapseVerticalTabs); return; }
    if (CardsRect().Contains(point)) {
        // A media or call card (#646): its buttons, else its tab.
        const auto [card, command] = CardAt(point);
        if (card < 0 || (buttons & B_SECONDARY_MOUSE_BUTTON)) return;
        BMessage message(kMediaCardCommand);
        message.AddInt64("tab", fCards[card].tab);
        message.AddString("command", command.c_str());
        Window()->PostMessage(&message);
        return;
    }
    if (FootRect().Contains(point)) {
        // A space's mark selects it (its menu on the secondary button); the
        // + makes one; collapsed, the one mark lists them all.
        const int32 space = SpaceAt(point);
        if (space < 0) return;
        const bool add = size_t(space) >= fSpaces.size();
        // Collapsed, whichever space it is, there is the one mark.
        const BRect cell = SpaceRect(fCollapsed ? 0 : space);
        if ((buttons & B_SECONDARY_MOUSE_BUTTON) || fCollapsed || add) {
            BMessage menu(add ? kNewSpace : kSpaceMenu);
            if (!add) menu.AddString("space", fSpaces[space].id.c_str());
            menu.AddBool("list", fCollapsed && !(buttons & B_SECONDARY_MOUSE_BUTTON));
            menu.AddPoint("where", ConvertToScreen(BPoint(cell.left, cell.top)));
            Window()->PostMessage(&menu);
        } else {
            BMessage select(kSelectSpace);
            select.AddString("space", fSpaces[space].id.c_str());
            Window()->PostMessage(&select);
        }
        return;
    }
    if (layout.newTab.Contains(point)) {
        // The secondary button offers containers (#634).
        if (buttons & B_SECONDARY_MOUSE_BUTTON) {
            BMessage menu(kNewTabMenu);
            menu.AddPoint("where", ConvertToScreen(BPoint(layout.newTab.left, layout.newTab.bottom + 1)));
            Window()->PostMessage(&menu);
        } else Window()->PostMessage(kNewTab);
        return;
    }
    if (layout.list.Contains(point)) {
        // The menu opens under the button; a click on the button keeps it open.
        BMessage list(kTabListMenu);
        list.AddPoint("where", ConvertToScreen(BPoint(layout.list.left, layout.list.bottom + 1)));
        list.AddRect("button", ConvertToScreen(layout.list));
        Window()->PostMessage(&list);
        return;
    }
    if (layout.overflow && (layout.scrollLeft.Contains(point) || layout.scrollRight.Contains(point))) {
        // A tab per click; held down, the tabs keep going.
        const int direction = layout.scrollLeft.Contains(point) ? -1 : 1;
        StepScroll(direction);
        StartRepeat(direction, 90000);
        SetMouseEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
        return;
    }
    if (const int32 bookmark = BookmarkAt(point); bookmark >= 0) {
        // A bookmark of the sidebar, as on the bookmarks bar: its menu (the
        // bar's, with the extensions' items), or opened when let go.
        const auto& item = SidebarBookmarks()[bookmark];
        if (buttons & B_SECONDARY_MOUSE_BUTTON) {
            BMessage menu(BookmarksBar::kBookmarkBarMenu);
            menu.AddInt32("index", bookmark);
            menu.AddPoint("where", ConvertToScreen(point));
            menu.AddInt64("bookmark", item.separator || item.queryContents ? 0 : item.id);
            Window()->PostMessage(&menu);
            return;
        }
        if (item.separator) return;
        fPressedBookmark = bookmark;
        fPressedButtons = buttons;
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        Invalidate();
        return;
    }
    if (const int64 group = ChipAt(point)) {
        // A group's label: a click folds or unfolds the group; its menu has the rest.
        BMessage message((buttons & B_SECONDARY_MOUSE_BUTTON) ? kTabGroupMenu : kToggleTabGroup);
        message.AddInt64("group", group);
        message.AddPoint("where", ConvertToScreen(point));
        Window()->PostMessage(&message);
        return;
    }
    if (const int64 folder = FolderAt(point)) {
        if (clicks == 2 && (buttons & B_PRIMARY_MOUSE_BUTTON)) {
            const Stop stop { StopKind::Folder, folder, size_t(PinRowOf(folder)) };
            if (NameRect(stop).Contains(point)) {
                // The first of the two clicks opened or closed it.
                BMessage toggle(kTogglePinFolder);
                toggle.AddInt64("folder", folder);
                Window()->PostMessage(&toggle);
                Rename(stop, false);
                return;
            }
        }
        if (fPinsOn && (buttons & B_PRIMARY_MOUSE_BUTTON)) {
            // Opened when let go; until then it may be dragged.
            fDragFolder = folder;
            fDragStart = fDragPoint = point;
            fDragging = fDragOutside = false;
            SetMouseEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
            return;
        }
        BMessage message((buttons & B_SECONDARY_MOUSE_BUTTON) ? kPinFolderMenu : kShowGroupPanel);
        message.AddInt64("folder", folder);
        message.AddPoint("where", ConvertToScreen(point));
        Window()->PostMessage(&message);
        return;
    }
    if (const int32 index = TabAt(point); index >= 0) {
        const size_t i = size_t(index);
        if (buttons & B_SECONDARY_MOUSE_BUTTON) {
            BMessage menu(kTabMenu);
            menu.AddInt64("id", fTabs[i].id);
            menu.AddPoint("where", ConvertToScreen(point));
            Window()->PostMessage(&menu);
            return;
        }
        if ((buttons & B_PRIMARY_MOUSE_BUTTON) && AudioRect(i).Contains(point)) {
            BMessage mute(kToggleTabMute);
            mute.AddInt64("id", fTabs[i].id);
            Window()->PostMessage(&mute);
            return;
        }
        if (const Stop stop { StopKind::Tab, fTabs[i].id, i }; clicks == 2 && (buttons & B_PRIMARY_MOUSE_BUTTON) && fTabs[i].pinned
            && NameRect(stop).Contains(point)) {
            Rename(stop, false);
            return;
        }
        // Of the pinned tabs only a pin's row has a close box; a middle click
        // unloads and resets them (#632, the window decides).
        const bool close = CloseRect(i).Contains(point) || (buttons & B_TERTIARY_MOUSE_BUTTON);
        if (close && !fVertical && !fTabs[i].pinned) {
            const Layout layout = ComputeLayout();
            const bool last = layout.tabLeft[i] + layout.tabWidth[i] >= layout.contentWidth - 1;
            fHeldWidth.Closing(layout.width, last ? layout.contentWidth - fScroll : 0);
            fHeldOverflow = layout.overflow;
            fHeldScroll = last ? fScroll - layout.width : fScroll;
        }
        BMessage message(close ? kCloseTab : kSelectTab);
        message.AddInt64("id", fTabs[i].id);
        // One of the profile's pins may be dragged without opening its page.
        if (close || !(fTabs[i].favorite || fTabs[i].pinRow)) Window()->PostMessage(&message);
        if (!close && (buttons & B_PRIMARY_MOUSE_BUTTON)) {
            // Follow the pointer anywhere until the button is released: the
            // tab may be dragged along the strip or out of it.
            fDragTab = fTabs[i].id;
            fDragStart = fDragPoint = point;
            fDragging = fDragOutside = false;
            SetMouseEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
        }
        return;
    }
    // The empty part's menu: New Tab, Close Duplicate Tabs, Sort Tabs… (#633).
    if (buttons & B_SECONDARY_MOUSE_BUTTON) {
        BMessage menu(kTabMenu);
        menu.AddInt64("id", 0);
        menu.AddPoint("where", ConvertToScreen(point));
        Window()->PostMessage(&menu);
        return;
    }
    // A double click on the empty part of the strip opens a tab.
    if (clicks == 2 && (buttons & B_PRIMARY_MOUSE_BUTTON)) Window()->PostMessage(kNewTab);
}
void TabStripView::MouseUp(BPoint where)
{
    if (fResizing) { ResizeTo(where, true); return; }
    if (const int32 pressed = std::exchange(fPressedBookmark, -1); pressed >= 0) {
        const auto& bookmarks = SidebarBookmarks();
        if (BookmarkAt(where) == pressed && size_t(pressed) < bookmarks.size()) {
            const auto& item = bookmarks[pressed];
            if (item.folder) ShowBookmarkFolder(pressed);
            else {
                BMessage open(kOpenBookmark);
                open.AddString("url", item.url.c_str());
                open.AddInt64("id", item.id);
                open.AddBool("new_tab", (fPressedButtons & B_TERTIARY_MOUSE_BUTTON) || (modifiers() & B_COMMAND_KEY));
                Window()->PostMessage(&open);
            }
        }
        Invalidate();
        return;
    }
    StopRepeat();
    if (DropInSpace(where)) return;
    if (fDragFolder || (fDragTab && fPinsOn)) {
        const auto target = std::exchange(fPinTarget, {});
        const int64 id = fDragFolder ? fDragFolder : fDragTab;
        const auto* dragged = Dragged();
        const bool pin = dragged && (dragged->favorite || dragged->pinRow);
        if (!fDragging && (pin || fDragFolder)) {
            // A click.
            const int32 row = pin ? TabAt(where) : -1;
            const bool back = row >= 0 && fTabs[row].id == id && fTabs[row].pinRow && fTabs[row].leftPin && PinIconRect(row).Contains(where);
            BMessage open(back ? kBackToPin : pin ? kSelectTab : PinRowOf(id) >= 0 ? kTogglePinFolder : kShowGroupPanel);
            open.AddInt64(pin ? "id" : "folder", id);
            open.AddPoint("where", ConvertToScreen(where));
            Window()->PostMessage(&open);
        } else if (fDragging && !fDragOutside && target.kind != PinTarget::Kind::None) {
            BMessage place(kPinCommand);
            place.AddString("action", "place");
            place.AddInt64("id", id);
            place.AddString("to", target.kind == PinTarget::Kind::Favorites ? "favorites" : target.kind == PinTarget::Kind::Space ? "space" : "tabs");
            place.AddInt64("folder", target.parent);
            place.AddInt64("before", target.before);
            place.AddInt32("index", target.index);
            Window()->PostMessage(&place);
        }
        if (std::exchange(fDragFolder, 0)) {
            if (fDragging) SetViewCursor(B_CURSOR_SYSTEM_DEFAULT);
            fDragging = fDragOutside = false;
        }
        Invalidate();
    }
    if (fHoverSent) {
        BMessage hover(kTabDragHover);
        hover.AddInt64("id", fDragTab);
        hover.AddBool("end", true);
        Window()->PostMessage(&hover);
        fHoverSent = false;
    }
    if (fDragTab && fDragging && fDragOutside) {
        BMessage out(kTabDragOut);
        out.AddInt64("id", fDragTab);
        out.AddPoint("where", ConvertToScreen(where));
        Window()->PostMessage(&out);
    }
    // Dropped onto another tab: the two are shown together (Split View).
    if (const int64 anchor = std::exchange(fDropOn, 0)) {
        if (fDragTab && fDragging && !fDragOutside) {
            BMessage join(kTileCommand);
            join.AddString("action", "join");
            join.AddInt64("id", fDragTab);
            join.AddInt64("anchor", anchor);
            join.AddInt32("drag", fDragSerial);
            Window()->PostMessage(&join);
        }
        Invalidate();
    }
    if (const int64 folder = std::exchange(fDropFolder, 0)) {
        if (fDragTab && fDragging && !fDragOutside) {
            BMessage put(kPinFolderAction);
            put.AddString("action", "add");
            put.AddInt64("id", fDragTab);
            put.AddInt64("folder", folder);
            Window()->PostMessage(&put);
        }
        Invalidate();
    }
    if (fDragging) SetViewCursor(B_CURSOR_SYSTEM_DEFAULT);
    // A tab dropped at an end of the scrolled tabs comes wholly into sight.
    if (fDragTab && fDragging && !fDragOutside)
        if (const int32 index = IndexOf(fDragTab); index >= 0) ScrollTo(OffsetShowing(index, fScroll));
    fDragTab = 0;
    fDragAway.reset();
    fDragging = fDragOutside = false;
}
namespace {
bool DraggedPage(const BMessage*, std::string& url, std::string& title, int64& id);
constexpr uint32 kTabDragRest = 'tdrs';
constexpr uint32 kSpaceRest = 'tdsp';
bool IsExtensionPackage(const BPath& path)
{
    const std::string name = path.Leaf();
    auto ends = [&](const char* suffix) { const size_t n = std::strlen(suffix); return name.size() > n && !strcasecmp(name.c_str() + name.size() - n, suffix); };
    if (ends(".crx") || ends(".xpi")) return true;
#if SUMMIT_MODERN_WEBKIT
    if (ends(".zip")) return bool(ReadExtensionPackageFile(path.Path(), "manifest.json"));
#endif
    BPath manifest(path.Path(), "manifest.json");
    return BEntry(path.Path(), true).IsDirectory() && BEntry(manifest.Path()).Exists();
}
}
void AcceptPageDrop(BMessage& message)
{
    BMessage reply(B_REPLY), origin;
    reply.AddInt32("be:action", B_COPY_TARGET);
    if (message.FindMessage("be:originator-data", &origin) == B_OK)
        reply.AddMessage("be:originator-data", &origin);
    message.SendReply(&reply);
}
DroppedItems ReadDroppedItems(const BMessage& message)
{
    DroppedItems items;
    entry_ref ref;
    for (int32 i = 0; message.FindRef("refs", i, &ref) == B_OK; ++i) {
        const BPath path(&ref);
        if (path.InitCheck() != B_OK) continue;
        if (IsExtensionPackage(path)) items.packages.push_back(ref);
        else if (auto url = BookmarkFileURL(path.Path()); !url.empty()) items.urls.push_back(std::move(url));
        else items.urls.push_back(FileURL(path.Path()));
    }
    if (!items.urls.empty() || !items.packages.empty()) return items;
    if (const char* url = message.GetString("summit:url", nullptr); url && *url) {
        items.urls.push_back(url);
        return items;
    }
    // Addresses as text: a line each.
    for (const char* type : { "text/uri-list", "text/plain" }) {
        const void* data = nullptr;
        ssize_t size = 0;
        if (message.FindData(type, B_MIME_TYPE, &data, &size) != B_OK || size <= 0 || size >= 65536) continue;
        std::istringstream lines(std::string(static_cast<const char*>(data), size_t(size)));
        for (std::string line; std::getline(lines, line) && items.urls.size() < 50; ) {
            line = Trim(line);
            if (line.empty() || line[0] == '#') continue;
            // Text that is not addresses alone is no page.
            if (!IsBookmarkableURL(line) || line.find_first_of(" \t") != std::string::npos) { items.urls.clear(); break; }
            items.urls.push_back(line);
        }
        if (!items.urls.empty()) break;
    }
    return items;
}

// ---- Tabs, pins and folders dropped on a space's mark (#1360) ----
const StripTab* TabStripView::Dragged() const
{
    if (fDragFolder || !fDragTab) return nullptr;
    if (fDragAway) return &*fDragAway;
    const int32 index = IndexOf(fDragTab);
    return index < 0 ? nullptr : &fTabs[index];
}
void TabStripView::SetDropSpace(int32 space)
{
    if (space == fDropSpace) return;
    fDropSpace = space;
    fSpaceRunner.reset();
    if (space >= 0 && size_t(space) < fSpaces.size() && !fSpaces[space].active) {
        // The space whose mark it rests on is shown.
        BMessage rested(kSpaceRest);
        fSpaceRunner = std::make_unique<BMessageRunner>(BMessenger(this), &rested, 700000, 1);
    }
    Invalidate(FootRect());
}
// True: the drag ended on a space's mark, or among the tabs of a space that
// it has shown.
bool TabStripView::DropInSpace(BPoint where)
{
    const int32 space = fDropSpace;
    const bool on = Dragging() && !fDragOutside && space >= 0;
    const bool away = Dragging() && !fDragOutside && !on && fDragAway && fPinTarget.kind == PinTarget::Kind::None && !FootRect().Contains(where);
    const int64 id = fDragFolder ? fDragFolder : fDragTab;
    SetDropSpace(-1);
    SetPageDrop(-1);
    fDragShowed = false;
    // The other ends of a drag follow in MouseUp.
    if ((!on && !away) || size_t(std::max(space, 0)) > fSpaces.size()) return false;
    BMessage move(kMoveTabToSpace);
    move.AddInt64("id", id);
    move.AddInt32("drag", fDragSerial);
    if (on && size_t(space) == fSpaces.size()) move.AddBool("new", true);
    else if (on) move.AddString("space", fSpaces[space].id.c_str());
    else {
        for (const auto& each : fSpaces) if (each.active) move.AddString("space", each.id.c_str());
        move.AddInt32("index", PageDropPlace(where));
    }
    Window()->PostMessage(&move);
    fPinTarget = {};
    fDragTab = fDragFolder = fDropOn = fDropFolder = 0;
    fDragAway.reset();
    fDragging = false;
    SetViewCursor(B_CURSOR_SYSTEM_DEFAULT);
    Invalidate();
    return true;
}

// ---- Pages dropped on the strip (#734) ----
int32 TabStripView::PageDropPlace(BPoint where) const
{
    const Layout layout = ComputeLayout();
    const float along = fVertical ? where.y : where.x;
    int32 place = int32(FixedTabs());
    for (const auto i : VisibleTabs()) {
        // Dropped pages are not pinned: they go after the pinned tabs.
        if (i < PinnedCount()) continue;
        const BRect rect = TabRect(layout, i);
        if (along < (Start(rect) + End(rect)) / 2) return int32(i);
        place = int32(i) + 1;
    }
    return std::min<int32>(place, int32(fTabs.size()));
}
void TabStripView::SetPageDrop(int32 place)
{
    if (place == fPageDrop) return;
    fPageDrop = place;
    Invalidate();
}
void TabStripView::DrawPageDrop(const Layout& layout)
{
    if (fTabs.empty()) return;
    const bool end = size_t(fPageDrop) >= fTabs.size();
    const BRect rect = TabRect(layout, end ? fTabs.size() - 1 : size_t(fPageDrop));
    if (!rect.IsValid()) return;
    const float at = std::max(end ? End(rect) : Start(rect) - 1, fVertical ? 1.0f : 1.0f);
    PushState();
    SetHighColor(ui_color(B_CONTROL_HIGHLIGHT_COLOR));
    SetPenSize(3);
    if (fVertical) StrokeLine(BPoint(rect.left, at), BPoint(rect.right, at));
    else StrokeLine(BPoint(at, rect.top + 2), BPoint(at, rect.bottom - 2));
    PopState();
}

void TabStripView::MouseMoved(BPoint where, uint32 transit, const BMessage* drag)
{
    if ((transit == B_EXITED_VIEW || transit == B_OUTSIDE_VIEW) && fHeldWidth.Release()) {
        fScroll = std::clamp(fScroll, 0.0f, MaxScroll());
        Invalidate();
    }
    if (drag) {
        const bool over = transit != B_EXITED_VIEW && transit != B_OUTSIDE_VIEW;
        const bool pages = drag->HasRef("refs") || drag->HasString("summit:url") || drag->HasData("text/uri-list", B_MIME_TYPE)
            || drag->HasData("text/plain", B_MIME_TYPE) || drag->HasString("be:types");
        SetPageDrop(over && pages ? PageDropPlace(where) : -1);
        // A drag that rests on a tab shows it, to be dropped on its page.
        const int32 i = over ? TabAt(where) : -1;
        const int64 rest = i >= 0 && fTabs[i].id != fSelected ? fTabs[i].id : 0;
        if (rest != fRestTab) {
            fRestTab = rest;
            fRestRunner.reset();
            if (rest) {
                BMessage rested(kTabDragRest);
                rested.AddInt64("id", rest);
                fRestRunner = std::make_unique<BMessageRunner>(BMessenger(this), &rested, 500000, 1);
            }
        }
        return;
    }
    if (fResizing) {
        uint32 buttons = 0;
        if (auto* message = Window()->CurrentMessage()) message->FindInt32("buttons", reinterpret_cast<int32*>(&buttons));
        ResizeTo(where, !(buttons & B_PRIMARY_MOUSE_BUTTON));
        return;
    }
    if (fPressedBookmark >= 0) return;
    if (fDragTab || fDragFolder) {
        uint32 buttons = 0;
        if (auto* message = Window()->CurrentMessage()) message->FindInt32("buttons", reinterpret_cast<int32*>(&buttons));
        if (!(buttons & B_PRIMARY_MOUSE_BUTTON)) { MouseUp(where); return; }
        if (!fDragging && (std::fabs(where.x - fDragStart.x) > 6 || std::fabs(where.y - fDragStart.y) > 6)) {
            fDragging = true;
            ++fDragSerial;
            BCursor grab(B_CURSOR_ID_GRABBING);
            SetViewCursor(&grab);
        }
        if (!fDragging) return;
        DragTo(where);
        return;
    }
    int64 hoverClose = 0;
    bool hoverNewTab = false, hoverList = false, hoverToggle = false, hoverEdge = false;
    int32 hoverBookmark = -1, hoverSpace = -1;
    int hoverArrow = 0;
    std::string tip;
    if (transit != B_EXITED_VIEW && transit != B_OUTSIDE_VIEW) {
        const Layout layout = ComputeLayout();
        hoverList = layout.list.Contains(where);
        hoverToggle = layout.toggle.Contains(where);
        hoverEdge = EdgeRect().Contains(where);
        hoverBookmark = hoverEdge ? -1 : BookmarkAt(where);
        hoverSpace = hoverEdge ? -1 : SpaceAt(where);
        if (const auto [card, command] = hoverEdge ? std::pair<int32, std::string>(-1, "") : CardAt(where);
            card != fHoverCard || command != fHoverCardButton) {
            fHoverCard = card;
            fHoverCardButton = command;
            if (const BRect cards = CardsRect(); cards.IsValid()) Invalidate(cards);
        }
        if (layout.overflow) hoverArrow = layout.scrollLeft.Contains(where) ? -1 : layout.scrollRight.Contains(where) ? 1 : 0;
        if (fVertical || HaikuInterfaceStyle()) {
            hoverNewTab = layout.newTab.Contains(where);
            const int32 i = TabAt(where);
            if (i >= 0 && CloseRect(i).Contains(where)) hoverClose = fTabs[i].id;
            if (fVertical) {
                if (i >= 0) {
                    tip = TabName(i);
                    if (hoverClose) tip = fTabs[i].pinned ? "Close tab, keep pin" : "Close " + tip;
                    else if (AudioRect(i).Contains(where))
                        tip = (fTabs[i].audio == TabAudio::Muted ? "Unmute " : "Mute ") + tip;
                } else if (const auto* group = Group(ChipAt(where)))
                    // A closed one's tabs show in a panel.
                    tip = group->collapsed ? "" : group->title.empty() ? "Unnamed group" : group->title;
                else if (const int32 row = PinRowOf(FolderAt(where)); row >= 0) tip = fPinRows[row].closed ? "" : fPinRows[row].title;
                else if (hoverBookmark >= 0) {
                    const auto& item = SidebarBookmarks()[hoverBookmark];
                    tip = item.separator ? std::string() : item.folder || item.title.empty() ? item.title
                        : fCollapsed ? item.title : item.url;
                    if (tip.empty() && !item.separator) tip = item.url;
                } else if (const int32 space = SpaceAt(where); space >= 0)
                    tip = size_t(space) < fSpaces.size() ? fSpaces[space].name : "New space…";
                else if (const auto [card, command] = CardAt(where); card >= 0) {
                    tip = CardCommandName(fCards[card], command);
                }
                else if (hoverToggle) tip = fCollapsed ? "Expand sidebar" : "Collapse sidebar";
                else if (hoverEdge) tip = fCollapsed ? "Drag to expand the sidebar" : "Drag to resize the sidebar";
                else if (hoverNewTab) tip = "New tab";
                else if (hoverList) tip = "List all tabs";
                else if (hoverArrow) tip = hoverArrow < 0 ? "Scroll up" : "Scroll down";
            }
        }
    }
#if SUMMIT_MODERN_WEBKIT
    // The window shows the tab's card (#713), which takes the tips' place.
    const int64 hoverTab = [&]() -> int64 {
        if (transit == B_EXITED_VIEW || transit == B_OUTSIDE_VIEW) return 0;
        const int32 i = TabAt(where);
        return i >= 0 ? fTabs[i].id : 0;
    }();
    // And the panel with the tabs of a closed group or a folder (#736).
    const bool inside = transit != B_EXITED_VIEW && transit != B_OUTSIDE_VIEW && !hoverTab;
    const auto* hovered = inside ? Group(ChipAt(where)) : nullptr;
    const int64 hoverGroup = hovered && hovered->collapsed ? hovered->id : 0, over = inside ? FolderAt(where) : 0;
    // An open one shows its pins already.
    const int32 openRow = PinRowOf(over);
    const int64 hoverFolder = openRow >= 0 && !fPinRows[openRow].closed ? 0 : over;
    if (hoverTab != fHoverTab && (ClosesPin(size_t(IndexOf(hoverTab))) || ClosesPin(size_t(IndexOf(fHoverTab))))) Invalidate();
    if (hoverTab != fHoverTab || hoverGroup != fHoverGroup || hoverFolder != fHoverFolder) {
        fHoverTab = hoverTab;
        fHoverGroup = hoverGroup;
        fHoverFolder = hoverFolder;
        BMessage hover(kTabHover);
        hover.AddInt64("id", hoverTab);
        hover.AddInt64("group", hoverGroup);
        hover.AddInt64("folder", hoverFolder);
        Window()->PostMessage(&hover);
    }
    if (hoverTab && fHoverCards && !hoverClose) tip.clear();
#endif
    if (tip != fTitleTip) {
        fTitleTip = std::move(tip);
        SetToolTip(fTitleTip.empty() ? nullptr : fTitleTip.c_str());
    }
    // An arrow held down stops when the pointer leaves it.
    if (fRepeatDirection && hoverArrow != fRepeatDirection) StopRepeat();
    if (hoverEdge != fHoverEdge) {
        if (hoverEdge) {
            BCursor resize(B_CURSOR_ID_RESIZE_EAST_WEST);
            SetViewCursor(&resize);
        } else SetViewCursor(B_CURSOR_SYSTEM_DEFAULT);
    }
    if (hoverClose == fHoverClose && hoverNewTab == fHoverNewTab && hoverList == fHoverList && hoverArrow == fHoverArrow
        && hoverToggle == fHoverToggle && hoverEdge == fHoverEdge && hoverBookmark == fHoverBookmark && hoverSpace == fHoverSpace)
        return;
    fHoverSpace = hoverSpace;
    fHoverToggle = hoverToggle;
    fHoverEdge = hoverEdge;
    fHoverBookmark = hoverBookmark;
    fHoverClose = hoverClose;
    fHoverNewTab = hoverNewTab;
    fHoverList = hoverList;
    fHoverArrow = hoverArrow;
    Invalidate();
}
TabStripView::PinTarget TabStripView::PinTargetAt(BPoint where) const
{
    PinTarget target;
    const Layout layout = ComputeLayout();
    const auto* dragged = Dragged();
    const bool pin = fDragFolder || (dragged && (dragged->favorite || dragged->pinRow));
    if (!pin && (!dragged || dragged->visit)) return target;
    const float thick = std::max(2.0f, std::round(2 * Scale()));
    if (!fVertical) {
        // Across the top the pins are icons: beside another one, where that
        // one is. A tab stays among the tabs, as before.
        if (!pin) return target;
        const float along = std::max(where.x, 0.0f);
        for (size_t i = 0; i < PinnedCount(); ++i) {
            const BRect rect = TabRect(layout, i);
            if (along > rect.right && i + 1 < PinnedCount()) continue;
            if (along > rect.right + PinnedWidth()) break;
            const bool after = along > (rect.left + rect.right) / 2;
            target.kind = fTabs[i].favorite ? PinTarget::Kind::Favorites : PinTarget::Kind::Space;
            target.parent = fTabs[i].pinFolder;
            const bool next = i + 1 < PinnedCount() && fTabs[i + 1].favorite == fTabs[i].favorite && fTabs[i + 1].pinFolder == fTabs[i].pinFolder;
            target.before = !after ? fTabs[i].id : next ? fTabs[i + 1].id : 0;
            const float x = after ? rect.right : rect.left;
            target.mark = BRect(std::max(0.0f, x - thick / 2), rect.top + 2, x + thick / 2, rect.bottom - 2);
            return target;
        }
        target.kind = PinTarget::Kind::Tabs;
        target.index = PageDropPlace(where);
        return target;
    }
    where.x = std::clamp(where.x, Bounds().left + 4, Bounds().right - 4);
    const float y = where.y - layout.area.top + fScroll;
    const auto line = [&](float at, int depth) {
        const float top = std::max(layout.area.top, std::floor(layout.area.top + at - fScroll) - thick / 2 - 1);
        return BRect(5 + Indent(depth), top, Bounds().right - 5, top + thick - 1);
    };
    // The favorites: in the order of the tiles.
    struct Tile { int64 id; bool folder; BRect rect; };
    std::vector<Tile> tiles;
    for (size_t i = 0; i < PinnedCount(); ++i)
        if (!fTabs[i].pinRow && layout.tabWidth[i] > 0) tiles.push_back({ fTabs[i].id, false, TabRect(layout, i) });
    for (const auto& folder : layout.folders) tiles.push_back({ folder.id, true, FolderRect(layout, folder) });
    std::sort(tiles.begin(), tiles.end(), [](const Tile& a, const Tile& b) { return std::pair(a.rect.top, a.rect.left) < std::pair(b.rect.top, b.rect.left); });
    const float bookmarksEnd = layout.bookmarksAt + SidebarBookmarks().size() * layout.bookmarkHeight;
    const float rowsEnd = fPinRows.empty() ? std::max(bookmarksEnd, layout.dividerAt) : layout.pinRowTop.back() + layout.width;
    // Over the bookmarks, whichever of the two is nearer.
    if (y < (layout.bookmarksAt + bookmarksEnd) / 2 && (!tiles.empty() || y < std::max(1.0f, layout.bookmarksAt) || bookmarksEnd > layout.bookmarksAt)) {
        target.kind = PinTarget::Kind::Favorites;
        if (tiles.empty()) { target.mark = line(3, 0); return target; }
        size_t at = 0;
        for (size_t i = 0; i < tiles.size(); ++i)
            if (tiles[i].rect.top <= where.y && (tiles[i].rect.left <= where.x || tiles[i].rect.top > tiles[at].rect.top)) at = i;
        std::vector<PinRowShape> shapes;
        int moving = -1;
        for (const auto& tile : tiles) {
            if (tile.id == fDragFolder) moving = int(shapes.size());
            shapes.push_back({ 0, tile.folder, true });
        }
        const BRect over = tiles[at].rect;
        const auto drop = PinDropAt(shapes, at, std::clamp((where.x - over.left) / std::max(1.0f, over.Width()), 0.0f, 1.0f), moving);
        if (!drop) return {};
        target.into = drop->into;
        target.parent = drop->parent >= 0 ? tiles[drop->parent].id : 0;
        target.before = drop->before >= 0 ? tiles[drop->before].id : 0;
        const float x = drop->line > at ? over.right + 1 : over.left - 1;
        target.mark = drop->into ? over : BRect(std::max(0.0f, x - thick / 2), over.top, x + thick / 2, over.bottom);
        return target;
    }
    if (y < rowsEnd + (layout.dividerAt >= 0 ? 8 : 0)) {
        target.kind = PinTarget::Kind::Space;
        std::vector<PinRowShape> shapes;
        int moving = -1;
        for (const auto& row : fPinRows) {
            if (row.folder && row.id == fDragFolder) moving = int(shapes.size());
            shapes.push_back({ row.depth, row.folder, row.closed });
        }
        size_t at = 0;
        while (at < shapes.size() && y >= layout.pinRowTop[at] + layout.width) ++at;
        const double share = at < shapes.size() ? std::clamp((y - layout.pinRowTop[at]) / layout.width, 0.0f, 1.0f) : 1;
        const auto drop = PinDropAt(shapes, at, share, moving);
        if (!drop) return {};
        target.into = drop->into;
        target.parent = drop->parent >= 0 ? fPinRows[drop->parent].id : 0;
        target.before = drop->before >= 0 ? fPinRows[drop->before].id : 0;
        target.mark = drop->into ? PinRowRect(layout, drop->parent)
            : line(drop->line < shapes.size() ? layout.pinRowTop[drop->line] : fPinRows.empty() ? rowsEnd : rowsEnd - 1, drop->depth);
        return target;
    }
    // Among the tabs: no longer pinned. Folders stay above.
    if (!pin || fDragFolder) return target;
    target.kind = PinTarget::Kind::Tabs;
    target.index = PageDropPlace(where);
    if (size_t(target.index) >= PinnedCount() && !fTabs.empty()) {
        const bool end = size_t(target.index) >= fTabs.size();
        if (PinnedCount() == fTabs.size()) target.mark = line(rowsEnd + 11, 0);
        else {
            const BRect rect = TabRect(layout, end ? fTabs.size() - 1 : size_t(target.index));
            const float at = end ? rect.bottom + 1 : rect.top - 1;
            target.mark = BRect(5, at - thick / 2, Bounds().right - 5, at + thick / 2);
        }
    }
    return target;
}
bool TabStripView::DragPin(BPoint where)
{
    const auto* dragged = Dragged();
    const bool pin = fDragFolder || (dragged && (dragged->favorite || dragged->pinRow));
    const Layout layout = ComputeLayout();
    auto target = fDragOutside ? PinTarget {} : PinTargetAt(where);
    if (pin && layout.overflow && fVertical && !fDragOutside) {
        // Held past an end, the sidebar scrolls that way.
        const int direction = where.y < layout.area.top ? -1 : where.y > layout.area.bottom ? 1 : 0;
        if (direction != fRepeatDirection) {
            if (direction) StartRepeat(direction, 40000);
            else StopRepeat();
        }
    }
    const bool over = target.kind != PinTarget::Kind::None;
    if (target != fPinTarget) {
        fPinTarget = std::move(target);
        Invalidate();
    }
    return pin || over;
}
void TabStripView::DrawPinTarget()
{
    if (!fPinTarget.mark.IsValid()) return;
    PushState();
    if (fVertical) ClipToRect(ComputeLayout().area);
    SetHighColor(ui_color(B_CONTROL_HIGHLIGHT_COLOR));
    if (fPinTarget.into) {
        SetPenSize(2);
        StrokeRoundRect(fPinTarget.mark.InsetByCopy(1, 1), 5, 5);
    } else FillRect(fPinTarget.mark);
    PopState();
}
void TabStripView::DragTo(BPoint where)
{
    fDragPoint = where;
    // Far enough above or below the strip, the tab leaves the window.
    fDragOutside = where.y < Bounds().top - 24 || where.y > Bounds().bottom + 24
        || where.x < Bounds().left - 24 || where.x > Bounds().right + 24;
    // Over a space's mark it would go to that space; the one on show has it.
    const int32 space = fDragOutside || fCollapsed ? -1 : SpaceAt(where);
    SetDropSpace(space >= 0 && size_t(space) < fSpaces.size() && fSpaces[space].active && !fDragShowed ? -1 : space);
    if (const auto* dragged = Dragged(); FootRect().Contains(where) && (space >= 0 || fDragAway || !dragged || dragged->favorite || dragged->pinRow)) {
        StopRepeat();
        SetPageDrop(-1);
        fPinTarget = {};
        fDropOn = fDropFolder = 0;
        Invalidate();
        return;
    }
    if (fDragFolder) { DragPin(where); return; }
    const int32 from = IndexOf(fDragTab);
    // Out of the strip, the window shows where the tab would tile (#336).
    if (fDragOutside || fHoverSent) {
        BMessage hover(kTabDragHover);
        hover.AddInt64("id", fDragTab);
        hover.AddPoint("where", ConvertToScreen(where));
        hover.AddBool("end", !fDragOutside);
        Window()->PostMessage(&hover);
        fHoverSent = fDragOutside;
    }
    const int64 dropOn = std::exchange(fDropOn, 0);
    if (fDragOutside || from < 0) {
        StopRepeat();
        if (dropOn) Invalidate();
        // In a space that the drag has shown, it goes where it is dropped.
        const bool pins = fDragAway && !fDragOutside && fPinsOn && DragPin(where);
        if (!pins && std::exchange(fPinTarget, {}).kind != PinTarget::Kind::None) Invalidate();
        SetPageDrop(fDragAway && !fDragOutside && !pins ? PageDropPlace(where) : -1);
        return;
    }
    const bool pinned = fTabs[from].pinned;
    if (fPinsOn && DragPin(where)) {
        if (dropOn) Invalidate();
        return;
    }
    // Over a folder's tile a pinned tab would go into it.
    const int64 folder = pinned ? FolderAt(where) : 0;
    if (std::exchange(fDropFolder, folder) != folder) Invalidate();
    if (folder) return;
    const Layout layout = ComputeLayout();
    float along = fVertical ? where.y : where.x;
    if ((!pinned || fVertical) && layout.overflow) {
        // Held past an end of the scrolled tabs, they scroll that way, and
        // the tab goes to the place at that end.
        const int direction = along < Start(layout.area) ? -1 : along > End(layout.area) ? 1 : 0;
        if (direction != fRepeatDirection) {
            if (direction) StartRepeat(direction, 40000);
            else StopRepeat();
        }
        along = std::clamp(along, Start(layout.area) + 1, End(layout.area) - 1);
    }
    // Among the pinned or the other tabs: the tab under the pointer (which
    // may wander off the strip across it), or the first or last one when it
    // is before or past them.
    const size_t partStart = pinned ? 0 : PinnedCount(), partEnd = pinned ? PinnedCount() : fTabs.size();
    BPoint probe = where;
    if (fVertical) probe = BPoint(std::clamp(where.x, Bounds().left + 4, Bounds().right - 4), along);
    else probe = BPoint(along, std::floor((Bounds().top + Bounds().bottom) / 2));
    int32 target = -1, to = from;
    for (auto i : VisibleTabs()) {
        if (i < partStart || i >= partEnd) continue;
        const BRect rect = TabRect(layout, i);
        if (rect.Contains(probe)) { target = int32(i); break; }
        if (i == partStart && along < Start(rect)) to = int32(i);
        if (i + 1 == partEnd && along > End(rect)) to = int32(i);
    }
    if (fVertical && pinned && target >= 0 && target != from) {
        // The sidebar's tiles: a tile takes the place of the one it is over.
        to = target;
    } else if (target >= 0 && target != from) {
        // Split View: over the middle of another tab the dragged one would
        // be dropped onto it (onto a tile of its own tiling: they change
        // places); only past the far part of it does it take that tab's
        // place, a tiling's entry moving as a whole. Within its own
        // tiling's entry it does not move.
        const BRect rect = TabRect(layout, target);
        const float share = (along - Start(rect)) / std::max(1.0f, Span(rect));
        const bool together = fTabs[from].tiling && fTabs[from].tiling == fTabs[target].tiling;
        const bool joinable = !fTabs[from].pinned && !fTabs[target].pinned;
        if (together || (joinable && share >= 0.25f && share <= 0.75f)) {
            if (joinable && share >= 0.2f && share <= 0.8f) fDropOn = fTabs[target].id;
            if (fDropOn != dropOn) Invalidate();
            return;
        }
        const bool forward = target > from;
        const float far = joinable ? 0.75f : 0.5f;
        if (forward ? share < far : share > 1 - far) {
            if (dropOn) Invalidate();
            return;
        }
        const auto [entryFirst, entryLast] = EntryOf(size_t(target));
        to = int32(forward ? entryLast : entryFirst);
    } else if (target == from) to = from;
    if (dropOn) Invalidate();
    // Its tab group: between two tabs of a group it is in that group; next
    // to its own group it stays in it. Held before the start of its group
    // (over the label) or past its end, it leaves the group.
    int64 group = fTabs[from].group;
    if (!pinned && to != from) {
        auto moved = std::move(fTabs[from]);
        fTabs.erase(fTabs.begin() + from);
        fTabs.insert(fTabs.begin() + to, std::move(moved));
        const int64 left = size_t(to) > partStart ? fTabs[to - 1].group : 0;
        const int64 right = size_t(to) + 1 < partEnd ? fTabs[to + 1].group : 0;
        if (left == right) group = left;
        else if (!group || (left != group && right != group)) group = CommonGroup(left, right);
    } else if (!pinned && group) {
        const BRect rect = TabRect(from);
        const bool first = size_t(from) == partStart || !GroupInside(fTabs[from - 1].group, group);
        const bool last = size_t(from) + 1 == partEnd || !GroupInside(fTabs[from + 1].group, group);
        // Out of an inner group it is in the one around it.
        if ((first && along < Start(rect)) || (last && along > End(rect))) group = Group(group) ? Group(group)->parent : 0;
    } else if (to != from) {
        auto moved = std::move(fTabs[from]);
        fTabs.erase(fTabs.begin() + from);
        fTabs.insert(fTabs.begin() + to, std::move(moved));
    }
    if (to == from && group == fTabs[from].group) return;
    fTabs[to].group = group;
    NestTabs();
    Invalidate();
    BMessage move(kMoveTab);
    move.AddInt64("id", fDragTab);
    move.AddInt32("index", to);
    move.AddInt64("group", group);
    move.AddInt32("drag", fDragSerial);
    Window()->PostMessage(&move);
}
std::string TabStripView::TabName(size_t index) const
{
    const auto& tab = fTabs[index];
    return !tab.title.empty() ? tab.title : !tab.url.empty() ? tab.url : "New tab";
}

// A custom-drawn tab has no child label. Expose its full name through the
// native scripting interface even when only the site icon is visible.
BHandler* TabStripView::ResolveSpecifier(BMessage* message, int32 index, BMessage* specifier, int32 what, const char* property)
{
    if (property && !std::strcmp(property, "TabName")
        && (what == B_INDEX_SPECIFIER || what == B_DIRECT_SPECIFIER))
        return this;
    return BView::ResolveSpecifier(message, index, specifier, what, property);
}

status_t TabStripView::GetSupportedSuites(BMessage* data)
{
    static property_info properties[] = {
        { const_cast<char*>("TabName"), { B_GET_PROPERTY, B_COUNT_PROPERTIES, 0 }, { B_INDEX_SPECIFIER, B_DIRECT_SPECIFIER, 0 },
            const_cast<char*>("The full page title of the tab at an index."), 0, { }, { }, { } },
        { }
    };
    data->AddString("suites", "suite/vnd.Kunanyi-Summit-tabs");
    BPropertyInfo info(properties);
    data->AddFlat("messages", &info);
    return BView::GetSupportedSuites(data);
}

void TabStripView::MessageReceived(BMessage* message)
{
    if (message->what == B_GET_PROPERTY || message->what == B_COUNT_PROPERTIES) {
        BMessage specifier;
        const char* property = nullptr;
        if (message->GetCurrentSpecifier(nullptr, &specifier, nullptr, &property) == B_OK
            && property && !std::strcmp(property, "TabName")) {
            BMessage reply(B_REPLY);
            const int32 index = specifier.GetInt32("index", -1);
            if (message->what == B_COUNT_PROPERTIES) reply.AddInt32("result", int32(fTabs.size()));
            else if (index >= 0 && size_t(index) < fTabs.size()) reply.AddString("result", TabName(index).c_str());
            else reply.AddInt32("error", B_BAD_INDEX);
            message->SendReply(&reply);
            return;
        }
    }
    if (message->what == B_MOUSE_WHEEL_CHANGED) {
        // The wheel (either direction) scrolls the tabs, a tab per notch;
        // smooth wheels and touchpads send fractions.
        float x = 0, y = 0;
        message->FindFloat("be:wheel_delta_x", &x);
        message->FindFloat("be:wheel_delta_y", &y);
        const Layout layout = ComputeLayout();
        // In the sidebar a sideways swipe (two fingers, a tilted wheel)
        // goes to the next or previous space (#629): one per swipe.
        if (fVertical && fSpaces.size() > 1 && std::fabs(x) > std::fabs(y)) {
            const bigtime_t now = system_time();
            if (now - fSwipeAt > 300000) fSwipe = 0;
            fSwipeAt = now;
            fSwipe += x;
            if (std::fabs(fSwipe) >= 1 && now - fSwitchedAt > 450000) {
                BMessage next(kSwitchSpace);
                next.AddInt32("direction", fSwipe > 0 ? 1 : -1);
                Window()->PostMessage(&next);
                fSwitchedAt = now;
                fSwipe = 0;
            }
            return;
        }
        if (layout.overflow) ScrollBy((std::fabs(y) >= std::fabs(x) ? y : x) * layout.width);
        return;
    }
    if (message->what == kTabStripRepeat) {
        if (!fRepeatDirection) return;
        if (fDragTab && fDragging) {
            ScrollBy(fRepeatDirection * 0.25f * ComputeLayout().width);
            DragTo(fDragPoint);
        } else if (system_time() - fRepeatStarted > 350000) StepScroll(fRepeatDirection);
        return;
    }
    if (message->what == kSpaceRest) {
        fSpaceRunner.reset();
        if (fDropSpace < 0 || size_t(fDropSpace) >= fSpaces.size() || fSpaces[fDropSpace].active || !Dragging()) return;
        fDragShowed = true;
        BMessage select(kSelectSpace);
        select.AddString("space", fSpaces[fDropSpace].id.c_str());
        Window()->PostMessage(&select);
        return;
    }
    if (message->what == kNameTyped) { NameTyped(*message); return; }
    if (message->what == kTabDragRest) {
        fRestRunner.reset();
        if (const int64 id = message->GetInt64("id", 0); id && id == fRestTab) {
            BMessage select(kSelectTab);
            select.AddInt64("id", id);
            Window()->PostMessage(&select);
        }
        return;
    }
    if (IsFocus() && fMenuKey.Pressed(*message)) {
        const auto stops = Stops();
        if (const int32 at = FocusedStop(stops); at >= 0) ShowStopMenu(stops[at]);
        return;
    }
    if (message->WasDropped()) {
        const int32 place = PageDropPlace(ConvertFromScreen(message->DropPoint()));
        SetPageDrop(-1);
        fRestTab = 0;
        fRestRunner.reset();
        const auto items = ReadDroppedItems(*message);
        if (!items.urls.empty() || !items.packages.empty()) {
            BMessage open(kDropPages);
            for (const auto& url : items.urls) open.AddString("url", url.c_str());
            for (const auto& package : items.packages) open.AddRef("refs", &package);
            open.AddInt64("before", size_t(place) < fTabs.size() ? fTabs[place].id : 0);
            Window()->PostMessage(&open);
            AcceptPageDrop(*message);
            return;
        }
    }
    BView::MessageReceived(message);
}
void TabStripView::FrameResized(float, float)
{
    // Narrower or wider, the selected tab stays in sight.
    float offset = std::clamp(fScroll, 0.0f, MaxScroll());
    if (const int32 current = IndexOf(fSelected); current >= 0) offset = OffsetShowing(current, offset);
    fScroll = offset;
    UpdateAttention();
    PlaceEditor();
    Invalidate();
    // Its theme runs over a longer or shorter column.
    if (fTop && ThemeShown()) fTop->Invalidate();
}

// ---- A name edited in its row (#1359) ----
BRect TabStripView::PinIconRect(int32 index) const
{
    BRect row = TabRect(ComputeLayout(), index);
    if (!fCollapsed) row.right = row.left + 27 + StringWidth("/");
    return row;
}

bool TabStripView::ShowPinFolder(int64 folder)
{
    if (!fVertical || fCollapsed || PinRowOf(folder) < 0) return false;
    MakeFocus(true);
    const auto stops = Stops();
    for (size_t i = 0; i < stops.size(); ++i)
        if (stops[i].kind == StopKind::Folder && stops[i].id == folder) FocusStop(stops, int32(i));
    return true;
}

BRect TabStripView::NameRect(const Stop& stop) const
{
    if (fCollapsed) return BRect();
    const Layout layout = ComputeLayout();
    BRect row;
    float left = 0, right = 0;
    if (stop.kind == StopKind::Folder) {
        const int32 index = PinRowOf(stop.id);
        if (index < 0 || size_t(index) >= layout.pinRowTop.size()) return BRect();
        row = PinRowRect(layout, index);
        left = row.left + 27;
        right = row.right - 18 * Scale();
    } else {
        const int32 index = IndexOf(stop.id);
        if (index < 0 || (fTabs[index].pinned && !IsPinRow(index))) return BRect();
        row = TabRect(layout, index);
        const bool haiku = HaikuInterfaceStyle() || fVertical;
        left = row.left + (haiku ? 27 : 28) + (fTabs[index].audio != TabAudio::None ? 18 : 0);
        right = CloseShown(index) ? CloseRect(index).left - 3 : row.right - 3;
        if (!fVertical && haiku) row.top += Raised(index) ? 2 : 4;
    }
    // Scrolled out of sight, or too narrow to type in.
    if (right - left < 60 * Scale() || !layout.area.Contains(BPoint(left, (row.top + row.bottom) / 2)) || !layout.area.Contains(BPoint(right, (row.top + row.bottom) / 2)))
        return BRect();
    return BRect(std::floor(left), row.top + 2, std::floor(right), row.bottom - 2);
}
void TabStripView::Rename(const Stop& stop, bool keys)
{
    CloseEditor();
    const BRect frame = NameRect(stop);
    if (!frame.IsValid()) {
        BMessage ask(stop.kind == StopKind::Tab ? kRenameTab : stop.kind == StopKind::Group ? kTabGroupAction : PinRowOf(stop.id) >= 0 || fPinsOn ? kPinCommand : kPinFolderAction);
        ask.AddInt64("id", stop.id);
        if (stop.kind == StopKind::Group) ask.AddInt64("group", stop.id);
        else if (ask.what == kPinFolderAction) ask.AddInt64("folder", stop.id);
        ask.AddString("action", "rename");
        Window()->PostMessage(&ask);
        return;
    }
    HideToolTip();
    fTitleTip.clear();
    SetToolTip(static_cast<const char*>(nullptr));
    fEditor = new NameEditor(stop, keys);
    AddChild(fEditor);
    fEditor->SetText(stop.kind == StopKind::Folder ? fPinRows[PinRowOf(stop.id)].title.c_str() : TabName(IndexOf(stop.id)).c_str());
    fEditor->Place(frame);
    fEditor->SelectAll();
    const std::string key = fFocusKey;
    const int32 index = fFocusIndex;
    fEditor->MakeFocus(true);
    fFocusKey = key;
    fFocusIndex = index;
    fAccess.Focused(kEditorKey);
}
// The row moved, or is gone.
void TabStripView::PlaceEditor()
{
    if (!fEditor) return;
    if (const BRect frame = NameRect(fEditor->stop); frame.IsValid()) fEditor->Place(frame);
    else CloseEditor();
}
void TabStripView::CloseEditor()
{
    auto* editor = std::exchange(fEditor, nullptr);
    if (!editor) return;
    editor->Abandon();
    editor->RemoveSelf();
    delete editor;
    fAccess.Changed();
    Invalidate();
}
void TabStripView::NameTyped(const BMessage& message)
{
    if (!fEditor || message.GetPointer("editor") != fEditor) return;
    const Stop stop = fEditor->stop;
    const bool strip = message.GetBool("key", false) && fEditor->keys;
    if (message.GetBool("keep", false)) {
        const bool folder = stop.kind == StopKind::Folder;
        BMessage named(folder ? kPinCommand : kTabNamed);
        named.AddInt64("id", stop.id);
        named.AddString(folder ? "title" : "name", fEditor->Text());
        if (folder) named.AddString("action", "rename");
        Window()->PostMessage(&named);
    }
    CloseEditor();
    if (strip) {
        MakeFocus();
        const auto stops = Stops();
        for (size_t i = 0; i < stops.size(); ++i) if (stops[i].Key() == stop.Key()) FocusStop(stops, int32(i));
    } else if (!Window()->CurrentFocus()) Window()->PostMessage(kFocusPage);
}

// ---- The keyboard in the strip (#1049) ----
bool MenuKey::Pressed(const BMessage& message)
{
    constexpr int32 kKey = 0x68;
    const int32 modifiers = message.GetInt32("modifiers", 0);
    switch (message.what) {
    case B_MODIFIERS_CHANGED: {
        const bool down = modifiers & B_MENU_KEY;
        return down != std::exchange(fDown, down) && down;
    }
    case B_UNMAPPED_KEY_DOWN: return message.GetInt32("key", 0) == kKey && !message.GetInt32("be:key_repeat", 0) && !(modifiers & B_MENU_KEY);
    case B_KEY_DOWN:
        return message.GetInt32("key", 0) == B_F10_KEY && message.GetString("bytes", "")[0] == B_FUNCTION_KEY
            && (modifiers & (B_SHIFT_KEY | B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY)) == B_SHIFT_KEY;
    }
    return false;
}
void DrawItemFocus(BView* view, BRect rect)
{
    view->PushState();
    // The system's colour is for the system's panels: a private window and an
    // extension's theme have their own.
    const auto colors = ChromeColorsFor(view);
    const bool own = colors.privateBrowsing || colors.panel.IsDark() != ui_color(B_PANEL_BACKGROUND_COLOR).IsDark();
    view->SetHighColor(own ? colors.text : ui_color(B_KEYBOARD_NAVIGATION_COLOR));
    const float width = std::max(2.0f, std::round(2 * FontScale()));
    view->SetPenSize(width);
    rect.InsetBy(width / 2, width / 2);
    view->StrokeRoundRect(rect, 4, 4);
    view->PopState();
}
namespace {
FocusBox BoxOf(BRect rect) { return { rect.left, rect.top, rect.right + 1, rect.bottom + 1 }; }
// Command and Control keys are the window's, not a list's.
bool OthersKey(BView* view)
{
    const auto* message = view->Window() ? view->Window()->CurrentMessage() : nullptr;
    return message && (message->GetInt32("modifiers", 0) & (B_COMMAND_KEY | B_CONTROL_KEY));
}
}
std::vector<TabStripView::Stop> TabStripView::Stops() const
{
    std::vector<Stop> header, strip, stops;
    const Layout layout = ComputeLayout();
    if (fVertical) header.push_back({ StopKind::Toggle, 0, 0, "", layout.toggle });
    header.push_back({ StopKind::NewTab, 0, 0, "", layout.newTab });
    header.push_back({ StopKind::List, 0, 0, "", layout.list });
    // Labels and folders come before the tab after them.
    std::vector<std::pair<float, Stop>> scrolled;
    for (const auto& folder : layout.folders)
        scrolled.push_back({ folder.top * 4 + folder.left, { StopKind::Folder, folder.id, 0, "", FolderRect(layout, folder), true } });
    for (size_t i = 0; i < fTabs.size(); ++i) {
        if (i < FixedTabs()) strip.push_back({ StopKind::Tab, fTabs[i].id, i, "", TabRect(layout, i) });
        else if (layout.tabWidth[i] > 0)
            scrolled.push_back({ layout.tabLeft[i] * 4 + layout.crossLeft[i], { StopKind::Tab, fTabs[i].id, i, "", TabRect(layout, i), true } });
    }
    for (size_t row = 0; row < layout.pinRowTop.size(); ++row)
        if (fPinRows[row].folder)
            scrolled.push_back({ layout.pinRowTop[row] * 4, { StopKind::Folder, fPinRows[row].id, row, "", PinRowRect(layout, row), true } });
    for (size_t i = 0; i < SidebarBookmarks().size(); ++i)
        if (const auto& item = SidebarBookmarks()[i]; !item.separator)
            scrolled.push_back({ (layout.bookmarksAt + i * layout.bookmarkHeight) * 4, { StopKind::Bookmark, item.id, i, item.id ? "" : item.url, BookmarkRect(layout, i), true } });
    for (const auto& chip : layout.chips)
        scrolled.push_back({ chip.left * 4, { StopKind::Group, chip.group, 0, "", ChipRect(layout, chip), true } });
    std::stable_sort(scrolled.begin(), scrolled.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [at, stop] : scrolled) strip.push_back(std::move(stop));
    // The buttons come first in the sidebar, last in a row.
    if (fVertical) stops = std::move(header);
    stops.insert(stops.end(), std::make_move_iterator(strip.begin()), std::make_move_iterator(strip.end()));
    if (!fVertical) stops.insert(stops.end(), std::make_move_iterator(header.begin()), std::make_move_iterator(header.end()));
    for (size_t i = 0; i < fCards.size(); ++i) {
        BRect card = CardRect(i);
        if (!card.IsValid()) break;
        const auto buttons = CardButtons(i);
        // The card itself, above or beside its buttons.
        for (const auto& [command, rect] : buttons)
            if (fCards[i].call) card.right = std::min(card.right, rect.left - 2);
            else if (command == "close") card.right = rect.left - 2;
            else card.bottom = std::min(card.bottom, rect.top - 2);
        stops.push_back({ StopKind::Card, fCards[i].tab, i, "show", card });
        for (const auto& [command, rect] : buttons) stops.push_back({ StopKind::Card, fCards[i].tab, i, command, rect });
    }
    if (FootRect().IsValid()) {
        for (size_t i = 0; i <= fSpaces.size(); ++i) {
            const bool add = i == fSpaces.size();
            if (fCollapsed && (add || !fSpaces[i].active)) continue;
            const BRect rect = SpaceRect(fCollapsed ? 0 : i);
            if (rect.IsValid()) stops.push_back({ add ? StopKind::NewSpace : StopKind::Space, 0, i, add ? "" : fSpaces[i].id, rect });
        }
    }
    return stops;
}
int32 TabStripView::FocusedStop(const std::vector<Stop>& stops) const
{
    for (size_t i = 0; i < stops.size(); ++i) if (stops[i].Key() == fFocusKey) return int32(i);
    return stops.empty() ? -1 : std::clamp(fFocusIndex, 0, int32(stops.size()) - 1);
}
void TabStripView::FocusStop(const std::vector<Stop>& stops, int32 index)
{
    if (index < 0 || size_t(index) >= stops.size()) return;
    const Stop& stop = stops[index];
    const bool moved = fFocusKey != stop.Key();
    fFocusKey = stop.Key();
    fFocusIndex = index;
    if (stop.scrolled) {
        // Wholly in sight, moving as little as possible.
        const Layout layout = ComputeLayout();
        const float start = Start(stop.rect), end = End(stop.rect);
        if (start < Start(layout.area)) ScrollBy(start - Start(layout.area));
        else if (end > End(layout.area)) ScrollBy(end - End(layout.area));
    }
    Invalidate();
    if (!moved || !IsFocus()) return;
    SayFocus(stop);
    fAccess.Focused(fFocusKey);
}
void TabStripView::SayFocus(const Stop& stop)
{
    // The strip shows icons alone in places: the status line says what this is.
    fFocusName = StopName(stop);
    BMessage focused(kStripItemFocused);
    focused.AddString("text", fFocusName.c_str());
    Window()->PostMessage(&focused);
}
void TabStripView::MakeFocus(bool focus)
{
    if (focus == IsFocus()) return;
    BView::MakeFocus(focus);
    if (!Window()) return;
    if (focus) {
        // On the tab that is shown.
        const auto stops = Stops();
        int32 at = -1;
        for (size_t i = 0; i < stops.size() && at < 0; ++i) if (stops[i].kind == StopKind::Tab && stops[i].id == fSelected) at = int32(i);
        fFocusKey.clear();
        FocusStop(stops, std::max(at, 0));
    } else {
        BMessage left(kStripItemFocused);
        Window()->PostMessage(&left);
    }
    Invalidate();
}
void TabStripView::WindowActivated(bool active)
{
    BView::WindowActivated(active);
    if (IsFocus()) Invalidate();
}
void TabStripView::AttachedToWindow()
{
    BView::AttachedToWindow();
    fAccess.Attached();
}
void TabStripView::DetachedFromWindow()
{
    fAccess.Detached();
    BView::DetachedFromWindow();
}
void TabStripView::KeyDown(const char* bytes, int32 count)
{
    if (const auto* message = Window()->CurrentMessage(); message && fMenuKey.Pressed(*message)) {
        const auto stops = Stops();
        if (const int32 at = FocusedStop(stops); at >= 0) ShowStopMenu(stops[at]);
        return;
    }
    if (count != 1 || OthersKey(this)) { BView::KeyDown(bytes, count); return; }
    if (bytes[0] == B_ESCAPE) { Window()->PostMessage(kFocusPage); return; }
    const auto stops = Stops();
    const int32 at = FocusedStop(stops);
    if (at < 0) { BView::KeyDown(bytes, count); return; }
    const Stop& stop = stops[at];
    if (const auto* message = Window()->CurrentMessage(); bytes[0] == B_FUNCTION_KEY && message && message->GetInt32("key", 0) == B_F2_KEY
        && (stop.kind == StopKind::Tab || stop.kind == StopKind::Folder || stop.kind == StopKind::Group)) {
        Rename(stop, true);
        return;
    }
    // Where each is without the scrolling: the header above the scrolled
    // part, the cards and the foot under it.
    std::vector<FocusBox> boxes;
    const float end = MaxScroll();
    bool before = true;
    for (const auto& item : stops) {
        if (item.scrolled) before = false;
        const float by = item.scrolled ? fScroll : before ? 0 : end;
        boxes.push_back(BoxOf(fVertical ? item.rect.OffsetByCopy(0, by) : item.rect.OffsetByCopy(by, 0)));
    }
    const auto* group = stop.kind == StopKind::Group ? Group(stop.id) : nullptr;
    auto move = [&](FocusMove to) {
        const int next = MoveFocus(boxes, at, to, Span(ComputeLayout().area));
        FocusStop(stops, next);
        return next != at;
    };
    auto listed = [](const Stop& item) { return item.scrolled || item.kind == StopKind::Tab; };
    switch (bytes[0]) {
    case B_UP_ARROW: move(FocusMove::Up); return;
    case B_DOWN_ARROW: move(FocusMove::Down); return;
    case B_PAGE_UP: move(FocusMove::PageUp); return;
    case B_PAGE_DOWN: move(FocusMove::PageDown); return;
    case B_LEFT_ARROW: case B_RIGHT_ARROW: {
        const bool left = bytes[0] == B_LEFT_ARROW;
        // In the sidebar a group folds and unfolds, as a list's rows do, and
        // Left goes from a tab to its group.
        const int32 row = stop.kind == StopKind::Folder || stop.kind == StopKind::Tab ? PinRowOf(stop.id) : -1;
        if (fVertical && group && group->collapsed != left) { ActivateStop(stop, true); return; }
        if (row >= 0 && fPinRows[row].folder && fPinRows[row].closed != left) { ActivateStop(stop, true); return; }
        if (move(left ? FocusMove::Left : FocusMove::Right) || !fVertical || !left) return;
        const int64 parent = group ? group->parent : stop.kind == StopKind::Tab ? fTabs[stop.index].group : 0;
        for (size_t i = 0; parent && i < stops.size(); ++i)
            if (stops[i].kind == StopKind::Group && stops[i].id == parent) FocusStop(stops, int32(i));
        if (const int32 around = PinRowAround(row); around >= 0)
            for (size_t i = 0; i < stops.size(); ++i)
                if (stops[i].kind == StopKind::Folder && stops[i].id == fPinRows[around].id) FocusStop(stops, int32(i));
        return;
    }
    case B_HOME:
        FocusStop(stops, int32(std::find_if(stops.begin(), stops.end(), listed) - stops.begin()));
        return;
    case B_END:
        for (size_t i = stops.size(); i-- > 0;) if (listed(stops[i])) { FocusStop(stops, int32(i)); return; }
        return;
    case B_ENTER: ActivateStop(stop, false); return;
    case B_SPACE: ActivateStop(stop, true); return;
    case B_DELETE:
        if (stop.kind == StopKind::Tab) {
            BMessage close(kCloseTab);
            close.AddInt64("id", stop.id);
            close.AddBool("keep_focus", true);
            Window()->PostMessage(&close);
        }
        return;
    default: BView::KeyDown(bytes, count);
    }
}
void TabStripView::ActivateStop(const Stop& stop, bool stay)
{
    const BPoint below = ConvertToScreen(BPoint(stop.rect.left, stop.rect.bottom + 1));
    switch (stop.kind) {
    case StopKind::Toggle: Window()->PostMessage(kCollapseVerticalTabs); return;
    case StopKind::NewTab: Window()->PostMessage(kNewTab); return;
    case StopKind::List: {
        BMessage list(kTabListMenu);
        list.AddPoint("where", below);
        list.AddRect("button", ConvertToScreen(stop.rect));
        Window()->PostMessage(&list);
        return;
    }
    case StopKind::Tab: {
        BMessage select(kSelectTab);
        select.AddInt64("id", stop.id);
        select.AddBool("keep_focus", stay);
        Window()->PostMessage(&select);
        return;
    }
    case StopKind::Group: case StopKind::Folder: {
        BMessage open(stop.kind == StopKind::Group ? kToggleTabGroup : PinRowOf(stop.id) >= 0 ? kTogglePinFolder : kShowGroupPanel);
        open.AddInt64(stop.kind == StopKind::Group ? "group" : "folder", stop.id);
        open.AddPoint("where", below);
        Window()->PostMessage(&open);
        return;
    }
    case StopKind::Bookmark: {
        const auto& item = SidebarBookmarks()[stop.index];
        if (item.folder) { ShowBookmarkFolder(stop.index); return; }
        BMessage open(kOpenBookmark);
        open.AddString("url", item.url.c_str());
        open.AddInt64("id", item.id);
        Window()->PostMessage(&open);
        if (!stay) Window()->PostMessage(kFocusPage);
        return;
    }
    case StopKind::Card: {
        BMessage command(kMediaCardCommand);
        command.AddInt64("tab", stop.id);
        command.AddString("command", stop.text.c_str());
        Window()->PostMessage(&command);
        return;
    }
    case StopKind::Space: {
        // Collapsed, the one mark lists them all.
        if (fCollapsed) {
            BMessage list(kSpaceMenu);
            list.AddString("space", stop.text.c_str());
            list.AddBool("list", true);
            list.AddPoint("where", ConvertToScreen(stop.rect.LeftTop()));
            Window()->PostMessage(&list);
            return;
        }
        BMessage select(kSelectSpace);
        select.AddString("space", stop.text.c_str());
        select.AddBool("keep_focus", stay);
        Window()->PostMessage(&select);
        return;
    }
    case StopKind::NewSpace: Window()->PostMessage(kNewSpace); return;
    }
}
void TabStripView::ShowStopMenu(const Stop& stop)
{
    BMessage menu(kTabMenu);
    BPoint where(stop.rect.left, stop.rect.bottom + 1);
    switch (stop.kind) {
    case StopKind::Tab: menu.AddInt64("id", stop.id); break;
    case StopKind::Group: menu.what = kTabGroupMenu; menu.AddInt64("group", stop.id); break;
    case StopKind::Folder: menu.what = kPinFolderMenu; menu.AddInt64("folder", stop.id); break;
    case StopKind::NewTab: menu.what = kNewTabMenu; break;
    case StopKind::Bookmark: {
        const auto& item = SidebarBookmarks()[stop.index];
        menu.what = BookmarksBar::kBookmarkBarMenu;
        menu.AddInt32("index", int32(stop.index));
        menu.AddInt64("bookmark", item.queryContents ? 0 : item.id);
        break;
    }
    case StopKind::Space:
        menu.what = kSpaceMenu;
        menu.AddString("space", stop.text.c_str());
        menu.AddBool("list", false);
        where.y = stop.rect.top;
        break;
    // The strip's own.
    case StopKind::Toggle: case StopKind::List: case StopKind::Card: case StopKind::NewSpace: menu.AddInt64("id", 0); break;
    }
    menu.AddPoint("where", ConvertToScreen(where));
    Window()->PostMessage(&menu);
}
std::string TabStripView::CardCommandName(const MediaCardLabel& shown, const std::string& command) const
{
    return command == "toggle" ? (shown.playing ? "Pause" : "Play") : command == "previous" ? "Previous"
        : command == "next" ? "Next" : command == "mute" ? (shown.muted ? "Unmute" : "Mute")
        : command == "pip" ? "Picture in picture" : command == "close" ? "Close"
        : command == "microphone" ? (shown.microphoneMuted ? "Turn on microphone" : "Mute microphone")
        : command == "camera" ? (shown.cameraMuted ? "Turn on camera" : "Turn off camera")
        : "Show tab";
}
std::string TabStripView::StopName(const Stop& stop) const
{
    switch (stop.kind) {
    case StopKind::Toggle: return fCollapsed ? "Expand sidebar" : "Collapse sidebar";
    case StopKind::NewTab: return "New tab";
    case StopKind::List: return "List all tabs";
    case StopKind::Tab: return TabName(stop.index);
    case StopKind::Group: {
        const auto* group = Group(stop.id);
        return !group || group->title.empty() ? "Unnamed group" : "Group " + group->title;
    }
    case StopKind::Folder:
        if (const int32 row = PinRowOf(stop.id); row >= 0) return fPinRows[row].says;
        for (const auto& folder : fPinFolders) if (folder.id == stop.id) return folder.says.empty() ? "Folder " + folder.title : folder.says;
        return "Folder";
    case StopKind::Bookmark: {
        const auto& item = SidebarBookmarks()[stop.index];
        return item.title.empty() ? item.url : item.title;
    }
    case StopKind::Card: {
        const auto& card = fCards[stop.index];
        const auto name = CardCommandName(card, stop.text);
        return card.title.empty() ? name : name + ": " + card.title;
    }
    case StopKind::Space: return "Space " + fSpaces[stop.index].name;
    case StopKind::NewSpace: return "New space…";
    }
    return "";
}
void TabStripView::DrawFocus()
{
    if (!IsFocus() || !Window() || !Window()->IsActive()) return;
    const auto stops = Stops();
    const int32 at = FocusedStop(stops);
    if (at < 0) return;
    // Pause became Play, or the page has its title now.
    if (StopName(stops[at]) != fFocusName) SayFocus(stops[at]);
    PushState();
    if (stops[at].scrolled) ClipToRect(ComputeLayout().area);
    DrawItemFocus(this, stops[at].rect);
    PopState();
}
std::vector<AccessItem> TabStripView::AccessItems()
{
    std::vector<AccessItem> items;
    const auto stops = Stops();
    const int32 at = IsFocus() ? FocusedStop(stops) : -1;
    const BRect area = ComputeLayout().area;
    for (size_t i = 0; i < stops.size(); ++i) {
        const Stop& stop = stops[i];
        AccessItem item;
        item.key = stop.Key();
        item.name = StopName(stop);
        item.focused = int32(i) == at;
        if (const BRect shown = stop.scrolled ? stop.rect & area : stop.rect; shown.IsValid()) item.frame = ConvertToScreen(shown);
        switch (stop.kind) {
        case StopKind::Tab: {
            const auto& tab = fTabs[stop.index];
            item.role = AccessRole::Tab;
            item.selected = tab.id == fSelected;
            item.menu = true;
            std::string& says = item.description;
            auto add = [&](const char* state) { says += (says.empty() ? "" : ", ") + std::string(state); };
            if (tab.pinned) add(tab.favorite ? "favorite" : "pinned");
            if (const int32 around = PinRowAround(PinRowOf(tab.id)); around >= 0) add(("in the folder " + fPinRows[around].title).c_str());
            if (const auto* group = Group(tab.group); group && !group->title.empty()) add(("in the group " + group->title).c_str());
            if (tab.unread > 0) add((std::to_string(tab.unread) + " unread").c_str());
            if (tab.audio == TabAudio::Muted) add("muted");
            else if (tab.audio != TabAudio::None) add("plays sound");
            if (tab.unloaded) add("not loaded");
            if (tab.leftPin) add("not on its pinned page");
            break;
        }
        case StopKind::Group:
            item.expandable = true;
            if (const auto* group = Group(stop.id)) item.expanded = !group->collapsed;
            item.menu = true;
            break;
        case StopKind::Folder:
            item.menu = true;
            if (const int32 row = PinRowOf(stop.id); row >= 0) {
                item.expandable = true;
                item.expanded = !fPinRows[row].closed;
            } else item.role = AccessRole::MenuButton;
            break;
        case StopKind::Bookmark:
            item.role = SidebarBookmarks()[stop.index].folder ? AccessRole::MenuButton : AccessRole::Link;
            item.menu = true;
            break;
        case StopKind::Space:
            item.role = AccessRole::ToggleButton;
            item.selected = fSpaces[stop.index].active;
            item.menu = true;
            break;
        case StopKind::List: item.role = AccessRole::MenuButton; break;
        case StopKind::NewTab: item.menu = true; break;
        case StopKind::Toggle: case StopKind::Card: case StopKind::NewSpace: break;
        }
        items.push_back(std::move(item));
        if (!fEditor || fEditor->stop.Key() != stop.Key()) continue;
        AccessItem name;
        name.key = kEditorKey;
        name.role = AccessRole::TextField;
        name.name = "Name";
        name.value = fEditor->Text();
        name.focused = fEditor->IsFocus();
        name.frame = fEditor->ConvertToScreen(fEditor->Bounds());
        items.push_back(std::move(name));
    }
    return items;
}
bool TabStripView::AccessAct(const std::string& key, AccessAction action)
{
    const auto stops = Stops();
    for (size_t i = 0; i < stops.size(); ++i) {
        if (stops[i].Key() != key || !Window()) continue;
        if (action == AccessAction::Press) ActivateStop(stops[i], false);
        else if (action == AccessAction::ShowMenu) ShowStopMenu(stops[i]);
        else {
            MakeFocus();
            FocusStop(stops, int32(i));
        }
        return true;
    }
    return false;
}
static constexpr int32 kOverflowItem = -2;
namespace {
// Menu labels are cut at a character boundary; BMenu does not truncate.
std::string BookmarkLabel(const BookmarkButton& item)
{
    std::string label = item.title.empty() ? item.url : item.title;
    if (label.empty()) label = item.folder ? "Untitled folder" : "Untitled";
    if (label.size() <= 70) return label;
    size_t cut = 70;
    while (cut && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;
    return label.substr(0, cut) + "…";
}

// A folder's submenu, filled when it first opens: imported folders can hold
// thousands of bookmarks, and most menus are never opened. It runs on the
// menu's own thread and reads only the snapshot it keeps.
class BookmarkFolderMenu final : public BMenu {
public:
    BookmarkFolderMenu(std::shared_ptr<const BookmarkButton> root, const BookmarkButton& folder, const BMessenger& target)
        : BMenu(BookmarkLabel(folder).c_str()), fRoot(std::move(root)), fFolder(folder), fTarget(target) { }
    void AttachedToWindow() override
    {
        if (!fFilled) {
            fFilled = true;
            AddBookmarkItems(this, fRoot, fFolder, fTarget);
        }
        BMenu::AttachedToWindow();
    }

private:
    std::shared_ptr<const BookmarkButton> fRoot;
    const BookmarkButton& fFolder;
    BMessenger fTarget;
    bool fFilled = false;
};

// What a drag over the bar carries: one of its own buttons ("summit:bookmark"),
// a tab or another page ("summit:url"), a Tracker file (a bookmark file's
// address, or the file itself), or an address as text.
bool DraggedPage(const BMessage* drag, std::string& url, std::string& title, int64& id)
{
    if (!drag) return false;
    id = drag->GetInt64("summit:bookmark", 0);
    title = drag->GetString("summit:title", "");
    if (const char* text = drag->GetString("summit:url", nullptr)) url = text;
    if (id || !url.empty()) return true;
    entry_ref ref;
    if (drag->FindRef("refs", &ref) == B_OK) {
        BPath path(&ref);
        if (path.InitCheck() != B_OK) return false;
        // A bookmark file's title is its name, as Tracker shows it; other
        // files are bookmarked themselves.
        url = BookmarkFileURL(path.Path());
        title = ref.name;
        if (url.empty()) {
            BEntry entry(&ref, true);
            if (!entry.IsFile()) return false;
            url = FileURL(path.Path());
        }
        return true;
    }
    const void* data = nullptr;
    ssize_t size = 0;
    if (drag->FindData("text/plain", B_MIME_TYPE, &data, &size) == B_OK && size > 0 && size < 65536) {
        const std::string text = Trim(std::string(static_cast<const char*>(data), static_cast<size_t>(size)));
        if (IsBookmarkableURL(text) && text.find_first_of(" \t\r\n") == std::string::npos) {
            url = text;
            return true;
        }
    }
    return false;
}
}

namespace {
class PageMenuItem final : public BMenuItem {
public:
    PageMenuItem(const char* label, BMessage* message, std::shared_ptr<const BBitmap> icon)
        : BMenuItem(label, message), fIcon(std::move(icon)) { }
    void GetContentSize(float* width, float* height) override
    {
        BMenuItem::GetContentSize(width, height);
        const float size = IconSize();
        *width += size + Gap();
        *height = std::max(*height, size + 2);
    }
    void DrawContent() override
    {
        BMenu* menu = Menu();
        BPoint where = ContentLocation();
        const float size = IconSize();
        if (fIcon) {
            const BRect frame = Frame();
            const float top = std::floor(frame.top + (frame.Height() + 1 - size) / 2);
            // Not in a pushed state: app_server draws bitmaps there without
            // the window's scale.
            const drawing_mode mode = menu->DrawingMode();
            source_alpha alpha;
            alpha_function function;
            menu->GetBlendingMode(&alpha, &function);
            menu->SetDrawingMode(B_OP_ALPHA);
            menu->SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
            menu->DrawBitmap(fIcon.get(), fIcon->Bounds(), BRect(where.x, top, where.x + size - 1, top + size - 1),
                B_FILTER_BITMAP_BILINEAR);
            menu->SetBlendingMode(alpha, function);
            menu->SetDrawingMode(mode);
        }
        where.x += size + Gap();
        menu->MovePenTo(where);
        BMenuItem::DrawContent();
    }
private:
    // The menu font's line height, 16 at its usual size.
    float IconSize() const
    {
        font_height height;
        Menu()->GetFontHeight(&height);
        return std::ceil((height.ascent + height.descent) * 1.15f);
    }
    float Gap() const { return std::ceil(IconSize() / 3); }
    std::shared_ptr<const BBitmap> fIcon;
};
}

namespace {
class ColorMenuItem final : public BMenuItem {
public:
    ColorMenuItem(const char* label, BMessage* message, rgb_color color) : BMenuItem(label, message), fColor(color) { }
    void GetContentSize(float* width, float* height) override
    {
        BMenuItem::GetContentSize(width, height);
        *width += DotSize() * 2;
    }
    void DrawContent() override
    {
        BMenu* menu = Menu();
        BPoint where = ContentLocation();
        const float size = DotSize();
        const BRect frame = Frame();
        const float top = std::floor(frame.top + (frame.Height() + 1 - size) / 2);
        const rgb_color high = menu->HighColor();
        menu->SetHighColor(fColor);
        menu->FillEllipse(BRect(where.x, top, where.x + size - 1, top + size - 1));
        menu->SetHighColor(high);
        where.x += size * 2;
        menu->MovePenTo(where);
        BMenuItem::DrawContent();
    }
private:
    float DotSize() const
    {
        font_height height;
        Menu()->GetFontHeight(&height);
        return std::ceil(height.ascent * 0.75f);
    }
    rgb_color fColor;
};
}

BMenuItem* NewColorMenuItem(const char* label, BMessage* message, rgb_color color)
{
    return new ColorMenuItem(label, message, color);
}

BMenuItem* NewPageMenuItem(const char* label, BMessage* message, std::shared_ptr<const BBitmap> icon)
{
    return new PageMenuItem(label, message, std::move(icon));
}

BMenuItem* NewPageMenuItem(const char* label, BMessage* message, const BBitmap* icon)
{
    return new PageMenuItem(label, message, icon ? std::make_shared<const BBitmap>(icon) : nullptr);
}

BookmarkButton BookmarkButtons(const Bookmarks& bookmarks, const std::vector<PageRecord>& history, const BookmarkNode& node)
{
    struct Snapshot {
        Bookmarks bookmarks;
        std::vector<PageRecord> history;
        BookmarkButton Button(const BookmarkNode& node, std::vector<std::string> ancestors,
            const std::shared_ptr<const Snapshot>& owner, bool expandQueries = true, int64 queryParent = 0) const
        {
            BookmarkButton button{node.id, node.url, node.title, nullptr, node.folder, {}};
            button.separator = node.separator;
            if (!node.id && IsBookmarkQueryURL(node.url)) {
                button.queryParent = queryParent;
                button.querySection = BookmarkQuerySectionForURL(node.url);
            }
            if (IsBookmarkQueryURL(node.url) && (expandQueries || IsBookmarkFolderQueryURL(node.url))) {
                button.folder = true;
                button.queryContents = [owner, node, ancestors = std::move(ancestors), expandQueries, queryParent] {
                    BookmarkButton expanded{node.id, node.url, node.title, nullptr, true, {}};
                    const auto identity = node.url + "\n" + node.origin.scope;
                    if (ancestors.size() >= 8 || std::find(ancestors.begin(), ancestors.end(), identity) != ancestors.end()) {
                        expanded.emptyMessage = "This smart folder contains a circular query.";
                        return expanded;
                    }
                    auto path = ancestors; path.push_back(identity);
                    auto result = QueryBookmarks(node.url, owner->bookmarks, owner->history, node.origin);
                    expanded.emptyMessage = result.error;
                    for (size_t index = 0; index < result.items.size(); ++index) {
                        auto child = owner->Button(result.items[index], path, owner, expandQueries && result.expandQueries,
                            node.id ? node.id : queryParent);
                        if (result.visitTimes.size() == result.items.size())
                            child.title = (child.title.empty() ? child.url : child.title) + " — " + FormatBookmarkVisitTime(result.visitTimes[index]);
                        expanded.children.push_back(std::move(child));
                    }
                    return expanded;
                };
            } else for (const auto& child : node.children) button.children.push_back(Button(child, ancestors, owner, expandQueries, queryParent));
            return button;
        }
    };
    const auto snapshot = std::make_shared<const Snapshot>(Snapshot{bookmarks, history});
    return snapshot->Button(node, {}, snapshot);
}

void AddBookmarkItems(BMenu* menu, std::shared_ptr<const BookmarkButton> root, const BookmarkButton& folder,
    const BMessenger& target, size_t limit)
{
    if (folder.queryContents) {
        // Keep the expansion alive for its lazy submenus too.
        auto expanded = std::make_shared<const BookmarkButton>(folder.queryContents());
        AddBookmarkItems(menu, expanded, *expanded, target, limit);
        return;
    }
    size_t shown = 0;
    bool bookmarks = false;
    for (const auto& child : folder.children) {
        if (shown++ == limit) {
            auto* more = new BMenuItem("More bookmarks…", new BMessage(kShowBookmarks));
            more->SetTarget(target);
            menu->AddItem(more);
            break;
        }
        if (child.separator) {
            menu->AddSeparatorItem();
            continue;
        }
        if (child.folder) {
            menu->AddItem(NewBookmarkFolderItem(root, child, target));
            continue;
        }
        auto* open = new BMessage(kOpenBookmark);
        open->AddString("url", child.url.c_str());
        open->AddInt64("id", child.id);
        if (child.queryParent && child.querySection) {
            open->AddInt64("query_parent", child.queryParent);
            open->AddUInt32("query_section", child.querySection);
        }
        auto* item = NewPageMenuItem(BookmarkLabel(child).c_str(), open, child.icon);
        item->SetTarget(target);
        menu->AddItem(item);
        bookmarks = bookmarks || (!IsBookmarkletURL(child.url) && !IsBookmarkQueryURL(child.url));
    }
    if (folder.children.empty()) {
        auto* empty = new BMenuItem(folder.emptyMessage.empty() ? "(Empty)" : folder.emptyMessage.c_str(), nullptr);
        empty->SetEnabled(false);
        menu->AddItem(empty);
    }
    if (bookmarks) {
        menu->AddSeparatorItem();
        auto* openAll = new BMessage(kOpenBookmarkFolder);
        openAll->AddInt64("id", folder.id);
        if (!folder.id)
            for (const auto& child : folder.children)
                if (!child.folder && !child.separator && !IsBookmarkletURL(child.url) && !IsBookmarkQueryURL(child.url))
                    openAll->AddString("url", child.url.c_str());
        auto* item = new BMenuItem("Open all in tabs", openAll);
        item->SetTarget(target);
        menu->AddItem(item);
    }
}

BMenuItem* NewBookmarkFolderItem(std::shared_ptr<const BookmarkButton> root, const BookmarkButton& folder,
    const BMessenger& target)
{
    return new BMenuItem(new BookmarkFolderMenu(std::move(root), folder, target));
}

BookmarksBar::BookmarksBar() : BView("bookmarks-bar", B_WILL_DRAW | B_FRAME_EVENTS | B_NAVIGABLE), fAccess(*this, *this, ItemAccess::List::ToolBar, "Bookmarks bar")
{
    SetViewColor(B_TRANSPARENT_COLOR);
    SetExplicitMinSize(BSize(200, Scaled(27)));
    SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, Scaled(27)));
}
const std::vector<BookmarkButton>& BookmarksBar::Items() const
{
    static const std::vector<BookmarkButton> none;
    return fBar ? fBar->children : none;
}
void BookmarksBar::SetBookmarks(std::shared_ptr<const BookmarkButton> bar)
{
    fBar = std::move(bar);
    fHover = fPressed = -1;
    fDropIndex = -1;
    LayoutItems();
    Invalidate();
    fAccess.Changed();
}
void BookmarksBar::LayoutItems()
{
    fRects.clear();
    const float height = Bounds().Height();
    float x = 6;
    for (const auto& bookmark : Items()) {
        float width = 8 + 16 + 8;
        if (!bookmark.title.empty()) width += 5 + std::min(Scaled(150), std::ceil(StringWidth(bookmark.title.c_str())));
        if (bookmark.separator) width = 12;
        fRects.push_back(BRect(x, 2, x + width - 1, height - 3));
        x += width + 2;
    }
    fVisible = fRects.size();
    fOverflow = BRect();
    if (!fRects.empty() && fRects.back().right > Bounds().right - 6) {
        // Keep room for a » button that lists the rest.
        fOverflow = BRect(Bounds().right - 30, 2, Bounds().right - 6, height - 3);
        fVisible = 0;
        while (fVisible < fRects.size() && fRects[fVisible].right < fOverflow.left - 4) ++fVisible;
    }
}
void BookmarksBar::FrameResized(float, float) { LayoutItems(); Invalidate(); }
int32 BookmarksBar::ItemAt(BPoint where) const
{
    if (fOverflow.IsValid() && fOverflow.Contains(where)) return kOverflowItem;
    for (size_t i = 0; i < fVisible; ++i) if (fRects[i].Contains(where)) return int32(i);
    return -1;
}
// A folder icon in the colours of the bar's text, as the site icons' globe.
static void DrawFolderIcon(BView* view, BPoint leftTop, rgb_color ink, bool haiku)
{
    view->PushState();
    const rgb_color fill = haiku ? rgb_color{238, 196, 82, 255} : Mix(ink, rgb_color{255, 255, 255, 255}, 0.55f);
    const rgb_color edge = haiku ? rgb_color{150, 110, 20, 255} : ink;
    BRect tab(leftTop.x + 1, leftTop.y + 2, leftTop.x + 7, leftTop.y + 5);
    BRect body(leftTop.x + 1, leftTop.y + 4, leftTop.x + 15, leftTop.y + 14);
    view->SetHighColor(fill);
    view->FillRoundRect(tab, 1.5f, 1.5f);
    view->FillRoundRect(body, 1.5f, 1.5f);
    view->SetHighColor(edge);
    view->SetPenSize(1);
    view->StrokeRoundRect(body, 1.5f, 1.5f);
    view->StrokeLine(BPoint(tab.left, tab.bottom), BPoint(tab.left, tab.top + 1));
    view->StrokeLine(BPoint(tab.left + 1, tab.top), BPoint(tab.right - 1, tab.top));
    view->StrokeLine(BPoint(tab.right, tab.top + 1), BPoint(tab.right + 1, body.top));
    view->PopState();
}
void BookmarksBar::Draw(BRect update)
{
    const BRect bounds = Bounds();
    const bool haiku = HaikuInterfaceStyle();
    const auto colors = ChromeColorsFor(this);
    const bool dark = haiku ? colors.privateBrowsing : colors.Dark();
    const rgb_color panel = colors.panel;
    const rgb_color ink = haiku || dark ? colors.text : rgb_color{49, 69, 66, 255};
    SetHighColor(panel);
    FillRect(bounds);
    SetHighColor(dark ? tint_color(panel, B_DARKEN_1_TINT) : haiku ? tint_color(panel, B_DARKEN_2_TINT) : rgb_color{221, 227, 224, 255});
    StrokeLine(BPoint(bounds.left, bounds.bottom), BPoint(bounds.right, bounds.bottom));
    font_height metrics;
    GetFontHeight(&metrics);
    const float baseline = std::floor((bounds.Height() + metrics.ascent - metrics.descent) / 2);
    const auto& items = Items();
    if (items.empty()) {
        SetHighColor(haiku || dark ? Mix(ink, panel, 0.5f) : rgb_color{135, 147, 141, 255});
        DrawString(fDropIndex >= 0 ? "Drop here to bookmark it on the bar"
            : "Add favourite pages here with Bookmarks › Add to bookmarks bar, or drag tabs here", BPoint(12, baseline));
        return;
    }
    for (size_t i = 0; i < fVisible; ++i) {
        const BRect rect = fRects[i];
        if (items[i].separator) {
            SetHighColor(Mix(ink, panel, 0.55f));
            const float x = std::floor((rect.left + rect.right) / 2);
            StrokeLine(BPoint(x, rect.top + 4), BPoint(x, rect.bottom - 4));
            continue;
        }
        const bool target = fDropInto && int32(i) == fDropIndex;
        if (int32(i) == fPressed || int32(i) == fHover || target) {
            if (haiku) {
                // Flat buttons that rise under the pointer, like a Haiku toolbar.
                BRect button = rect;
                const uint32 flags = int32(i) == fPressed || target ? BControlLook::B_ACTIVATED : BControlLook::B_HOVER;
                be_control_look->DrawButtonFrame(this, button, update, colors.control, panel, flags);
                be_control_look->DrawButtonBackground(this, button, update, colors.control, flags);
            } else {
                SetHighColor(dark ? Mix(panel, colors.text, int32(i) == fPressed || target ? 0.16f : 0.09f)
                    : int32(i) == fPressed || target ? rgb_color{212, 225, 222, 255} : rgb_color{225, 232, 230, 255});
                FillRoundRect(rect, 5, 5);
            }
        }
        const BPoint iconAt(rect.left + 8, std::floor(rect.top + (rect.Height() - 15) / 2));
        if (items[i].folder) DrawFolderIcon(this, iconAt, ink, haiku);
        else DrawSiteIcon(this, items[i].icon.get(), iconAt);
        if (items[i].title.empty()) continue;
        BString title(items[i].title.c_str());
        TruncateString(&title, B_TRUNCATE_END, Scaled(150));
        SetHighColor(ink);
        SetDrawingMode(B_OP_OVER);
        DrawString(title.String(), BPoint(rect.left + 29, baseline));
        SetDrawingMode(B_OP_COPY);
    }
    if (fDropIndex >= 0 && !fDropInto) {
        // Where a dragged page goes.
        const float x = size_t(fDropIndex) < fVisible ? fRects[fDropIndex].left - 1
            : fVisible ? fRects[fVisible - 1].right + 1 : 5;
        SetHighColor(haiku || dark ? ui_color(B_CONTROL_HIGHLIGHT_COLOR) : rgb_color{44, 125, 104, 255});
        FillRect(BRect(x - 1, 3, x, bounds.bottom - 3));
    }
    if (fOverflow.IsValid()) {
        if (fHover == kOverflowItem) {
            SetHighColor(dark ? Mix(panel, colors.text, 0.09f) : haiku ? tint_color(panel, B_DARKEN_1_TINT) : rgb_color{225, 232, 230, 255});
            FillRoundRect(fOverflow, 5, 5);
        }
        SetHighColor(ink);
        SetPenSize(1.4f);
        const BPoint c(std::floor((fOverflow.left + fOverflow.right) / 2), std::floor((fOverflow.top + fOverflow.bottom) / 2));
        for (float dx : {-3.0f, 2.0f}) {
            StrokeLine(c + BPoint(dx - 2, -4), c + BPoint(dx + 2, 0));
            StrokeLine(c + BPoint(dx + 2, 0), c + BPoint(dx - 2, 4));
        }
        SetPenSize(1);
    }
    if (IsFocus() && Window()->IsActive())
        if (const BRect rect = ItemRect(fFocus); rect.IsValid()) DrawItemFocus(this, rect);
}
void BookmarksBar::MouseDown(BPoint where)
{
    uint32 buttons = 0;
    if (auto* message = Window()->CurrentMessage())
        message->FindInt32("buttons", reinterpret_cast<int32*>(&buttons));
    const int32 index = ItemAt(where);
    if (index == kOverflowItem) { ShowOverflow(); return; }
    if (buttons & B_SECONDARY_MOUSE_BUTTON) {
        AskForMenu(index, ConvertToScreen(where));
        return;
    }
    if (index < 0) return;
    fPressed = index;
    fPressedButtons = buttons;
    fPressPoint = where;
    SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
    Invalidate();
}
void BookmarksBar::MouseUp(BPoint where)
{
    if (fPressed >= 0 && ItemAt(where) == fPressed) {
        if (Items()[fPressed].folder) ShowFolder(fPressed);
        else Open(fPressed, (fPressedButtons & B_TERTIARY_MOUSE_BUTTON) || (modifiers() & B_COMMAND_KEY));
    }
    fPressed = -1;
    Invalidate();
}
void BookmarksBar::MouseMoved(BPoint where, uint32 transit, const BMessage* drag)
{
    if (drag) {
        // A page dragged over the bar: show where it would go.
        std::string url, title;
        int64 id = 0;
        bool into = false;
        if (transit == B_EXITED_VIEW || transit == B_OUTSIDE_VIEW || !DraggedPage(drag, url, title, id)) SetDropTarget(-1, false);
        else {
            const int32 index = DropIndex(where, into);
            SetDropTarget(index, into);
        }
        return;
    }
    if (fPressed >= 0 && (fPressedButtons & B_PRIMARY_MOUSE_BUTTON)
        && std::fabs(where.x - fPressPoint.x) + std::fabs(where.y - fPressPoint.y) > 5) {
        // Dragging a button: to another place on the bar, into a folder, or
        // to Tracker, which makes a bookmark file of it.
        const auto& item = Items()[fPressed];
        BMessage message(B_SIMPLE_DATA);
        message.AddInt64("summit:bookmark", item.id);
        message.AddString("summit:title", item.title.c_str());
        if (!item.folder && !item.separator) {
            message.AddString("summit:url", item.url.c_str());
            AddBookmarkFileDragData(message, item.url, item.title);
            fDraggedURL = item.url;
            fDraggedTitle = item.title;
        }
        DragMessage(&message, fRects[fPressed]);
        fPressed = -1;
        fHover = -1;
        Invalidate();
        return;
    }
    const int32 hover = transit == B_EXITED_VIEW || transit == B_OUTSIDE_VIEW ? -1 : ItemAt(where);
    if (hover == fHover) return;
    fHover = hover;
    if (hover >= 0) SetToolTip(Items()[hover].separator ? "Separator"
        : Items()[hover].folder ? Items()[hover].title.c_str() : Items()[hover].url.c_str());
    else SetToolTip(hover == kOverflowItem ? "More bookmarks" : static_cast<const char*>(nullptr));
    Invalidate();
}
int32 BookmarksBar::DropIndex(BPoint where, bool& into) const
{
    into = false;
    const auto& items = Items();
    for (size_t i = 0; i < fVisible; ++i) {
        const BRect rect = fRects[i];
        if (where.x > rect.right) continue;
        // The middle half of a folder drops into it.
        if (items[i].folder && !items[i].queryContents && where.x > rect.left + rect.Width() / 4 && where.x < rect.right - rect.Width() / 4) {
            into = true;
            return int32(i);
        }
        return int32(where.x < (rect.left + rect.right) / 2 ? i : i + 1);
    }
    // Past the buttons shown: at the very end.
    return int32(items.size());
}
void BookmarksBar::SetDropTarget(int32 index, bool into)
{
    if (index == fDropIndex && into == fDropInto) return;
    fDropIndex = index;
    fDropInto = into;
    Invalidate();
}
void BookmarksBar::MessageReceived(BMessage* message)
{
    if (IsFocus() && fMenuKey.Pressed(*message)) {
        MenuForFocus();
        return;
    }
    if (message->what == B_COPY_TARGET) {
        // Tracker asks for the file of a button dragged to it.
        std::string error;
        WriteDroppedBookmarkFile(*message, fDraggedURL, fDraggedTitle, error);
        if (!error.empty()) std::fprintf(stderr, "Summit: %s\n", error.c_str());
        return;
    }
    std::string url, title;
    int64 id = 0;
    if (message->WasDropped() && DraggedPage(message, url, title, id)) {
        bool into = false;
        const int32 index = DropIndex(ConvertFromScreen(message->DropPoint()), into);
        SetDropTarget(-1, false);
        BMessage request(id ? kMoveBookmark : kDropBookmark);
        if (id) request.AddInt64("id", id);
        else {
            request.AddString("url", url.c_str());
            request.AddString("title", title.c_str());
        }
        request.AddInt64("folder", into ? Items()[index].id : kBookmarksBarFolder);
        if (!into && size_t(index) < Items().size()) request.AddInt64("index", index);
        Window()->PostMessage(&request);
        AcceptPageDrop(*message);
        return;
    }
    BView::MessageReceived(message);
}
void BookmarksBar::Open(int32 index, bool newTab)
{
    if (index < 0 || size_t(index) >= Items().size() || Items()[index].separator) return;
    BMessage open(kOpenBookmark);
    open.AddString("url", Items()[index].url.c_str());
    open.AddInt64("id", Items()[index].id);
    open.AddBool("new_tab", newTab);
    Window()->PostMessage(&open);
}
static BMessage* BookmarkMessage(uint32 what, const std::string& url, bool newTab = false)
{
    auto* message = new BMessage(what);
    message->AddString("url", url.c_str());
    if (newTab) message->AddBool("new_tab", true);
    return message;
}
static BMessage* NodeMessage(uint32 what, const char* field, int64 id)
{
    auto* message = new BMessage(what);
    message->AddInt64(field, id);
    return message;
}
BPopUpMenu* BookmarksBar::NewMenu(const char* name)
{
    if (fMenusCancelled && *fMenusCancelled) return new CancellableMenu(name, *fMenusCancelled);
    auto* menu = new BPopUpMenu(name, false, false);
    menu->SetAsyncAutoDestruct(true);
    return menu;
}
void BookmarksBar::ShowOverflow()
{
    // The tooltip of the button under the pointer would cover the menu.
    HideToolTip();
    auto* menu = NewMenu("more-bookmarks");
    const BMessenger target(Window());
    for (size_t i = fVisible; i < Items().size(); ++i) {
        const auto& item = Items()[i];
        if (item.separator) menu->AddSeparatorItem();
        else if (item.folder) menu->AddItem(NewBookmarkFolderItem(fBar, item, target));
        else menu->AddItem(new BMenuItem(BookmarkLabel(item).c_str(), BookmarkMessage(kOpenBookmark, item.url)));
    }
    menu->SetTargetForItems(Window());
    menu->SetAsyncAutoDestruct(true);
    menu->Go(ConvertToScreen(BPoint(fOverflow.left, fOverflow.bottom + 1)), true, false,
        ConvertToScreen(fOverflow), true);
}
void BookmarksBar::ShowFolder(int32 index)
{
    if (index < 0 || size_t(index) >= Items().size()) return;
    HideToolTip();
    auto* menu = NewMenu("bookmark-folder");
    AddBookmarkItems(menu, fBar, Items()[index], BMessenger(Window()));
    menu->SetAsyncAutoDestruct(true);
    const BRect button = fRects[index];
    // Opened by a click, so it stays open once the button is up.
    menu->Go(ConvertToScreen(BPoint(button.left, button.bottom + 1)), true, true, ConvertToScreen(button), true);
}
void BookmarksBar::ShowContextMenu(int32 index, BPoint where, const std::function<void(BMenu*)>& extend, const BMessage* closed)
{
    HideToolTip();
    if (index >= static_cast<int32>(Items().size())) return;
    auto* menu = NewMenu("bookmark");
    if (index < 0) {
        menu->AddItem(new BMenuItem("New folder…", NodeMessage(kNewBookmarkFolder, "folder", kBookmarksBarFolder)));
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Show all bookmarks", new BMessage(kShowBookmarks)));
    } else if (Items()[index].separator) {
        menu->AddItem(new BMenuItem("Delete separator", NodeMessage(kDeleteBookmarkNode, "id", Items()[index].id)));
    } else if (Items()[index].queryContents) {
        const auto& query = Items()[index];
        auto* show = BookmarkMessage(kOpenBookmark, query.url);
        show->AddInt64("id", query.id);
        menu->AddItem(new BMenuItem("Show smart folder", show));
        menu->AddItem(new BMenuItem("Open all in tabs", NodeMessage(kOpenBookmarkFolder, "id", query.id)));
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Edit smart folder…", NodeMessage(kEditBookmark, "id", query.id)));
        menu->AddItem(new BMenuItem("Delete smart folder", NodeMessage(kDeleteBookmarkNode, "id", query.id)));
    } else if (Items()[index].folder) {
        const int64 id = Items()[index].id;
        menu->AddItem(new BMenuItem("Open all in tabs", NodeMessage(kOpenBookmarkFolder, "id", id)));
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Edit folder…", NodeMessage(kEditBookmark, "id", id)));
        menu->AddItem(new BMenuItem("New folder…", NodeMessage(kNewBookmarkFolder, "folder", id)));
        menu->AddItem(new BMenuItem("Delete folder", NodeMessage(kDeleteBookmarkNode, "id", id)));
    } else {
        const auto& item = Items()[index];
        menu->AddItem(new BMenuItem("Open", BookmarkMessage(kOpenBookmark, item.url)));
        if (!IsBookmarkletURL(item.url))
            menu->AddItem(new BMenuItem("Open in new tab", BookmarkMessage(kOpenBookmark, item.url, true)));
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Edit…", NodeMessage(kEditBookmark, "id", item.id)));
        menu->AddItem(new BMenuItem("Remove from bookmarks bar", BookmarkMessage(kRemoveFromBookmarksBar, item.url)));
        menu->AddItem(new BMenuItem("Delete bookmark", NodeMessage(kDeleteBookmarkNode, "id", item.id)));
    }
    menu->SetTargetForItems(Window());
    if (extend) {
        menu->AddSeparatorItem();
        extend(menu);
        if (dynamic_cast<BSeparatorItem*>(menu->ItemAt(menu->CountItems() - 1))) delete menu->RemoveItem(menu->CountItems() - 1);
    }
    // The closing, for menus.onHidden: only a cancellable menu tells.
    if (auto* cancellable = dynamic_cast<CancellableMenu*>(menu); cancellable && closed)
        cancellable->SetNotices(BMessenger(Window()), BMessage(uint32(0)), *closed);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(where, true, false, true);
}

// ---- The keyboard in the bookmarks bar (#1049) ----
std::vector<int32> BookmarksBar::FocusOrder() const
{
    std::vector<int32> order;
    for (size_t i = 0; i < fVisible; ++i) if (!Items()[i].separator) order.push_back(int32(i));
    if (fOverflow.IsValid()) order.push_back(kOverflowItem);
    return order;
}
BRect BookmarksBar::ItemRect(int32 index) const
{
    return index == kOverflowItem ? fOverflow : index >= 0 && size_t(index) < fRects.size() ? fRects[index] : BRect();
}
void BookmarksBar::FocusItem(int32 index)
{
    fFocus = index;
    Invalidate();
    if (!IsFocus() || !Window()) return;
    BMessage focused(kStripItemFocused);
    if (index == kOverflowItem) focused.AddString("text", "More bookmarks");
    else if (index >= 0 && size_t(index) < Items().size())
        focused.AddString("text", (Items()[index].title.empty() ? Items()[index].url : Items()[index].title).c_str());
    Window()->PostMessage(&focused);
    fAccess.Focused(std::to_string(index));
}
void BookmarksBar::MakeFocus(bool focus)
{
    if (focus == IsFocus()) return;
    BView::MakeFocus(focus);
    if (!Window()) return;
    const auto order = FocusOrder();
    if (focus) FocusItem(std::find(order.begin(), order.end(), fFocus) != order.end() ? fFocus : order.empty() ? -1 : order.front());
    else {
        BMessage left(kStripItemFocused);
        Window()->PostMessage(&left);
    }
    Invalidate();
}
void BookmarksBar::WindowActivated(bool active)
{
    BView::WindowActivated(active);
    if (IsFocus()) Invalidate();
}
void BookmarksBar::AttachedToWindow()
{
    BView::AttachedToWindow();
    fAccess.Attached();
}
void BookmarksBar::DetachedFromWindow()
{
    fAccess.Detached();
    BView::DetachedFromWindow();
}
void BookmarksBar::Activate(int32 index)
{
    if (index == kOverflowItem) { ShowOverflow(); return; }
    if (index < 0 || size_t(index) >= Items().size()) return;
    if (Items()[index].folder) { ShowFolder(index); return; }
    Open(index, false);
    Window()->PostMessage(kFocusPage);
}
void BookmarksBar::MenuForFocus()
{
    const BRect rect = ItemRect(fFocus);
    AskForMenu(std::max<int32>(fFocus, -1), ConvertToScreen(rect.IsValid() ? BPoint(rect.left, rect.bottom + 1) : Bounds().LeftBottom()));
}
void BookmarksBar::KeyDown(const char* bytes, int32 count)
{
    if (const auto* message = Window()->CurrentMessage(); message && fMenuKey.Pressed(*message)) {
        MenuForFocus();
        return;
    }
    if (count != 1 || OthersKey(this)) { BView::KeyDown(bytes, count); return; }
    const auto order = FocusOrder();
    const auto at = std::find(order.begin(), order.end(), fFocus);
    switch (bytes[0]) {
    case B_ESCAPE: Window()->PostMessage(kFocusPage); return;
    case B_LEFT_ARROW: if (at != order.end() && at != order.begin()) FocusItem(*(at - 1)); return;
    case B_RIGHT_ARROW: if (at != order.end() && at + 1 != order.end()) FocusItem(*(at + 1)); return;
    case B_HOME: if (!order.empty()) FocusItem(order.front()); return;
    case B_END: if (!order.empty()) FocusItem(order.back()); return;
    case B_DOWN_ARROW:
        if (fFocus == kOverflowItem || (fFocus >= 0 && size_t(fFocus) < Items().size() && Items()[fFocus].folder)) Activate(fFocus);
        return;
    case B_ENTER: case B_SPACE: Activate(fFocus); return;
    default: BView::KeyDown(bytes, count);
    }
}
void BookmarksBar::AskForMenu(int32 index, BPoint where)
{
#if SUMMIT_MODERN_WEBKIT
    // A bookmark's or folder's menu has the extensions' items (#374): the
    // window asks for them first.
    if (index >= 0 && size_t(index) < Items().size() && !Items()[index].separator && !Items()[index].queryContents && Items()[index].id) {
        BMessage menu(kBookmarkBarMenu);
        menu.AddInt32("index", index);
        menu.AddPoint("where", where);
        menu.AddInt64("bookmark", Items()[index].id);
        Window()->PostMessage(&menu);
        return;
    }
#endif
    ShowContextMenu(index, where);
}
std::vector<AccessItem> BookmarksBar::AccessItems()
{
    std::vector<AccessItem> items;
    for (const int32 index : FocusOrder()) {
        AccessItem item;
        item.key = std::to_string(index);
        item.focused = IsFocus() && index == fFocus;
        item.frame = ConvertToScreen(ItemRect(index));
        item.role = AccessRole::MenuButton;
        if (index == kOverflowItem) item.name = "More bookmarks";
        else {
            const auto& shown = Items()[index];
            item.name = shown.title.empty() ? shown.url : shown.title;
            if (!shown.folder) item.role = AccessRole::Link;
            item.menu = true;
        }
        items.push_back(std::move(item));
    }
    return items;
}
bool BookmarksBar::AccessAct(const std::string& key, AccessAction action)
{
    for (const int32 index : FocusOrder()) {
        if (std::to_string(index) != key || !Window()) continue;
        if (action == AccessAction::Press) Activate(index);
        else if (action == AccessAction::ShowMenu) AskForMenu(index, ConvertToScreen(ItemRect(index).LeftBottom()));
        else {
            MakeFocus();
            FocusItem(index);
        }
        return true;
    }
    return false;
}

ProgressLine::ProgressLine() : BView("progress", B_WILL_DRAW)
{
    SetViewColor(B_TRANSPARENT_COLOR);
    SetExplicitMinSize(BSize(0, 2));
    SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, 2));
}
void ProgressLine::SetProgress(float value)
{
    value = std::clamp(value, 0.0f, 1.0f);
    if (value == fProgress) return;
    fProgress = value;
    Invalidate();
}
void ProgressLine::Draw(BRect)
{
    const auto colors = ChromeColorsFor(this);
    SetHighColor(colors.Dark() ? tint_color(colors.panel, B_DARKEN_1_TINT) : rgb_color{214, 221, 217, 255});
    FillRect(Bounds());
    if (fProgress > 0 && fProgress < 1) {
        SetHighColor(colors.Dark() ? rgb_color{131, 222, 191, 255} : rgb_color{44, 125, 104, 255});
        BRect progress = Bounds(); progress.right *= fProgress; FillRect(progress);
    }
}
}
