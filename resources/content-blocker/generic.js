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
 * At Aggressive the engine hands every selector the lookup answers to
 * hideAlways, as if marked "!a": the main lists' selectors are hidden
 * whoever's content they match (Options::aggressiveByLookup; without it, on
 * air/OS for now, the "-aggressive" lists hide them by rule).
 */
(function summitGeneric(lookup, site, hideAlways, testHooks) {
    'use strict';

    const MAX_URLS = 64;        // URL-bearing elements looked at in one candidate
    const MAX_FIGHTS = 16;      // times a style is put back on one element
    const MAX_MISSES = 256;     // recent unrelated classes and ids (#587)
    const MAX_MISS_LENGTH = 128;
    const URL_ATTRIBUTES = [ 'src', 'href', 'data', 'poster', 'action' ];
    const URL_SELECTOR = '[src],[href],[data],[poster],[action]';

    const doc = document;
    const win = window;
    const scratch = doc.createDocumentFragment();
    site = String(site || '').toLowerCase();

    const byToken = new Map();
    const misses = new Set();
    const noSelectors = [];
    const askedAlways = new Set();
    const pendingAlways = [];
    const decided = new WeakMap();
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
        if (party === 'none') observeContent(element);
        hide(element);
        observeStyle(element);
    }

    // An element hidden for want of content that now has the page's own.
    function observeContent(element) {
        const observer = new MutationObserver(() => {
            const party = partyOf(element);
            if (party === 'none' && !hasOwnText(element)) return;
            observer.disconnect();
            if (party === 'third') return;
            decided.set(element, false);
            show(element);
        });
        observer.observe(element, { subtree: true, childList: true, characterData: true,
            attributes: true, attributeFilter: URL_ATTRIBUTES });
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

    // Hits are bounded by the list's index. A feed can supply an unlimited
    // number of other ids alongside a hit. Keep only recent short misses,
    // refreshing common classes as the feed scrolls.
    function selectorsFor(token) {
        if (byToken.has(token)) return byToken.get(token);
        if (misses.delete(token)) {
            misses.add(token);
            return noSelectors;
        }
        const found = lookup([token]);
        if (!found || !found.length) {
            if (token.length <= MAX_MISS_LENGTH) {
                if (misses.size === MAX_MISSES) misses.delete(misses.values().next().value);
                misses.add(token);
            }
            return noSelectors;
        }
        const selectors = [];
        for (const selector of found) {
            if (typeof selector !== 'string') continue;
            if (selector[0] === '!') {
                if (!askedAlways.has(selector)) {
                    askedAlways.add(selector);
                    pendingAlways.push(selector);
                }
            } else if (validSelector(selector)) selectors.push(selector);
        }
        byToken.set(token, selectors);
        return selectors;
    }

    const scopes = new WeakMap();
    const dirty = new Set();
    let scheduled = false;
    const take = win.summitTakeGenericCandidates;

    function schedule() {
        if (scheduled) return;
        scheduled = true;
        if (doc.visibilityState === 'visible' && win.requestAnimationFrame) win.requestAnimationFrame(pass);
        else win.setTimeout(pass, 50);
    }

    function watchScope(root, selector) {
        let selectors = scopes.get(root);
        if (!selectors) {
            selectors = new Set();
            scopes.set(root, selectors);
            const observer = new MutationObserver(() => {
                if (root.getRootNode() !== doc) return;
                dirty.add(root);
                schedule();
            });
            observer.observe(root, { subtree: true, childList: true, attributes: true });
        }
        if (!selectors.has(selector)) {
            selectors.add(selector);
            dirty.add(root);
        }
    }

    function consider(element) {
        const tokens = new Set(element.classList);
        if (element.id) tokens.add(element.id);
        for (const token of tokens) {
            for (const selector of selectorsFor(token)) {
                if (element.matches(selector)) decide(element);
                // A bare class/id can only match the element that supplied it.
                if (/^[.#][\w-]+$/.test(selector)) continue;
                const root = /[+~]/.test(selector) ? element.parentElement : element;
                if (root) watchScope(root, selector);
            }
        }
    }

    const pending = new Set();
    function pass(initial) {
        scheduled = false;
        const candidates = take ? take(initial === true) : pending;
        for (const element of candidates) {
            if (element.getRootNode() === doc) consider(element);
        }
        pending.clear();
        if (pendingAlways.length) hideAlways(pendingAlways.splice(0));
        for (const root of dirty) {
            if (root.getRootNode() !== doc) continue;
            const selector = [...scopes.get(root)].join(',');
            if (root.matches(selector)) decide(root);
            for (const element of root.querySelectorAll(selector)) decide(element);
        }
        dirty.clear();
    }

    function start() {
        if (take) {
            win.summitScheduleGenericPass = schedule;
        } else {
            // Also support installations with the previous engine library.
            function add(root) {
                if (root.nodeType !== 1) return;
                if (root.hasAttribute('id') || root.hasAttribute('class')) pending.add(root);
                for (const el of root.querySelectorAll('[id],[class]')) pending.add(el);
            }
            add(doc.documentElement);
            new MutationObserver(records => {
                for (const record of records) {
                    if (record.type === 'attributes') pending.add(record.target);
                    else for (const node of record.addedNodes) add(node);
                }
                if (pending.size) schedule();
            }).observe(doc, { subtree: true, childList: true, attributes: true, attributeFilter: ['class', 'id'] });
        }
        pass(true);
    }

    if (testHooks) {
        testHooks.pass = pass;
        testHooks.tokenCount = () => byToken.size + misses.size;
    }
    if (doc.readyState === 'loading') doc.addEventListener('DOMContentLoaded', start, { once: true });
    else start();
})
