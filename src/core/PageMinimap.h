#pragma once

// Evaluate in a persistent isolated world of the top frame on navigation
// and on preference changes. No bridge, page copies, or network requests.
// Keep only a small canvas for the duration of a scroll. The viewport is a
// separate layer so moving it does not require drawing the page again.
namespace summit::minimap {

inline constexpr const char* kWorldName = "summit-page-minimap";
inline constexpr const char* kStopScript = "globalThis.summitPageMinimap?.stop()";
inline constexpr const char* kScript = R"js((() => {
if (window !== top || globalThis.summitPageMinimap || !(document instanceof HTMLDocument)) return;
const events = new AbortController();
const options = { signal: events.signal, passive: true };
let host, marker, source, size, target, frame, drawing, timer;

function hide() {
  clearTimeout(timer);
  cancelAnimationFrame(frame);
  cancelAnimationFrame(drawing);
  frame = drawing = 0;
  host?.remove();
  host = marker = source = target = null;
}

function stop() {
  hide();
  events.abort();
  delete globalThis.summitPageMinimap;
}

// Sample the whole document, including its end on very long pages. Read
// layout in short batches. Draw text by its line boxes, never its contents.
function paint(canvas, root, width, height, page) {
  const ctx = canvas.getContext('2d');
  if (!ctx) return;
  ctx.scale(canvas.width / width, canvas.height / height);
  ctx.fillStyle = getComputedStyle(document.documentElement).backgroundColor;
  ctx.fillRect(0, 0, width, height);
  const content = page && document.body ? document.body : root;
  const nodes = content.getElementsByTagName('*');
  const count = Math.min(nodes.length, 4000);
  const step = count > 1 ? (nodes.length - 1) / (count - 1) : 1;
  const range = document.createRange();
  let index = -1; // include text directly in the scrolling element
  function batch() {
    const until = performance.now() + 3;
    const box = page ? null : root.getBoundingClientRect();
    const dx = page ? scrollX : root.scrollLeft - box.left - root.clientLeft;
    const dy = page ? scrollY : root.scrollTop - box.top - root.clientTop;
    const first = index;
    while (index < count) {
      if (index > first && index > 0 && index % 64 === 0 && performance.now() >= until) {
        drawing = requestAnimationFrame(batch);
        return;
      }
      const el = index < 0 ? content : nodes[Math.round(index * step)];
      ++index;
      if (!el) return; // the document shrank during the last frame
      const r = el.getBoundingClientRect();
      if (!r.width || !r.height) continue;
      const style = getComputedStyle(el);
      if (style.position === 'fixed' || style.visibility !== 'visible' || style.opacity === '0') continue;
      const x = r.left + dx, y = r.top + dy;
      if (el instanceof HTMLImageElement && el.complete && el.naturalWidth) {
        try { ctx.drawImage(el, x, y, r.width, r.height); } catch { }
        continue;
      }
      ctx.fillStyle = style.backgroundColor;
      ctx.fillRect(x, y, r.width, r.height);
      if (/^(VIDEO|IFRAME|CANVAS|svg)$/.test(el.tagName)) {
        ctx.fillStyle = '#8293a6';
        ctx.fillRect(x, y, r.width, r.height);
        continue;
      }
      ctx.fillStyle = style.color;
      ctx.globalAlpha = .68;
      let children = 0;
      for (let node = el.firstChild; node && children++ < 64; node = node.nextSibling) {
        if (node.nodeType !== Node.TEXT_NODE || !node.length) continue;
        range.selectNodeContents(node);
        const lines = range.getClientRects();
        const stride = Math.max(1, Math.ceil(lines.length / 256));
        for (let i = 0; i < lines.length; i += stride) {
          const line = lines[i];
          ctx.fillRect(line.left + dx, line.top + dy + line.height * .2, line.width, line.height * .6);
        }
      }
      ctx.globalAlpha = 1;
    }
  }
  batch();
}

function show() {
  frame = 0;
  const page = target === document || target === document.scrollingElement;
  const root = page ? document.scrollingElement : target;
  if (!root?.isConnected || document.hidden || document.fullscreenElement) return hide();
  const view = root.clientHeight;
  const height = root.scrollHeight, width = root.scrollWidth;
  if (view < 80 || width < 1 || height <= view) return hide();
  const key = [width, height, innerWidth, innerHeight].join('/');
  const w = Math.min(128, Math.round(innerWidth * .14));
  const h = Math.min(720, Math.round(innerHeight * .8), Math.ceil(w * height / Math.min(width, innerWidth)));
  if (!host?.isConnected || source !== root || size !== key) {
    cancelAnimationFrame(drawing);
    host?.remove();
    source = root;
    size = key;
    host = document.createElement('div');
    host.setAttribute('aria-hidden', 'true');
    host.inert = true;
    host.style.cssText = 'all:initial!important;position:fixed!important;right:16px!important;top:50%!important;' +
      'transform:translateY(-50%)!important;z-index:2147483647!important;pointer-events:none!important;' +
      'overflow:hidden!important;border-radius:5px!important;background:white!important;' +
      'box-shadow:0 0 0 1px #0004,0 2px 12px #0004!important;width:' + w + 'px!important;height:' + h + 'px!important';
    const shadow = host.attachShadow({mode:'closed'});
    const canvas = document.createElement('canvas');
    canvas.width = w * 2;
    canvas.height = h * 2;
    canvas.style.cssText = 'display:block;width:100%;height:100%';
    marker = document.createElement('div');
    marker.style.cssText = 'position:absolute;inset:0 0 auto;box-sizing:border-box;border:2px solid #1475eb;' +
      'background:#1475eb24;box-shadow:inset 0 0 0 1px #fffc,0 0 0 1px #fffc';
    shadow.append(canvas, marker);
    paint(canvas, root, width, height, page);
    document.documentElement.append(host);
  }
  // Keep the outline visible even on a page hundreds of screens tall.
  const span = Math.min(h, Math.max(6, h * view / height));
  const position = Math.max(0, Math.min(1, (page ? scrollY : root.scrollTop) / (height - view)));
  marker.style.height = span + 'px';
  marker.style.transform = 'translateY(' + position * (h - span) + 'px)';
  clearTimeout(timer);
  timer = setTimeout(hide, 1100);
}

document.addEventListener('scroll', event => {
  if (!event.isTrusted) return;
  const el = event.target;
  // A full-page scroll container, but not a small list inside the page.
  if (el !== document && (!(el instanceof Element) || el.clientWidth * el.clientHeight < innerWidth * innerHeight * .6)) return;
  target = el;
  if (!frame) frame = requestAnimationFrame(show);
}, { ...options, capture: true });
window.addEventListener('resize', hide, options);
document.addEventListener('visibilitychange', hide, options);
window.addEventListener('beforeprint', hide, options);
window.addEventListener('pagehide', stop, options);
globalThis.summitPageMinimap = { stop };
})())js";

} // namespace summit::minimap
