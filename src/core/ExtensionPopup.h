#pragma once
// The size of an extension's popup: its page's, as in other browsers, within
// these limits. No toolkit types.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace summit::extensionpopup {
// In CSS pixels. The first size is there until the page is measured.
constexpr int kMinWidth = 120, kMinHeight = 40, kMaxWidth = 800, kMaxHeight = 600, kFirstWidth = 360, kFirstHeight = 120;

struct Size {
    int width = kFirstWidth, height = kFirstHeight;
    bool operator==(const Size& other) const { return width == other.width && height == other.height; }
};

class Fitting {
public:
    // What the page asks for, and the width that it was laid out in without a
    // scroll bar. beside, below: the room that its scroll bars take now, 0
    // where they lie over the page. at: a steady clock, in milliseconds.
    Size next(int width, int height, int now, int beside, int below, int64_t at)
    {
        Size size { std::clamp(width, kMinWidth, kMaxWidth), std::clamp(height, kMinHeight, kMaxHeight) };
        // Narrower, but never by turns: not to a width that proved too small, and
        // not again by the same share, as a width in parts of the popup's (50vw) asks.
        // What a page asks for later than kReaction is its own change, no answer to ours.
        const bool answer = at - narrowed < kReaction;
        if (size.width < now) {
            if (!answer) tooNarrow = narrowedTo = 0;
            const bool share = narrowedTo == now && std::abs(size.width * narrowedFrom - now * now) <= narrowedFrom;
            if (size.width <= tooNarrow || share) size.width = std::clamp(now, kMinWidth, kMaxWidth);
            else {
                narrowedFrom = now;
                narrowedTo = size.width;
                narrowed = at;
            }
        } else if (size.width > now && narrowedTo == now && answer) tooNarrow = now;
        // A page that is larger than the popup may be scrolls: its bar must not
        // take the room that the page needs the other way.
        if (height > kMaxHeight) size.width = std::min(size.width + beside, kMaxWidth);
        if (width > kMaxWidth) size.height = std::min(size.height + below, kMaxHeight);
        return size;
    }

private:
    static constexpr int64_t kReaction = 1000;
    int narrowedFrom = 0, narrowedTo = 0, tooNarrow = 0;
    int64_t narrowed = -kReaction;
};

// The body of an async function with the parameter `last`: answers with
// what Fitting::next takes, without the clock, as text, once the page asks for something
// else than `last` and has kept still for a moment. An empty `last` is the
// first question: answered at once, if the page has a body yet.
inline const std::string kFollowSize = R"(
const root = document.documentElement, limit = )" + std::to_string(kMaxHeight) + R"(;
const measure = () => {
    const body = document.body;
    if (!body)
        return '';
    const style = getComputedStyle(body), outer = getComputedStyle(root), box = body.getBoundingClientRect();
    const sum = (style, names) => names.reduce((all, name) => all + (parseFloat(style[name]) || 0), 0);
    const height = Math.ceil(box.height + sum(style, ['marginTop', 'marginBottom']));
    const around = sum(outer, ['paddingLeft', 'paddingRight', 'borderLeftWidth', 'borderRightWidth']);
    const own = box.width + sum(style, ['marginLeft', 'marginRight']) + around;
    // scrollWidth is never less than the popup's width. Where the page names its own
    // width it counts only when something sticks out, so the popup can become narrower.
    const widthOf = element => element.computedStyleMap().get('width'), named = [root, body].some(element => widthOf(element)?.unit === 'px');
    // A body that is as wide as its content, as in a flex root: how wide it would be with room for all of it.
    let fitted = 0;
    if (!named && !widthOf(body)?.unit && !root.scrollLeft && /flex|grid|inline|table/.test(outer.display + ' ' + style.display)) {
        const sheet = new CSSStyleSheet(), sheets = [...document.adoptedStyleSheets], room = )" + std::to_string(kMaxWidth) + R"(;
        sheet.replaceSync(`:root { width: ${room}px !important; box-sizing: border-box !important; }`);
        document.adoptedStyleSheets = [...sheets, sheet];
        const width = body.getBoundingClientRect().width + sum(style, ['marginLeft', 'marginRight']) + around;
        document.adoptedStyleSheets = sheets;
        if (width < room - 1)
            fitted = width;
    }
    const inside = named && style.overflowX === 'visible' ? body.scrollWidth + sum(style, ['marginLeft', 'marginRight']) : 0;
    const known = named || fitted > 0, wide = known && root.scrollWidth <= root.clientWidth ? Math.max(inside, fitted) : root.scrollWidth;
    // A scroll bar goes when the popup is high enough: a page without a width of its own gets its room back.
    const beside = innerWidth - root.clientWidth, bar = height <= limit ? beside : 0;
    return JSON.stringify([Math.ceil(Math.max(wide, own)) + (known ? 0 : bar), height, root.clientWidth + bar, beside, innerHeight - root.clientHeight]);
};
// The first answer doesn't wait: some pages choose their height by the popup's, once, as they start.
// It only makes the popup larger; whether it gets smaller is for the page at rest.
const first = last ? '' : measure();
if (first) {
    const [width, height, now, ...bars] = JSON.parse(first);
    return JSON.stringify([Math.max(width, now), Math.max(height, innerHeight), now, ...bars]);
}
return await new Promise(done => {
    let timer = 0;
    const sizes = new ResizeObserver(() => {
        clearTimeout(timer);
        timer = setTimeout(() => {
            const now = measure();
            if (!now || now === last)
                return;
            sizes.disconnect();
            done(now);
        }, 100);
    });
    sizes.observe(root);
    if (document.body)
        sizes.observe(document.body);
});)";
}
