#include "PageCapture.h"

#include "Address.h"
#include "PageScriptText.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace summit::pagecapture {

const char* const kMetricsScript = R"js((() => {
const root = document.documentElement, body = document.body, page = document.scrollingElement || root;
// In a zoomed page the view is not a whole number of CSS pixels wide, and
// clientWidth and innerHeight are: one more pixel would come out empty.
const shown = globalThis.visualViewport, exact = (size, whole) => Math.abs(size - whole) < 1.5 ? size : whole;
const viewWidth = exact(shown?.width * shown?.scale, root.clientWidth || innerWidth), viewHeight = exact(shown?.height * shown?.scale, innerHeight);
const width = page.scrollWidth > Math.ceil(viewWidth) ? page.scrollWidth : viewWidth;
const height = page.scrollHeight > Math.ceil(viewHeight) ? page.scrollHeight : Math.min(viewHeight, root.clientHeight || viewHeight);
let inside = false;
if (height <= innerHeight + 1 && body) {
  const middle = document.elementsFromPoint(innerWidth / 2, innerHeight / 2);
  inside = middle.some((element) => element !== root && element !== body && element.scrollHeight > element.clientHeight + 50
    && element.clientWidth * element.clientHeight > innerWidth * innerHeight * .4 && /auto|scroll/.test(getComputedStyle(element).overflowY));
}
return JSON.stringify({ width, height, viewWidth, viewHeight, left: scrollX, top: scrollY, inside });
})())js";

const char* const kPrepareScript = R"js((() => {
const now = performance.now();
let state = globalThis.summitCapture;
if (!state) {
  state = globalThis.summitCapture = { left: scrollX, top: scrollY, started: now, y: 0, down: true, lazy: [], boxes: [] };
  for (const image of document.querySelectorAll('img[loading=lazy],iframe[loading=lazy]')) {
    state.lazy.push(image);
    image.loading = 'eager';
  }
}
if (now - state.started > 10000) state.down = state.stop = true;
const height = (document.scrollingElement || document.documentElement).scrollHeight;
if (!state.stop && state.y + innerHeight < height && state.y < innerHeight * 60) {
  state.y += Math.max(200, innerHeight * .9);
  scrollTo({ left: 0, top: state.y, behavior: 'instant' });
  return true;
}
if (scrollX || scrollY) scrollTo({ left: 0, top: 0, behavior: 'instant' });
if (state.stop) return false;
state.waiting ??= now;
return now - state.waiting < 200 || (now - state.waiting < 3000 && [...document.images].some((image) => !image.complete));
})())js";

const char* const kHideFixedScript = R"js((() => {
const state = globalThis.summitCapture ??= { left: scrollX, top: scrollY, lazy: [], boxes: [] };
const change = (element, values) => {
  state.boxes.push([element, element.getAttribute('style')]);
  for (const name in values) element.style.setProperty(name, values[name], 'important');
};
const walk = (tree) => {
  for (const element of tree.querySelectorAll('*')) {
    if (element.shadowRoot) walk(element.shadowRoot);
    const style = getComputedStyle(element);
    if (style.position === 'sticky' || style.position === '-webkit-sticky')
      change(element, { position: 'relative', inset: 'auto' });
    else if (style.position === 'fixed' && style.visibility !== 'hidden') {
      const box = element.getBoundingClientRect();
      if (!box.width || !box.height) continue;
      // A header stays, at the head of the picture. A backdrop as large as
      // the view is the page itself for some sites.
      const header = box.top <= 4 && box.height < innerHeight * .4, backdrop = box.width >= innerWidth - 1 && box.height >= innerHeight - 1;
      if (header) change(element, { position: 'absolute' });
      else if (!backdrop || element.contains(document.activeElement)) change(element, { visibility: 'hidden', transition: 'none' });
    }
  }
};
walk(document);
return state.boxes.length;
})())js";

const char* const kRestoreScript = R"js((() => {
const state = globalThis.summitCapture;
if (!state) return false;
delete globalThis.summitCapture;
for (const [element, style] of state.boxes.reverse()) {
  // Materialize lazy CSSOM writes before removal. Otherwise WebKit
  // can leave style="" on a header that had no style attribute.
  if (style !== null) element.setAttribute('style', style);
  else if (element.hasAttribute('style')) element.removeAttribute('style');
}
for (const image of state.lazy) image.loading = 'lazy';
scrollTo({ left: state.left, top: state.top, behavior: 'instant' });
return true;
})())js";

const char* const kAreaStartScript = R"js((() => {
if (globalThis.summitCaptureArea) summitCaptureArea.end('cancelled');
const host = document.createElement('div');
const fixed = { all: 'initial', position: 'fixed', inset: '0', width: '100vw', height: '100vh', 'max-width': 'none', 'max-height': 'none', margin: '0',
  border: '0', padding: '0', background: 'none', overflow: 'hidden', display: 'block', 'z-index': '2147483647', cursor: 'crosshair', 'touch-action': 'none' };
for (const name in fixed) host.style.setProperty(name, fixed[name], 'important');
const root = host.attachShadow({ mode: 'closed' });
const make = (style, parent) => {
  const element = document.createElement('div');
  for (const name in style) element.style.setProperty(name, style[name]);
  parent.append(element);
  return element;
};
const shade = make({ position: 'absolute', inset: '0', background: 'rgba(0,0,0,.35)' }, root);
const box = make({ position: 'absolute', display: 'none', outline: '1px solid #fff', 'box-shadow': '0 0 0 2px rgba(0,0,0,.6), 0 0 0 100000px rgba(0,0,0,.35)' }, root);
const label = make({ position: 'absolute', display: 'none', padding: '3px 7px', 'border-radius': '5px', background: 'rgba(18,18,20,.85)', color: '#fff',
  font: '12px/1.3 system-ui,sans-serif', 'white-space': 'nowrap', 'pointer-events': 'none' }, root);
label.setAttribute('role', 'status');
let from = null, area = null;
const state = { state: 'picking' };
const clamp = (value, low, high) => Math.min(high, Math.max(low, value));
const show = () => {
  shade.style.display = area ? 'none' : 'block';
  box.style.display = label.style.display = area ? 'block' : 'none';
  if (!area) return;
  for (const [name, value] of [['left', area.x], ['top', area.y], ['width', area.width], ['height', area.height]]) box.style[name] = value + 'px';
  label.textContent = Math.round(area.width) + ' × ' + Math.round(area.height);
  const under = area.y + area.height + 8;
  label.style.left = clamp(area.x, 4, Math.max(4, innerWidth - 100)) + 'px';
  label.style.top = (under + 24 < innerHeight ? under : Math.max(4, area.y - 30)) + 'px';
};
const events = new AbortController();
const end = (result) => {
  if (state.state !== 'picking') return;
  events.abort();
  host.remove();
  state.state = result;
  if (result === 'taken') Object.assign(state, { x: area.x + scrollX, y: area.y + scrollY, width: area.width, height: area.height });
};
const between = (event) => {
  const x = clamp(event.clientX, 0, innerWidth), y = clamp(event.clientY, 0, innerHeight);
  return { x: Math.min(x, from.x), y: Math.min(y, from.y), width: Math.abs(x - from.x), height: Math.abs(y - from.y) };
};
// They go no further than the window: only a page that listens there itself,
// and did so earlier, hears of them.
const on = (types, call) => { for (const type of types.split(' ')) addEventListener(type, (event) => {
  if (!event.isTrusted) return;
  event.stopImmediatePropagation();
  if (type !== 'wheel') event.preventDefault();
  call(event);
}, { capture: true, passive: type === 'wheel', signal: events.signal }); };
on('pointerdown', (event) => {
  if (event.button === 2) return end('cancelled');
  if (event.button) return;
  from = { x: event.clientX, y: event.clientY };
  area = null;
  show();
});
on('pointermove', (event) => { if (from) { area = between(event); show(); } });
on('pointerup', (event) => {
  if (!from) return;
  area = between(event);
  from = null;
  if (area.width >= 5 && area.height >= 5) return end('taken');
  area = null;
  show();
});
on('pointercancel', () => { from = area = null; show(); });
on('mousedown mousemove mouseup click auxclick dblclick contextmenu touchstart touchmove touchend dragstart selectstart keyup keypress', () => {});
on('wheel', () => {});
on('keydown', (event) => {
  if (event.key === 'Escape') return end('cancelled');
  if (event.key === 'Enter') return area ? end('taken') : undefined;
  const way = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[event.key];
  if (!way) return;
  if (!area) area = { x: innerWidth / 4, y: innerHeight / 4, width: innerWidth / 2, height: innerHeight / 2 };
  else {
    const step = event.altKey ? 1 : 10;
    if (event.shiftKey) {
      area.width = clamp(area.width + way[0] * step, 10, innerWidth - area.x);
      area.height = clamp(area.height + way[1] * step, 10, innerHeight - area.y);
    } else {
      area.x = clamp(area.x + way[0] * step, 0, innerWidth - area.width);
      area.y = clamp(area.y + way[1] * step, 0, innerHeight - area.height);
    }
  }
  show();
});
addEventListener('pagehide', () => end('cancelled'), { signal: events.signal });
document.documentElement.append(host);
// Over dialogs and full screen elements of the page too.
try { host.popover = 'manual'; host.showPopover(); } catch (error) { }
globalThis.summitCaptureArea = { state, end };
return true;
})())js";

const char* const kAreaScript = R"js((() => {
const picker = globalThis.summitCaptureArea;
if (!picker) return JSON.stringify({ state: 'cancelled' });
const text = JSON.stringify(picker.state);
if (picker.state.state !== 'picking') delete globalThis.summitCaptureArea;
return text;
})())js";

const char* const kAreaStopScript = R"js((() => {
if (globalThis.summitCaptureArea) { summitCaptureArea.end('cancelled'); delete globalThis.summitCaptureArea; }
})())js";

namespace {

double Usable(double factor)
{
    return factor >= .05 && factor <= 20 ? factor : 1;
}

// The points of a stretch of CSS pixels: whole ones that hold all of it.
void Stretch(double from, double length, double zoom, double most, int& start, int& size)
{
    const double limit = std::max(0., std::ceil(most * zoom - .01));
    const double low = std::clamp(std::floor(from * zoom + .01), 0., limit), high = std::clamp(std::ceil((from + length) * zoom - .01), low, limit);
    start = static_cast<int>(low);
    size = static_cast<int>(high - low);
}

} // namespace

std::optional<Metrics> ParseMetrics(std::string_view text)
{
    if (text.size() > 4096) return std::nullopt;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return std::nullopt;
    Metrics metrics;
    metrics.width = pagescript::Number(json, "width");
    metrics.height = pagescript::Number(json, "height");
    metrics.viewWidth = pagescript::Number(json, "viewWidth");
    metrics.viewHeight = pagescript::Number(json, "viewHeight");
    metrics.left = std::max(0., pagescript::Number(json, "left"));
    metrics.top = std::max(0., pagescript::Number(json, "top"));
    metrics.scrollsInside = pagescript::Flag(json, "inside");
    for (double side : { metrics.width, metrics.height, metrics.viewWidth, metrics.viewHeight })
        if (!(side >= 1) || side > 1e8) return std::nullopt;
    if (!(metrics.left < 1e8) || !(metrics.top < 1e8)) return std::nullopt;
    return metrics;
}

Tile VisibleTile(const Metrics& metrics, const Display& display)
{
    const double zoom = Usable(display.zoom);
    Tile tile;
    Stretch(metrics.left, metrics.viewWidth, zoom, std::max(metrics.width, metrics.viewWidth), tile.x, tile.width);
    Stretch(metrics.top, metrics.viewHeight, zoom, std::max(metrics.height, metrics.viewHeight), tile.y, tile.height);
    return tile;
}

Tile AreaTile(const Area& area, const Metrics& metrics, const Display& display)
{
    const double zoom = Usable(display.zoom);
    Tile tile;
    Stretch(area.x, area.width, zoom, metrics.width, tile.x, tile.width);
    Stretch(area.y, area.height, zoom, std::max(metrics.height, metrics.viewHeight), tile.y, tile.height);
    return tile;
}

Plan PlanFullPage(const Metrics& metrics, const Display& display, const Limits& limits)
{
    Plan plan;
    const double zoom = Usable(display.zoom), scale = Usable(display.scale);
    int left = 0, width = 0, top = 0, height = 0;
    Stretch(0, metrics.width, zoom, metrics.width, left, width);
    Stretch(0, metrics.height, zoom, metrics.height, top, height);
    if (width <= 0 || height <= 0 || limits.side <= 0) return plan;
    // Wider than any picture can be: the left part.
    width = std::min(width, std::max(1, static_cast<int>(limits.side / scale)));
    plan.pixelWidth = static_cast<int>(std::lround(width * scale));
    const double rows = std::min<double>(limits.side, static_cast<double>(limits.pixels) / plan.pixelWidth);
    // Whole hundreds of points, so that tiles meet at whole pixels at every
    // scale that is a whole percentage.
    const int step = std::max(1, static_cast<int>(limits.tilePixels / scale / 100)) * 100;
    int all = height;
    if (std::lround(height * scale) > rows) {
        plan.tooTall = true;
        all = static_cast<int>(rows / scale);
        if (all > step) all -= all % step;
        if (all < 1) return plan;
        plan.percent = std::clamp(static_cast<int>(100. * all / height), 1, 99);
    }
    plan.pixelHeight = static_cast<int>(std::lround(all * scale));
    for (int y = 0; y < all; y += step)
        plan.tiles.push_back({ 0, y, width, std::min(step, all - y), static_cast<int>(std::lround(y * scale)) });
    return plan;
}

std::string Message(const Plan& plan)
{
    if (plan.tiles.empty()) return "This page cannot be captured.";
    if (!plan.tooTall) return { };
    return "This page is too tall to capture whole. Capture its first " + std::to_string(plan.percent) + " %?";
}

Area ParseArea(std::string_view text)
{
    Area area;
    if (text.size() > 4096) return area;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return area;
    const auto state = pagescript::Text(json, "state", 16);
    if (state == "picking") area.state = Area::State::Picking;
    if (state != "taken") return area;
    area.x = std::max(0., pagescript::Number(json, "x"));
    area.y = std::max(0., pagescript::Number(json, "y"));
    area.width = pagescript::Number(json, "width");
    area.height = pagescript::Number(json, "height");
    if (area.width >= 1 && area.height >= 1 && area.width < 1e6 && area.height < 1e6 && area.x < 1e8 && area.y < 1e8) area.state = Area::State::Taken;
    return area;
}

std::string FileName(std::string_view title, std::string_view url, const std::tm& local)
{
    char when[40];
    std::snprintf(when, sizeof(when), "%04d-%02d-%02d at %02d.%02d.%02d.png", (local.tm_year + 1900) % 10000, (local.tm_mon + 1) % 100, local.tm_mday % 100,
        local.tm_hour % 100, local.tm_min % 100, local.tm_sec % 100);
    auto clean = [](std::string_view text) {
        std::string name;
        // Invalid UTF-8 becomes U+FFFD, as in the pages' own text.
        const std::string valid = nlohmann::json::parse(nlohmann::json(text).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace)).get<std::string>();
        for (size_t i = 0; i < valid.size(); ++i) {
            const auto byte = static_cast<unsigned char>(valid[i]);
            // Direction marks and other invisible characters: U+200B-U+200F,
            // U+2028-U+202E, U+2060-U+206F, U+FEFF.
            if (byte == 0xe2 && i + 2 < valid.size()) {
                const auto second = static_cast<unsigned char>(valid[i + 1]), third = static_cast<unsigned char>(valid[i + 2]);
                if ((second == 0x80 && ((third >= 0x8b && third <= 0x8f) || (third >= 0xa8 && third <= 0xae))) || (second == 0x81 && third >= 0xa0 && third <= 0xaf)) {
                    i += 2;
                    continue;
                }
            }
            if (valid.compare(i, 3, "\xef\xbb\xbf") == 0) { i += 2; continue; }
            const bool unusable = byte < 0x20 || byte == 0x7f || std::string_view("\\/:*?\"<>|").find(valid[i]) != std::string_view::npos;
            const char put = unusable ? ' ' : valid[i];
            if (put == ' ' && (name.empty() || name.back() == ' ')) continue;
            name += put;
        }
        name = pagescript::Clipped(name, 110);
        name.erase(0, std::min(name.size(), name.find_first_not_of(". ")));
        while (!name.empty() && (name.back() == ' ' || name.back() == '.')) name.pop_back();
        return name;
    };
    std::string name = clean(title);
    if (name.empty() && (url.starts_with("http://") || url.starts_with("https://"))) name = clean(AddressHost(url));
    if (name.empty()) name = "Page";
    return name + " " + when;
}

} // namespace summit::pagecapture
