// Page translation's document script (resources/translation/document.js) on
// a small fake DOM: what is on screen goes first, batches stay small, a
// scroll reorders what is left (#618); edits, Show Original, cancelling and
// the retained-text limit keep working.
// node tests/translation/order.js resources/translation/document.js
const assert = require('assert').strict;
const fs = require('fs');
const vm = require('vm');

const source = fs.readFileSync(process.argv[2] || `${__dirname}/../../resources/translation/document.js`, 'utf8');

// A page: an article of paragraphs 100 px apart in a 500 px viewport.
function page({paragraphs = 40, text = i => `Absatz ${i}: ` + 'Wort '.repeat(48), extra} = {}) {
    const records = [], observers = [], listeners = new Map();
    const win = {innerHeight: 500, innerWidth: 800, scrollY: 0};
    const rect = box => ({top: box.top - win.scrollY, bottom: box.bottom - win.scrollY, left: box.left, right: box.right});
    class Node {
        constructor(doc) { this.ownerDocument = doc; this.parentNode = null; this.childNodes = []; }
        get parentElement() { return this.parentNode?.nodeType === 1 ? this.parentNode : null; }
        get firstChild() { return this.childNodes[0] || null; }
        get lastChild() { return this.childNodes.at(-1) || null; }
        get previousSibling() {
            const siblings = this.parentNode?.childNodes || [];
            return siblings[siblings.indexOf(this) - 1] || null;
        }
        getRootNode() { let node = this; while (node.parentNode) node = node.parentNode; return node; }
        get isConnected() { return this.getRootNode() === document; }
        append(...children) {
            for (const child of children) {
                if (child.parentNode) child.remove();
                child.parentNode = this; this.childNodes.push(child);
            }
            records.push({type: 'childList', target: this});
            return this;
        }
        remove() {
            const parent = this.parentNode;
            parent.childNodes.splice(parent.childNodes.indexOf(this), 1); this.parentNode = null;
            records.push({type: 'childList', target: parent});
        }
    }
    class Text extends Node {
        constructor(doc, data) { super(doc); this.nodeType = 3; this.value = data; }
        get nodeName() { return '#text'; }
        get data() { return this.value; }
        set data(value) { this.value = String(value); records.push({type: 'characterData', target: this}); }
    }
    class Element extends Node {
        constructor(doc, tag, attributes = {}) {
            super(doc); this.nodeType = 1; this.tagName = tag.toUpperCase(); this.box = null; this.style = {};
            this.attributes = new Map(Object.entries(attributes)); this.shadowRoot = null;
        }
        get nodeName() { return this.tagName; }
        getAttribute(name) { return this.attributes.has(name) ? this.attributes.get(name) : null; }
        setAttribute(name, value) { this.attributes.set(name, String(value)); records.push({type: 'attributes', target: this, attributeName: name}); }
        removeAttribute(name) { this.attributes.delete(name); records.push({type: 'attributes', target: this, attributeName: name}); }
        get hidden() { return this.attributes.has('hidden'); }
        get translate() { return this.getAttribute('translate') !== 'no'; }
        get isContentEditable() { return this.attributes.has('contenteditable'); }
        get classList() { return {contains: name => (this.getAttribute('class') || '').split(/\s+/).includes(name)}; }
        getBoundingClientRect() { return rect(this.box || {top: 0, bottom: 0, left: 0, right: 0}); }
    }
    const document = new Node(null);
    Object.assign(document, {nodeType: 9, nodeName: '#document', contentType: 'text/html', URL: 'https://example.test/artikel'});
    document.ownerDocument = null;
    const element = (tag, attributes, ...children) => new Element(document, tag, attributes).append(
        ...children.map(child => typeof child === 'string' ? new Text(document, child) : child));
    const title = element('title', {}, 'Ein langer Artikel');
    const html = element('html', {lang: 'de'}, element('head', {}, title), element('body'));
    document.append(html);
    Object.defineProperties(document, {
        documentElement: {get: () => html},
        head: {get: () => html.childNodes[0]},
        body: {get: () => html.childNodes[1]},
        title: {get: () => title.childNodes.map(node => node.data).join(''),
            set: value => { title.childNodes.slice().forEach(node => node.remove()); title.append(new Text(document, value)); }},
    });
    const body = document.body;
    body.box = {top: 0, bottom: paragraphs * 100 + 100, left: 0, right: 800};
    const items = [];
    for (let i = 0; i < paragraphs; ++i) {
        const p = element('p', {id: 'p' + i}, text(i));
        p.box = {top: i * 100, bottom: i * 100 + 90, left: 0, right: 800};
        items.push(p); body.append(p);
    }
    if (extra) extra({element, body, items});
    document.createRange = () => ({
        node: null,
        selectNodeContents(node) { this.node = node; },
        getBoundingClientRect() { return rect(this.node.box || this.node.parentElement.box); },
    });
    class MutationObserver {
        constructor(callback) { this.callback = callback; this.roots = []; observers.push(this); }
        observe(root) { this.roots.push(root); }
        disconnect() { this.roots = []; }
    }
    const within = (root, node) => { for (; node; node = node.parentNode) if (node === root) return true; return false; };
    const context = {
        document, location: {protocol: 'https:'}, navigator: {languages: ['en-US']}, MutationObserver,
        Node: {ELEMENT_NODE: 1, TEXT_NODE: 3}, TextEncoder, TextDecoder,
        getComputedStyle: element => ({display: element.style.display || 'block', visibility: element.style.visibility || 'visible'}),
        addEventListener: (type, listener) => listeners.set(type + listener, listener),
        removeEventListener: (type, listener) => listeners.delete(type + listener),
    };
    Object.defineProperties(context, {
        innerHeight: {get: () => win.innerHeight}, innerWidth: {get: () => win.innerWidth}, scrollY: {get: () => win.scrollY},
    });
    context.window = context;
    document.defaultView = context;
    vm.createContext(context);
    vm.runInContext(source, context);
    records.length = 0;
    const api = context.__summitTranslation;
    return {
        api, items, document, title, element,
        // Delivers mutation records, as the event loop would after a task.
        flush() {
            const batch = records.splice(0);
            for (const observer of observers) {
                const mine = batch.filter(record => observer.roots.some(root => within(root, record.target)));
                if (mine.length) observer.callback(mine);
            }
        },
        scroll(y) {
            win.scrollY = y;
            for (const [key, listener] of listeners) if (key.startsWith('scroll')) listener();
        },
        scrolling: () => [...listeners.keys()].some(key => key.startsWith('scroll')),
    };
}

const unescape = text => text.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&amp;/g, '&');
// The ids and original texts of a batch, as the translator gets them.
function texts(groups) {
    const result = [];
    for (const group of groups) {
        const spans = [...group.html.matchAll(/<span data-summit-id="(\d+)">([^<]*)<\/span>/g)];
        assert.deepEqual(spans.map(span => span[1]), [...group.ids]);
        for (const [, id, text] of spans) result.push({id, text: unescape(text)});
    }
    return result;
}
const translateBatch = groups => texts(groups).map(({id, text}) => ({id, text: 'EN ' + text}));
const bytes = groups => texts(groups).reduce((sum, {text}) => sum + Buffer.byteLength(text), 0);
// Which paragraphs (or "title") a batch has, in order.
function names(view, groups) {
    const ids = new Set(groups.flatMap(group => group.ids));
    const found = [];
    for (const {id, text} of texts(groups)) {
        if (!ids.has(id)) continue;
        const match = /^Absatz (\d+):/.exec(text);
        found.push(match ? 'p' + match[1] : text === 'Ein langer Artikel' ? 'title' : text);
    }
    return found;
}
// Translates everything, one batch at a time, read one batch ahead of the
// translator as the front ends do; the batches.
function translateAll(view, epoch) {
    const batches = [];
    let current = view.api.collect().groups;
    while (current.length) {
        batches.push(current);
        const ahead = view.api.collect().groups; // While the translator works.
        assert.equal(view.api.apply(epoch, translateBatch(current)).applied, texts(current).length);
        view.flush();
        current = ahead.length ? ahead : view.api.collect().groups;
    }
    return batches;
}
const range = (from, to) => Array.from({length: to - from}, (_, i) => 'p' + (from + i));

let checks = 0;
const check = (name, test) => { test(); ++checks; console.log('ok', name); };

check('at the top: the viewport first, in a small first batch', () => {
    const view = page();
    const {epoch} = view.api.begin('de', 'en');
    const first = view.api.collect().groups;
    assert.deepEqual(names(view, first), ['p0', 'p1']);
    assert.ok(bytes(first) <= 800);
    // The rest of the viewport, on its own: all of it shows sooner.
    const second = view.api.collect().groups;
    assert.deepEqual(names(view, second), ['p2', 'p3', 'p4']);
    view.api.apply(epoch, translateBatch(first));
    view.api.apply(epoch, translateBatch(second));
    view.flush();
    // Then the title and the two screens below, then the rest.
    const rest = translateAll(view, epoch).map(groups => names(view, groups));
    assert.deepEqual(rest[0], ['title', 'p5', 'p6', 'p7', 'p8', 'p9', 'p10', 'p11']);
    assert.deepEqual(rest.flat(), ['title', ...range(5, 40)]);
    assert.ok(view.items.every(p => p.firstChild.data.startsWith('EN Absatz')));
    assert.equal(view.document.title, 'EN Ein langer Artikel');
    assert.equal(view.document.documentElement.getAttribute('lang'), 'en');
    assert.equal(view.api.collect().groups.length, 0);
});

check('scrolled to the middle: what is in view, then below, then the rest from the top', () => {
    const view = page();
    view.scroll(1000);
    const {epoch} = view.api.begin('de', 'en');
    const order = translateAll(view, epoch).flatMap(groups => names(view, groups));
    assert.deepEqual(order, [...range(10, 15), 'title', ...range(15, 25), ...range(0, 10), ...range(25, 40)]);
});

check('batches: at most 8 groups and 4000 bytes, a longer paragraph alone', () => {
    const view = page({text: i => `Absatz ${i}: ` + 'Wort '.repeat(i % 5 === 0 ? 900 : 30)});
    const {epoch} = view.api.begin('de', 'en');
    const batches = translateAll(view, epoch);
    assert.ok(batches.length > 8);
    for (const groups of batches) {
        assert.ok(groups.length <= 8);
        assert.ok(groups.length === 1 || bytes(groups) <= 4000, `${bytes(groups)} bytes in ${groups.length} groups`);
    }
    assert.equal(batches.flat().length, 41);
});

check('a scroll while translating: what is now in view goes next', () => {
    const view = page({paragraphs: 60});
    const {epoch} = view.api.begin('de', 'en');
    const first = view.api.collect().groups, ahead = view.api.collect().groups;
    assert.deepEqual(names(view, first), ['p0', 'p1']);
    view.scroll(4000);
    view.api.apply(epoch, translateBatch(first));
    view.api.apply(epoch, translateBatch(ahead));
    view.flush();
    assert.deepEqual(names(view, view.api.collect().groups), range(40, 45));
    assert.deepEqual(names(view, view.api.collect().groups), ['title', ...range(45, 52)]);
    // No reordering without a scroll or a change: the list is kept.
    assert.ok(view.scrolling());
});

check('a site edit while its text is translated is kept and translated again', () => {
    const view = page();
    const {epoch} = view.api.begin('de', 'en');
    const first = view.api.collect().groups;
    view.items[0].firstChild.data = 'Absatz 0: Die Website hat diesen Text geändert.';
    view.flush();
    const result = view.api.apply(epoch, translateBatch(first));
    assert.equal(result.applied, 1);
    assert.equal(view.items[0].firstChild.data, 'Absatz 0: Die Website hat diesen Text geändert.');
    assert.ok(view.items[1].firstChild.data.startsWith('EN '));
    view.flush();
    const next = view.api.collect().groups;
    assert.deepEqual(names(view, next).slice(0, 1), ['p0']);
    view.api.apply(epoch, translateBatch(next));
    assert.equal(view.items[0].firstChild.data, 'EN Absatz 0: Die Website hat diesen Text geändert.');
});

check('Show Original restores the text, keeps a later site edit and stops listening', () => {
    const view = page({paragraphs: 12});
    const originals = view.items.map(p => p.firstChild.data);
    const {epoch} = view.api.begin('de', 'en');
    translateAll(view, epoch);
    view.items[3].firstChild.data = 'Website edit after translation.';
    view.flush();
    const restored = view.api.restore();
    assert.equal(restored.active, false);
    assert.deepEqual(view.items.map(p => p.firstChild.data),
        originals.map((text, i) => i === 3 ? 'Website edit after translation.' : text));
    assert.equal(view.document.title, 'Ein langer Artikel');
    assert.equal(view.document.documentElement.getAttribute('lang'), 'de');
    assert.ok(!view.scrolling());
    // A late answer for the old translation changes nothing.
    assert.equal(view.api.apply(epoch, [{id: '1', text: 'late'}]).applied, 0);
});

check('cancelled part-way: the batches out are read again, first', () => {
    const view = page();
    const {epoch} = view.api.begin('de', 'en');
    const first = view.api.collect().groups, ahead = view.api.collect().groups;
    view.api.fail(epoch, [...first, ...ahead].flatMap(group => group.ids));
    const again = view.api.collect().groups;
    assert.deepEqual(names(view, again).slice(0, 2), ['p0', 'p1']);
    assert.ok(again.flatMap(group => group.ids).every(id => first.flatMap(group => group.ids).includes(id)
        || ahead.flatMap(group => group.ids).includes(id)));
});

check('excluded and hidden text is never read', () => {
    const view = page({paragraphs: 3, extra({element, body}) {
        const hidden = element('p', {hidden: ''}, 'Verborgen bleibt das.');
        const none = element('p', {}, 'Unsichtbar bleibt das.'); none.style.display = 'none';
        const marked = element('p', {class: 'notranslate'}, 'Markiert bleibt das.');
        const no = element('p', {translate: 'no'}, 'Nein bleibt das.');
        for (const p of [hidden, none, marked, no]) { p.box = {top: 10, bottom: 50, left: 0, right: 800}; body.append(p); }
    }});
    const {epoch} = view.api.begin('de', 'en');
    const all = translateAll(view, epoch).flatMap(groups => names(view, groups));
    assert.deepEqual(all.sort(), ['p0', 'p1', 'p2', 'title']);
});

check('the retained-text limit stops reading and says the page is partly translated', () => {
    const view = page({paragraphs: 100, text: i => `Absatz ${i}: ` + 'Wort '.repeat(9000)});
    const {epoch} = view.api.begin('de', 'en');
    const batches = translateAll(view, epoch);
    assert.ok(batches.every(groups => groups.length === 1));
    const translated = batches.length;
    assert.ok(translated > 80 && translated < 90, String(translated));
    assert.equal(view.api.state().truncated, true);
});

check('before Reader view: a page translated in part gets its own text back, a whole one stays', () => {
    const view = page({paragraphs: 12});
    const originals = view.items.map(p => p.firstChild.data);
    assert.equal(view.api.settle().active, false); // Not translated: nothing to do.
    let {epoch} = view.api.begin('de', 'en');
    const first = view.api.collect().groups;
    view.api.apply(epoch, translateBatch(first));
    assert.ok(view.items[0].firstChild.data.startsWith('EN '));
    assert.equal(view.api.settle().active, false);
    assert.deepEqual(view.items.map(p => p.firstChild.data), originals);
    // Whole, before and after the page changed something without text.
    ({epoch} = view.api.begin('de', 'en'));
    translateAll(view, epoch);
    assert.equal(view.api.settle().active, true);
    view.items[2].setAttribute('class', 'read');
    view.flush();
    assert.equal(view.api.settle().active, true);
    assert.ok(view.items.every(p => p.firstChild.data.startsWith('EN ')));
    // Only an attribute is left.
    view.items[1].setAttribute('title', 'Hinweis');
    view.flush();
    assert.equal(view.api.settle().active, true);
    // The website put its own text into one paragraph since.
    view.items[4].firstChild.data = 'Absatz 4: Neu von der Website.';
    view.flush();
    assert.equal(view.api.settle().active, false);
    assert.equal(view.items[4].firstChild.data, 'Absatz 4: Neu von der Website.');
    assert.equal(view.items[5].firstChild.data, originals[5]);
});

check('before Reader view: text still at the translator counts as not translated', () => {
    const view = page({paragraphs: 2});
    const originals = view.items.map(p => p.firstChild.data);
    const {epoch} = view.api.begin('de', 'en');
    const first = view.api.collect().groups, ahead = view.api.collect().groups;
    assert.deepEqual(names(view, [...first, ...ahead]).sort(), ['p0', 'p1', 'title']);
    view.api.apply(epoch, translateBatch(first));
    assert.equal(view.api.settle().active, false);
    assert.deepEqual(view.items.map(p => p.firstChild.data), originals);
});

console.log(`${checks} checks passed`);
