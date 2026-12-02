/*
 * Summit's generic element hiding (issues #321, #337). MIT licence.
 * Summit's own code, after Brave's description of its "first-party element
 * rule" (https://github.com/brave/brave-browser/wiki/Cosmetic-filtering).
 *
 * This file is one function expression. The engine runs
 *     (<this file>)(lookup, site, hideAlways);
 * at document start, in an isolated world, in every frame of a site whose
 * lists have generic selectors that start with a class or an id
 * (".ad-banner > iframe", "#ad"): the main lists' at Standard, the cookie
 * notice and annoyance lists' at every level. lookup(["ad-banner", ...])
 * answers the selectors that start with one of those classes or ids ("."
 * and "#" are tried for each) and apply on the frame's host; site is the
 * registrable domain of the top document ("example.co.uk").
 *
 * Selectors the lookup answers as "!c<selector>" (a cookie notice list's,
 * #337) or "!a<selector>" (another annoyance list's) are hidden whoever's
 * content they match: they are handed, as they are, to hideAlways, which
 * adds them to the document's style sheets (as uBlock Origin does with
 * generic selectors), once each.
 *
 * An element any other selector matches is hidden unless it is the page's own
 * content:
 *   - it, or an element in it, loads or links to another site: hidden;
 *   - else it loads or links to the page's own site: kept;
 *   - else it has text of more than 30 characters and at least 5 words:
 *     kept; otherwise hidden.
 * An element hidden for want of anything (an empty ad slot) is shown again
 * if it later fills with the page's own content. Hiding is an inline
 * "display: none !important", put back when the page resets it.
 *
 * Aggressive hides the same selectors by rule alone (the "-aggressive"
 * lists), without this script.
 */
(function summitGeneric(lookup, site, hideAlways, testHooks) {
    'use strict';

    const MAX_QUEUE = 500;      // added elements queued before a pass looks at the whole document
    const MAX_URLS = 64;        // URL-bearing elements looked at in one candidate
    const MAX_FIGHTS = 16;      // times a style is put back on one element
    const URL_ATTRIBUTES = [ 'src', 'href', 'data', 'poster', 'action' ];
    const URL_SELECTOR = '[src],[href],[data],[poster],[action]';

    const doc = document;
    const win = window;
    const scratch = doc.createDocumentFragment();
    site = String(site || '').toLowerCase();

    const askedTokens = new Set();
    const knownSelectors = [];
    const askedAlways = new Set();
    let combined = '';
    // Elements decided: true when hidden.
    const decided = new WeakMap();
    // Hidden only for want of content: looked at again when they change.
    const tentative = new Set();
    const fights = new WeakMap();

    function sameSite(host) {
        host = host.toLowerCase();
        if (!site) return false;
        return host === site || host.endsWith('.' + site);
    }

    // 'third', 'first' or 'none'.
    function partyOf(element) {
        let first = false;
        const nodes = [ element ];
        for (const node of element.querySelectorAll(URL_SELECTOR)) {
            nodes.push(node);
            if (nodes.length > MAX_URLS) break;
        }
        for (const node of nodes) {
            for (const name of URL_ATTRIBUTES) {
                const value = node.getAttribute(name);
                if (!value) continue;
                const text = value.trim();
                if (text === '' || text[0] === '#') continue;
                let url;
                try {
                    url = new URL(text, doc.baseURI);
                } catch (e) {
                    continue;
                }
                if (url.protocol !== 'http:' && url.protocol !== 'https:') continue;
                if (!sameSite(url.hostname)) return 'third';
                first = true;
            }
        }
        return first ? 'first' : 'none';
    }

    function hasOwnText(element) {
        const text = (element.textContent || '').trim();
        if (text.length <= 30) return false;
        return text.split(/\s+/).length >= 5;
    }

    function hide(element) {
        element.style.setProperty('display', 'none', 'important');
    }

    function show(element) {
        if (element.style.getPropertyValue('display') === 'none') element.style.removeProperty('display');
    }

    function decide(element) {
        if (decided.has(element)) return;
        const party = partyOf(element);
        let hidden = party === 'third' || (party === 'none' && !hasOwnText(element));
        decided.set(element, hidden);
        if (!hidden) return;
        if (party === 'none') tentative.add(element);
        hide(element);
        observeStyle(element);
    }

    // An element hidden for want of content that now has the page's own.
    function reconsider() {
        for (const element of tentative) {
            if (!element.isConnected) {
                tentative.delete(element);
                continue;
            }
            const party = partyOf(element);
            if (party === 'none' && !hasOwnText(element)) continue;
            tentative.delete(element);
            if (party === 'third') continue;
            decided.set(element, false);
            show(element);
        }
    }

    // The page putting the element back.
    const styleObserver = new MutationObserver(records => {
        for (const record of records) {
            const element = record.target;
            if (decided.get(element) !== true) continue;
            if (element.style.getPropertyValue('display') === 'none' && element.style.getPropertyPriority('display') === 'important') continue;
            const count = (fights.get(element) || 0) + 1;
            fights.set(element, count);
            if (count <= MAX_FIGHTS) hide(element);
        }
    });

    function observeStyle(element) {
        styleObserver.observe(element, { attributes: true, attributeFilter: [ 'style' ] });
    }

    function validSelector(selector) {
        try {
            scratch.querySelector(selector);
            return true;
        } catch (e) {
            return false;
        }
    }

    function tokensOf(element, into) {
        const id = element.id;
        if (id && !askedTokens.has(id)) into.add(id);
        const list = element.classList;
        for (let i = 0; i < list.length; ++i) {
            if (!askedTokens.has(list[i])) into.add(list[i]);
        }
    }

    // Asks for the selectors of tokens not asked about before; answers the
    // new ones.
    function selectorsFor(tokens) {
        if (tokens.size === 0) return [];
        const asked = [ ...tokens ];
        for (const token of asked) askedTokens.add(token);
        let answer;
        try {
            answer = lookup(asked);
        } catch (e) {
            return [];
        }
        const fresh = [];
        const always = [];
        for (const selector of answer || []) {
            if (typeof selector !== 'string' || askedAlways.has(selector)) continue;
            if (selector[0] === '!') {
                askedAlways.add(selector);
                always.push(selector);
                continue;
            }
            if (knownSelectors.includes(selector) || !validSelector(selector)) continue;
            knownSelectors.push(selector);
            fresh.push(selector);
        }
        if (always.length && typeof hideAlways === 'function') {
            try {
                hideAlways(always);
            } catch (e) {
            }
        }
        if (fresh.length) combined = knownSelectors.join(',');
        return fresh;
    }

    function applySelectors(selectors, root) {
        for (const selector of selectors) {
            let matches;
            try {
                matches = root.querySelectorAll(selector);
            } catch (e) {
                continue;
            }
            for (const element of matches) decide(element);
        }
    }

    // The whole document.
    function fullPass() {
        const tokens = new Set();
        for (const element of doc.querySelectorAll('[id],[class]')) tokensOf(element, tokens);
        const fresh = selectorsFor(tokens);
        // Every selector over the document: elements decided are skipped.
        applySelectors(fresh.length === knownSelectors.length ? fresh : knownSelectors, doc);
    }

    // Elements added (or whose class or id changed) since the last pass.
    let queue = [];
    let overflow = false;
    let scheduled = false;

    function pass() {
        scheduled = false;
        if (overflow) {
            overflow = false;
            queue = [];
            fullPass();
            reconsider();
            return;
        }
        const roots = queue;
        queue = [];
        const tokens = new Set();
        for (const root of roots) {
            if (!root.isConnected) continue;
            tokensOf(root, tokens);
            for (const element of root.querySelectorAll('[id],[class]')) tokensOf(element, tokens);
        }
        const fresh = selectorsFor(tokens);
        if (fresh.length) applySelectors(fresh, doc);
        if (combined) {
            for (const root of roots) {
                if (!root.isConnected) continue;
                try {
                    if (root.matches(combined)) decide(root);
                    for (const element of root.querySelectorAll(combined)) decide(element);
                } catch (e) {
                }
            }
        }
        if (tentative.size) reconsider();
    }

    function schedule() {
        if (scheduled) return;
        scheduled = true;
        // Before the next frame is painted, so what hides never shows.
        if (doc.visibilityState === 'visible' && win.requestAnimationFrame) win.requestAnimationFrame(pass);
        else win.setTimeout(pass, 50);
    }

    const observer = new MutationObserver(records => {
        for (const record of records) {
            if (record.type === 'attributes') {
                if (record.target.nodeType === 1) queue.push(record.target);
            } else {
                for (const node of record.addedNodes) {
                    if (node.nodeType === 1) queue.push(node);
                }
                if (tentative.size && record.target.nodeType === 1) queue.push(record.target);
            }
            if (queue.length > MAX_QUEUE) {
                overflow = true;
                queue = [];
            }
        }
        if (queue.length || overflow) schedule();
    });

    function start() {
        fullPass();
        observer.observe(doc, { childList: true, subtree: true, attributes: true, attributeFilter: [ 'class', 'id' ] });
    }

    if (testHooks) {
        testHooks.pass = pass;
        testHooks.fullPass = fullPass;
        testHooks.known = knownSelectors;
    }

    if (doc.readyState === 'loading') doc.addEventListener('DOMContentLoaded', start, { once: true });
    else start();
})
