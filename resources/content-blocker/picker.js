/*
 * Summit's Block Element picker (issue #320). MIT licence.
 *
 * The browser evaluates this script in a private isolated world of the
 * page's main frame (evaluating it again keeps what is there), then drives
 * it with snippets that return JSON values:
 *
 *   summitPicker.start([x, y])  overlay on; picks what is under the pointer
 *                               (x, y: an optional first point, viewport px)
 *   summitPicker.state()        {state: "picking"|"picked"|"cancelled",
 *                                candidates: [{selector, count}], url}
 *   summitPicker.preview(sel)   hides what sel matches, showing again what the
 *                               last preview hid: the count, -1 if invalid
 *   summitPicker.finish()       overlay off, previews undone
 *
 * While picking, the overlay takes every pointer event (none reaches the
 * page). Click or Enter picks, Escape cancels, the Up and Down arrows (or the
 * wheel with Alt or Shift held) move the pick to the parent and back.
 * Candidates go from most specific (fewest matches) to most general.
 */
(() => {
    'use strict';
    if (globalThis.summitPicker) return;

    const doc = document;
    const make = (name) => doc.createElementNS('http://www.w3.org/1999/xhtml', name);
    const HOST_STYLE = 'all: initial !important; position: fixed !important; inset: 0 !important;'
        + ' z-index: 2147483647 !important; display: block !important; pointer-events: none !important;'
        + ' margin: 0 !important; border: 0 !important; padding: 0 !important; width: auto !important;'
        + ' height: auto !important; background: transparent !important; overflow: visible !important;'
        + ' transform: none !important; filter: none !important; opacity: 1 !important;'
        + ' visibility: visible !important; clip-path: none !important; contain: none !important;';
    const CSS = `
        .veil { position: fixed; inset: 0; pointer-events: auto; cursor: crosshair; background: transparent; }
        .veil.off { pointer-events: none; cursor: auto; }
        .box { position: fixed; display: none; box-sizing: border-box; pointer-events: none;
            border: 2px solid #1a73e8; outline: 1px solid rgba(255, 255, 255, 0.9);
            background: rgba(26, 115, 232, 0.2); border-radius: 2px; }
        .box.picked { border-color: #e8710a; background: rgba(232, 113, 10, 0.2); }
        .tag { position: fixed; display: none; pointer-events: none; box-sizing: border-box;
            max-width: min(480px, 90vw); overflow: hidden; white-space: nowrap; text-overflow: ellipsis;
            padding: 0 6px; border: 1px solid rgba(255, 255, 255, 0.35); border-radius: 3px;
            background: #1b1b1f; color: #f1f1f1; box-shadow: 0 1px 4px rgba(0, 0, 0, 0.5);
            font: 12px/18px system-ui, -apple-system, "Noto Sans", "DejaVu Sans", sans-serif;
            letter-spacing: normal; text-align: left; direction: ltr; }
        .tag .name { color: #8ab4f8; font-weight: 600; }
        .tag .size { color: #b0b0b0; margin-left: 6px; }`;
    const EVENTS = ['pointermove', 'mousemove', 'pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click',
        'dblclick', 'auxclick', 'contextmenu', 'pointerover', 'pointerout', 'mouseover', 'mouseout',
        'touchstart', 'touchmove', 'touchend', 'touchcancel', 'wheel', 'keydown', 'scroll', 'resize'];
    const KEYS = new Set(['Escape', 'ArrowUp', 'ArrowDown', 'Enter']);

    let mode = 'cancelled';      // "picking", "picked" or "cancelled"
    let host = null, veil = null, box = null, tag = null;
    let current = null, picked = null, chain = [], level = 0;
    let candidates = [], previewed = [];
    let touch = null;
    let pointX = -1, pointY = -1, frame = 0;
    const swallowKeys = new Set();

    const esc = globalThis.CSS && CSS.escape ? (s) => CSS.escape(s) : (s) => Array.from(String(s), (c, i) => {
        const code = c.codePointAt(0);
        if (!code) return '\uFFFD';
        if (code < 32 || code === 127 || (/\d/.test(c) && (i === 0 || (i === 1 && s[0] === '-'))))
            return '\\' + code.toString(16) + ' ';
        if (c === '-' && s.length === 1) return '\\-';
        return code >= 128 || /[\w-]/.test(c) ? c : '\\' + c;
    }).join('');
    const quote = (v) => v.replace(/["\\]/g, '\\$&').replace(/[\x00-\x1f\x7f]/g,
        (c) => '\\' + c.charCodeAt(0).toString(16) + ' ');

    // Ids and classes made by tools and frameworks change from one page load
    // (or build) to the next: long tokens, numbers, letter-digit soup,
    // random case ("bdVaJa"), CSS-in-JS and CSS module hashes.
    function generated(token) {
        if (token.length > 40 || /\d{4,}/.test(token) || /[^\w-]/.test(token)) return true;
        if (/^(?:css|sc|jsx|svelte|emotion|astro|tw)-|^jss\d+$/i.test(token)) return true;
        for (const part of token.split(/[-_]+/)) {
            if (part.length < 5 || /^\d+x\d+$/.test(part)) continue; // "300x250" is an ad size
            if (/\d/.test(part) && /[a-z]/i.test(part) && (part.match(/\d[a-z]|[a-z]\d/gi) || []).length >= 2) return true;
            if (part !== part.toUpperCase() && (part.match(/[A-Z][a-z]?(?=[A-Z]|$)/g) || []).length >= 2) return true;
        }
        return false;
    }

    const stableClasses = (el) => Array.from(el.classList).filter((c) => !generated(c)).slice(0, 4).map(esc);

    // Child paths ("div.foo > div:nth-of-type(2)"): the shortest that finds
    // only this element, and the one from the nearest ancestor with a stable
    // id (or body) when that is at most three steps longer.
    function pathsFor(el) {
        const parts = [];
        let unique = 0, anchored = false;
        for (let e = el; e && e.nodeType === 1; e = e.parentElement) {
            if (e === doc.body || e === doc.documentElement || (e.id && !generated(e.id))) {
                parts.unshift(e === doc.body || e === doc.documentElement ? e.localName : '#' + esc(e.id));
                anchored = true;
                break;
            }
            if (parts.length >= 12 || (unique && parts.length >= unique + 3)) break;
            let part = esc(e.localName);
            const cls = stableClasses(e)[0];
            if (cls) part += '.' + cls;
            const parent = e.parentElement;
            if (parent) {
                let same = 0, index = 0;
                for (let c = parent.firstElementChild; c; c = c.nextElementSibling) {
                    if (c.localName === e.localName) {
                        same++;
                        if (c === e) index = same;
                    }
                }
                if (same > 1) part += ':nth-of-type(' + index + ')';
            }
            parts.unshift(part);
            try {
                if (!unique && doc.querySelectorAll(parts.join(' > ')).length === 1) unique = parts.length;
            } catch (error) {
                return [];
            }
        }
        const paths = unique ? [parts.slice(-unique).join(' > ')] : [];
        if (anchored || !unique) paths.push(parts.join(' > '));
        return paths;
    }

    // Selectors for the element, each checked to match it, with the number of
    // elements it matches: fewest first, then id, src/href, classes, path.
    function candidatesFor(el) {
        const out = [], seen = new Set();
        const add = (selector, rank) => {
            if (!selector || seen.has(selector)) return;
            seen.add(selector);
            try {
                if (el.matches(selector)) out.push({ selector, count: doc.querySelectorAll(selector).length, rank });
            } catch (e) {
                // not a selector this engine takes
            }
        };
        const name = esc(el.localName);
        if (el.id && !generated(el.id)) add('#' + esc(el.id), 0);
        for (const attr of ['src', 'href']) {
            const value = el.getAttribute(attr);
            if (!value || /^(?:data|javascript|blob):/i.test(value)) continue;
            if (value.length <= 200) add(`${name}[${attr}="${quote(value)}"]`, 1);
            const path = value.split(/[?#]/)[0];
            if (path !== value && path.length >= 10) add(`${name}[${attr}^="${quote(path)}"]`, 1);
            const origin = /^(?:https?:)?\/\/[^/?#]+\//i.exec(value);
            if (origin && origin[0] !== path) add(`${name}[${attr}^="${quote(origin[0])}"]`, 1);
        }
        const classes = stableClasses(el).map((c) => '.' + c);
        if (classes.length) {
            add(name + classes.join(''), 2);
            add(classes.join(''), 2);
            if (classes.length > 1) for (const c of classes) add(name + c, 2);
        }
        for (const path of pathsFor(el)) add(path, 3);
        out.sort((a, b) => a.count - b.count || a.rank - b.rank);
        return out.slice(0, 12).map(({ selector, count }) => ({ selector, count }));
    }

    // ---- The overlay ----------------------------------------------------

    function build() {
        host = make('summit-picker');
        host.setAttribute('style', HOST_STYLE);
        const root = host.attachShadow({ mode: 'closed' });
        const style = make('style');
        style.textContent = CSS;
        veil = make('div');
        veil.className = 'veil';
        box = make('div');
        box.className = 'box';
        tag = make('div');
        tag.className = 'tag';
        root.append(style, veil, box, tag);
        attach();
    }

    function attach() {
        if (!doc.documentElement) return;
        doc.documentElement.appendChild(host);
        try {
            // The top layer: above page dialogs, and out of a transformed <html>.
            host.popover = 'manual';
            host.showPopover();
        } catch (e) {
            // no popovers: the z-index has to do
        }
    }

    function describe(el, rect) {
        tag.textContent = '';
        const name = make('span');
        name.className = 'name';
        name.textContent = el.localName + (el.id ? '#' + el.id : '')
            + Array.from(el.classList).slice(0, 3).map((c) => '.' + c).join('');
        const size = make('span');
        size.className = 'size';
        size.textContent = Math.round(rect.width) + ' \u00d7 ' + Math.round(rect.height);
        tag.append(name, size);
    }

    function draw() {
        if (!host) return;
        if (!host.isConnected) attach(); // the page threw it out
        const el = mode === 'picked' ? picked : current;
        const rect = el && el.isConnected ? el.getBoundingClientRect() : null;
        if (!rect || (!rect.width && !rect.height)) {
            box.style.display = tag.style.display = 'none';
            return;
        }
        Object.assign(box.style, { display: 'block', left: rect.left + 'px', top: rect.top + 'px',
            width: rect.width + 'px', height: rect.height + 'px' });
        box.classList.toggle('picked', mode === 'picked');
        describe(el, rect);
        tag.style.display = 'block';
        const width = tag.offsetWidth || 0, height = tag.offsetHeight || 20;
        const top = rect.top - height - 3 >= 0 ? rect.top - height - 3
            : Math.min(rect.bottom + 3, innerHeight - height);
        Object.assign(tag.style, { top: Math.max(0, top) + 'px',
            left: Math.max(0, Math.min(rect.left, innerWidth - width)) + 'px' });
    }

    function under(x, y) {
        const list = doc.elementsFromPoint ? doc.elementsFromPoint(x, y)
            : doc.elementFromPoint ? [doc.elementFromPoint(x, y)] : [];
        for (const el of list) {
            if (el && el !== host && el !== doc.documentElement && el !== doc.body) return el;
        }
        return null;
    }

    function hover() {
        frame = 0;
        if (mode !== 'picking' || pointX < 0) return draw();
        const el = under(pointX, pointY);
        if (el && el !== chain[0]) {
            chain = [el];
            level = 0;
            current = el;
        }
        draw();
    }

    function later() {
        if (!frame) frame = requestAnimationFrame(hover);
    }

    function climb(up) {
        if (!current) return;
        if (up) {
            const parent = chain[level].parentElement;
            if (!parent || parent === doc.body || parent === doc.documentElement) return;
            if (level === chain.length - 1) chain.push(parent);
            level++;
        } else if (level > 0) {
            level--;
        }
        current = chain[level];
        draw();
    }

    function pick(el) {
        if (!el) return;
        picked = el;
        mode = 'picked';
        candidates = candidatesFor(el);
        if (veil) veil.classList.add('off'); // the page is the page's again
        draw();
    }

    function cancel() {
        mode = 'cancelled';
        teardown();
    }

    // The keyup (and keypress) of a key the picker took, even after the
    // picker is gone (Escape).
    function drain(e) {
        if (!swallowKeys.has(e.key)) return;
        e.stopImmediatePropagation();
        e.preventDefault();
        if (e.type !== 'keyup') return;
        swallowKeys.delete(e.key);
        if (swallowKeys.size) return;
        removeEventListener('keyup', drain, true);
        removeEventListener('keypress', drain, true);
    }

    function onKey(e) {
        if (e.type !== 'keydown' || !KEYS.has(e.key) || (mode === 'picked' && e.key !== 'Escape')) return;
        swallowKeys.add(e.key);
        addEventListener('keyup', drain, true);
        addEventListener('keypress', drain, true);
        e.stopImmediatePropagation();
        e.preventDefault();
        if (e.key === 'Escape') cancel();
        else if (e.key === 'Enter') pick(current);
        else climb(e.key === 'ArrowUp');
    }

    function onEvent(e) {
        const type = e.type;
        if (type === 'scroll' || type === 'resize') return later();
        if (!e.isTrusted) return; // the page's own events choose nothing
        if (type.startsWith('key')) return onKey(e);
        if (mode !== 'picking' || e.target !== host) return;
        e.stopImmediatePropagation();
        if (type === 'wheel') {
            if (e.altKey || e.shiftKey) {
                e.preventDefault();
                climb(e.deltaY < 0);
            }
            return; // a plain wheel scrolls the page
        }
        if (type.startsWith('touch')) {
            // WPE need not synthesize a click after a prevented pointerdown.
            // Do not select on a scroll or a pinch, or activate a link underneath.
            if (type === 'touchstart') touch = e.touches.length === 1 ? e.touches[0] : null;
            else if (touch && type === 'touchmove') {
                const next = e.touches[0];
                if (!next || Math.hypot(next.clientX - touch.clientX, next.clientY - touch.clientY) > 10)
                    touch = null;
            } else if (type === 'touchend' && touch) {
                e.preventDefault();
                pointX = touch.clientX;
                pointY = touch.clientY;
                touch = null;
                hover();
                pick(current);
            } else touch = null;
            return;
        }
        e.preventDefault(); // no focus change, selection, navigation or page menu
        if (type === 'pointermove' || type === 'mousemove') {
            pointX = e.clientX;
            pointY = e.clientY;
            later();
        } else if (type === 'click' && e.button === 0) {
            if (pointX !== e.clientX || pointY !== e.clientY || !current) {
                pointX = e.clientX;
                pointY = e.clientY;
                hover();
            }
            pick(current);
        }
    }

    function listen(on) {
        for (const type of EVENTS) {
            if (on) addEventListener(type, onEvent, { capture: true, passive: false });
            else removeEventListener(type, onEvent, { capture: true });
        }
    }

    function unpreview() {
        for (const [el, value, priority, hadStyle] of previewed) {
            if (el.style.getPropertyValue('display') !== 'none' || el.style.getPropertyPriority('display') !== 'important')
                continue; // the page has set its own since
            if (value) el.style.setProperty('display', value, priority);
            else el.style.removeProperty('display');
            if (!hadStyle && !el.style.length) el.removeAttribute('style');
        }
        previewed = [];
    }

    function teardown() {
        unpreview();
        listen(false);
        if (frame) cancelAnimationFrame(frame);
        frame = 0;
        if (host) {
            try {
                host.hidePopover();
            } catch (e) {
                // not a popover
            }
            host.remove();
        }
        host = veil = box = tag = null;
    }

    // ---- What the browser calls -----------------------------------------

    function start(x, y) {
        teardown();
        mode = 'picking';
        current = picked = null;
        chain = [];
        level = 0;
        candidates = [];
        pointX = pointY = -1;
        build();
        listen(true);
        if (Number.isFinite(x) && Number.isFinite(y)) {
            pointX = x;
            pointY = y;
            hover();
        }
        return true;
    }

    // Touch controls move up and back down after tapping a target.
    function resizeSelection(up) {
        if (mode === 'picked') {
            unpreview();
            climb(up);
            pick(current);
        }
        return state();
    }

    function state() {
        if (mode === 'picked' && picked && picked.isConnected) {
            for (const c of candidates) {
                try {
                    c.count = doc.querySelectorAll(c.selector).length;
                } catch (e) {
                    c.count = 0;
                }
            }
        }
        return {
            state: mode,
            narrower: level > 0,
            wider: !!current?.parentElement && current.parentElement !== doc.body && current.parentElement !== doc.documentElement,
            candidates: mode === 'picked' ? candidates.map(({ selector, count }) => ({ selector, count })) : [],
            url: location.href,
        };
    }

    function preview(selector) {
        unpreview();
        if (selector === undefined || selector === null || selector === '') {
            draw();
            return 0;
        }
        let list;
        try {
            list = doc.querySelectorAll(String(selector));
        } catch (e) {
            return -1;
        }
        for (const el of list) {
            if (el === host) continue;
            previewed.push([el, el.style.getPropertyValue('display'), el.style.getPropertyPriority('display'),
                el.hasAttribute('style')]);
            el.style.setProperty('display', 'none', 'important');
        }
        if (host) draw(); // a hidden pick has no box
        return previewed.length;
    }

    function finish() {
        if (mode === 'picking') mode = 'cancelled';
        teardown();
        return true;
    }

    globalThis.summitPicker = {
        start, state, preview, finish, resizeSelection,
        // For callers (and tests) that already hold the element.
        candidatesFor, pick: (el) => (pick(el), state()),
    };
})();
