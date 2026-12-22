#include "DarkPages.h"

#include "PageScriptText.h"

#include <algorithm>

namespace summit::darkpages {

// Only while pages see the dark appearance: what a site shows then is asked.
const char* const kScript = R"js((() => {
if (globalThis.summitDarkPages) return;
const handler = globalThis.webkit && webkit.messageHandlers && webkit.messageHandlers.summitDarkPages;
if (!handler || !/^https?:$/.test(location.protocol)) return;
const root = document.documentElement, name = 'data-summit-dark';
if (!root || root.namespaceURI !== 'http://www.w3.org/1999/xhtml') return;
let sent = null, timer = 0, stopped = false;
const linear = (value) => value <= .04045 ? value / 12.92 : ((value + .055) / 1.055) ** 2.4;
// Luminance from 0 to 1, or null for a colour that lets through what is under it.
const luminance = (color) => {
  const parts = color.match(/-?[\d.]+(?:e-?\d+)?%?/g);
  if (!parts || color === 'transparent') return null;
  const slash = color.includes('/'), rgb = /^rgba?\(/.test(color);
  const number = (text) => text.endsWith('%') ? parseFloat(text) / 100 : parseFloat(text);
  const alpha = slash ? number(parts[parts.length - 1]) : rgb && parts.length > 3 ? number(parts[3]) : 1;
  if (alpha < .5) return null;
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
const isDark = () => {
  const width = root.clientWidth || innerWidth, height = innerHeight, under = canvas();
  const long = root.scrollHeight > height * 1.5;
  let dark = 0, light = 0, wrapper = null;
  const count = (value) => { if (value === null) return; if (value < .18) ++dark; else if (value > .35) ++light; };
  for (let row = 0; row < 6; ++row) for (let column = 0; column < 6; ++column) {
    let found = under;
    for (const element of document.elementsFromPoint(width * (column + .5) / 6, height * (row + .5) / 6)) {
      if (/^(img|picture|video|canvas|svg|iframe|embed|object)$/i.test(element.localName)) { found = null; break; }
      const style = getComputedStyle(element);
      const color = luminance(style.backgroundColor);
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
  // decides for an application, which lies over a page without a colour.
  const own = (element) => element ? luminance(getComputedStyle(element).backgroundColor) : null;
  const base = wrapper ?? own(document.body) ?? own(root) ?? under, seen = dark + light;
  if (base === null) return seen ? dark >= light : null;
  return seen < 4 || (long && base > .35) ? base < .18 : dark / seen > (base < .18 ? .3 : .8);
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
  if (dark) { if (root.getAttribute(name) !== 'off') root.setAttribute(name, 'off'); }
  else if (root.hasAttribute(name)) root.removeAttribute(name);
  if (!settled || sent === dark) return;
  sent = dark;
  try { Promise.resolve(handler.postMessage(JSON.stringify({ url: location.href.slice(0, 2048), dark, top: window === top }))).catch(() => {}); } catch (error) { }
};
const events = new AbortController(), options = { passive: true, signal: events.signal };
const later = (delay) => { clearTimeout(timer); timer = setTimeout(() => look(true), delay); };
const ready = () => { look(false); later(1200); };
if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', ready, options);
else ready();
if (document.readyState !== 'complete') addEventListener('load', () => { later(150); }, options);
// Sites switch their own theme by a class or an attribute, often late.
const changes = new MutationObserver(() => { if (document.readyState !== 'loading') later(200); });
const attributes = { attributes: true, attributeFilter: ['class', 'style', 'data-theme', 'data-color-mode', 'data-color-scheme', 'data-bs-theme', 'data-mode', 'theme', 'dark'] };
changes.observe(root, attributes);
document.addEventListener('DOMContentLoaded', () => { if (document.body) changes.observe(document.body, attributes); }, options);
globalThis.summitDarkPages = { stop() {
  stopped = true;
  clearTimeout(timer);
  events.abort();
  changes.disconnect();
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
    return "@media (prefers-color-scheme: dark) {\n" + DarkPageRules(":root:not([data-summit-dark=\"off\"])") + "}\n";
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
