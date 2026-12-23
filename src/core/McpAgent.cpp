#include "McpAgent.h"

namespace summit::mcp {
namespace {
// Shared by both scripts: the world's ref table, roles and names.
constexpr const char* kCommon = R"JS(
const A = globalThis.__summitAgent || (globalThis.__summitAgent = { next: 1, ids: new WeakMap(), els: new Map() });
const refOf = (el) => {
  let id = A.ids.get(el);
  if (!id) { id = 'e' + A.next++; A.ids.set(el, id); A.els.set(id, new WeakRef(el)); }
  return id;
};
const INPUT_ROLES = { checkbox: 'checkbox', radio: 'radio', button: 'button', submit: 'button', reset: 'button',
  image: 'button', range: 'slider', search: 'searchbox', email: 'textbox', tel: 'textbox', url: 'textbox',
  text: 'textbox', password: 'textbox', number: 'spinbutton', file: 'button', color: 'button', date: 'textbox',
  'datetime-local': 'textbox', month: 'textbox', week: 'textbox', time: 'textbox' };
const roleOf = (el) => {
  const explicit = (el.getAttribute('role') || '').trim().split(/\s+/)[0];
  if (explicit && explicit !== 'presentation' && explicit !== 'none') return explicit;
  const tag = el.localName;
  if (tag === 'a') return el.hasAttribute('href') ? 'link' : '';
  if (tag === 'button' || tag === 'summary') return 'button';
  if (tag === 'input') { const type = (el.getAttribute('type') || 'text').toLowerCase(); return type === 'hidden' ? '' : (INPUT_ROLES[type] || 'textbox'); }
  if (tag === 'select') return el.multiple || el.size > 1 ? 'listbox' : 'combobox';
  if (tag === 'textarea') return 'textbox';
  if (/^h[1-6]$/.test(tag)) return 'heading';
  if (tag === 'option') return 'option';
  if (el.isContentEditable && (!el.parentElement || !el.parentElement.isContentEditable)) return 'textbox';
  if (tag === 'iframe') return 'iframe';
  return '';
};
const clean = (text, max = 80) => { text = (text || '').replace(/\s+/g, ' ').trim(); return text.length > max ? text.slice(0, max - 1) + '…' : text; };
const byIds = (ids) => clean(ids.split(/\s+/).map((id) => { const e = document.getElementById(id); return e ? e.textContent : ''; }).join(' '));
const labelOf = (el) => {
  if (el.labels && el.labels.length) return clean([...el.labels].map((l) => l.innerText || l.textContent).join(' '));
  const wrap = el.closest && el.closest('label');
  return wrap ? clean(wrap.innerText || wrap.textContent) : '';
};
const nameOf = (el) => {
  const aria = el.getAttribute('aria-label'); if (aria && aria.trim()) return clean(aria);
  const by = el.getAttribute('aria-labelledby'); if (by) { const t = byIds(by); if (t) return t; }
  const tag = el.localName;
  if (tag === 'input' || tag === 'select' || tag === 'textarea') {
    const label = labelOf(el); if (label) return label;
    const type = (el.getAttribute('type') || '').toLowerCase();
    if (['submit', 'button', 'reset'].includes(type)) return clean(el.value || type);
    if (type === 'image') return clean(el.alt || el.value || 'image');
    return clean(el.getAttribute('placeholder') || el.title || el.name || '');
  }
  if (tag === 'img') return clean(el.alt || el.title);
  let text = clean(el.innerText || el.textContent);
  if (!text) { const img = el.querySelector && el.querySelector('img[alt], svg[aria-label]'); if (img) text = clean(img.getAttribute('alt') || img.getAttribute('aria-label')); }
  return text || clean(el.title || el.getAttribute('placeholder') || '');
};
// Fields without a usable name ("", "On", "Off"): the text beside them in
// their row (a settings page's "Region"), from the nearest ancestor that has
// text of its own outside the field, its labels and lists.
const FIELD_ROLES = new Set(['textbox', 'searchbox', 'checkbox', 'radio', 'combobox', 'listbox', 'switch', 'slider', 'spinbutton']);
const contextOf = (el) => {
  const own = [el, ...(el.labels || [])];
  let a = el.parentElement;
  for (let depth = 0; a && depth < 4; ++depth, a = a.parentElement) {
    const walker = document.createTreeWalker(a, NodeFilter.SHOW_TEXT);
    for (let node = walker.nextNode(); node; node = walker.nextNode()) {
      const parent = node.parentElement;
      if (!parent || own.some((o) => o.contains(node)) || parent.closest('select, option, script, style, button, textarea')) continue;
      const text = clean(node.textContent, 50);
      if (text.length >= 2) return text;
    }
  }
  return '';
};
const shownName = (el) => {
  const name = nameOf(el);
  if (!FIELD_ROLES.has(roleOf(el)) || (name.length > 3 && !/^(on|off|yes|no|toggle|show|hide)$/i.test(name))) return name;
  const context = contextOf(el);
  return context ? (name ? context + ': ' + name : context) : name;
};
const visible = (el) => {
  if (!el.getClientRects().length) return false;
  const style = getComputedStyle(el);
  return style.visibility !== 'hidden' && style.visibility !== 'collapse' && Number(style.opacity) !== 0;
};
const FOCUSABLE = 'a[href], button, input, select, textarea, summary, iframe, [role], [contenteditable=""], [contenteditable=true], [tabindex], [onclick], h1, h2, h3, h4, h5, h6';
const INTERACTIVE = new Set(['link', 'button', 'textbox', 'searchbox', 'checkbox', 'radio', 'combobox', 'listbox',
  'option', 'slider', 'spinbutton', 'switch', 'tab', 'menuitem', 'menuitemcheckbox', 'menuitemradio', 'treeitem', 'heading', 'iframe',
  'status', 'alert', 'dialog', 'alertdialog']);
// Listed for their text (a form's answer, an error), without a ref.
const TEXT_ONLY = new Set(['heading', 'status', 'alert']);
const walk = (root, out) => {
  for (const el of root.querySelectorAll(FOCUSABLE)) out.push(el);
  for (const host of root.querySelectorAll('*')) if (host.shadowRoot) walk(host.shadowRoot, out);
  return out;
};
const elements = () => walk(document, []).filter((el) => { const r = roleOf(el); return (INTERACTIVE.has(r) || el.hasAttribute('onclick') || el.tabIndex >= 0 && el.hasAttribute('tabindex')) && visible(el); });
)JS";
}

std::string SnapshotScript(int limit)
{
    return std::string("(() => {") + kCommon + R"JS(
const limit = )JS" + std::to_string(limit) + R"JS(;
const lines = ['# ' + clean(document.title, 120), 'url: ' + location.href];
const all = elements();
let listed = 0, skipped = 0;
for (const el of all) {
  if (listed >= limit) break;
  const role = roleOf(el) || 'generic';
  let line = '- ' + role;
  const name = shownName(el);
  if (TEXT_ONLY.has(role) && !name) { ++skipped; continue; }
  if (name) line += ' ' + JSON.stringify(name);
  if (role === 'heading') line += ' [level=' + (Number(el.localName.slice(1)) || Number(el.getAttribute('aria-level')) || 2) + ']';
  if (el.disabled || el.getAttribute('aria-disabled') === 'true') line += ' [disabled]';
  if ('checked' in el && (el.type === 'checkbox' || el.type === 'radio')) line += el.checked ? ' [checked]' : ' [unchecked]';
  else if (el.getAttribute('aria-checked')) line += ' [checked=' + el.getAttribute('aria-checked') + ']';
  if (el.getAttribute('aria-expanded')) line += ' [expanded=' + el.getAttribute('aria-expanded') + ']';
  if (el.getAttribute('aria-selected') === 'true' || el.getAttribute('aria-current')) line += ' [selected]';
  if (el.required) line += ' [required]';
  if (el.localName === 'select') { const o = el.selectedOptions && el.selectedOptions[0]; if (o) line += ' value=' + JSON.stringify(clean(o.label || o.text, 40)); }
  else if ((role === 'textbox' || role === 'searchbox' || role === 'spinbutton') && 'value' in el && el.value)
    line += ' value=' + (el.type === 'password' ? '"•••"' : JSON.stringify(clean(el.value, 40)));
  if (role === 'link') {
    const href = el.getAttribute('href') || '';
    if (href && !href.startsWith('javascript:')) {
      // Same-site addresses as paths: shorter, and what a click opens.
      let shown = href;
      try { const u = new URL(href, location.href); if (u.origin === location.origin)
        shown = u.pathname === location.pathname && u.search === location.search && u.hash ? u.hash : u.pathname + u.search + u.hash; } catch (e) { }
      line += ' -> ' + clean(shown, 60);
    }
  }
  if (!TEXT_ONLY.has(role)) line += ' [ref=' + refOf(el) + ']';
  lines.push(line);
  ++listed;
}
if (all.length > listed + skipped) lines.push('… ' + (all.length - listed - skipped) + ' more (raise limit, or act by role and name)');
return lines.join('\n');
})())JS";
}

std::string ActScript(const nlohmann::json& target, const std::string& action, const nlohmann::json& options)
{
    nlohmann::json args = options;
    args["target"] = target;
    args["action"] = action;
    return std::string("((t) => {") + kCommon + R"JS(
const want = t.target || {};
const lower = (s) => clean(s, 1000).toLowerCase();
let el = null;
if (want.ref) {
  const held = A.els.get(want.ref);
  el = held && held.deref();
  if (!el || !el.isConnected) return JSON.stringify({ error: 'ref ' + want.ref + ' is stale or unknown (the page changed): take a new snapshot' });
} else {
  const all = elements();
  const score = (el) => {
    const name = lower(shownName(el)), role = roleOf(el);
    if (want.role && role !== want.role) return 0;
    if (want.name !== undefined) { const n = lower(want.name); return name === n ? 3 : name.includes(n) ? 1 : 0; }
    if (want.label !== undefined) { const l = lower(want.label);
      const label = lower(labelOf(el) || el.getAttribute('aria-label') || el.getAttribute('placeholder') || (FIELD_ROLES.has(role) ? contextOf(el) : ''));
      return label === l ? 3 : label.includes(l) ? 1 : 0; }
    if (want.text !== undefined) { const x = lower(want.text); const text = lower(el.innerText || el.value || '');
      return text === x ? 3 : text.includes(x) ? 1 : 0; }
    return want.role ? 1 : 0;
  };
  let best = 0, count = 0;
  for (const candidate of all) { const s = score(candidate); if (s > best) { best = s; el = candidate; count = 1; } else if (s && s === best) ++count; }
  if (!el) return JSON.stringify({ error: 'no element matches ' + JSON.stringify(want) + ': take a snapshot' });
  if (count > 1 && best < 3) return JSON.stringify({ error: count + ' elements match ' + JSON.stringify(want) + ': use a ref from a snapshot' });
}
const describe = { ref: refOf(el), role: roleOf(el), name: shownName(el) };
el.scrollIntoView({ block: 'center', inline: 'center', behavior: 'instant' });
let r = el.getBoundingClientRect();
const editable = el.isContentEditable || ['input', 'textarea'].includes(el.localName);
if (t.action === 'locate') {
  // Where a real click reaches it: its middle, else a label of it (a
  // switch's input is often 1 px and clipped, its label the control); when
  // something else covers it, covered (the caller clicks it in the DOM).
  const labels = [...(el.labels || [])];
  const reaches = (x, y) => { const hit = document.elementFromPoint(x, y);
    return !!hit && (el === hit || el.contains(hit) || labels.some((l) => l.contains(hit))); };
  let x = r.left + r.width / 2, y = r.top + r.height / 2;
  if (r.width <= 2 || r.height <= 2 || !reaches(x, y)) {
    const label = labels.find((l) => visible(l) && l.getBoundingClientRect().width > 2);
    if (label) { label.scrollIntoView({ block: 'center', inline: 'center', behavior: 'instant' }); r = label.getBoundingClientRect(); x = r.left + r.width / 2; y = r.top + r.height / 2; }
    if (!reaches(x, y)) return JSON.stringify({ ok: true, ...describe, covered: true, editable });
  }
  return JSON.stringify({ ok: true, ...describe, x, y, viewportWidth: innerWidth, viewportHeight: innerHeight, editable });
}
if (el.disabled) return JSON.stringify({ error: describe.role + ' ' + JSON.stringify(describe.name) + ' is disabled' });
if (t.action === 'click') { if (el.focus) el.focus(); el.click(); return JSON.stringify({ ok: true, ...describe, method: 'dom' }); }
const setValue = (value) => {
  const proto = el.localName === 'textarea' ? HTMLTextAreaElement.prototype : el.localName === 'select' ? HTMLSelectElement.prototype : HTMLInputElement.prototype;
  Object.getOwnPropertyDescriptor(proto, 'value').set.call(el, value);
  el.dispatchEvent(new Event('input', { bubbles: true, composed: true }));
  el.dispatchEvent(new Event('change', { bubbles: true }));
};
if (t.action === 'focus') {
  el.focus();
  if (t.clear) { if ('select' in el && editable) el.select(); else if (el.isContentEditable) document.execCommand('selectAll'); }
  return JSON.stringify({ ok: true, ...describe, editable });
}
if (t.action === 'type') {
  if (!editable) return JSON.stringify({ error: describe.role + ' ' + JSON.stringify(describe.name) + ' takes no text' });
  el.focus();
  if (el.isContentEditable) { if (t.clear) document.execCommand('selectAll'); document.execCommand('insertText', false, t.text || ''); }
  else setValue((t.clear ? '' : el.value) + (t.text || ''));
  if (t.submit && el.form) { if (el.form.requestSubmit) el.form.requestSubmit(); else el.form.submit(); }
  return JSON.stringify({ ok: true, ...describe, method: 'dom', submitted: !!(t.submit && el.form) });
}
if (t.action === 'select') {
  if (el.localName !== 'select') return JSON.stringify({ error: describe.role + ' ' + JSON.stringify(describe.name) + ' is not a list' });
  const v = lower(t.value || '');
  const option = [...el.options].find((o) => lower(o.value) === v || lower(o.label || o.text) === v) || [...el.options].find((o) => lower(o.label || o.text).includes(v));
  if (!option) return JSON.stringify({ error: 'no option ' + JSON.stringify(t.value) + ' (' + [...el.options].map((o) => o.label || o.text).slice(0, 20).join(', ') + ')' });
  el.focus();
  setValue(option.value);
  return JSON.stringify({ ok: true, ...describe, selected: option.label || option.text });
}
return JSON.stringify({ error: 'unknown action ' + t.action });
})()JS" + args.dump() + ")";
}

bool HasTarget(const nlohmann::json& arguments)
{
    if (!arguments.is_object()) return false;
    for (const char* key : {"ref", "role", "name", "text", "label"})
        if (arguments.contains(key) && arguments[key].is_string() && !arguments[key].get<std::string>().empty()) return true;
    return false;
}

nlohmann::json Target(const nlohmann::json& arguments)
{
    nlohmann::json target = nlohmann::json::object();
    for (const char* key : {"ref", "role", "name", "text", "label"})
        if (arguments.contains(key) && arguments[key].is_string() && !arguments[key].get<std::string>().empty()) target[key] = arguments[key];
    return target;
}

ClickKind ClickFrom(const nlohmann::json& arguments, std::string& error)
{
    error.clear();
    ClickKind click;
    const auto text = [&arguments](const char* key) {
        return arguments.is_object() && arguments.contains(key) && arguments[key].is_string() ? arguments[key].get<std::string>() : std::string();
    };
    const std::string button = text("button");
    if (button == "right") click.button = ClickKind::Right;
    else if (button == "middle") click.button = ClickKind::Middle;
    else if (!button.empty() && button != "left") error = "Unknown button " + button + ".";
    if (arguments.is_object() && arguments.contains("count") && arguments["count"].is_number())
        click.count = static_cast<int>(std::clamp(arguments["count"].get<double>(), 1.0, 3.0));
    std::string held = text("modifiers");
    while (!held.empty()) {
        const auto plus = held.find('+');
        const std::string name = held.substr(0, plus);
        held.erase(0, plus == std::string::npos ? held.size() : plus + 1);
        if (name == "Ctrl" || name == "Control") click.control = true;
        else if (name == "Shift") click.shift = true;
        else if (name == "Alt") click.alt = true;
        else if (name == "Meta" || name == "Super") click.meta = true;
        else if (!name.empty()) error = "Unknown modifier " + name + ".";
    }
    return error.empty() ? click : ClickKind { };
}
}
