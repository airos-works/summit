# Dark mode

Websites see the system's appearance: with air/OS's **Dark mode** on
(Screen preferences, or `screenmode --dark-mode on`), Summit reports
`prefers-color-scheme: dark`, so sites that have a dark version serve it;
pages that declare `color-scheme: dark` also get dark form controls and scroll
bars, as in other browsers. Switching takes effect at once in open tabs,
without reloading (verified 2026-11-03 on air/OS in QEMU with the CI build of
4b20da2: a test page went DARK → LIGHT → DARK live).

## How it works

- Engine, UI process (`Source/WebKit/UIProcess/haiku/WebView.cpp`):
  `WebView::effectiveAppearanceIsDark()` (the `PageClient` hook WebKit asks
  for every page) is true when air/OS's `ui_dark_mode()` is. The function is
  looked up at run time (`dlsym`), so the same engine runs on stock Haiku,
  which has no dark mode switch; there, and with the switch off, dark document
  colors chosen in Appearance count, as in the legacy `BWebView`.
- `BWebKitView` forwards `B_COLORS_UPDATED` (which app_server sends when the
  appearance is switched) to the page as `viewAppearanceHaiku`, and the page
  calls `WebPageProxy::effectiveAppearanceDidChange()`, which tells every web
  process (`WebPage::SetUseColorAppearance`).
- WebCore's `RenderThemeHaiku` already picks the dark system colors for pages
  in the dark appearance.

## Testing

On air/OS: open a page with `@media (prefers-color-scheme: dark)` rules (for
example `matchMedia('(prefers-color-scheme: dark)').matches` in the Web
Inspector console), then switch Dark mode in Screen: the page follows.

## Website colours (#643)

Off by default. With **Preferences › Appearance › Use website colours for
the toolbar and the selected tab** on, the toolbar and the selected tab take
the page's colour, as Safari's "Show colour in tab bar" and Zen's do:

- the page's `<meta name="theme-color">`, including its
  `media="(prefers-color-scheme: dark)"` variant, which WebKit picks by the
  appearance (so GitHub and YouTube get their dark colour in dark mode);
- else the colour sampled along the top of the page (WebKit's page colour
  sampler), when it differs from the plain toolbar;
- else the page's background, when it differs.

The text and icons on the tinted parts turn black or white, whichever has
the higher contrast (WCAG luminance). Private and Tor windows keep their own
colours, untinted. The tab strip's frame and the other tabs are not tinted.

**No flicker while loading.** The engine sends the colours with the state of
the page (after the page's first rendering, not on every change), and the
window keeps the last page's colour until the new page has one or has
finished loading; a change of colour fades in over 160 ms. Checked on
air/OS in QEMU with screen grabs 10 ms apart, going between a page with a
`theme-color`, one with only a coloured header, GitHub and YouTube: each
change is one fade from the old colour to the new, with no frame of the
plain toolbar in between; a page's dark `theme-color` replaces the light
one at once when Dark mode is switched on.

**How it works.** The engine's Haiku page client passes `themeColor`,
`sampledPageTopColor` and `underPageBackgroundColor` to the application in
`B_WEBKIT_STATE_CHANGED` (`themeColor`, `pageTopColor`,
`pageBackgroundColor`, as `rgb_color`), and
`BWebKitView::SetPageColorSampling()` turns WebCore's page colour sampler on
for windows that use the colours. The application's side is
`src/ui/BrowserWindowWebsiteColors.cpp`; `BrowserWindow::ChromeColor()`
gives the tint only to the toolbar's keys outside the tab strip and to the
selected tab's keys inside it. GNOME and KDE take the `theme-color` from
`webkit_web_view_get_theme_color()` and, for a page without one, its body's
(else root's) background colour, read once when the page has loaded
(`linux/common/Look.cpp`); they do not fade.
