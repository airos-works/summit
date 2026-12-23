#include "ScrollChrome.h"

#include "PageScriptText.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace summit::scrollchrome {

const char* const kScript = R"js((() => {
if (globalThis.summitScrollChrome) return;
const handler = globalThis.webkit && webkit.messageHandlers && webkit.messageHandlers.summitScrollChrome;
if (!handler) return;
const step = 8, pause = 60;
const numbers = new WeakMap();
let next = 0, timer = 0, sentAt = 0, sentTop = -1, sentFrom = -1, target = null;
const send = () => {
  timer = 0;
  const root = document.scrollingElement || document.documentElement;
  if (!root || document.fullscreenElement) return;
  const element = target && target.isConnected && target !== root ? target : root;
  let from = 0;
  if (element !== root) {
    // An element that is scrolled in the page's place, as in mail and chat
    // pages; a list or a code box in the page is not.
    if (element.clientWidth * element.clientHeight < innerWidth * innerHeight * .6) return;
    from = numbers.get(element);
    if (!from) numbers.set(element, from = ++next);
  }
  const top = Math.max(0, element.scrollTop), view = element === root ? innerHeight : element.clientHeight;
  const maximum = Math.max(0, element.scrollHeight - element.clientHeight);
  if (from === sentFrom && Math.abs(top - sentTop) < step && top > 0) return;
  sentFrom = from;
  sentTop = top;
  sentAt = Date.now();
  const snaps = (type) => !!type && type !== 'none' && !/^(x|inline)\b/.test(type);
  const snap = element === root ? snaps(getComputedStyle(document.documentElement).scrollSnapType) || (document.body && snaps(getComputedStyle(document.body).scrollSnapType))
    : snaps(getComputedStyle(element).scrollSnapType);
  try { Promise.resolve(handler.postMessage(JSON.stringify({ top, maximum, view, snap: !!snap, from }))).catch(() => {}); } catch (error) { }
};
const events = new AbortController();
document.addEventListener('scroll', (event) => {
  if (!event.isTrusted) return;
  target = event.target === document ? null : event.target;
  if (!timer) timer = setTimeout(send, Math.max(0, pause - (Date.now() - sentAt)));
}, { capture: true, passive: true, signal: events.signal });
globalThis.summitScrollChrome = { stop() { clearTimeout(timer); events.abort(); delete globalThis.summitScrollChrome; } };
})();)js";

const char* const kStopScript = "(() => { if (globalThis.summitScrollChrome) summitScrollChrome.stop(); })();";

std::optional<Position> ParseMessage(std::string_view text)
{
    if (text.size() > 1024) return std::nullopt;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object() || !json.contains("top")) return std::nullopt;
    Position position;
    position.top = pagescript::Number(json, "top", -1);
    position.maximum = pagescript::Number(json, "maximum", -1);
    position.view = pagescript::Number(json, "view", -1);
    position.snaps = pagescript::Flag(json, "snap");
    position.scroller = pagescript::Integer(json, "from");
    for (double value : { position.top, position.maximum, position.view })
        if (!std::isfinite(value) || value < 0) return std::nullopt;
    return position;
}

bool Toolbar::Set(bool hidden)
{
    if (fHidden == hidden) return false;
    fHidden = hidden;
    return true;
}

bool Toolbar::Show()
{
    fKnown = false;     // what comes next may be another page
    return Set(false);
}

bool Toolbar::SetNeeded(bool needed)
{
    // Asked with every message: only a change starts the way anew, or slow
    // scrolling would never add up.
    if (fNeeded != needed) fTurn = fLast.top;
    fNeeded = needed;
    return needed && Set(false);
}

bool Toolbar::Scrolled(const Position& position, int64_t now)
{
    const Position last = std::exchange(fLast, position);
    // Another scroller, or the page was laid out again (a window size, a
    // zoom): its position is a new start. So is being pushed up because the
    // page became shorter. The toolbar's own going and coming moves nothing
    // else, and one turn of a wheel may be all that is told after it.
    const bool laidOut = std::abs(last.view - position.view) > fHeight + 1 || (position.maximum < last.maximum && position.top < last.top && position.top >= position.maximum - 1);
    if (!fKnown || last.scroller != position.scroller || laidOut) {
        const bool first = !std::exchange(fKnown, true);
        fTurn = position.top;
        if (first && position.top > fHeight) return false;
    }
    // A page that has little more to show than the toolbar's own height, or
    // that snaps (every change of its height moves it), keeps the toolbar.
    // A page already scrolled with the toolbar hidden gets it back only
    // when it can no longer be scrolled that far at all.
    const double enough = std::max(3 * fHeight, position.view / 2);
    if (fNeeded || position.snaps || position.top <= (fHidden ? 1 : fHeight) || position.maximum < (fHidden ? fHeight : enough)) {
        fTurn = position.top;
        const bool changed = Set(false);
        if (changed) { fChanged = now; fSettling = true; }
        return changed;
    }
    if (fSettling && now - fChanged < kSettle) {
        fTurn = position.top;
        return false;
    }
    fSettling = false;
    fTurn = fHidden ? std::max(fTurn, position.top) : std::min(fTurn, position.top);
    if (std::abs(position.top - fTurn) < (fHidden ? kShowAfter : kHideAfter)) return false;
    fTurn = position.top;
    fChanged = now;
    fSettling = true;
    return Set(!fHidden);
}

} // namespace summit::scrollchrome
