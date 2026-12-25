// Text selection by touch (Android, browser/TextSelection.kt), in Summit's own world of the page ("summit-embeds",
// which the content blocker's embeds script keeps for each page: a world nothing keeps is made again for every
// evaluation, and forgets these functions). Results are
// objects (the app reads them as JSON). Positions given to and returned by these functions are in the page view's
// logical pixels; the page's own (client) coordinates differ
// by the pinch zoom and the visual viewport's offset.
(() => {
  if (globalThis.summitSelection) return;

  const toClient = (x, y) => {
    const v = window.visualViewport;
    return v ? [x / v.scale + v.offsetLeft, y / v.scale + v.offsetTop] : [x, y];
  };
  const toView = (x, y) => {
    const v = window.visualViewport;
    return v ? [(x - v.offsetLeft) * v.scale, (y - v.offsetTop) * v.scale] : [x, y];
  };
  const scale = () => window.visualViewport ? window.visualViewport.scale : 1;

  // The text position nearest a point (client coordinates), as [node, offset].
  const caretAt = (x, y) => {
    if (document.caretPositionFromPoint) {
      const p = document.caretPositionFromPoint(x, y);
      if (p && p.offsetNode) return [p.offsetNode, p.offset];
    }
    const r = document.caretRangeFromPoint ? document.caretRangeFromPoint(x, y) : null;
    return r ? [r.startContainer, r.startOffset] : null;
  };

  const selectable = node => {
    const element = node.nodeType === Node.ELEMENT_NODE ? node : node.parentElement;
    if (!element || element.closest('input, textarea, [contenteditable=""], [contenteditable="true"]')) return false;
    const style = getComputedStyle(element);
    return (style.userSelect || style.webkitUserSelect) !== 'none' && style.visibility !== 'hidden';
  };

  // The word (Intl.Segmenter: also for languages without spaces) at offset in a text node, as [start, end].
  const segmenter = new Intl.Segmenter(undefined, { granularity: 'word' });
  const wordIn = (text, offset) => {
    let found = null;
    for (const segment of segmenter.segment(text)) {
      const end = segment.index + segment.segment.length;
      // A caret at a word's end (a touch on its last letter's right half) is in that word too.
      if (segment.isWordLike && offset >= segment.index && offset <= end) {
        found = [segment.index, end];
        if (offset < end) break;
      } else if (segment.index > offset) break;
    }
    return found;
  };

  // Where the selection is: its text, the start's and the end's bottom corners and its bounds.
  const state = () => {
    const selection = getSelection();
    if (!selection || selection.isCollapsed || !selection.rangeCount) return null;
    const range = selection.getRangeAt(0);
    const rects = Array.from(range.getClientRects()).filter(r => r.width > 0 || r.height > 0);
    if (!rects.length) return null;
    const first = rects[0], last = rects[rects.length - 1];
    const bounds = range.getBoundingClientRect();
    const start = range.startContainer, element = start.nodeType === Node.ELEMENT_NODE ? start : start.parentElement;
    const [startX, startY] = toView(first.left, first.bottom);
    const [endX, endY] = toView(last.right, last.bottom);
    const [left, top] = toView(bounds.left, bounds.top);
    const [right, bottom] = toView(bounds.right, bounds.bottom);
    return {
      text: selection.toString(),
      language: String(element?.closest('[lang]')?.getAttribute('lang') || '').slice(0, 40),
      startX, startY, startHeight: first.height * scale(),
      endX, endY, endHeight: last.height * scale(),
      left, top, right, bottom,
    };
  };

  // The selection's ends, as [node, offset].
  const ends = () => {
    const selection = getSelection();
    if (!selection.rangeCount) return null;
    const range = selection.getRangeAt(0);
    return { start: [range.startContainer, range.startOffset], end: [range.endContainer, range.endOffset] };
  };

  globalThis.summitSelection = {
    // Selects the word at the point; null (no selection) when there is no selectable word there.
    wordAt(x, y) {
      const [cx, cy] = toClient(x, y);
      // A link, an image, media or a control has its own context menu, or is used by the press.
      const target = document.elementFromPoint(cx, cy);
      if (!target || target.closest('a[href], img, svg, video, audio, canvas, input, textarea, select, button, [contenteditable=""], [contenteditable="true"]'))
        return null;
      const caret = caretAt(cx, cy);
      if (!caret || caret[0].nodeType !== Node.TEXT_NODE || !selectable(caret[0])) return null;
      // The point must be on the text, not in a margin beside it.
      const word = wordIn(caret[0].data, caret[1]);
      if (!word) return null;
      const range = document.createRange();
      range.setStart(caret[0], word[0]);
      range.setEnd(caret[0], word[1]);
      const box = range.getBoundingClientRect();
      const slop = 12;
      if (cx < box.left - slop || cx > box.right + slop || cy < box.top - slop || cy > box.bottom + slop)
        return null;
      const selection = getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
      return state();
    },

    // Moves the start or the end of the selection to the text nearest the point; they swap when they cross.
    moveEnd(which, x, y) {
      const anchor = ends();
      if (!anchor) return null;
      const [cx, cy] = toClient(x, y);
      const caret = caretAt(cx, cy);
      if (!caret || !selectable(caret[0])) return state();
      const other = which === 'start' ? anchor.end : anchor.start;
      const range = document.createRange();
      range.setStart(caret[0], caret[1]);
      const forward = range.comparePoint(other[0], other[1]) >= 0;
      const selection = getSelection();
      if (forward) selection.setBaseAndExtent(caret[0], caret[1], other[0], other[1]);
      else selection.setBaseAndExtent(other[0], other[1], caret[0], caret[1]);
      if (selection.isCollapsed) return state();
      // The handle being dragged is now this end of the selection (they swap when they cross).
      const result = state();
      if (result) result.dragged = forward ? 'start' : 'end';
      return result;
    },

    selectAll() {
      getSelection().selectAllChildren(document.body);
      return state();
    },

    state,

    clear() {
      getSelection().removeAllRanges();
    },
  };
})();
