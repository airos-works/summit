// Website colours (#643, docs/browser-ui.md): with Appearance › Use website
// colours, the toolbar and the selected tab take the page's colour, as in
// Safari and Orion. The engine reports the page's <meta name="theme-color">
// (its media queries applied), the colour WebCore samples along the page's
// top and the page's background (BWebKitView state "themeColor",
// "pageTopColor", "pageBackgroundColor"). The colour shows through the same
// keys as an extension theme's (BrowserWindow::ExtensionColor), so every
// part of the chrome that follows themes follows it. Private and Tor
// windows keep their own look.
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "SharedProfile.h"
#include "core/Profile.h"
#include <MessageRunner.h>
#include <WebKit/WebKitView.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace summit {
namespace {
constexpr uint32 kWebsiteTintStep = 'wtst';
constexpr bigtime_t kTintDuration = 160000, kTintStep = 16000;

double Channel(uint8 value)
{
    const double c = value / 255.0;
    return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}
// WCAG 2 relative luminance.
double Luminance(rgb_color color)
{
    return 0.2126 * Channel(color.red) + 0.7152 * Channel(color.green) + 0.0722 * Channel(color.blue);
}
double Contrast(rgb_color a, rgb_color b)
{
    const double la = Luminance(a), lb = Luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
rgb_color Blend(rgb_color a, rgb_color b, float amount)
{
    auto mix = [&](uint8 x, uint8 y) { return uint8(std::lround(x + (y - x) * amount)); };
    return {mix(a.red, b.red), mix(a.green, b.green), mix(a.blue, b.blue), 255};
}
bool Same(rgb_color a, rgb_color b)
{
    return a.red == b.red && a.green == b.green && a.blue == b.blue && a.alpha == b.alpha;
}
// A fallback colour worth showing: not a plain near-white or near-black,
// which is every ordinary document's and would only flip the chrome's
// brightness (a theme-color is always shown).
bool Distinct(rgb_color color)
{
    const int high = std::max({color.red, color.green, color.blue}), low = std::min({color.red, color.green, color.blue});
    const double luminance = Luminance(color);
    return high - low > 24 || (luminance > 0.08 && luminance < 0.85);
}
} // namespace

bool BrowserWindow::WebsiteColor(const char* key, rgb_color& color) const
{
    if (!fWebsiteTint.alpha || !key) return false;
    if (!std::strcmp(key, "toolbar") || !std::strcmp(key, "tab_selected")) {
        color = fWebsiteTint;
        return true;
    }
    if (!std::strcmp(key, "toolbar_text") || !std::strcmp(key, "icons") || !std::strcmp(key, "tab_text")) {
        // Black or white, whichever reads better (at least 4.5:1 with one of
        // them for any colour).
        const rgb_color black = {0, 0, 0, 255}, white = {255, 255, 255, 255};
        color = Contrast(fWebsiteTint, white) >= Contrast(fWebsiteTint, black) ? rgb_color {250, 250, 250, 255} : rgb_color {20, 20, 20, 255};
        return true;
    }
    return false;
}

rgb_color BrowserWindow::ChromeColor(const BView* view, const char* key, rgb_color fallback) const
{
    if (rgb_color website; WebsiteColor(key, website)) {
        bool strip = false;
        for (const BView* parent = view; parent && !strip; parent = parent->Parent())
            strip = parent == fTabStrip || parent == fTabRow;
        const bool tabKey = !std::strcmp(key, "tab_selected") || !std::strcmp(key, "tab_text");
        if (strip == tabKey) return website;
    }
    return ThemeColor(key, fallback);
}

void BrowserWindow::PageColorsChanged(Tab& tab, const BMessage& message)
{
    rgb_color theme, top, background;
    const bool hasTheme = message.FindColor("themeColor", &theme) == B_OK && theme.alpha;
    const bool hasTop = message.FindColor("pageTopColor", &top) == B_OK && top.alpha;
    const bool hasBackground = message.FindColor("pageBackgroundColor", &background) == B_OK && background.alpha;
    tab.pageBackground = hasBackground ? background : rgb_color {0, 0, 0, 0};
    rgb_color chosen = {0, 0, 0, 0};
    if (hasTheme) chosen = theme;
    else if (hasTop) { if (Distinct(top)) chosen = top; }
    else if (hasBackground && Distinct(background)) chosen = background;
    if (chosen.alpha && chosen.alpha < 255) {
        // A translucent theme colour over the window's panel.
        chosen = Blend(ChromeColorsFor(fPrivate, fTor).panel, {chosen.red, chosen.green, chosen.blue, 255}, chosen.alpha / 255.f);
    }
    chosen.alpha = chosen.alpha ? 255 : 0;
    // While a page loads it has no colours until its head is read: the
    // last page's colour stays until the new one has its own, or finished
    // without one, so that the chrome does not flash plain in between.
    if (!chosen.alpha && tab.loading) return;
    if (Same(chosen, tab.pageColor)) return;
    tab.pageColor = chosen;
    if (tab.id == fSelected) UpdateWebsiteTint(true);
}

void BrowserWindow::UpdateWebsiteTint(bool animate)
{
    const Tab* tab = ActiveTab();
    rgb_color target = {0, 0, 0, 0};
    if (fUseWebsiteColors && !fPrivate && !fTor && tab && tab->pageColor.alpha && !tab->processExited) target = tab->pageColor;
    if (Same(target, fTintTo) && (fTintRunner || Same(target, fWebsiteTint))) return;
    // From what is shown: the plain chrome when there is no tint.
    const rgb_color plain = ThemeColor("toolbar", ChromeColorsFor(fPrivate, fTor).panel);
    fTintFrom = fWebsiteTint.alpha ? fWebsiteTint : plain;
    fTintTo = target;
    if (!animate || !IsActive() || IsHidden()) {
        fTintRunner.reset();
        fWebsiteTint = target;
        ApplyExtensionColors();
        return;
    }
    fTintStarted = system_time();
    BMessage step(kWebsiteTintStep);
    fTintRunner = std::make_unique<BMessageRunner>(BMessenger(this), &step, kTintStep);
}

void BrowserWindow::ReadLookPreferences()
{
    const bool use = fShared->Read([](const Profile& profile) { return profile.useWebsiteColors; });
    if (use == fUseWebsiteColors) return;
    fUseWebsiteColors = use;
#ifdef B_WEBKIT_HAS_PAGE_COLORS
    // The top of the page is sampled only for windows that show it.
    for (auto& tab : fTabs)
        if (tab.view && !fPrivate && !fTor) tab.view->SetPageColorSampling(use);
#endif
    UpdateWebsiteTint(false);
}

bool BrowserWindow::LookMessage(BMessage& message)
{
    if (message.what == kWebsiteTintStep) {
        const float amount = std::min(1.f, float(system_time() - fTintStarted) / kTintDuration);
        if (amount >= 1) {
            fTintRunner.reset();
            fWebsiteTint = fTintTo;
        } else {
            const rgb_color plain = ThemeColor("toolbar", ChromeColorsFor(fPrivate, fTor).panel);
            // Eased in and out.
            const float eased = amount * amount * (3 - 2 * amount);
            fWebsiteTint = Blend(fTintFrom, fTintTo.alpha ? fTintTo : plain, eased);
        }
        ApplyExtensionColors();
        return true;
    }
    return PageTweaksMessage(message) || MediaCardsMessage(message);
}

void BrowserWindow::RefreshLook()
{
    UpdateWebsiteTint(true);
    UpdateMediaCards();
    // The Page Tweaks panel is about one page, as the shield panel is:
    // another tab closes it.
    if (fTweaksPanel.IsValid() && fSelected != fTweaksPanelTab) {
        fTweaksPanel.SendMessage(B_QUIT_REQUESTED);
        fTweaksPanel = {};
    }
}

} // namespace summit
#endif
