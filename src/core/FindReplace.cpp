#include "FindReplace.h"

#include "PageScriptText.h"

#include <algorithm>

namespace summit::findreplace {
namespace {
const char* const kActions[] = { "start", "count", "next", "previous", "replace", "replaceAll", "undoAll", "end" };

// A function of one argument, the request. The state between calls is kept in
// the isolated world's own global.
const char* const kScript = R"js((request) => {
const LIMIT = 20000, SLICE = 200, SLOW = 5000, SCAN = 8 << 20, PATIENCE = 400;
const state = globalThis.__summitFindReplace ||= { target: null, all: null, steps: 0, waiting: null };
const answer = (fields) => JSON.stringify({ state: 'ok', next: 'done', ...fields });

// ------------------------------------------------------------- the field
const TEXT_TYPES = new Set(['text', 'search', 'url', 'tel']);
const deepest = () => {
  let element = document.activeElement;
  for (let depth = 0; element && depth < 50; ++depth) {
    let inner = null;
    if (element.localName === 'iframe' || element.localName === 'frame') {
      let child = null;
      try { child = element.contentDocument; } catch (error) { }
      if (!child) return { other: true };
      inner = child.activeElement || child.body;
    } else if (element.shadowRoot) inner = element.shadowRoot.activeElement;
    if (!inner) break;
    element = inner;
  }
  return { element };
};
const secret = (element) => element.localName === 'input'
  && (element.type === 'password' || /password|one-time-code|cc-(number|csc)/i.test(element.getAttribute('autocomplete') || ''));
const editableRoot = (element) => {
  const page = element.ownerDocument;
  if (page.designMode === 'on') return page.body;
  if (!element.isContentEditable) return null;
  for (let parent; (parent = element.parentElement) && parent.isContentEditable;) element = parent;
  return element;
};
// {field} for something to search, or {state}.
const classify = (element) => {
  if (!element || !element.isConnected) return { state: 'none' };
  if (element.localName === 'input' || element.localName === 'textarea') {
    if (secret(element)) return { state: 'password' };
    if (element.localName === 'input' && !TEXT_TYPES.has(element.type) && element.type !== 'email')
      return { state: /^(number|date|time|month|week|datetime-local)$/.test(element.type) ? 'readonly' : 'none' };
    if (element.disabled || element.readOnly) return { state: 'readonly' };
    return { field: element, plain: true, ranges: element.type !== 'email' };
  }
  const root = editableRoot(element);
  return root ? { field: root, plain: false } : { state: 'none' };
};
const target = () => {
  const { element, other } = deepest();
  const now = classify(element);
  if (now.field || now.state === 'password' || now.state === 'readonly') { state.target = element; return now; }
  // The browser's bar has the focus now, and the page may have let the
  // field go: the one it had is still meant.
  if (state.target && state.target.isConnected) return classify(state.target);
  return other ? { state: 'frame' } : now;
};

// ------------------------------------------------------------ the search
const pattern = (rich) => {
  const words = request.find.replace(/[\^$\\.*+?()[\]{}|\/]/g, '\\$&');
  // A page's source may break lines or use no-break spaces where one space shows.
  let source = rich ? words.replace(/[\s\u00a0]+/g, '\\s+') : words;
  if (request.wholeWord) source = '(?<![\\p{L}\\p{N}\\p{M}_])(?:' + source + ')(?![\\p{L}\\p{N}\\p{M}_])';
  return new RegExp(source, request.matchCase ? 'gu' : 'giu');
};
const search = (text, rich, limit = LIMIT) => {
  const found = [];
  if (!request.find) return { found, more: false };
  const expression = pattern(rich);
  const cut = text.length > SCAN;
  if (cut) text = text.slice(0, SCAN);
  for (let match; (match = expression.exec(text));) {
    if (!match[0].length) { ++expression.lastIndex; continue; }
    if (found.length >= limit) return { found, more: true };
    found.push({ start: match.index, end: match.index + match[0].length });
  }
  return { found, more: cut };
};

// ------------------------------------------------- inputs and text areas
const plainEditor = ({ field, ranges }) => ({
  text: () => field.value,
  selection: () => ranges ? { start: field.selectionStart, end: field.selectionEnd } : { start: 0, end: 0 },
  select(match) {
    if (field.getRootNode().activeElement !== field) field.focus({ preventScroll: true });
    if (!ranges) { field.select(); return; }
    field.setSelectionRange(match.start, match.end);
  },
  // Scrolls the match into view: WebKit's find shows what it finds, and from
  // the match's own start it finds the match.
  reveal(match) {
    field.scrollIntoView({ block: 'nearest', inline: 'nearest' });
    if (!ranges) return;
    const text = field.value.slice(match.start, match.end), view = field.ownerDocument.defaultView;
    if (text.length <= 500 && !text.includes('\n') && typeof view.find === 'function') {
      field.setSelectionRange(match.start, match.start);
      try { view.find(text, true, false, false, false); } catch (error) { }
    }
    if (field.getRootNode().activeElement !== field) field.focus({ preventScroll: true });
    if (field.selectionStart !== match.start || field.selectionEnd !== match.end) field.setSelectionRange(match.start, match.end);
  },
  insert(match, replacement) {
    if (field.localName === 'input') replacement = replacement.replace(/[\r\n]+/g, ' ');
    const before = field.value;
    let after = before.slice(0, match.start) + replacement + before.slice(match.end);
    if (!ranges) { this.select(match); replacement = after; } else this.select(match);
    const page = field.ownerDocument;
    if (replacement) page.execCommand('insertText', false, replacement);
    else page.execCommand('delete');
    if (field.value !== before || after === before) return 'done';
    return 'unchanged';
  },
  fits: (more) => field.maxLength < 0 || field.value.length + more <= field.maxLength,
});

// ------------------------------------------------------ editable regions
const INLINE = new Set(['a', 'abbr', 'b', 'bdi', 'bdo', 'big', 'cite', 'code', 'del', 'dfn', 'em', 'font', 'i', 'ins', 'kbd', 'label', 'mark',
  'q', 's', 'samp', 'small', 'span', 'strike', 'strong', 'sub', 'sup', 'time', 'tt', 'u', 'var', 'wbr']);
const GONE = new Set(['script', 'style', 'template', 'noscript', 'textarea', 'select', 'input', 'button', 'iframe', 'svg', 'math', 'canvas',
  'video', 'audio', 'object']);
const richEditor = ({ field }) => {
  const page = field.ownerDocument, view = page.defaultView;
  // Pieces of text and where each starts; U+FFFC where a word or phrase
  // cannot go on (a block's edge, a picture, something not editable).
  let pieces = null, flat = '';
  const read = () => {
    pieces = [];
    const parts = [];
    let length = 0;
    const stop = () => { if (length && parts[parts.length - 1] !== '\ufffc') { parts.push('\ufffc'); ++length; } };
    const walk = (node) => {
      for (let child = node.firstChild; child && length < SCAN; child = child.nextSibling) {
        if (child.nodeType === 3) {
          if (!child.data) continue;
          pieces.push({ node: child, start: length });
          parts.push(child.data);
          length += child.data.length;
        } else if (child.nodeType === 1) {
          const name = child.localName;
          if (GONE.has(name) || !child.isContentEditable && page.designMode !== 'on' || child.getClientRects().length === 0 && name !== 'wbr') {
            if (name !== 'script' && name !== 'style') stop();
            continue;
          }
          const inline = INLINE.has(name);
          if (!inline) stop();
          walk(child);
          if (!inline) stop();
        }
      }
    };
    walk(field);
    flat = parts.join('');
    return flat;
  };
  const pieceAt = (offset, end) => {
    let low = 0, high = pieces.length - 1;
    while (low < high) {
      const middle = (low + high + 1) >> 1;
      if (end ? pieces[middle].start < offset : pieces[middle].start <= offset) low = middle; else high = middle - 1;
    }
    return pieces[low];
  };
  const range = (match) => {
    const from = pieceAt(match.start, false), to = pieceAt(match.end, true), made = page.createRange();
    made.setStart(from.node, match.start - from.start);
    made.setEnd(to.node, match.end - to.start);
    return made;
  };
  const composed = () => {
    const selection = view.getSelection(), root = field.getRootNode();
    if (!selection || !selection.rangeCount) return null;
    if (root !== page && selection.getComposedRanges) {
      let found = null;
      try { found = selection.getComposedRanges({ shadowRoots: [root] })[0]; } catch (error) { }
      if (found) return found;
    }
    return selection.getRangeAt(0);
  };
  const offsetOf = (container, offset) => {
    if (!field.contains(container)) return -1;
    if (container.nodeType === 3) {
      const piece = pieces.find((one) => one.node === container);
      if (piece) return piece.start + offset;
    }
    // The first text at or after the point.
    const point = page.createRange();
    point.setStart(container, Math.min(offset, container.nodeType === 3 ? container.length : container.childNodes.length));
    for (const piece of pieces) if (point.comparePoint(piece.node, 0) >= 0) return piece.start;
    return flat.length;
  };
  return {
    text: read,
    selection() {
      const now = composed();
      if (!now) return { start: 0, end: 0 };
      const start = offsetOf(now.startContainer, now.startOffset), end = offsetOf(now.endContainer, now.endOffset);
      return start < 0 || end < 0 ? { start: 0, end: 0 } : { start, end };
    },
    select(match) {
      if (page.designMode !== 'on' && field.getRootNode().activeElement !== field) field.focus({ preventScroll: true });
      const wanted = range(match);
      view.getSelection().setBaseAndExtent(wanted.startContainer, wanted.startOffset, wanted.endContainer, wanted.endOffset);
    },
    reveal(match) {
      this.select(match);
      const element = range(match).startContainer.parentElement;
      if (element) element.scrollIntoView({ block: 'nearest', inline: 'nearest' });
    },
    // 'moved' when the page's own editor has changed the text meanwhile.
    insert(match, replacement) {
      let wanted;
      try { wanted = range(match); } catch (error) { return 'moved'; }
      if (!wanted.startContainer.isConnected || !wanted.endContainer.isConnected || wanted.toString() !== match.text) return 'moved';
      const before = field.textContent;
      this.select(match);
      if (replacement) page.execCommand('insertText', false, replacement);
      else page.execCommand('delete');
      return field.textContent !== before || replacement === match.text ? 'done' : 'unchanged';
    },
    fits: () => true,
  };
};

// ------------------------------------------------------------ the actions
if (request.action === 'start') { state.target = null; state.all = null; state.steps = 0; state.waiting = null; }
const now = target();
if (!now.field) return answer({ state: now.state });
const rich = !now.plain, editor = rich ? richEditor(now) : plainEditor(now);
const page = now.field.ownerDocument;
const text = editor.text();
const report = (fields = {}) => {
  const whole = editor.text(), { found, more } = search(whole, rich), at = editor.selection();
  const current = found.findIndex((match) => match.start === at.start && match.end === at.end) + 1;
  return answer({ count: found.length, more, current, ...fields });
};

switch (request.action) {
case 'start': {
  const at = editor.selection();
  const selection = text.slice(at.start, at.end);
  return report({ selection: selection.length > 200 || /[\n\ufffc]/.test(selection) ? '' : selection });
}
case 'count':
  return report();
case 'end':
  if (now.field.getRootNode().activeElement !== now.field && page.designMode !== 'on') now.field.focus({ preventScroll: true });
  state.target = null;
  state.all = null;
  return answer({});
case 'undoAll': {
  if (page.designMode !== 'on') now.field.focus({ preventScroll: true });
  const until = performance.now() + SLICE;
  while (state.steps > 0 && performance.now() < until) { --state.steps; if (!page.execCommand('undo')) state.steps = 0; }
  return report({ next: state.steps ? 'continue' : 'done' });
}
}

const { found, more } = search(text, rich, request.action === 'replaceAll' ? 1e6 : LIMIT);
if (request.action === 'next' || request.action === 'previous' || request.action === 'replace') {
  state.all = null;
  if (!found.length) return report();
  const at = editor.selection();
  const selected = found.findIndex((match) => match.start === at.start && match.end === at.end);
  let pick, replaced = 0;
  const waiting = request.action === 'replace' ? state.waiting : null;
  if (waiting && waiting.text === text && performance.now() < waiting.until) return report({ next: 'continue' });
  state.waiting = null;
  if (waiting) {
    if (waiting.text === text) return report({ state: 'refused' });
    pick = found.find((one) => one.start >= waiting.end) || found[0];
    editor.reveal(pick);
    return report({ replaced: 1 });
  }
  if (request.action === 'previous') {
    for (let i = found.length - 1; i >= 0 && !pick; --i) if (found[i].end <= at.start) pick = found[i];
    pick ||= found[found.length - 1];
  } else if (request.action === 'replace' && selected >= 0) {
    const match = found[selected];
    match.text = text.slice(match.start, match.end);
    if (!editor.fits(request.replace.length - match.text.length)) return report({ state: 'toolong' });
    const outcome = editor.insert(match, request.replace);
    if (outcome === 'unchanged') {
      // Some editors (Lexical, for one) take the event and change the text a
      // moment later: look again in the next call before saying no.
      if (rich) { state.waiting = { text, until: performance.now() + PATIENCE, end: match.start + request.replace.length }; return answer({ count: found.length, more, next: 'continue' }); }
      return report({ state: 'refused' });
    }
    replaced = outcome === 'done' ? 1 : 0;
    const left = search(editor.text(), rich).found, after = match.start + request.replace.length;
    pick = left.find((one) => one.start >= after) || left[0];
    if (!pick) return report({ replaced });
  } else pick = found.find((match) => match.start >= at.end && (match.start !== at.start || match.end !== at.end)) || found[0];
  editor.reveal(pick);
  return report({ replaced });
}

// Replace All: from the last match to the first, so that what is left to do
// keeps its place, and a replacement that contains the text is not replaced
// again. state.all holds how far it came.
const key = JSON.stringify([request.find, request.replace, request.matchCase, request.wholeWord]);
if (!state.all || state.all.key !== key || state.all.field !== now.field) {
  state.all = { key, field: now.field, before: Infinity, moved: 0, waiting: null };
  state.steps = 0;
}
const all = state.all;
const finish = (fields) => { state.all = null; return report(fields); };
let replaced = 0;
if (all.waiting) {
  if (all.waiting.text === text && performance.now() < all.waiting.until) return report({ next: 'continue' });
  if (all.waiting.text === text) return finish({ state: 'refused' });
  all.before = all.waiting.start;
  all.waiting = null;
  replaced = 1;
}
const left = found.filter((match) => match.end <= all.before);
if (!left.length) return finish({ replaced });
const grown = left.reduce((sum, match) => sum + request.replace.length - (match.end - match.start), 0);
if (!editor.fits(grown)) return finish({ state: 'toolong', replaced });

if (now.plain && (request.withoutUndo || !now.ranges || left.length > 1)) {
  const first = left[0].start, last = left[left.length - 1].end;
  let joined = '', at = first;
  for (const match of left) { joined += text.slice(at, match.start) + request.replace; at = match.end; }
  // One edit, so one step of undo, when little is between the matches.
  const small = joined.length <= 20000 && (joined.match(/\n/g) || []).length <= 20;
  if (!now.ranges || small && !request.withoutUndo) {
    const outcome = editor.insert({ start: first, end: last }, joined);
    ++state.steps;
    return outcome === 'done' ? finish({ replaced: left.length }) : finish({ state: 'refused' });
  }
  if (request.withoutUndo && now.ranges) {
    editor.select(left[0]);
    now.field.setRangeText(joined, first, last, 'end');
    now.field.dispatchEvent(new InputEvent('input', { bubbles: true, composed: true, inputType: 'insertReplacementText' }));
    state.steps = 0;
    return finish({ replaced: left.length });
  }
}
const from = performance.now();
for (const match of left) match.text = text.slice(match.start, match.end);
while (left.length) {
  const match = left[left.length - 1], outcome = editor.insert(match, request.replace);
  if (outcome === 'moved') break;
  if (outcome === 'unchanged') {
    if (rich) { all.waiting = { text: editor.text(), until: performance.now() + PATIENCE, start: match.start }; break; }
    all.before = match.start;
    return finish({ state: 'refused', replaced });
  }
  all.moved = 0;
  left.pop();
  ++replaced;
  ++state.steps;
  all.before = match.start;
  const spent = performance.now() - from;
  if (spent > SLICE) {
    const seconds = left.length * spent / replaced / 1000;
    if (now.plain && left.length && seconds * 1000 > SLOW)
      return report({ replaced, next: 'ask', seconds: Math.ceil(seconds) });
    break;
  }
}
if (!left.length) return finish({ replaced });
// The page's editor made other text of it: start from what is there, at most
// as many times as there were matches.
if (!replaced && !all.waiting && ++all.moved > 3) return finish({ state: 'refused' });
return answer({ replaced, count: left.length, next: 'continue' });
})js";
} // namespace

std::string Script(Action action, const Options& options)
{
    const nlohmann::json request = {
        { "action", kActions[static_cast<int>(action)] },
        { "find", pagescript::Clipped(options.find, kMaximumText) },
        { "replace", pagescript::Clipped(options.replace, kMaximumText) },
        { "matchCase", options.matchCase },
        { "wholeWord", options.wholeWord },
        { "withoutUndo", options.withoutUndo },
    };
    return std::string("(") + kScript + ")(" + pagescript::Literal(request) + ")";
}

std::optional<Result> ParseResult(std::string_view json)
{
    if (json.size() > 100000) return std::nullopt;
    const auto object = nlohmann::json::parse(json, nullptr, false);
    if (!object.is_object()) return std::nullopt;
    Result result;
    const std::string state = pagescript::Text(object, "state", 20), next = pagescript::Text(object, "next", 20);
    using State = Result::State;
    if (state == "ok") result.state = State::Ok;
    else if (state == "none") result.state = State::NoField;
    else if (state == "password") result.state = State::Password;
    else if (state == "readonly") result.state = State::ReadOnly;
    else if (state == "frame") result.state = State::OtherSite;
    else if (state == "refused") result.state = State::Refused;
    else if (state == "toolong") result.state = State::TooLong;
    else return std::nullopt;
    if (next == "continue") result.next = Result::Then::Continue;
    else if (next == "ask") result.next = Result::Then::AskWithoutUndo;
    result.count = std::max(0, pagescript::Integer(object, "count"));
    result.more = pagescript::Flag(object, "more");
    result.current = std::clamp(pagescript::Integer(object, "current"), 0, result.count);
    result.replaced = std::max(0, pagescript::Integer(object, "replaced"));
    result.secondsLeft = std::max(0, pagescript::Integer(object, "seconds"));
    result.selection = pagescript::Text(object, "selection", 1000);
    return result;
}

std::string CountText(const Result& result)
{
    if (!result.count) return "No matches";
    if (result.more) return "More than " + std::to_string(result.count) + " matches";
    if (result.current) return std::to_string(result.current) + " of " + std::to_string(result.count);
    return result.count == 1 ? "1 match" : std::to_string(result.count) + " matches";
}

std::string Message(const Result& result)
{
    switch (result.state) {
    case Result::State::Ok: return { };
    case Result::State::NoField: return "Click in a text field first";
    case Result::State::Password: return "Not in password fields";
    case Result::State::ReadOnly: return "This field can’t be edited";
    case Result::State::OtherSite: return "Not in a frame of another site";
    case Result::State::Refused: return "The page did not take the change";
    case Result::State::TooLong: return "The result is too long for this field";
    }
    return { };
}

} // namespace summit::findreplace
