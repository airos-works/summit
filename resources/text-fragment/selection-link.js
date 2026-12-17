// Copy Link with Highlight (#644): a text directive ("text=prefix-,start,end,-suffix",
// https://wicg.github.io/scroll-to-text-fragment/) for the page's selection. Summit runs
// it in an isolated world of its own; the browser adds it to the page's clean address.
//
// The page's visible text is flattened as WebKit's finder searches it
// (Source/WebCore/dom/FragmentDirectiveRangeFinder.cpp): hidden elements left out,
// whitespace collapsed, blocks apart. The directive starts small and grows (context
// words, longer start and end) until the first match WebKit's algorithm would find,
// run here on the flattened text, is the selection itself. Returns JSON:
// {"directive", "text"} or {"error"}. Without a document (tests,
// tools/test-text-fragment.mjs) it returns its functions.
(() => {
    'use strict';
    const kMaxText = 3 * 1024 * 1024;
    // A selection of up to this many words in one block is matched exactly.
    const kExactWords = 10, kExactLength = 300;
    const kTermWords = 3, kMaxTermWords = 10, kMaxContextWords = 5;
    // What WebKit's finder never searches (#search-invisible), and elements
    // whose text nodes are not rendered (so not searched either).
    const kInvisible = new Set(['SCRIPT', 'STYLE', 'NOSCRIPT', 'TEMPLATE', 'IFRAME', 'OBJECT', 'EMBED', 'VIDEO', 'AUDIO',
        'IMG', 'METER', 'PROGRESS', 'SELECT', 'TEXTAREA', 'CANVAS']);
    const kNoBoundary = /[\p{Script=Han}\p{Script=Hiragana}\p{Script=Katakana}\p{Script=Thai}\p{Script=Lao}\p{Script=Khmer}\p{Script=Myanmar}]/u;
    const kWord = /[\p{L}\p{N}\p{M}]/u;

    // Lower case and folded quote marks, one code unit for one (indexes
    // stay those of the text); block breaks count as spaces.
    function lower(text) {
        let out = '';
        for (const c of text) {
            let l = c.toLowerCase();
            if (l.length !== c.length) l = c;
            if (/[\u2018\u2019\u201A\u201B\u02BC\u2032]/.test(l)) l = "'";
            else if (/[\u201C\u201D\u201E\u201F\u2033]/.test(l)) l = '"';
            else if (l === '\n') l = ' ';
            out += l;
        }
        return out;
    }

    // A word boundary as ICU sees one, erring towards more of them (more
    // matches, so a directive is only kept when it is certainly unique).
    function isWord(c) {
        return c !== undefined && kWord.test(c) && !kNoBoundary.test(c);
    }
    function atBoundary(text, index) {
        return index <= 0 || index >= text.length || !(isWord(text[index - 1]) && isWord(text[index]));
    }
    function indexOf(text, query, from, startBounded, endBounded) {
        for (let index = text.indexOf(query, from); index >= 0; index = text.indexOf(query, index + 1)) {
            if ((!startBounded || atBoundary(text, index)) && (!endBounded || atBoundary(text, index + query.length)))
                return index;
        }
        return -1;
    }
    function skipSpaces(text, index) {
        while (index < text.length && text[index] === ' ') ++index;
        return index;
    }

    // WebKit's findRangeFromTextDirective on lowered text: [start, end] of
    // the first match, or null. Terms are lowered too.
    function find(text, terms) {
        const mustEnd = !!terms.end || !terms.suffix;
        let position = 0;
        while (position <= text.length) {
            let start;
            if (terms.prefix) {
                const prefix = indexOf(text, terms.prefix, position, true, false);
                if (prefix < 0) return null;
                position = prefix + 1;
                const after = skipSpaces(text, prefix + terms.prefix.length);
                if (after >= text.length) return null;
                const found = indexOf(text, terms.start, after, false, mustEnd);
                if (found < 0) return null;
                if (found !== after) continue;
                start = found;
            } else {
                start = indexOf(text, terms.start, position, true, mustEnd);
                if (start < 0) return null;
                position = start + 1;
            }
            let end = start + terms.start.length, from = end;
            for (;;) {
                if (terms.end) {
                    const found = indexOf(text, terms.end, from, true, !terms.suffix);
                    if (found < 0) return null;
                    end = found + terms.end.length;
                }
                if (!terms.suffix) return [start, end];
                const after = skipSpaces(text, end);
                const suffix = indexOf(text, terms.suffix, after, false, true);
                if (suffix < 0) return null;
                if (suffix === after) return [start, end];
                if (!terms.end) break;
                from = end;
            }
        }
        return null;
    }

    function encode(term) {
        return encodeURIComponent(term).replace(/-/g, '%2D');
    }
    function words(text) {
        return text.split(/[ \n]+/).filter(Boolean);
    }

    // The directive for flat[start, end) (whole words; blocks apart with
    // "\n", single spaces), or null when none matches it first.
    function generate(flat, start, end) {
        const lowered = lower(flat);
        const selected = flat.slice(start, end);
        if (!selected.trim()) return null;
        const blocks = selected.split('\n');
        const single = blocks.length === 1;
        const first = words(blocks[0]), last = words(blocks[blocks.length - 1]);
        // Context words: those of the block before (or after) the selection
        // in the same block, else in the block next to it; never across a
        // block's edge.
        const beforeText = flat.slice(0, start).replace(/[ \n]+$/, '');
        const before = words(beforeText.slice(beforeText.lastIndexOf('\n') + 1));
        const afterText = flat.slice(end).replace(/^[ \n]+/, '');
        const afterBreak = afterText.indexOf('\n');
        const after = words(afterBreak < 0 ? afterText : afterText.slice(0, afterBreak));
        const check = (terms) => {
            const low = {};
            for (const key of Object.keys(terms)) low[key] = terms[key] ? lower(terms[key]) : '';
            const match = find(lowered, low);
            return match && match[0] === start && match[1] === end;
        };
        const directive = (terms) => 'text=' + (terms.prefix ? encode(terms.prefix) + '-,' : '') + encode(terms.start)
            + (terms.end ? ',' + encode(terms.end) : '') + (terms.suffix ? ',-' + encode(terms.suffix) : '');
        const attempt = (exact) => {
            let k1 = 0, k2 = 0, n1 = 0, n2 = 0;
            const room = () => single ? first.length - k1 - k2 : Infinity;
            if (!exact) {
                k1 = Math.min(kTermWords, first.length);
                k2 = Math.min(kTermWords, last.length);
                if (single) {
                    k1 = Math.min(k1, Math.floor(first.length / 2));
                    k2 = Math.min(k2, first.length - k1);
                }
                if (!k1 || !k2) return null;
            }
            const terms = (n1, n2, k1, k2) => ({
                prefix: n1 ? before.slice(before.length - n1).join(' ') : '',
                start: exact ? selected : first.slice(0, k1).join(' '),
                end: exact ? '' : last.slice(last.length - k2).join(' '),
                suffix: n2 ? after.slice(0, n2).join(' ') : '',
            });
            for (let step = 0; step < 24; ++step) {
                if (check(terms(n1, n2, k1, k2))) return directive(terms(n1, n2, k1, k2));
                // The smallest addition that is enough: a word after, a word
                // before, a longer end or start; else all of them, and again.
                const more = [];
                if (n2 < Math.min(kMaxContextWords, after.length)) more.push([n1, n2 + 1, k1, k2]);
                if (n1 < Math.min(kMaxContextWords, before.length)) more.push([n1 + 1, n2, k1, k2]);
                if (!exact && k2 < Math.min(kMaxTermWords, last.length) && room() > 0) more.push([n1, n2, k1, k2 + 1]);
                if (!exact && k1 < Math.min(kMaxTermWords, first.length) && room() > 0) more.push([n1, n2, k1 + 1, k2]);
                if (!more.length) break;
                for (const next of more)
                    if (check(terms(...next))) return directive(terms(...next));
                for (const next of more) [n1, n2, k1, k2] = [Math.max(n1, next[0]), Math.max(n2, next[1]), Math.max(k1, next[2]), Math.max(k2, next[3])];
                if (single && k1 + k2 > first.length) k1 = first.length - k2;
            }
            return null;
        };
        const short = single && first.length <= kExactWords && selected.length <= kExactLength;
        if (short) return attempt(true);
        // A start and an end; in one block, the whole text as a last resort.
        return attempt(false) || (single && selected.length <= 4 * kExactLength ? attempt(true) : null);
    }

    if (typeof document === 'undefined') return { generate, find, lower };

    // The page's visible text as WebKit searches it, and where the
    // selection is in it.
    function flatten(range) {
        const parts = [];
        let length = 0, pending = '', start = -1, end = -1, lastBlock = null;
        const styles = new Map();
        const style = (element) => {
            let found = styles.get(element);
            if (!found) {
                const computed = getComputedStyle(element);
                found = { display: computed.display, visibility: computed.visibility, whiteSpace: computed.whiteSpace };
                styles.set(element, found);
            }
            return found;
        };
        const isBlock = (element) => {
            const display = style(element).display;
            return !(display.startsWith('inline') || display === 'contents' || display.startsWith('ruby'));
        };
        const blockOf = (node) => {
            let element = node.parentElement;
            while (element && element !== document.documentElement && !isBlock(element)) element = element.parentElement;
            return element;
        };
        const append = (text) => {
            if (pending && length) { parts.push(pending); length += 1; }
            pending = '';
            parts.push(text);
            length += text.length;
        };
        const root = document.body || document.documentElement;
        const walker = document.createTreeWalker(root, NodeFilter.SHOW_ELEMENT | NodeFilter.SHOW_TEXT, {
            acceptNode(node) {
                if (node.nodeType === Node.TEXT_NODE) return NodeFilter.FILTER_ACCEPT;
                if (kInvisible.has(node.tagName) || style(node).display === 'none') return NodeFilter.FILTER_REJECT;
                return NodeFilter.FILTER_ACCEPT;
            },
        });
        for (let node = walker.nextNode(); node; node = walker.nextNode()) {
            if (node.nodeType !== Node.TEXT_NODE) {
                if (node.tagName === 'BR') pending = '\n';
                continue;
            }
            const parent = node.parentElement;
            if (!parent || style(parent).visibility !== 'visible') continue;
            const block = blockOf(node);
            if (block !== lastBlock) {
                if (lastBlock !== null) pending = '\n';
                lastBlock = block;
            }
            const data = node.data;
            let from = -1, to = -1;
            if (range.intersectsNode(node)) {
                from = node === range.startContainer ? range.startOffset : 0;
                to = node === range.endContainer ? range.endOffset : data.length;
            }
            const preserve = /^(pre|break-spaces)/.test(style(parent).whiteSpace);
            for (let i = 0; i <= data.length; ++i) {
                if (i === from && start < 0) start = length;
                if (i === to) end = length;
                if (i === data.length) break;
                const c = data[i];
                if (c === '\n' && preserve) pending = '\n';
                else if (/\s/.test(c)) {
                    if (preserve) append(' ');
                    else if (pending !== '\n') pending = ' ';
                } else {
                    let run = c;
                    // The rest of a run of other characters at once.
                    while (i + 1 < data.length && i + 1 !== from && i + 1 !== to && !/\s/.test(data[i + 1])) run += data[++i];
                    append(run);
                }
            }
            if (length > kMaxText) return null;
        }
        return { text: parts.join(''), start, end };
    }

    const selection = getSelection();
    if (!selection || selection.isCollapsed || !selection.rangeCount)
        return JSON.stringify({ error: 'Select some text on the page first.' });
    const flat = flatten(selection.getRangeAt(0));
    if (!flat) return JSON.stringify({ error: 'This page is too long for a link to a passage.' });
    let { text, start, end } = flat;
    if (start < 0 || end < 0) return JSON.stringify({ error: 'The selection is not in the page’s text.' });
    // Whole words (a selection that ends inside one takes all of it, not
    // the punctuation after it), without the spaces around them.
    while (start < end && /[ \n]/.test(text[start])) ++start;
    while (end > start && /[ \n]/.test(text[end - 1])) --end;
    while (start > 0 && start < end && isWord(text[start - 1]) && isWord(text[start])) --start;
    while (end < text.length && end > start && isWord(text[end - 1]) && isWord(text[end])) ++end;
    if (start >= end) return JSON.stringify({ error: 'Select some text on the page first.' });
    const directive = generate(text, start, end);
    if (!directive) return JSON.stringify({ error: 'Summit could not make a link that leads only to this passage.' });
    return JSON.stringify({ directive, text: text.slice(start, end).replace(/\n/g, ' ') });
})()
