#include "WebsiteColors.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace summit::win::websitecolors {
// A colour is read back from a canvas, which knows all of CSS's notations and
// is never drawn.
const char* const kScript = R"JS((() => {
if (globalThis.summitWebsiteColors) return;
const handler = globalThis.webkit && webkit.messageHandlers && webkit.messageHandlers.summitWebsiteColors;
if (!handler) return;
const paper = document.createElement('canvas').getContext('2d'), night = matchMedia('(prefers-color-scheme: dark)');
let said = null, timer = 0;
const read = (value) => {
  if (!paper || !value) return '';
  paper.fillStyle = '#000001'; paper.fillStyle = value;
  const first = paper.fillStyle;
  paper.fillStyle = '#000002'; paper.fillStyle = value;
  if (first !== paper.fillStyle) return '';
  const hex = /^#(..)(..)(..)$/.exec(first);
  if (hex) return hex.slice(1).map((part) => parseInt(part, 16)).join(',');
  const parts = /^rgba\((\d+), (\d+), (\d+), ([\d.]+)\)$/.exec(first);
  return parts && parseFloat(parts[4]) > 0.5 ? parts.slice(1, 4).join(',') : '';
};
const colour = () => {
  for (const meta of document.querySelectorAll('meta[name="theme-color" i]')) {
    if (meta.media && !matchMedia(meta.media).matches) continue;
    const value = read(meta.content);
    if (value) return value;
  }
  // Before the page is there its background is not its own yet.
  if (document.readyState === 'loading') return null;
  for (const element of [document.body, document.documentElement]) {
    const value = element && read(getComputedStyle(element).backgroundColor);
    if (value) return value;
  }
  return '';
};
const tell = () => {
  timer = 0;
  const now = colour();
  if (now === null || now === said) return;
  said = now;
  try { Promise.resolve(handler.postMessage(now)).catch(() => {}); } catch (error) { }
};
const soon = () => { if (!timer) timer = setTimeout(tell, 100); };
const watch = new MutationObserver(soon);
const start = () => {
  tell();
  for (const element of [document.head, document.body]) if (element) watch.observe(element, element === document.head
    ? { childList: true, subtree: true, attributes: true, attributeFilter: ['content', 'media', 'name', 'href'] }
    : { attributes: true, attributeFilter: ['class', 'style'] });
  watch.observe(document.documentElement, { attributes: true, attributeFilter: ['class', 'style', 'data-theme'] });
};
const shown = () => { said = null; tell(); };
if (document.readyState === 'loading') addEventListener('DOMContentLoaded', start, { once: true }); else start();
addEventListener('load', soon);
addEventListener('pageshow', shown);
night.addEventListener('change', soon);
globalThis.summitWebsiteColors = { stop() {
  clearTimeout(timer);
  watch.disconnect();
  removeEventListener('DOMContentLoaded', start);
  removeEventListener('load', soon);
  removeEventListener('pageshow', shown);
  night.removeEventListener('change', soon);
  delete globalThis.summitWebsiteColors;
} };
})();)JS";
const char* const kStopScript = "(() => { if (globalThis.summitWebsiteColors) summitWebsiteColors.stop(); })();";

std::optional<COLORREF> parse(const std::string& said)
{
    int red = 0, green = 0, blue = 0;
    if (said.size() > 11 || std::sscanf(said.c_str(), "%d,%d,%d", &red, &green, &blue) != 3) return {};
    return RGB(std::clamp(red, 0, 255), std::clamp(green, 0, 255), std::clamp(blue, 0, 255));
}

namespace {
// WCAG's relative luminance and contrast.
double luminance(COLORREF color)
{
    auto linear = [](int channel) {
        const double value = channel / 255.;
        return value <= .03928 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4);
    };
    return .2126 * linear(GetRValue(color)) + .7152 * linear(GetGValue(color)) + .0722 * linear(GetBValue(color));
}
double contrast(COLORREF a, COLORREF b)
{
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}
}

Colors on(COLORREF site, const Colors& usual)
{
    auto color = usual;
    const COLORREF black = RGB(0, 0, 0), white = RGB(255, 255, 255);
    color.bar = site;
    color.ink = contrast(site, black) >= contrast(site, white) ? black : white;
    color.soft = mix(site, color.ink, 80);
    color.faint = mix(site, color.ink, 45);
    color.over = mix(site, color.ink, 14);
    color.strip = mix(site, color.ink, 16);
    // A chosen star or the progress line can still be told from the bar.
    if (contrast(site, usual.accent) < 3) color.accent = color.ink;
    return color;
}
}
