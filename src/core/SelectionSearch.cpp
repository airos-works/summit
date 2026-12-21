#include "SelectionSearch.h"

#include "PageScriptText.h"

#include <algorithm>
#include <cmath>

namespace summit::selectionsearch {

const char* const kScript = R"js((() => {
if (globalThis.summitSelectionSearch) return;
const handler = globalThis.webkit && webkit.messageHandlers && webkit.messageHandlers.summitSelectionSearch;
if (!handler) return;
const quiet = 180, handTime = 1500, shortest = 2, longest = 300;
let roots = [], timer = 0, down = false, shown = false, lastHand = 0;
const post = (message) => { try { Promise.resolve(handler.postMessage(JSON.stringify(message))).catch(() => {}); } catch (error) { } };
const hide = () => {
  clearTimeout(timer);
  timer = 0;
  if (shown) { shown = false; post({}); }
};
const editable = (node) => {
  if (document.designMode === 'on') return true;
  for (let at = node; at; at = at.parentNode || at.host) {
    if (at.nodeType !== 1) continue;
    if (at.isContentEditable) return true;
    if (/^(input|textarea|select)$/i.test(at.localName)) return true;
    const role = at.getAttribute('role');
    if (role === 'textbox' || role === 'searchbox' || role === 'combobox') return true;
  }
  return false;
};
const deepActive = () => {
  let at = document.activeElement;
  while (at && at.shadowRoot && at.shadowRoot.activeElement) at = at.shadowRoot.activeElement;
  return at;
};
// Where this frame lies in the top one's view; null in a frame of another
// site, which cannot know.
const origin = () => {
  let x = 0, y = 0, win = window;
  try {
    while (win !== win.top) {
      const frame = win.frameElement;
      if (!frame) return null;
      const box = frame.getBoundingClientRect();
      x += box.left + frame.clientLeft;
      y += box.top + frame.clientTop;
      win = win.parent;
    }
    const seen = win.visualViewport, scale = seen ? seen.scale : 1;
    return { x: x - (seen ? seen.offsetLeft : 0), y: y - (seen ? seen.offsetTop : 0), scale, width: win.innerWidth, height: win.innerHeight };
  } catch (error) { return null; }
};
// The selected range; one inside a shadow tree is only told to who knows the
// tree (those the last press or key was in).
const rangeOf = (selection) => {
  if (roots.length && selection.getComposedRanges) {
    try {
      const at = selection.getComposedRanges({ shadowRoots: roots })[0];
      if (at && at.startContainer.getRootNode() !== document && !at.collapsed) {
        const range = document.createRange();
        range.setStart(at.startContainer, at.startOffset);
        range.setEnd(at.endContainer, at.endOffset);
        return range;
      }
    } catch (error) { }
  }
  return selection.rangeCount && !selection.isCollapsed ? selection.getRangeAt(0) : null;
};
const look = () => {
  timer = 0;
  if (down) return;
  const selection = getSelection(), range = selection && rangeOf(selection);
  if (!range) return hide();
  if (Date.now() - lastHand > handTime && !shown) return;
  const active = deepActive();
  if (editable(range.startContainer) || editable(range.endContainer)
    || (active && active !== document.body && /^(input|textarea)$/i.test(active.localName))) return hide();
  // Text of a whole long page is not worth making.
  let text = '';
  try { text = range.startContainer === range.endContainer || range.getClientRects().length < 400 ? String(selection) || String(range) : ''; } catch (error) { }
  if (text.length > longest * 8) return hide();
  text = text.replace(/[\s\u0000-\u001f\u007f\u00ad\u200b-\u200f\u2028-\u202e\u2066-\u2069\ufeff]+/g, (gap) => /[\s\u0000-\u001f]/.test(gap) ? ' ' : '').trim();
  const length = [...text].length;
  if (length < shortest || length > longest || !/[\p{L}\p{N}\p{S}]/u.test(text)) return hide();
  const boxes = [...range.getClientRects()].filter((box) => box.width >= 1 && box.height >= 1);
  const all = range.getBoundingClientRect(), base = origin();
  if (!boxes.length || !base) return hide();
  let backward = false;
  if (selection.anchorNode === selection.focusNode) backward = selection.focusOffset < selection.anchorOffset;
  else backward = !!(selection.anchorNode.compareDocumentPosition(selection.focusNode) & Node.DOCUMENT_POSITION_PRECEDING);
  const line = backward ? boxes[0] : boxes[boxes.length - 1];
  const place = (box) => [(box.left + base.x) * base.scale, (box.top + base.y) * base.scale, box.width * base.scale, box.height * base.scale];
  shown = true;
  post({ text, line: place(line), box: place(all), backward, view: [base.width, base.height] });
};
const soon = (delay) => { clearTimeout(timer); timer = setTimeout(look, delay); };
const events = new AbortController();
const on = (target, type, call) => target.addEventListener(type, (event) => { if (event.isTrusted) call(event); }, { capture: true, passive: true, signal: events.signal });
on(window, 'pointerdown', (event) => { down = event.button === 0; hide(); });
const touched = (event) => { lastHand = Date.now(); roots = event.composedPath().filter((node) => node instanceof ShadowRoot); };
const up = (event) => { down = false; touched(event); soon(quiet); };
on(window, 'pointerup', up);
on(window, 'pointercancel', up);
on(window, 'dragend', up);
on(window, 'keydown', (event) => { if (event.key === 'Escape') hide(); else touched(event); });
on(window, 'blur', () => { down = false; });
on(document, 'selectionchange', () => {
  if (down) return;
  const selection = getSelection();
  if (!selection || !rangeOf(selection)) return hide();
  soon(quiet * 2);
});
const moved = () => { if (!shown) return; hide(); lastHand = Date.now(); soon(quiet * 2); };
on(window, 'scroll', moved);
on(window, 'resize', moved);
on(window, 'pagehide', hide);
globalThis.summitSelectionSearch = { stop() { hide(); events.abort(); delete globalThis.summitSelectionSearch; } };
})();)js";

const char* const kStopScript = "(() => { if (globalThis.summitSelectionSearch) summitSelectionSearch.stop(); })();";

namespace {

std::optional<Rect> ReadRect(const nlohmann::json& object, const char* key)
{
    const auto value = object.find(key);
    if (value == object.end() || !value->is_array() || value->size() != 4) return std::nullopt;
    double numbers[4];
    for (size_t i = 0; i < 4; ++i) {
        if (!(*value)[i].is_number()) return std::nullopt;
        numbers[i] = (*value)[i].get<double>();
        if (!std::isfinite(numbers[i]) || std::abs(numbers[i]) > 1e8) return std::nullopt;
    }
    if (numbers[2] < 0 || numbers[3] < 0) return std::nullopt;
    return Rect { numbers[0], numbers[1], numbers[2], numbers[3] };
}

size_t Characters(std::string_view text)
{
    return static_cast<size_t>(std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xc0) != 0x80; }));
}

} // namespace

std::optional<Selection> ParseMessage(std::string_view text)
{
    if (text.size() > 64 * 1024) return std::nullopt;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return std::nullopt;
    Selection selection;
    selection.text = pagescript::Text(json, "text", 16 * 1024);
    std::replace_if(selection.text.begin(), selection.text.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; }, ' ');
    const auto characters = Characters(selection.text);
    if (characters < kMinimumCharacters || characters > kMaximumCharacters) return std::nullopt;
    const auto line = ReadRect(json, "line"), box = ReadRect(json, "box");
    const auto view = json.find("view");
    if (!line || !box || view == json.end() || !view->is_array() || view->size() != 2 || !(*view)[0].is_number() || !(*view)[1].is_number())
        return std::nullopt;
    selection.line = *line;
    selection.box = *box;
    selection.backward = pagescript::Flag(json, "backward");
    selection.viewWidth = (*view)[0].get<double>();
    selection.viewHeight = (*view)[1].get<double>();
    if (!(selection.viewWidth >= 1) || !(selection.viewHeight >= 1)) return std::nullopt;
    return selection;
}

std::optional<Point> Place(const Selection& selection, double viewWidth, double viewHeight, double buttonWidth, double buttonHeight)
{
    constexpr double kGap = 6, kEdge = 4;
    if (!(viewWidth > 0) || !(viewHeight > 0) || !(selection.viewWidth > 0)
        || buttonWidth + 2 * kEdge > viewWidth || buttonHeight + 2 * kEdge > viewHeight) return std::nullopt;
    const double scale = viewWidth / selection.viewWidth;
    const double left = selection.line.x * scale, right = left + selection.line.width * scale;
    const double top = selection.line.y * scale, bottom = top + selection.line.height * scale;
    if (bottom <= 0 || top >= viewHeight || right <= 0 || left >= viewWidth) return std::nullopt;

    // Over the end of the text that was reached last.
    const double end = selection.backward ? left : right;
    const double x = std::clamp(end - buttonWidth / 2, kEdge, viewWidth - buttonWidth - kEdge);
    const double under = bottom + kGap, over = top - kGap - buttonHeight;
    const bool fitsUnder = under + buttonHeight + kEdge <= viewHeight, fitsOver = over >= kEdge;
    double y = 0;
    if (selection.backward ? fitsOver : !fitsUnder && fitsOver) y = over;
    else if (fitsUnder) y = under;
    else y = viewHeight - buttonHeight - kEdge;     // one line as tall as the view
    return Point { x, std::clamp(y, kEdge, viewHeight - buttonHeight - kEdge) };
}

std::string Shortened(std::string_view text, size_t characters)
{
    if (Characters(text) <= characters) return std::string(text);
    size_t end = 0, count = 0;
    while (end < text.size() && count < characters) {
        ++end;
        while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) ++end;
        ++count;
    }
    while (end && text[end - 1] == ' ') --end;
    return std::string(text.substr(0, end)) + "…";
}

} // namespace summit::selectionsearch
