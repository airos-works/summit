#include "DarkPages.h"

#include "PageScriptText.h"

#include <algorithm>

namespace summit::darkpages {

// Only while pages see the dark appearance: what a site shows then is asked.
const char* const kScript = R"js((() => {
if (globalThis.summitDarkPages) return;
const handler = globalThis.webkit && webkit.messageHandlers && webkit.messageHandlers.summitDarkPages;
if (!handler || !/^https?:$/.test(location.protocol)) return;
const root = document.documentElement, name = 'data-page-colors';
if (!root || root.namespaceURI !== 'http://www.w3.org/1999/xhtml') return;
let sent = null, timer = 0, stopped = false;
const linear = (value) => value <= .04045 ? value / 12.92 : ((value + .055) / 1.055) ** 2.4;
// Luminance from 0 to 1, or null for a colour that lets through what is under it.
const luminance = (color, least = .5) => {
  const parts = color.match(/-?[\d.]+(?:e-?\d+)?%?/g);
  if (!parts || color === 'transparent') return null;
  const slash = color.includes('/'), rgb = /^rgba?\(/.test(color);
  const number = (text) => text.endsWith('%') ? parseFloat(text) / 100 : parseFloat(text);
  const alpha = slash ? number(parts[parts.length - 1]) : rgb && parts.length > 3 ? number(parts[3]) : 1;
  if (alpha < least) return null;
  if (/^ok(lab|lch)\(/.test(color)) return number(parts[0]) ** 3;
  if (/^(lab|lch)\(/.test(color)) return ((parseFloat(parts[0]) + 16) / 116) ** 3;
  const [r, g, b] = rgb ? parts.map((part) => parseFloat(part) / 255) : /^color\((srgb|display-p3) /.test(color) ? parts.slice(-3 - (slash ? 1 : 0)).map(number) : [NaN];
  return Number.isNaN(r) ? null : .2126 * linear(r) + .7152 * linear(g) + .0722 * linear(b);
};
// What the page has where nothing in it paints: white, or dark for a page
// that says it can be. A frame shows the page around it there, so its text
// tells which one it was made for.
const canvas = () => {
  if (window !== top) {
    const text = luminance(getComputedStyle(document.body || root).color);
    return text === null ? null : text < .4 ? 1 : 0;
  }
  return /\bdark\b/.test(getComputedStyle(root).colorScheme) && matchMedia('(prefers-color-scheme: dark)').matches ? 0 : 1;
};
// Whether the style is on this page.
const styled = () => getComputedStyle(root).getPropertyValue('--page-colors-turned').trim() === '1';
let short = false;
const isDark = () => {
  const width = root.clientWidth || innerWidth, height = innerHeight, under = canvas();
  const long = root.scrollHeight > height * 1.5;
  short = !long;
  let dark = 0, light = 0, wrapper = null;
  const own = (element) => element ? luminance(getComputedStyle(element).backgroundColor) : null;
  // The body's colour fills the view where the root has none; the white of the style on the root is not the page's.
  const filled = styled() && getComputedStyle(root).backgroundColor === 'rgb(255, 255, 255)';
  const count = (value) => { if (value === null) return; if (value < .18) ++dark; else if (value > .35) ++light; };
  for (let row = 0; row < 6; ++row) for (let column = 0; column < 6; ++column) {
    let found = under;
    for (const element of document.elementsFromPoint(width * (column + .5) / 6, height * (row + .5) / 6)) {
      if (/^(img|picture|video|canvas|svg|iframe|embed|object)$/i.test(element.localName)) { found = null; break; }
      const style = getComputedStyle(element);
      // Not the shade a dialog puts over the page.
      if (style.opacity < .9) continue;
      let color = luminance(style.backgroundColor, .9);
      if (element === root && (filled || color === null)) color = own(document.body) ?? color;
      if (color !== null) {
        found = color;
        if (wrapper === null && element !== root && element !== document.body && element.offsetHeight >= root.scrollHeight * .7
          && element.offsetWidth >= width * .7) wrapper = color;
        break;
      }
      if (style.backgroundImage !== 'none' && element !== root && element !== document.body) { found = null; break; }
    }
    count(found);
  }
  // The background of the page, or of the element that holds nearly all of
  // it, decides: a long light page may begin with a dark head. What is seen
  // decides for an application, which lies over a page without a colour, or
  // covers most of a light one.
  const base = wrapper ?? own(document.body) ?? own(root) ?? under, seen = dark + light;
  if (base === null) return seen ? dark >= light : null;
  return seen < 4 || (long && base > .35) ? base < .18 : dark / seen > (base < .18 ? .3 : .8) && (base <= .35 || dark > 21);
};
// The style turns the lightness of every colour, but not pictures. So a part
// that is darker than the middle by itself (a dark head, the shade behind a
// dialog) would become light, and text over a picture would lose its contrast.
// Those parts are marked to keep their colours, light parts in them to be
// turned again. Only what is near the view is looked at.
const field = /^(input|textarea|select)$/, media = /^(img|picture|video|canvas|embed|object)$/;
const colors = /(?:rgba?|color|ok(?:lab|lch)|lab|lch)\([^()]*\)/g;
// What an element paints under its text: a luminance, 'picture' or null.
const ground = (style, large) => {
  const image = style.backgroundImage, own = luminance(style.backgroundColor, .3);
  if (image === 'none') return own;
  if (/url\(|image-set\(/.test(image)) {
    // A small one is an icon, or lies beside the text.
    return /no-repeat/.test(style.backgroundRepeat) && !/cover|100%/.test(style.backgroundSize) && (own !== null || !large) ? own : 'picture';
  }
  const stops = (image.match(colors) || []).map((color) => luminance(color, .3)).filter((value) => value !== null);
  return stops.length ? stops.reduce((sum, value) => sum + value, 0) / stops.length : own;
};
// A page may let every property change slowly (transition: all). A part that
// gets its mark would then be painted with the wrong lightness until the
// colour filter has gone over, longer on a busy page. So that ends at once.
const settle = () => {
  if (!document.getAnimations) return;
  for (const animation of document.getAnimations())
    if (animation.transitionProperty === '-apple-color-filter') try { animation.finish(); } catch (error) { }
};
let marked = new Set();
const parts = () => {
  const wide = root.clientWidth || innerWidth, high = innerHeight, area = wide * high;
  const marks = new Map(), seen = new Set(), pictures = [];
  const visit = (parent, kept, inner) => {
    for (const child of parent.children) {
      if (seen.size >= 3000) return;
      const component = child.shadowRoot, box = child.getBoundingClientRect(), { width, height } = box, size = width * height;
      if (size && !component && (box.bottom < -high || box.top > high * 3)) continue;
      seen.add(child);
      if (media.test(child.localName)) { if (size > area * .06) pictures.push([child, box]); continue; }
      if (/^(svg|iframe)$/.test(child.localName) || (size && !component && (width < 60 || height < 16))) continue;
      const control = field.test(child.localName);
      let state = kept;
      if (size > area * (kept ? .003 : .03) || (width > wide * .8 && height > 20)) {
        // Of the page's own ground only the colour: a picture there is behind everything.
        const style = getComputedStyle(child);
        const value = child === document.body ? luminance(style.backgroundColor, .3) : ground(style, width > wide * .5 && height > 100);
        if (value === 'picture') { if (size > area * .06) state = true; }
        else if (value !== null && (kept || !control)) state = kept ? value < .4 : value < .18;
      }
      // A field that is turned has the dark look of its own now.
      if (kept && control && child.getAttribute(name) === 'turn') state = false;
      // A component may reset what it would inherit.
      // The rule for fields does not reach into one.
      if (state !== kept || component || (inner && !state && control)) marks.set(child, state ? 'keep' : 'turn');
      if (component) visit(component, state, true);
      visit(child, state, inner);
    }
  };
  // What the root paints fills the view while the body is still short, or
  // around it. A dark one would turn light, so it is marked as well.
  const base = document.body && luminance(getComputedStyle(root).backgroundColor, .3), kept = base !== null && base < .18;
  if (kept) marks.set(root, 'keep');
  seen.add(root);
  if (document.body) visit({ children: [document.body] }, kept, false);
  let looked = 0;
  const over = (element, picture, box) => {
    if (++looked > 1500 || element === picture || marks.has(element)) return;
    if (!element.contains(picture)) {
      const own = element.getBoundingClientRect();
      if (own.width && own.height) {
        if (own.bottom <= box.top || own.top >= box.bottom || own.right <= box.left || own.left >= box.right) return;
        if (typeof ground(getComputedStyle(element), false) === 'number') return;
        if (own.left >= box.left - 4 && own.right <= box.right + 4 && own.top >= box.top - 4 && own.bottom <= box.bottom + 4) {
          if (element.textContent.trim()) { seen.add(element); marks.set(element, 'keep'); }
          return;
        }
      }
    }
    for (const child of element.children) over(child, picture, box);
  };
  for (const [picture, box] of pictures.slice(0, 40)) {
    let holder = picture;
    for (let level = 0; level < 6; ++level) {
      const parent = holder.parentElement;
      if (!parent || parent === document.body || parent.getBoundingClientRect().height > box.height * 1.6) break;
      holder = parent;
    }
    if (holder !== picture) over(holder, picture, box);
  }
  let changed = false;
  const holding = new Set(marks.keys());
  for (const element of marked) {
    if (marks.has(element) || !element.isConnected) continue;
    if (seen.has(element)) { element.removeAttribute(name); changed = true; }
    else holding.add(element);
  }
  for (const [element, value] of marks) if (element.getAttribute(name) !== value) { element.setAttribute(name, value); changed = true; }
  marked = holding;
  if (changed) settle();
  return changed;
};
const unmark = () => { for (const element of marked) element.removeAttribute(name); marked.clear(); };
// Again when the page shows something else, less and less often while that changes nothing.
let partsTimer = 0, partsAt = 0, pause = 500, scrolled = 0;
const refresh = (delay) => {
  if (partsTimer || stopped || document.readyState === 'loading') return;
  partsTimer = setTimeout(() => {
    partsTimer = 0;
    if (stopped || document.visibilityState !== 'visible') return;
    if (root.getAttribute(name) === 'off') {
      // Taken for dark by what was there before the rest of a long page.
      if (short && root.scrollHeight > innerHeight * 1.5) look(true);
      return;
    }
    if (!styled()) return;
    scrolled = scrollY;
    pause = parts() ? 500 : Math.min(pause * 2, 16000);
    partsAt = performance.now();
  }, Math.max(delay, partsAt + pause - performance.now()));
};
const look = (settled) => {
  if (stopped || document.visibilityState === 'prerender') return;
  // The dark style gives the root a plain white of its own, which would hide
  // the dark canvas of a page that has none.
  const style = getComputedStyle(root), painted = style.backgroundColor === 'rgb(255, 255, 255)' && /\bdark\b/.test(style.colorScheme);
  if (painted) root.setAttribute(name, 'off');
  const dark = isDark();
  if (dark === null) { if (painted) root.removeAttribute(name); return; }
  // A dark page of a site that is otherwise light: this page is left alone.
  if (dark) { unmark(); if (root.getAttribute(name) !== 'off') root.setAttribute(name, 'off'); }
  else {
    if (root.getAttribute(name) === 'off') root.removeAttribute(name);
    // Before the style comes to a new site, too.
    if (settled || styled()) parts();
  }
  // The browser's own page about an address that did not load is not the site's.
  if (!settled || sent === dark || root.hasAttribute('data-summit-page')) return;
  sent = dark;
  try { Promise.resolve(handler.postMessage(JSON.stringify({ url: location.href.slice(0, 2048), dark, top: window === top }))).catch(() => {}); } catch (error) { }
};
const events = new AbortController(), options = { passive: true, signal: events.signal };
const later = (delay) => { clearTimeout(timer); timer = setTimeout(() => look(true), delay); };
const ready = () => { look(false); later(1200); };
// With the style there from the start, a dark part is painted light until it is
// marked, and a busy page may show that for long. So the parts are looked at
// before the frame that shows something new, until a second after the page has
// loaded (15 seconds at most). A pause of twice a pass's time follows, but of
// 60 ms at most: the first pass has the page's own layout in it.
let early = -Infinity, cost = 0, fresh = true, complete = 0;
const frame = (now) => {
  if (stopped) return;
  if (document.readyState === 'complete') complete ||= now;
  if ((complete && now - complete > 1000) || now > 15000) { arrivals.abort(); refresh(300); return; }
  if (document.body && document.body.childElementCount && now - early > (fresh ? Math.min(cost * 2, 60) : document.readyState === 'loading' ? 150 : Infinity) && root.getAttribute(name) !== 'off' && styled()) {
    const start = performance.now();
    fresh = false;
    parts();
    early = performance.now();
    cost = early - start;
  }
  requestAnimationFrame(frame);
};
// A style sheet or a picture that has arrived may show a part, too.
const arrivals = new AbortController();
addEventListener('load', () => { fresh = true; }, { capture: true, passive: true, signal: arrivals.signal });
if (document.readyState === 'loading') {
  document.addEventListener('DOMContentLoaded', ready, options);
} else ready();
requestAnimationFrame(frame);
if (document.readyState !== 'complete') addEventListener('load', () => { later(150); }, options);
// Sites switch their own theme by a class or an attribute, often late.
const changes = new MutationObserver(() => { if (document.readyState !== 'loading') later(200); });
const attributes = { attributes: true, attributeFilter: ['class', 'style', 'data-theme', 'data-color-mode', 'data-color-scheme', 'data-bs-theme', 'data-mode', 'theme', 'dark'] };
changes.observe(root, attributes);
document.addEventListener('DOMContentLoaded', () => { if (document.body) changes.observe(document.body, attributes); }, options);
// New parts: by scrolling, from a menu, put in by the page, or in another size.
addEventListener('scroll', (event) => {
  if (event.target !== document || Math.abs(scrollY - scrolled) > innerHeight) { pause = Math.min(pause, 500); refresh(150); }
}, { ...options, capture: true });
addEventListener('click', () => { pause = 300; refresh(300); }, { ...options, capture: true });
// A frame often has no size before it is shown.
addEventListener('resize', () => { pause = 300; refresh(100); }, options);
document.addEventListener('visibilitychange', () => refresh(100), options);
const additions = new MutationObserver((records) => {
  fresh = true;
  if (!partsTimer && records.some((record) => [...record.addedNodes].some((node) => node.firstElementChild))) refresh(300);
});
additions.observe(root, { childList: true, subtree: true });
globalThis.summitDarkPages = { stop() {
  stopped = true;
  clearTimeout(timer);
  clearTimeout(partsTimer);
  events.abort();
  arrivals.abort();
  changes.disconnect();
  additions.disconnect();
  unmark();
  root.removeAttribute(name);
  delete globalThis.summitDarkPages;
} };
})();)js";

const char* const kStopScript = "(() => { if (globalThis.summitDarkPages) summitDarkPages.stop(); })();";

namespace {

constexpr int64_t kDay = 24 * 60 * 60;

bool UsableHost(const std::string& host)
{
    return !host.empty() && host.size() < 256 && PageTweakHost("https://" + host + "/") == host;
}

} // namespace

nlohmann::json ToJson(const Settings& settings)
{
    return { { "enabled", settings.enabled }, { "offSites", settings.offSites } };
}

Settings FromJson(const nlohmann::json& json)
{
    Settings settings;
    if (!json.is_object()) return settings;
    settings.enabled = pagescript::Flag(json, "enabled");
    if (const auto sites = json.find("offSites"); sites != json.end() && sites->is_array())
        for (const auto& site : *sites) {
            if (settings.offSites.size() >= 10000) break;
            if (site.is_string() && UsableHost(site.get_ref<const std::string&>())) settings.offSites.insert(site.get<std::string>());
        }
    return settings;
}

bool Active(const Settings& settings, bool darkAppearance, bool torWindow)
{
    return settings.enabled && darkAppearance && !torWindow;
}

std::optional<Report> ParseMessage(std::string_view text)
{
    if (text.size() > 16 * 1024) return std::nullopt;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return std::nullopt;
    const auto dark = json.find("dark");
    if (dark == json.end() || !dark->is_boolean()) return std::nullopt;
    Report report { PageTweakHost(pagescript::Text(json, "url", 4096)), dark->get<bool>(), pagescript::Flag(json, "top") };
    if (!UsableHost(report.host)) return std::nullopt;
    return report;
}

bool Verdicts::Learn(const Report& report, int64_t now)
{
    if (!UsableHost(report.host)) return false;
    const int64_t today = now / kDay;
    auto found = fSites.find(report.host);
    if (found == fSites.end()) {
        std::erase_if(fSites, [&](const auto& site) { return site.second.day < today - kKeepDays; });
        while (fSites.size() >= kMaximum)
            fSites.erase(std::min_element(fSites.begin(), fSites.end(), [](const auto& a, const auto& b) { return a.second.day < b.second.day; }));
        fSites[report.host] = { report.dark, report.top, today };
        fUnsaved = true;
        return !report.dark;
    }
    auto& site = found->second;
    // What a site looks like in a frame says little about its pages.
    if (site.top && !report.top) return false;
    const bool firstAsPage = report.top && !site.top;
    if (site.day != today || firstAsPage) fUnsaved = true;
    site.day = today;
    site.top |= report.top;
    if (site.dark == report.dark) {
        site.turned = 0;
        return false;
    }
    // One dark page of a light site is left alone by the script itself; a
    // site that has turned dark shows it page after page.
    if (report.dark && !firstAsPage && ++site.turned < 3) return false;
    site.dark = report.dark;
    site.turned = 0;
    fUnsaved = true;
    return true;
}

std::optional<bool> Verdicts::Dark(const std::string& host) const
{
    const auto found = fSites.find(host);
    if (found == fSites.end()) return std::nullopt;
    return found->second.dark;
}

bool Verdicts::Forget(const std::function<bool(const std::string&)>& selected)
{
    return std::erase_if(fSites, [&](const auto& site) { return selected(site.first); }) > 0;
}

bool Verdicts::ForgetBetween(int64_t start, int64_t end, const std::function<bool(const std::string&)>& selected)
{
    return std::erase_if(fSites, [&](const auto& site) {
        return site.second.day >= start / kDay && site.second.day <= end / kDay && (!selected || selected(site.first));
    }) > 0;
}

nlohmann::json Verdicts::Json() const
{
    auto json = nlohmann::json::object();
    for (const auto& [host, site] : fSites) json[host] = { site.day, site.dark, site.top };
    return json;
}

Verdicts Verdicts::From(const nlohmann::json& json)
{
    Verdicts verdicts;
    if (!json.is_object()) return verdicts;
    for (const auto& [host, item] : json.items()) {
        if (verdicts.fSites.size() >= kMaximum) break;
        if (!UsableHost(host) || !item.is_array() || item.size() < 3 || !item[0].is_number_integer() || !item[1].is_boolean() || !item[2].is_boolean()) continue;
        verdicts.fSites[host] = { item[1].get<bool>(), item[2].get<bool>(), item[0].get<int64_t>() };
    }
    return verdicts;
}

std::vector<std::string> Hosts(const Settings& settings, const Verdicts& verdicts)
{
    std::vector<std::string> hosts;
    for (const auto& [host, site] : verdicts.fSites)
        if (!site.dark && !settings.offSites.contains(host)) hosts.push_back(host);
    return hosts;
}

std::vector<std::string> Patterns(const Settings& settings, const Verdicts& verdicts)
{
    auto patterns = Hosts(settings, verdicts);
    for (auto& pattern : patterns) pattern = PageTweakPatterns(pattern);
    return patterns;
}

std::string StyleSheet()
{
    // The marks of the script. They hold in the shadow trees of components
    // too, where a selector from the root does not reach. In a part that
    // keeps its colours the fields do as well.
    return "@media (prefers-color-scheme: dark) {\n" + DarkPageRules(":root:not([data-page-colors=\"off\"])")
        + ":root:not([data-page-colors=\"off\"]) { --page-colors-turned: 1; }\n"
          ":root[data-page-colors=\"keep\"] { -apple-color-filter: none !important; }\n"
          "[data-page-colors=\"keep\"] { -apple-color-filter: none !important; }\n"
          "[data-page-colors=\"turn\"] { -apple-color-filter: apple-invert-lightness() !important; }\n"
          ":is(input, textarea, select)[data-page-colors=\"turn\"] { color-scheme: dark; }\n"
          "[data-page-colors=\"keep\"] :is(input, textarea, select, button):not([data-page-colors=\"turn\"], [data-page-colors=\"turn\"] *) { color-scheme: inherit; }\n"
          "}\n";
}

bool Darkens(const Settings& settings, const Verdicts& verdicts, const std::map<std::string, PageTweak>& tweaks, const std::string& host)
{
    if (const auto tweak = tweaks.find(host); tweak != tweaks.end() && tweak->second.dark) return true;
    return settings.enabled && !settings.offSites.contains(host) && verdicts.Dark(host) == false;
}

bool SetSite(Settings& settings, const Verdicts& verdicts, std::map<std::string, PageTweak>& tweaks, const std::string& host, bool dark)
{
    if (!UsableHost(host) || Darkens(settings, verdicts, tweaks, host) == dark) return false;
    if (dark) {
        settings.offSites.erase(host);
        if (!Darkens(settings, verdicts, tweaks, host)) {
            if (!tweaks.contains(host) && tweaks.size() >= kMaximumPageTweaks) return false;
            tweaks[host].dark = true;
        }
        return true;
    }
    if (const auto tweak = tweaks.find(host); tweak != tweaks.end()) {
        tweak->second.dark = false;
        if (tweak->second.Empty()) tweaks.erase(tweak);
    }
    if (Darkens(settings, verdicts, tweaks, host)) settings.offSites.insert(host);
    return true;
}

} // namespace summit::darkpages
