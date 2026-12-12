// Runs only in Summit's persistent isolated world. Never add identifiers or
// translation state to the website's globals, attributes or event handlers.
(() => {
    if (globalThis.__summitTranslation) return;
    const excluded = new Set(['SCRIPT', 'STYLE', 'NOSCRIPT', 'TEMPLATE', 'TEXTAREA',
        'INPUT', 'SELECT', 'OPTION', 'PRE', 'CODE', 'KBD', 'SAMP', 'SVG', 'MATH',
        'IFRAME', 'OBJECT', 'EMBED', 'CANVAS', 'VIDEO', 'AUDIO']);
    const blocks = new Set(['P', 'DIV', 'SECTION', 'ARTICLE', 'MAIN', 'ASIDE',
        'HEADER', 'FOOTER', 'NAV', 'LI', 'DT', 'DD', 'H1', 'H2', 'H3', 'H4',
        'H5', 'H6', 'TD', 'TH', 'CAPTION', 'FIGCAPTION', 'BLOCKQUOTE', 'BUTTON', 'LABEL']);
    // Text attributes people read (#334); control values are never read.
    const textAttributes = ['title', 'alt', 'placeholder', 'aria-label'];
    const encoder = new TextEncoder();
    const entries = new Map();
    // Node -> Map(attribute or '' for a text node's data, or '#title').
    let byNode = new WeakMap();
    const lookup = (node, key) => byNode.get(node)?.get(key);
    const remember = (node, key, entry) => {
        let map = byNode.get(node);
        if (!map) byNode.set(node, map = new Map());
        map.set(key, entry);
    };
    // What a translation target holds: a text node's data, an element's
    // attribute, or the document's title.
    const read = (node, key) => key === '' ? node.data : key === '#title' ? node.title : node.getAttribute(key);
    const write = (node, key, value) => {
        if (key === '') node.data = value;
        else if (key === '#title') node.title = value;
        else node.setAttribute(key, value);
    };
    let nextID = 0, epoch = 0, active = false, dirty = true, observer = null;
    let source = '', target = '', originalLang = null, changedLangElement = null;
    let totalBytes = 0, translatedCount = 0, truncated = false;
    const limits = {visit: 50000, entries: 20000, retained: 4000000, node: 50000, batch: 24000, group: 6000};
    // Text only (it goes between tags): quotes stay as they are, since the
    // translator copies an entity like &#39; into its output as text
    // ("n&#39; had more").
    const escape = text => text.replace(/[&<>]/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;'}[c]));
    const htmlDocument = doc => ['text/html', 'application/xhtml+xml'].includes(doc.contentType) && !!doc.body;
    const supported = () => ['http:', 'https:'].includes(location.protocol) && htmlDocument(document);
    // A same-origin frame's document (#334); cross-origin frames throw or
    // give null and stay as they are.
    function frameDocument(element) {
        if (element.tagName !== 'IFRAME' && element.tagName !== 'FRAME') return null;
        try {
            const doc = element.contentDocument;
            return doc && doc !== document && htmlDocument(doc) ? doc : null;
        } catch { return null; }
    }

    function skip(element) {
        if ((excluded.has(element.tagName) && !frameDocument(element)) || element.isContentEditable
            || element.translate === false || element.classList.contains('notranslate')
            || element.hidden || element.getAttribute('aria-hidden') === 'true') return true;
        const style = (element.ownerDocument.defaultView || window).getComputedStyle(element);
        return style.display === 'none' || style.visibility === 'hidden' || style.visibility === 'collapse';
    }
    // Inputs keep their values; only what they show while empty is read.
    const placeholderOnly = element => element.tagName === 'INPUT' || element.tagName === 'TEXTAREA';

    // A bounded preorder traversal of the page, its open shadow trees and
    // same-origin frames. visit(node, key, block): key is '' for a text
    // node, an attribute name, or '#title'; block groups text that reads as
    // one paragraph (an attribute is a group of its own). Do not read
    // control values, markup, credentials or text belonging to an
    // explicitly untranslated subtree. withAttributes false: only text.
    function walk(visit, withAttributes = true) {
        if (!supported()) return false;
        if (withAttributes && /\p{L}/u.test(document.title) && visit(document, '#title', {}) === false) return true;
        const stack = [{node: document.body, block: document.body}];
        let visited = 0;
        const push = (parent, block) => {
            for (let child = parent.lastChild; child; child = child.previousSibling) {
                if (stack.length + visited >= limits.visit) return false;
                if (child.nodeType === Node.ELEMENT_NODE || child.nodeType === Node.TEXT_NODE)
                    stack.push({node: child, block});
            }
            return true;
        };
        while (stack.length) {
            if (++visited > limits.visit) return true;
            const {node, block} = stack.pop();
            if (node.nodeType === Node.TEXT_NODE) {
                if (/\p{L}/u.test(node.data) && visit(node, '', block) === false) return true;
                continue;
            }
            if (node.nodeType !== Node.ELEMENT_NODE) continue;
            if (placeholderOnly(node)) {
                if (withAttributes && node.type !== 'hidden' && /\p{L}/u.test(node.getAttribute('placeholder') || '')
                    && !node.isContentEditable && node.translate !== false && !node.classList.contains('notranslate')
                    && visit(node, 'placeholder', {}) === false) return true;
                continue;
            }
            const frame = frameDocument(node);
            if (frame) {
                if (!skip(node) && !push(frame.body, frame.body)) return true;
                if (frame.body) observe(frame.body);
                continue;
            }
            if (skip(node)) continue;
            if (withAttributes) {
                for (const name of textAttributes) {
                    if (name === 'placeholder') continue;
                    const value = node.getAttribute(name);
                    if (value && /\p{L}/u.test(value) && visit(node, name, {}) === false) return true;
                }
            }
            const nextBlock = blocks.has(node.tagName) ? node : block;
            if (!push(node, nextBlock)) return true;
            // An open shadow tree is what the element shows; its slots show
            // the light children pushed above.
            if (node.shadowRoot) {
                observe(node.shadowRoot);
                if (!push(node.shadowRoot, nextBlock)) return true;
            }
        }
        return false;
    }

    function state() {
        return {epoch, active, source, target, translated: translatedCount, truncated};
    }

    // 16 KiB of text tells a page's language as well as the detector's 64
    // KiB limit does, and the walk costs time in proportion: on the ROCK 5
    // a Wikipedia article took 41 ms for 64 KiB and 18 ms for 16 KiB, on the
    // main thread right after every page load.
    function sample(limit = 16384, target = '') {
        // A page that says it is in the language translations go to is not
        // read at all: the walk calls getComputedStyle for every element, 12
        // to 18 ms on the ROCK 5 at the end of every load (#219).
        const declared = (document.documentElement?.getAttribute('lang') || '').trim().toLowerCase().split(/[-_]/)[0];
        const wanted = (target || navigator.languages[0] || '').toLowerCase().split(/[-_]/)[0];
        if (target && !/[-_]/.test(target) && declared && declared === wanted)
            return {url: document.URL, text: '', declaredTarget: true, languages: [...navigator.languages], ...state()};
        const parts = [];
        let bytes = 0;
        walk((node, key) => {
            if (key !== '') return true;
            const value = node.data.slice(0, limit).trim();
            // Sampling ends at a whole code point and never exceeds the
            // native detector's 64 KiB UTF-8 input limit.
            const remaining = limit - bytes - (parts.length ? 1 : 0);
            if (remaining <= 0) return false;
            let text = value;
            let encoded = encoder.encode(text);
            if (encoded.length > remaining) {
                text = new TextDecoder('utf-8', {fatal: false}).decode(encoded.slice(0, remaining));
                if (text.endsWith('\uFFFD')) text = text.slice(0, -1);
                encoded = encoder.encode(text);
            }
            if (text) { parts.push(text); bytes += encoded.length + (parts.length > 1 ? 1 : 0); }
            return bytes < limit - 4;
        }, false);
        return {url: document.URL, text: parts.join('\n'), languages: [...navigator.languages], ...state()};
    }

    function begin(from, to) {
        if (!supported() || typeof from !== 'string' || typeof to !== 'string'
            || !/^[a-z]{2,3}(?:-[A-Za-z]{4})?$/.test(from) || !/^[a-z]{2,3}(?:-[A-Za-z]{4})?$/.test(to))
            throw Error('This document cannot be translated.');
        restore();
        active = true; source = from; target = to; dirty = true;
        observer = new MutationObserver(changes => {
            if (!active) return;
            for (const change of changes) {
                // Summit's own writes.
                if (change.type === 'characterData') {
                    const entry = lookup(change.target, '');
                    if (entry && change.target.data === entry.translated) continue;
                } else if (change.type === 'attributes' && textAttributes.includes(change.attributeName)) {
                    const entry = lookup(change.target, change.attributeName);
                    if (entry && change.target.getAttribute(change.attributeName) === entry.translated) continue;
                } else if (change.target.nodeName === 'TITLE' || change.target.parentNode?.nodeName === 'TITLE') {
                    const entry = lookup(document, '#title');
                    if (entry && document.title === entry.translated) continue;
                }
                dirty = true;
                break;
            }
        });
        observed = new WeakSet();
        observe(document.body);
        if (document.head) observe(document.head);
        return state();
    }
    let observed = new WeakSet();
    function observe(root) {
        if (!observer || observed.has(root)) return;
        observed.add(root);
        observer.observe(root, {childList: true, characterData: true, subtree: true, attributes: true,
            attributeFilter: ['class', 'style', 'hidden', 'aria-hidden', 'translate', 'contenteditable', ...textAttributes]});
    }

    function collect() {
        if (!active || !dirty || !supported()) return {groups: [], ...state()};
        const groups = [];
        let group = null, bytes = 0, stopped = false;
        const finish = () => {
            if (group) { groups.push({html: '<p>' + group.html + '</p>', ids: group.ids}); group = null; }
        };
        const bounded = walk((node, key, block) => {
            const text = read(node, key);
            let entry = lookup(node, key);
            if (entry && (entry.pending || text === entry.translated)) return true;
            const length = encoder.encode(text).length;
            if (length > limits.node) { truncated = true; return true; }
            if (bytes + length > limits.batch && bytes) { stopped = true; return false; }
            if (!entry) {
                if (entries.size >= limits.entries || totalBytes + length > limits.retained) { truncated = true; return false; }
                entry = {id: String(++nextID), node, key, original: text, translated: null, pending: false};
                entries.set(entry.id, entry); remember(node, key, entry); totalBytes += length;
            } else {
                // The website edited this text after translation; use that
                // new text as the original, never overwrite the site's edit
                // with a translation requested for its previous contents.
                totalBytes -= encoder.encode(entry.original).length;
                entry.original = text; entry.translated = null;
                totalBytes += length;
                if (totalBytes > limits.retained) { truncated = true; return false; }
            }
            if (group && (group.block !== block || group.bytes + length > limits.group)) finish();
            if (!group && groups.length >= 128) { stopped = true; return false; }
            if (!group) group = {block, ids: [], html: '', bytes: 0};
            entry.pending = true;
            group.ids.push(entry.id);
            group.html += '<span data-summit-id="' + entry.id + '">' + escape(text) + '</span>';
            group.bytes += length; bytes += length;
            return true;
        });
        finish();
        // Pending text is ignored on another collect call. A completed batch
        // makes the document dirty again so remaining/new nodes get a turn.
        dirty = stopped;
        if (bounded && !stopped) truncated = true;
        return {groups, ...state()};
    }

    function apply(resultEpoch, values) {
        if (!active || resultEpoch !== epoch || !Array.isArray(values)) return {...state(), applied: 0};
        let applied = 0;
        for (const value of values) {
            if (!value || typeof value.id !== 'string' || typeof value.text !== 'string' || value.text.length > 200000) continue;
            const entry = entries.get(value.id);
            if (!entry || !entry.pending) continue;
            entry.pending = false;
            const node = entry.node;
            if (node !== document && !node.isConnected) continue;
            if (read(node, entry.key) !== entry.original) continue;
            let eligible = true, depth = 0;
            // An attribute's own element counts; a text node's parents
            // (through shadow hosts) up to its document's body.
            for (let parent = entry.key === '' ? node.parentElement : node === document ? null : node; parent;) {
                if (++depth > 1000 || (!placeholderOnly(parent) && skip(parent))) { eligible = false; break; }
                if (parent === parent.ownerDocument.body) break;
                parent = parent.parentElement || parent.getRootNode()?.host || null;
            }
            if (!eligible) continue;
            // Translation results are always text, never parsed as markup in
            // the website's document. The node and its parent stay intact.
            entry.translated = value.text;
            write(node, entry.key, value.text);
            ++applied; ++translatedCount;
        }
        if (applied && !changedLangElement) {
            changedLangElement = document.documentElement;
            originalLang = changedLangElement.getAttribute('lang');
            changedLangElement.setAttribute('lang', target);
        }
        dirty = true;
        return {...state(), applied};
    }

    function fail(resultEpoch, ids) {
        if (resultEpoch !== epoch || !Array.isArray(ids)) return state();
        for (const id of ids) { const entry = entries.get(id); if (entry) entry.pending = false; }
        dirty = true;
        return state();
    }

    function restore() {
        ++epoch; active = false;
        if (observer) observer.disconnect();
        observer = null;
        let restored = 0;
        for (const entry of entries.values()) {
            if (entry.translated === null || read(entry.node, entry.key) !== entry.translated) continue;
            write(entry.node, entry.key, entry.original);
            ++restored;
        }
        if (changedLangElement?.getAttribute('lang') === target) {
            if (originalLang === null) changedLangElement.removeAttribute('lang');
            else changedLangElement.setAttribute('lang', originalLang);
        }
        entries.clear(); byNode = new WeakMap(); observed = new WeakSet(); totalBytes = 0;
        changedLangElement = null; translatedCount = 0; truncated = false; dirty = true;
        return {...state(), restored};
    }

    globalThis.__summitTranslation = Object.freeze({sample, begin, collect, apply, fail, restore, state});
})();
