#include "SinceLastVisit.h"

#include <string>

namespace summit::sincelastvisit {
namespace {
// How the page's text is split into blocks and hashed: the same for the
// page script and Track Changes, so that their hashes compare.
const char* const kBlocks = R"js(
// ------------------------------------------------------------------ blocks
// Text is grouped by its nearest block: a paragraph, list item, table row,
// heading... (a table cell's text goes with its row). Navigation, banners,
// controls, hidden content, live regions and editable areas are left out.
const BLOCKS = new Set(['p', 'li', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'blockquote', 'pre', 'tr', 'dt', 'dd', 'figcaption',
  'caption', 'summary', 'article', 'section', 'div', 'main', 'aside', 'header', 'footer', 'table', 'ul', 'ol', 'dl', 'body',
  'fieldset', 'details', 'legend', 'address', 'figure', 'form', 'dialog', 'center', 'hgroup', 'search']);
const SKIP = new Set(['script', 'style', 'noscript', 'template', 'textarea', 'select', 'option', 'button', 'svg', 'math', 'iframe',
  'canvas', 'video', 'audio', 'object', 'embed', 'nav', 'input']);
// This script's own element. Nothing in the page carries Summit's name (#789).
const own = new WeakSet();
const SKIP_ROLES = new Set(['navigation', 'banner', 'contentinfo', 'search', 'menu', 'menubar', 'toolbar', 'tablist', 'timer',
  'marquee', 'status', 'alert', 'log', 'progressbar', 'slider', 'tooltip', 'dialog', 'alertdialog']);
const skipped = (element) => {
  const name = element.localName;
  if (SKIP.has(name) || element.hidden || own.has(element)) return true;
  if (element.getAttribute('aria-hidden') === 'true' || element.hasAttribute('aria-live') || element.hasAttribute('contenteditable')) return true;
  const role = element.getAttribute('role');
  if (role && SKIP_ROLES.has(role)) return true;
  // The site's own header and footer; an article's are part of it.
  if ((name === 'header' || name === 'footer') && !element.parentElement?.closest('article, main, section, [role=main]')) return true;
  return false;
};
const blockOf = (element) => {
  for (let at = element; at; at = at.parentElement) if (BLOCKS.has(at.localName)) return at;
  const root = element.getRootNode();
  return root && root.host ? blockOf(root.host) : null;
};

// Numbers that change by themselves (counts, scores, times) do not make a
// block new; amounts of money do. "3 hours ago", "5m" and dates as well.
const CURRENCY = /(?:[$€£¥₹₩₽¢₺₪₫฿]|\b(?:usd|eur|gbp|aud|cad|nzd|jpy|chf|cny|inr|sek|nok|dkk|pln|brl|mxn|zar|krw)\b)\s?\d[\d.,]*|\d[\d.,]*\s?(?:[$€£¥₹₩₽¢]|\bkr\b|zł|\b(?:usd|eur|gbp|aud|cad|nzd|jpy|chf|cny|inr|sek|nok|dkk|pln|brl|mxn|zar|krw)\b)/g;
const plain = (text) => text
  .replace(/(?:\d+|an?|one)\s*[a-z]+\s+ago\b|\bjust now\b|\byesterday\b|\btoday\b|\btomorrow\b/g, '~')
  .replace(/\d[\d.,:]*/g, '#')
  .replace(/#\s?(?:[smhdwy]|mo|mos|yr|yrs|hr|hrs|min|mins|sec|secs)\b/g, '#');
const normalise = (text) => {
  text = text.toLowerCase().replace(/\s+/g, ' ').trim();
  let out = '', last = 0;
  CURRENCY.lastIndex = 0;
  for (let match; (match = CURRENCY.exec(text));) {
    out += plain(text.slice(last, match.index)) + match[0].replace(/\s/g, '');
    last = match.index + match[0].length;
  }
  return (out + plain(text.slice(last))).replace(/\s+/g, ' ').trim();
};
// cyrb53 (public domain): 53 bits, as a JavaScript number.
const hash53 = (text) => {
  let h1 = 0xdeadbeef, h2 = 0x41c6ce57;
  for (let i = 0; i < text.length; i++) {
    const c = text.charCodeAt(i);
    h1 = Math.imul(h1 ^ c, 2654435761);
    h2 = Math.imul(h2 ^ c, 1597334677);
  }
  h1 = Math.imul(h1 ^ (h1 >>> 16), 2246822507) ^ Math.imul(h2 ^ (h2 >>> 13), 3266489909);
  h2 = Math.imul(h2 ^ (h2 >>> 16), 2246822507) ^ Math.imul(h1 ^ (h1 >>> 13), 3266489909);
  return 4294967296 * (2097151 & h2) + (h1 >>> 0);
};
const LETTERS = /\p{L}/gu;
const MAX_BLOCKS = 6000;
// A block's text and hash from the last scan: most blocks are unchanged at
// the next one.
const memo = new WeakMap();
// The page's blocks in document order, into out: {element, nodes, hash}. A
// generator: it yields every so often, so the page script can give the page
// the main thread back, while Track Changes runs it through at once.
function* scanBlocks(out) {
  const found = new Map();
  const order = [];
  const cache = new Map();
  let texts = 0;
  function* walk(root) {
    const walker = document.createTreeWalker(root, NodeFilter.SHOW_ELEMENT | NodeFilter.SHOW_TEXT, {
      acceptNode: (node) => node.nodeType === 1 && skipped(node) ? NodeFilter.FILTER_REJECT : NodeFilter.FILTER_ACCEPT,
    });
    let count = 0;
    for (let node; (node = walker.nextNode()) && order.length < MAX_BLOCKS && texts < 200000;) {
      if ((++count & 255) === 0) yield;
      if (node.nodeType === 1) {
        if (node.shadowRoot) yield* walk(node.shadowRoot);
        continue;
      }
      const value = node.nodeValue;
      if (!value || !/\S/.test(value)) continue;
      texts++;
      const parent = node.parentElement;
      if (!parent) continue;
      let block = cache.get(parent);
      if (block === undefined) cache.set(parent, block = blockOf(parent));
      if (!block) continue;
      let entry = found.get(block);
      if (!entry) {
        found.set(block, entry = { element: block, nodes: [], parts: [] });
        order.push(entry);
      }
      entry.nodes.push(node);
      entry.parts.push(value);
    }
  }
  if (document.body) yield* walk(document.body);
  for (let index = 0; index < order.length; index++) {
    if ((index & 63) === 0) yield;
    const entry = order[index];
    const raw = entry.parts.join(' ').slice(0, 20000);
    let known = memo.get(entry.element);
    if (!known || known.raw !== raw) {
      const text = normalise(raw);
      known = { raw, hash: (text.match(LETTERS) || []).length < 3 ? null : hash53(text) };
      memo.set(entry.element, known);
    }
    if (known.hash !== null) out.push({ element: entry.element, nodes: entry.nodes, hash: known.hash });
  }
}
)js";

// Kept to what WebKit gives every port: no page API is replaced, nothing is
// put in the page's world, and the page's DOM gets one element (the closed
// shadow root that shows the counter and the marks) only while there is
// something to show. The tint uses the CSS Custom Highlight API, so the
// page's own elements are never changed. Pages that are not tracked are not
// read at all.
const char* const kPage = R"js(
// Gives the page the main thread back every few milliseconds.
const scan = async () => {
  const out = [];
  const steps = scanBlocks(out);
  let until = performance.now() + 8;
  while (!steps.next().done) {
    if (performance.now() < until) continue;
    await new Promise((resolve) => setTimeout(resolve, 0));
    until = performance.now() + 8;
  }
  return out;
};
const shown = (element) => {
  if (!element.isConnected) return false;
  if (element.checkVisibility) return element.checkVisibility({ visibilityProperty: true });
  return element.getClientRects().length > 0;
};

// -------------------------------------------------------------------- view
const reduceMotion = () => window.matchMedia && matchMedia('(prefers-reduced-motion: reduce)').matches;
const highlights = typeof Highlight === 'function' && window.CSS && CSS.highlights;
const TINT = 'new-text', CURRENT = 'new-text-current';
let pageSheet = null;
const tintRules = () => {
  if (!highlights || !document.adoptedStyleSheets) return;
  if (!pageSheet) {
    pageSheet = new CSSStyleSheet();
    pageSheet.replaceSync(`::highlight(${TINT}) { background-color: rgba(255, 196, 0, 0.30); }
::highlight(${CURRENT}) { background-color: rgba(255, 166, 0, 0.62); }`);
  }
  // A page that sets its own list drops ours: put it back.
  if (!document.adoptedStyleSheets.includes(pageSheet)) document.adoptedStyleSheets = [...document.adoptedStyleSheets, pageSheet];
};
const rangesOf = (block) => block.nodes.filter((node) => node.isConnected).map((node) => {
  const range = document.createRange();
  range.selectNodeContents(node);
  return range;
});

const highlightOf = (blocks) => {
  const highlight = new Highlight();
  for (const block of blocks) for (const range of rangesOf(block)) highlight.add(range);
  return highlight;
};

const describe = (since) => {
  const minutes = (Date.now() - since) / 60000;
  const relative = window.Intl && Intl.RelativeTimeFormat ? new Intl.RelativeTimeFormat('en', { numeric: 'auto' }) : null;
  if (relative && minutes < 60) return relative.format(-Math.max(1, Math.round(minutes)), 'minute');
  if (relative && minutes < 36 * 60) return relative.format(-Math.round(minutes / 60), 'hour');
  if (relative && minutes < 7 * 24 * 60) return relative.format(-Math.round(minutes / 1440), 'day');
  const date = new Date(since);
  return 'on ' + date.toLocaleDateString('en', { month: 'short', day: 'numeric',
    year: date.getFullYear() === new Date().getFullYear() ? undefined : 'numeric' });
};

const STYLE = `
:host { all: initial; }
.pill { position: absolute; right: 18px; bottom: 18px; pointer-events: auto; display: flex; align-items: center; gap: 2px;
  max-width: calc(100vw - 36px); box-sizing: border-box; padding: 4px 4px 4px 12px; border-radius: 18px;
  background: rgba(32, 33, 36, 0.94); color: #f4f4f4; font: 13px/1.3 system-ui, -apple-system, "Noto Sans", sans-serif;
  box-shadow: 0 2px 10px rgba(0, 0, 0, 0.35); user-select: none; transition: opacity 0.2s, transform 0.2s; }
.pill.hidden { opacity: 0; transform: translateY(8px); pointer-events: none; }
.dot { width: 9px; height: 9px; border-radius: 50%; background: #ffbf1f; flex: none; margin-right: 8px; }
.label { display: flex; flex-direction: column; margin-right: 6px; min-width: 0; cursor: pointer; }
.title { font-weight: 600; white-space: nowrap; }
.since { opacity: 0.75; font-size: 11.5px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
button { all: unset; box-sizing: border-box; min-width: 28px; height: 28px; padding: 0 7px; border-radius: 14px; cursor: pointer;
  display: inline-flex; align-items: center; justify-content: center; font: inherit; color: inherit; }
button:hover { background: rgba(255, 255, 255, 0.14); }
button:focus-visible { outline: 2px solid #8ab4ff; outline-offset: -2px; }
.position { font-size: 12px; opacity: 0.8; min-width: 38px; text-align: center; white-space: nowrap; }
.position[hidden] { display: none; }
.actions { display: flex; gap: 2px; }
.keep { background: rgba(255, 191, 31, 0.22); }
.keep:hover { background: rgba(255, 191, 31, 0.36); }
.collapsed .label .since, .collapsed .nav, .collapsed .actions, .quiet .nav, .quiet .keep { display: none; }
.ticks { position: absolute; right: 0; bottom: 0; pointer-events: none; }
.tick { position: absolute; right: 0; height: 3px; background: rgba(255, 180, 0, 0.9); border-radius: 1px; }
.flash { position: absolute; pointer-events: none; border: 2px solid rgba(255, 166, 0, 0.95); border-radius: 4px; transition: opacity 0.6s; }
@media (max-width: 600px) { .pill { left: 12px; right: 12px; bottom: calc(12px + env(safe-area-inset-bottom)); justify-content: space-between; }
  .pill:not(.collapsed) { flex-wrap: wrap; row-gap: 2px; }
  .pill:not(.collapsed) .actions { order: 1; flex-basis: 100%; justify-content: flex-end; }
  .pill.collapsed { left: auto; } }
@media (prefers-reduced-motion: reduce) { .pill, .flash { transition: none; } }
`;

let view = null;
const element = (name, className, text) => {
  const made = document.createElement(name);
  if (className) made.className = className;
  if (text !== undefined) made.textContent = text;
  return made;
};
const button = (text, label, action) => {
  const made = element('button', null, text);
  made.type = 'button';
  made.setAttribute('aria-label', label);
  made.title = label;
  made.addEventListener('click', (event) => {
    event.preventDefault();
    event.stopPropagation();
    if (event.isTrusted) action();
  });
  return made;
};
const makeView = () => {
  const host = element('div');
  own.add(host);
  // A line along the bottom of the window that what it shows hangs above:
  // Android's engine lifts fixed elements anchored to the bottom above its
  // toolbars (setObscuredBottom), but not fixed ones inside one that fills
  // the window.
  host.style.cssText = 'all:initial !important;position:fixed !important;left:0 !important;right:0 !important;bottom:0 !important;'
    + 'height:0 !important;overflow:visible !important;pointer-events:none !important;z-index:2147483647 !important;'
    + 'display:block !important;contain:layout style !important';
  const root = host.attachShadow({ mode: 'closed' });
  if (root.adoptedStyleSheets !== undefined && window.CSSStyleSheet) {
    const sheet = new CSSStyleSheet();
    sheet.replaceSync(STYLE);
    root.adoptedStyleSheets = [sheet];
  } else {
    root.append(element('style', null, STYLE));
  }
  const ticks = element('div', 'ticks');
  const pill = element('div', 'pill hidden');
  pill.setAttribute('role', 'region');
  pill.setAttribute('aria-label', 'Since Last Visit');
  const label = element('div', 'label');
  const title = element('span', 'title');
  const since = element('span', 'since');
  label.append(title, since);
  const position = element('span', 'position nav');
  const previous = button('↑', 'Previous change', () => step(-1));
  const next = button('↓', 'Next change', () => step(1));
  previous.classList.add('nav');
  next.classList.add('nav');
  // Keep Tracking: these changes count as seen, the next visit shows what
  // changes from now on. Stop Tracking: the page is forgotten.
  const actions = element('span', 'actions');
  const keep = button('Keep Tracking', 'Keep tracking: mark these changes as seen', () => keepTracking());
  keep.classList.add('keep');
  actions.append(keep, button('Stop Tracking', 'Stop tracking changes on this page', () => stopTracking()));
  const close = button('✕', 'Hide until the next visit', () => teardown(false));
  const live = element('span');
  live.setAttribute('aria-live', 'polite');
  live.style.cssText = 'position:absolute;width:1px;height:1px;overflow:hidden;clip-path:inset(50%)';
  pill.append(element('span', 'dot'), label, previous, position, next, actions, close, live);
  label.addEventListener('click', (event) => {
    if (!event.isTrusted) return;
    if (pill.classList.contains('collapsed')) expand(); else step(1);
  });
  // Not on hover: the pill grows to the left as it expands, which would move
  // its buttons under the pointer. A click on the count, or the keyboard's
  // focus (the close button, which stays in place), opens it.
  pill.addEventListener('focusin', () => expand());
  pill.addEventListener('keydown', (event) => {
    if (event.key === 'ArrowDown' || event.key === 'ArrowRight') { event.preventDefault(); step(1); }
    else if (event.key === 'ArrowUp' || event.key === 'ArrowLeft') { event.preventDefault(); step(-1); }
    else if (event.key === 'Escape') { event.preventDefault(); teardown(false); }
  });
  root.append(ticks, pill);
  return { host, root, ticks, pill, title, since, position, live, collapseTimer: 0 };
};
const attach = () => {
  if (!view) view = makeView();
  if (!view.host.isConnected) document.documentElement.append(view.host);
};
const expand = () => {
  if (!view) return;
  view.pill.classList.remove('collapsed');
  clearTimeout(view.collapseTimer);
  view.collapseTimer = setTimeout(() => {
    if (view && !view.pill.matches(':hover') && !view.pill.contains(view.root.activeElement)) view.pill.classList.add('collapsed');
  }, 9000);
};
// ------------------------------------------------------------------- state
// One page visit: its blocks, what is marked, the visit compared with.
let visit = null;
let watcher = null;
let stopped = false;
const resetVisit = () => { visit = { url: pageURL(), since: 0, style: 'tint', blocks: [], marked: [], current: -1, initial: new WeakSet(), mostlyNew: false, unchanged: false }; };

const paint = () => {
  if (!visit) return;
  const marked = visit.marked;
  if (highlights) {
    if (visit.style === 'tint' && marked.length && !visit.mostlyNew) {
      tintRules();
      CSS.highlights.set(TINT, highlightOf(marked));
    } else {
      CSS.highlights.delete(TINT);
    }
    const current = marked[visit.current];
    if (current) { tintRules(); CSS.highlights.set(CURRENT, highlightOf([current])); }
    else CSS.highlights.delete(CURRENT);
  }
  // A tracked page with nothing new says so for a moment.
  const quiet = !marked.length && !visit.mostlyNew;
  if (quiet && !visit.unchanged) {
    if (view) { view.pill.classList.add('hidden'); view.ticks.replaceChildren(); }
    return;
  }
  attach();
  const count = marked.length;
  view.pill.classList.toggle('quiet', quiet);
  view.title.textContent = quiet ? 'No changes' : visit.mostlyNew ? 'Mostly new' : count === 1 ? '1 change' : `${count} changes`;
  view.since.textContent = 'since your visit ' + describe(visit.since);
  view.pill.querySelectorAll('.nav').forEach((part) => { part.style.display = visit.mostlyNew ? 'none' : ''; });
  view.position.textContent = visit.current >= 0 ? `${visit.current + 1} of ${count}` : '';
  view.position.hidden = visit.current < 0;
  view.pill.classList.remove('hidden');
  placeTicks();
};
const placeTicks = () => {
  if (!view || !visit) return;
  view.ticks.replaceChildren();
  if (visit.style === 'count' || visit.mostlyNew || !visit.marked.length) return;
  const scrolling = document.scrollingElement || document.documentElement;
  const height = Math.max(scrolling.scrollHeight, 1);
  // From the top of the window to what toolbars over the page leave of it.
  const track = Math.round(view.host.getBoundingClientRect().top) || window.innerHeight;
  view.ticks.style.height = track + 'px';
  // Over the scroll bar, or a thin strip where it overlays the page.
  const bar = Math.max(window.innerWidth - document.documentElement.clientWidth, 6);
  view.ticks.style.width = bar + 'px';
  const rows = new Set();
  for (const block of visit.marked) {
    const rect = block.element.getBoundingClientRect();
    const top = Math.round(((rect.top + window.scrollY) / height) * (track - 4));
    if (rows.has(top) || top < 0) continue;
    rows.add(top);
    const tick = element('div', 'tick');
    tick.style.top = top + 'px';
    tick.style.width = bar + 'px';
    view.ticks.append(tick);
    if (rows.size > 400) break;
  }
};
// Once a scroll it started is over (at once when nothing scrolls).
const afterScroll = (callback) => {
  let done = false, scrolled = false;
  const finish = () => {
    if (done) return;
    done = true;
    window.removeEventListener('scroll', moved, true);
    window.removeEventListener('scrollend', finish, true);
    callback();
  };
  const moved = () => { scrolled = true; };
  window.addEventListener('scroll', moved, true);
  window.addEventListener('scrollend', finish, true);
  setTimeout(() => { if (!scrolled) finish(); }, 120);
  setTimeout(finish, 1200);
};
const flash = (block) => {
  if (!view) return;
  afterScroll(() => {
    const rect = block.element.getBoundingClientRect();
    if (!view || !rect.width || !rect.height) return;
    const box = element('div', 'flash');
    const base = view.host.getBoundingClientRect();
    Object.assign(box.style, { left: rect.left - base.left - 4 + 'px', top: rect.top - base.top - 4 + 'px', width: rect.width + 8 + 'px', height: rect.height + 8 + 'px' });
    view.root.append(box);
    setTimeout(() => { box.style.opacity = '0'; }, 900);
    setTimeout(() => box.remove(), 1600);
  });
};
const step = (direction) => {
  if (!visit || !visit.marked.length) return;
  const count = visit.marked.length;
  if (visit.current < 0) {
    // From the first change below the top of the window (or above it, going back).
    const below = visit.marked.findIndex((block) => block.element.getBoundingClientRect().top > 8);
    visit.current = direction > 0 ? (below < 0 ? 0 : below) : ((below < 0 ? count : below) - 1 + count) % count;
  } else {
    visit.current = (visit.current + direction + count) % count;
  }
  const block = visit.marked[visit.current];
  block.element.scrollIntoView({ block: 'center', behavior: reduceMotion() ? 'auto' : 'smooth' });
  paint();
  flash(block);
  if (view) view.live.textContent = `Change ${visit.current + 1} of ${count}`;
  expand();
};
const keepTracking = () => {
  if (!visit) return;
  const hashes = visit.blocks.map((block) => block.hash);
  send({ type: 'seen', url: visit.url, hashes });
  visit.marked = [];
  visit.mostlyNew = false;
  visit.unchanged = false;
  visit.current = -1;
  visit.since = Date.now();
  paint();
};
const stopTracking = () => {
  send({ type: 'untrack', url: visit ? visit.url : pageURL() });
  teardown(true);
};
const teardown = (stop) => {
  if (highlights) { CSS.highlights.delete(TINT); CSS.highlights.delete(CURRENT); }
  if (pageSheet && document.adoptedStyleSheets) document.adoptedStyleSheets = document.adoptedStyleSheets.filter((sheet) => sheet !== pageSheet);
  if (view) { view.host.remove(); clearTimeout(view.collapseTimer); }
  view = null;
  if (visit) { visit.marked = []; visit.hidden = true; }
  if (stop) {
    stopped = true;
    if (watcher) { watcher.disconnect(); watcher = null; }
  }
};

// What the browser answered for the blocks of a report.
const apply = (blocks, reply, first) => {
  if (!visit || visit.hidden) return;
  visit.blocks = blocks;
  visit.style = reply.style || 'tint';
  if (first) {
    visit.since = reply.since || 0;
    for (const block of blocks) visit.initial.add(block.element);
  }
  if (!visit.since) { visit.marked = []; paint(); return; }
  const fresh = new Set(reply.fresh || []);
  // Content that came later (more of a feed, say) is new only between
  // blocks the last visit had: further on, the last visit may simply not
  // have loaded it.
  let lastKnown = -1;
  blocks.forEach((block, index) => { if (!fresh.has(index)) lastKnown = index; });
  const before = visit.marked[visit.current];
  const visible = [];
  const marked = [];
  blocks.forEach((block, index) => {
    if (!shown(block.element)) return;
    visible.push(block);
    if (fresh.has(index) && (visit.initial.has(block.element) || index < lastKnown)) marked.push(block);
  });
  if (first) visit.mostlyNew = reply.known > 0 && marked.length >= 8 && marked.length > 0.6 * visible.length;
  if (first) visit.unchanged = !marked.length;
  else if (marked.length) visit.unchanged = false;
  visit.marked = marked;
  visit.current = before ? marked.indexOf(before) : -1;
  paint();
  if (first && view) {
    view.live.textContent = !marked.length ? 'No changes since your last visit'
      : visit.mostlyNew ? 'Most of this page is new since your last visit'
      : `${marked.length} ${marked.length === 1 ? 'change' : 'changes'} since your last visit`;
    expand();
  }
  // "No changes" goes away by itself.
  if (first && visit.unchanged) {
    setTimeout(() => {
      if (!visit || !visit.unchanged || !view || view.pill.matches(':hover') || view.pill.contains(view.root.activeElement)) return;
      visit.unchanged = false;
      paint();
    }, 5000);
  }
};

// --------------------------------------------------------------- lifecycle
const delay = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
const visible = () => document.visibilityState === 'visible' ? Promise.resolve() : new Promise((resolve) => {
  const check = () => {
    if (document.visibilityState !== 'visible') return;
    document.removeEventListener('visibilitychange', check);
    resolve();
  };
  document.addEventListener('visibilitychange', check);
});
const loaded = () => document.readyState === 'complete' ? Promise.resolve()
  : Promise.race([new Promise((resolve) => window.addEventListener('load', resolve, { once: true })), delay(8000)]);
const ready = () => document.readyState !== 'loading' ? Promise.resolve()
  : new Promise((resolve) => document.addEventListener('DOMContentLoaded', resolve, { once: true }));
// Until the page stops changing for a moment (at most a few seconds).
const settled = () => new Promise((resolve) => {
  const started = performance.now();
  let timer = 0;
  const done = () => { observer.disconnect(); clearTimeout(timer); resolve(); };
  const observer = new MutationObserver(() => {
    clearTimeout(timer);
    if (performance.now() - started > 4000) done(); else timer = setTimeout(done, 700);
  });
  observer.observe(document.documentElement, { childList: true, subtree: true, characterData: true });
  timer = setTimeout(done, 700);
});

let generation = 0;
const report = async (first) => {
  if (stopped || !visit) return;
  const own = generation;
  const blocks = await scan();
  if (own !== generation) return;
  const reply = await send({ type: 'visit', first, url: visit.url, hashes: blocks.map((block) => block.hash) });
  if (own !== generation) return;
  // No longer tracked (Stop Tracking elsewhere, or cleared): nothing to show.
  if (!reply.on || !reply.tracked) { teardown(true); return; }
  apply(blocks, reply, first);
};
const start = async () => {
  const own = ++generation;
  resetVisit();
  stopped = false;
  const hello = await send({ type: 'hello', url: pageURL() });
  if (own !== generation) return;
  // Off (private tabs, or the feature off): nothing more, ever.
  if (!hello.on) { stopped = true; return; }
  watchAddress();
  // Not tracked: the page is not read; only another address of the page's
  // own (a single-page application's) is asked about.
  if (!hello.tracked) { stopped = true; return; }
  await ready();
  await loaded();
  await visible();
  await settled();
  if (own !== generation || stopped) return;
  visit.url = pageURL();
  await report(true);
  if (own === generation && !stopped) watch();
};

// A page that changes its address itself (pushState) is another page.
let addressWatched = false;
const checkAddress = () => { if (visit && pageURL() !== visit.url) navigated(); };
const watchAddress = () => {
  if (addressWatched) return;
  addressWatched = true;
  window.addEventListener('popstate', checkAddress);
  if (window.navigation && typeof navigation.addEventListener === 'function') {
    navigation.addEventListener('navigatesuccess', checkAddress);
    return;
  }
  // Without the Navigation API: after the clicks and title changes that come
  // with such navigations (no observer of the whole page while it is not
  // tracked).
  document.addEventListener('click', () => { setTimeout(checkAddress, 50); setTimeout(checkAddress, 600); }, true);
  if (document.head) new MutationObserver(checkAddress).observe(document.head, { childList: true, subtree: true, characterData: true });
};

// Later changes of a tracked page: more content.
let rescanTimer = 0, rescanWait = 3000, rescans = 0, watchStarted = 0, layoutWatched = false;
const watch = () => {
  if (watcher) return;
  watchStarted = performance.now();
  watcher = new MutationObserver((records) => {
    if (visit && pageURL() !== visit.url) { navigated(); return; }
    if (stopped) return;
    const meaningful = records.some((record) => {
      if (view && (record.target === view.host || record.target === document.documentElement && [...record.addedNodes].includes(view.host))) return false;
      if (record.type === 'characterData') return true;
      for (const node of record.addedNodes) if (node.nodeType === 3 || (node.nodeType === 1 && (node.textContent || '').trim().length > 20)) return true;
      return false;
    });
    if (!meaningful || rescanTimer || rescans > 120 || performance.now() - watchStarted > 15 * 60 * 1000) return;
    rescanTimer = setTimeout(async () => {
      rescanTimer = 0;
      rescans++;
      const marked = visit ? visit.marked.length : 0;
      await report(false);
      // Back off while nothing new turns up.
      rescanWait = visit && visit.marked.length > marked ? 3000 : Math.min(rescanWait * 2, 60000);
    }, rescanWait);
  });
  watcher.observe(document.documentElement, { childList: true, subtree: true, characterData: true });
  if (layoutWatched) return;
  layoutWatched = true;
  window.addEventListener('resize', () => { if (visit && visit.marked.length) placeTicks(); });
  // After layout changes the marks beside the scroll bar move too.
  if (window.ResizeObserver) {
    let pending = 0;
    new ResizeObserver(() => {
      if (pending || !visit || !visit.marked.length) return;
      pending = setTimeout(() => { pending = 0; placeTicks(); }, 250);
    }).observe(document.documentElement);
  }
};
const navigated = () => {
  if (highlights) { CSS.highlights.delete(TINT); CSS.highlights.delete(CURRENT); }
  if (view) { view.pill.classList.add('hidden'); view.ticks.replaceChildren(); }
  if (watcher) { watcher.disconnect(); watcher = null; }
  clearTimeout(rescanTimer);
  rescanTimer = 0;
  rescans = 0;
  rescanWait = 3000;
  start();
};

// For a browser command (Next Change / Previous Change).
api.next = () => step(1);
api.previous = () => step(-1);
api.count = () => (visit && visit.marked.length) || 0;

start();
)js";
} // namespace

const char* PageScript()
{
    static const std::string script = std::string("(() => {")
        + R"js(
if (window.top !== window || window.__summitSinceLastVisit) return;
const handlers = window.webkit && window.webkit.messageHandlers;
const handler = handlers && handlers.summitSinceLastVisit;
if (!handler || !/^https?:$/.test(location.protocol)) return;
const api = window.__summitSinceLastVisit = {};

// ---------------------------------------------------------------- messages
const send = (message) => handler.postMessage(JSON.stringify(message)).then((reply) => {
  if (reply && typeof reply === 'object') return reply;
  try { return JSON.parse(reply || '{}') || {}; } catch (error) { return {}; }
}).catch(() => ({}));
const pageURL = () => location.href.replace(/#.*$/, '');
)js" + kBlocks + kPage + "\n})();";
    return script.c_str();
}

const char* TrackScript()
{
    // Its value is the result: no lasting effect on the page.
    static const std::string script = std::string("(() => {\n") + kBlocks + R"js(
const out = [];
if (window.top === window && /^https?:$/.test(location.protocol)) {
  const steps = scanBlocks(out);
  while (!steps.next().done);
}
return JSON.stringify({ url: location.href.replace(/#.*$/, ''), hashes: out.map((block) => block.hash) });
})())js";
    return script.c_str();
}
} // namespace summit::sincelastvisit
