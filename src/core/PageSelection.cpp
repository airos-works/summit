#include "PageSelection.h"

#include "PageScriptText.h"

#include <algorithm>

namespace summit::pageselection {

// Where: the frame, then the field or the range that is selected in it.
#define SUMMIT_FIND_SELECTION R"js(
const find = (reading = false) => {
  let win = window;
  for (;;) {
    let at = win.document.activeElement;
    while (at && at.shadowRoot && at.shadowRoot.activeElement) at = at.shadowRoot.activeElement;
    if (at && /^i?frame$/i.test(at.localName)) {
      let inner = null;
      try { inner = at.contentDocument && at.contentWindow; } catch (error) { }
      if (inner) { win = inner; continue; }
      if (reading) return { blocked: true };
    }
    if (at && /^(input|textarea)$/i.test(at.localName)) {
      if (at.type === 'password' || /(current|new)-password|one-time-code/i.test(at.getAttribute('autocomplete') || ''))
        return reading ? { blocked: true } : null;
      let start = null, end = null;
      try { start = at.selectionStart; end = at.selectionEnd; } catch (error) { }
      if (typeof start === 'number' && end > start) return { win, field: at, text: at.value.slice(start, end) };
    }
    const selection = win.getSelection();
    if (selection && selection.rangeCount && !selection.isCollapsed) return { win, selection, text: String(selection) };
    if (at && /^(input|textarea)$/i.test(at.localName)) return { win, field: at, text: '' };
    // The selection may be in a frame that has lost the focus.
    for (const frame of win === window ? document.querySelectorAll('iframe,frame') : []) {
      try {
        const selection = frame.contentWindow.getSelection();
        if (selection.rangeCount && !selection.isCollapsed) return { win: frame.contentWindow, selection, text: String(selection) };
      } catch (error) { }
    }
    return null;
  }
};
)js"

const char* const kSelectionForFindScript = "(() => {" SUMMIT_FIND_SELECTION R"js(
const found = find();
return found ? found.text.slice(0, 4000) : '';
})())js";

const char* const kReadAloudScript = "(() => {" SUMMIT_FIND_SELECTION R"js(
const found = find(true);
const empty = { text: '', language: '', selected: false };
if (found?.blocked) return empty;
const doc = (found?.win || window).document;
const result = (text, at, selected) => {
  // Keep the air/OS limit without handing the speaker half a surrogate pair.
  text = text.slice(0, 100000).replace(/[\uD800-\uDBFF]$/, '');
  const language = at?.closest('[lang]')?.getAttribute('lang') || doc.documentElement?.lang || '';
  return { text, language: language.slice(0, 100), selected };
};
if (found) {
  const node = found.field || found.selection?.anchorNode;
  const at = node?.nodeType === 1 ? node : node?.parentElement;
  const security = at && found.win.getComputedStyle(at).webkitTextSecurity;
  if (security && security !== 'none') return empty;
  const text = found.text.trim();
  if (text) return result(text, at, true);
  if (found.field) return empty;
}
// Avoid falling back to hidden text (innerText on a hidden root returns
// textContent) and never read form values as part of the page.
const visible = el => el.getClientRects().length && window.getComputedStyle(el).visibility === 'visible';
const root = Array.from(doc.querySelectorAll('article,main,[role=main]')).find(visible) || doc.body;
if (!root || !visible(root)) return empty;
const walker = doc.createTreeWalker(root, 4);
let text = '', previous = null;
for (let node, n = 0; n < 50000 && text.length < 100000 && (node = walker.nextNode()); ++n) {
  const at = node.parentElement;
  if (!at || at.closest('script,style,noscript,template,input,textarea,select,[contenteditable],[hidden],[aria-hidden=true]')) continue;
  const style = window.getComputedStyle(at);
  if (style.visibility !== 'visible' || (style.webkitTextSecurity && style.webkitTextSecurity !== 'none')) continue;
  if (!at.getClientRects().length && style.display !== 'contents') continue;
  if (previous && previous !== at) text += ' ';
  text += node.data.slice(0, 100000 - text.length);
  previous = at;
}
return result(text.trim(), root, false);
})())js";

const char* const kJumpToSelectionScript = "(() => {" SUMMIT_FIND_SELECTION R"js(
const found = find();
if (!found) return false;
const range = found.field ? null : found.selection.getRangeAt(0);
const boxOf = () => {
  if (found.field) return found.field.getBoundingClientRect();
  const boxes = range.getClientRects();
  return boxes.length ? boxes[0] : range.getBoundingClientRect();
};
let element = found.field || (range.startContainer.nodeType === 1 ? range.startContainer : range.startContainer.parentElement);
if (!element) return false;
// Every scroller around it, from the inside out, then the frames around.
let win = found.win, box = boxOf;
for (;;) {
  const doc = win.document, root = doc.scrollingElement || doc.documentElement;
  for (let at = element.parentNode || element.host; at; at = at.parentNode || at.host) {
    if (at.nodeType !== 1 || at === root || at === doc.body || at === doc.documentElement) continue;
    const style = win.getComputedStyle(at);
    const down = /auto|scroll/.test(style.overflowY) && at.scrollHeight > at.clientHeight, across = /auto|scroll/.test(style.overflowX) && at.scrollWidth > at.clientWidth;
    if (!down && !across) continue;
    const place = at.getBoundingClientRect(), now = box();
    if (down) at.scrollBy({ top: now.top + now.height / 2 - (place.top + at.clientTop + at.clientHeight / 2), behavior: 'instant' });
    if (across && (now.left < place.left || now.right > place.right)) at.scrollBy({ left: now.left + now.width / 2 - (place.left + at.clientWidth / 2), behavior: 'instant' });
  }
  const now = box();
  win.scrollBy({ top: now.top + now.height / 2 - win.innerHeight / 2,
    left: now.left < 0 || now.right > win.innerWidth ? now.left + now.width / 2 - win.innerWidth / 2 : 0, behavior: 'instant' });
  let frame = null;
  try { frame = win === win.top ? null : win.frameElement; } catch (error) { }
  if (!frame) break;
  const inner = box;
  box = () => {
    const outer = frame.getBoundingClientRect(), now = inner();
    return new DOMRect(outer.left + frame.clientLeft + now.left, outer.top + frame.clientTop + now.top, now.width, now.height);
  };
  element = frame;
  win = win.parent;
}
if (found.field) found.field.focus({ preventScroll: true });
return true;
})())js";

std::string FindText(std::string_view selected)
{
    constexpr std::string_view kSpace = " \t\r\n\f\v";
    size_t from = 0;
    while (from < selected.size()) {
        const auto end = std::min(selected.find_first_of("\r\n", from), selected.size());
        auto line = selected.substr(from, end - from);
        if (const auto first = line.find_first_not_of(kSpace); first != line.npos)
            return pagescript::Clipped(line.substr(first, line.find_last_not_of(kSpace) - first + 1), 1000);
        from = end + 1;
    }
    return { };
}

} // namespace summit::pageselection
