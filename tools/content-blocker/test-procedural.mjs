#!/usr/bin/env node
// Tests resources/content-blocker/procedural.js, the procedural cosmetic
// filter engine (issue #321), in jsdom: reading every operator, nesting,
// regular expression flags, the actions, keeping up with DOM changes, and
// that a malformed filter leaves the others working.
//
//   NODE_PATH=<folder holding jsdom> node tools/content-blocker/test-procedural.mjs
//
// jsdom is only needed here; for example
//   npm install --prefix /tmp/node-tools jsdom
//   NODE_PATH=/tmp/node-tools/node_modules node tools/content-blocker/test-procedural.mjs
//
// jsdom has no layout: :matches-css is tested with what its getComputedStyle
// resolves (inline styles and style sheets, ::before and ::after included),
// and :matches-media with a stand-in matchMedia.

import assert from 'node:assert/strict';
import fs from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';

const { JSDOM, VirtualConsole } = createRequire(import.meta.url)('jsdom');

const source = fs.readFileSync(path.join(import.meta.dirname, '..', '..', 'resources', 'content-blocker',
    'procedural.js'), 'utf8');

let failures = 0;
const test = async (name, fn) => {
    try {
        await fn();
        console.log(`ok   ${name}`);
    } catch (error) {
        failures += 1;
        console.log(`FAIL ${name}\n     ${String(error.stack ?? error).split('\n').join('\n     ')}`);
    }
};

// A page with the engine injected the way Summit injects it, plus a hooks
// object (a second argument the engine never gets) to run passes at once.
function makePage(html, filters, { url = 'https://example.com/news/item?id=7', before } = {}) {
    const errors = [];
    const virtualConsole = new VirtualConsole();
    virtualConsole.on('jsdomError', (e) => errors.push(e));
    virtualConsole.on('error', (e) => errors.push(e));
    const dom = new JSDOM(`<!doctype html><html><head></head><body>${html}</body></html>`,
        { url, runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole });
    const window = dom.window, document = window.document;
    before?.(window);
    window.__hooks = {};
    window.eval(`(${source})(${JSON.stringify(filters)}, window.__hooks);`);
    const hooks = window.__hooks;
    delete window.__hooks;
    const $ = (sel) => document.querySelector(sel);
    const isHidden = (el) => el.style.getPropertyValue('display') === 'none'
        && el.style.getPropertyPriority('display') === 'important';
    return {
        window, document, hooks, errors, $,
        flush: () => hooks.flush(),
        hidden: (sel) => {
            const el = $(sel);
            assert.ok(el, `no ${sel}`);
            return isHidden(el);
        },
        hiddenIds: () => Array.from(document.querySelectorAll('[id]')).filter(isHidden).map((e) => e.id),
    };
}

// The engine's reading of one filter, or null when it skips it.
const reader = makePage('', ['x'], {});
const describe = (text) => reader.hooks.describe(text);

/******************************************************************************/
// Reading.

await test('every operator is read', () => {
    const cases = {
        'div:has-text(Sponsored)': 'text',
        'div:has-text(/promoted/i)': 'text',
        'div:min-text-length(100)': 'minlen',
        'span:upward(2)': 'up',
        'span:upward(.feed > .item)': 'upsel',
        'span:nth-ancestor(3)': 'up',
        'div:matches-css(position: fixed)': 'mcss',
        'div:matches-css(before, content: /Ad/)': 'mcss',
        'div:matches-css-before(content: "Ad")': 'mcss',
        'div:matches-css-after(content: /^"?Ad/)': 'mcss',
        'a:matches-attr(href="/^https?:\\/\\/ads\\./")': 'attr',
        'button:matches-attr("class"="/[\\w]{7}/")': 'attr',
        'div:matches-attr(/^data-ad/)': 'attr',
        'img:matches-prop(naturalWidth=160)': 'prop',
        'div:matches-prop(dataset.adSlot)': 'prop',
        'div.ad:matches-path(/^\\/news/)': 'path',
        'div.ad:matches-path(/shop/cart)': 'path',
        'div:xpath(./span[@class="x"])': 'xpath',
        'article:others()': 'others',
        'my-widget:shadow(.ad)': 'shadow(.ad)',
        '.player:watch-attr(class, style)': 'watch',
        '.player:watch-attr()': 'watch',
        'div:has-text(x):spath(> span)': 'text,spath[down]> span',
        'div:has(> span:has-text(Ad))': 'has(> spantext)',
        'div:not(:has-text(keep))': 'not(text)',
    };
    for (const [text, tasks] of Object.entries(cases)) {
        const d = describe(text);
        assert.ok(d, `skipped: ${text}`);
        assert.equal(d.tasks, tasks, text);
        assert.equal(d.action, 'hide', text);
    }
    assert.equal(describe(':xpath(//div[@id="x"])').prefix, '');
    assert.equal(describe(':xpath(//div[@id="x"])').tasks, 'xpath');
});

await test('actions are read', () => {
    assert.equal(describe('.banner:remove()').action, 'remove');
    assert.equal(describe('html:style(overflow: auto !important)').action, 'style');
    assert.equal(describe('body:style(overflow: auto !important; position: static)').action, 'style');
    assert.equal(describe('div:remove-attr(onclick)').action, 'remove-attr');
    assert.equal(describe('div:remove-attr(/^data-ad/)').action, 'remove-attr');
    assert.equal(describe('div:remove-class(blur)').action, 'remove-class');
    assert.equal(describe('div:remove-class(/^modal-/)').action, 'remove-class');
    assert.equal(describe('div:has-text(Ad):upward(2):remove()').action, 'remove');
    assert.equal(describe('.j-mini-player[class]:watch-attr(class):remove-attr(class)').action, 'remove-attr');
});

await test('aliases', () => {
    assert.equal(describe('div:-abp-contains(Ad)').tasks, 'text');
    assert.equal(describe('div:contains(/ad/i)').tasks, 'text');
    assert.equal(describe('div:-ext-has-text(Ad)').tasks, 'text');
    assert.equal(describe('div:-abp-has(span:-abp-contains(Ad))').tasks, 'has(spantext)');
    assert.equal(describe('div:if(span:has-text(Ad))').tasks, 'has(spantext)');
    assert.equal(describe('div:if-not(span:has-text(Ad))').tasks, 'not(spantext)');
    assert.equal(describe('div:-ext-matches-css(display: block)').tasks, 'mcss');
    assert.equal(describe('div:matches-property(id=x)').tasks, 'prop');
    // Plain CSS arguments stay native.
    assert.deepEqual({ ...describe('div:-abp-has(> a.ad):has-text(x)') }, {
        prefix: 'div:has(> a.ad)', tasks: 'text', action: 'hide', global: false, self: true });
    assert.equal(describe('div:if-not(.keep):has-text(x)').prefix, 'div:not(.keep)');
});

await test('nesting', () => {
    assert.equal(describe('div:not(:has(span:has-text(/a(b|c)d/i)))').tasks, 'not(has(spantext))');
    assert.equal(describe('div:has(:not(:has-text(x)))').tasks, 'has(not(text))');
    assert.equal(describe('section:has(> div:has(> a:matches-attr(href=/ads/)))').tasks, 'has(> divhas(> aattr))');
    assert.equal(describe('div:has-text(x) > span:has-text(y)').tasks, 'text,spath[down] > span,text');
    assert.equal(describe('div:has-text(x) span').tasks, 'text,spath[down] span');
    assert.equal(describe('div:has-text(x) + p').tasks, 'text,spath[anchor] + p');
    assert.equal(describe('span:upward(2).card').tasks, 'up,spath[self].card');
    assert.equal(describe('span:upward(2).card > p').tasks, 'up,spath[anchor].card > p');
    assert.equal(describe('div :has-text(x)').prefix, 'div *');
    assert.equal(describe('div > :has-text(x)').prefix, 'div > *');
    assert.equal(describe(':matches-path(/news/) .ad:has-text(x)').prefix, '.ad');
});

await test('regular expressions and quoting', () => {
    const page = makePage(`
        <p id="a">PROMOTED content</p><p id="b">promoted</p><p id="c">Don't miss</p>
        <p id="d">a)b</p><p id="e">line one
Sponsored</p><p id="f">x(y)z</p>`, [
        'p:has-text(/^promoted/i)',
        "p:has-text(Don't)",
        'p:has-text(/a\\)b/)',
        'p:has-text(/^Sponsored$/m)',
        'p:has-text("x(y)z")',
    ]);
    assert.equal(page.hooks.invalid.length, 0, page.hooks.invalid.join(' | '));
    assert.deepEqual(page.hiddenIds(), ['a', 'b', 'c', 'd', 'e', 'f']);
    // The g and y flags would make test() stateful; they are dropped.
    const g = makePage('<p id="a">ad</p><p id="b">ad</p>', ['p:has-text(/ad/g)']);
    assert.deepEqual(g.hiddenIds(), ['a', 'b']);
});

await test('malformed filters are skipped', () => {
    const bad = [
        'div:has-text(x',
        'div:has-text(x))',
        'div:-abp-properties(width: 300px)',
        'div:unknown-op(x)',
        'div:remove():has-text(x)',
        'div:remove(x)',
        'div:style(background: url(https://x.example/a.png))',
        'div:style(background-image: image-set("a.png" 1x))',
        'div:style(width: expression(alert(1)))',
        'div:style(color: red /* x */)',
        'div:style(content: "\\41")',
        'div:style(nonsense)',
        'div:style(colour: red)',
        'div:upward(0)',
        'div:upward(256)',
        'div:upward(> p)',
        'div:nth-ancestor(.x)',
        'div:min-text-length(-1)',
        'div:min-text-length(x)',
        'div:has-text(/(/)',
        'div:xpath(///)',
        'div:others(x)',
        'div:has(:remove())',
        'a:has-text(x), b',
        'a, b:has-text(x)',
        'div:has-text(x)!',
        'div:matches-css(nocolon)',
        'div:matches-css-before(before, color: red)',
        'div:matches-attr()',
        'div:matches-prop(a..b)',
        'div:watch-attr(a b)',
        'div:remove-attr(a b)',
        '',
        '##div',
        'div[',
    ];
    for (const text of bad) assert.equal(describe(text), null, `read: ${JSON.stringify(text)}`);
});

await test('a malformed filter does not break the others', () => {
    const page = makePage('<div id="a">Sponsored</div><div id="b">Promoted</div><div id="c">Content</div>', [
        'div:has-text(Sponsored)',
        'div:has-text(Promoted',
        'div:-abp-properties(width: 1px)',
        42,
        null,
        'div:has-text(/[/)',
        'div:has-text(Promoted)',
    ]);
    assert.deepEqual(page.hiddenIds(), ['a', 'b']);
    assert.equal(page.hooks.invalid.length, 3);
    assert.equal(page.errors.length, 0);
});

await test('the injected form runs and leaks nothing', () => {
    const dom = new JSDOM('<!doctype html><body><div id="a" class="ad">Ad</div><div id="b">x</div></body>',
        { runScripts: 'outside-only', pretendToBeVisual: true });
    const window = dom.window;
    const keys = new Set(Object.getOwnPropertyNames(window));
    const result = window.eval(`(${source})(${JSON.stringify(['.ad:has-text(Ad)'])});`);
    assert.equal(result, undefined);
    assert.equal(window.document.getElementById('a').style.display, 'none');
    assert.deepEqual(Object.getOwnPropertyNames(window).filter((k) => !keys.has(k)), []);
    // Nothing usable or nothing at all is not an error.
    for (const arg of ['null', '"x"', '[]', '{}', '[1, [2], {}]']) window.eval(`(${source})(${arg});`);
});

/******************************************************************************/
// Matching and actions.

await test(':has-text and :upward', () => {
    const page = makePage(`
        <div class="feed">
          <div class="item" id="i1"><div><span class="tag">Sponsored</span></div></div>
          <div class="item" id="i2"><div><span class="tag">News</span></div></div>
          <div class="item" id="i3"><div><span class="tag" id="t3">Promoted</span></div></div>
        </div>`, [
        'span.tag:has-text(Sponsored):upward(2)',
        'span.tag:has-text(/promoted/i):upward(.item)',
    ]);
    assert.deepEqual(page.hiddenIds(), ['i1', 'i3']);
});

await test(':nth-ancestor', () => {
    const page = makePage('<div id="g"><div id="p"><b id="c">x</b></div></div>', ['b:nth-ancestor(2)']);
    assert.deepEqual(page.hiddenIds(), ['g']);
});

await test(':has and :not with procedural arguments', () => {
    const page = makePage(`
        <div class="card" id="c1"><p>Ad</p></div>
        <div class="card" id="c2"><p>News</p></div>
        <div class="card" id="c3"><span>Ad</span></div>
        <div class="box" id="b1"><em>keep</em></div>
        <div class="box" id="b2"><em>drop</em></div>`, [
        '.card:has(> p:has-text(Ad))',
        '.box:not(:has-text(keep))',
    ]);
    assert.deepEqual(page.hiddenIds(), ['c1', 'b2']);
});

await test(':has falls back to the engine for what CSS cannot take', () => {
    const page = makePage('<div id="a"><p><b>x</b></p></div><div id="b"><p>y</p></div>',
        ['div:has(p:has(b))', 'div:has(+ div:has-text(zzz))']);
    assert.deepEqual(page.hiddenIds(), ['a']);
});

await test(':has with :scope and with a sibling that has', () => {
    // uBlock Origin's procedural-cosmetic-filters.html #a4 and #a20.
    const page = makePage(`
        <div class="w"><div id="x"></div><a><b></b></a></div>
        <div class="w"><div id="y"></div><a><i></i></a></div>`,
        ['div:has(:scope + a > b)', 'div:has(~ a:has(b))']);
    assert.deepEqual(page.hiddenIds(), ['x']);
});

await test('CSS after an operator', () => {
    const page = makePage(`
        <div class="box" id="b1">Ad <span id="s1">x</span><span id="s2" class="y">y</span></div>
        <p id="p1">after</p>
        <div class="w"><div class="card" id="k"><i id="i">Ad</i><p id="kp">z</p></div></div>`, [
        'div.box:has-text(Ad) > span.y',
        'div.box:has-text(Ad) + p',
        'i:has-text(Ad):upward(1).card > p',
        'i:upward(2):not(.w)',
    ]);
    assert.deepEqual(page.hiddenIds(), ['s2', 'p1', 'kp']);
});

await test(':min-text-length', () => {
    const page = makePage(`<p id="a">${'x'.repeat(50)}</p><p id="b">short</p>`, ['p:min-text-length(20)']);
    assert.deepEqual(page.hiddenIds(), ['a']);
});

await test(':matches-css, -before, -after', () => {
    const page = makePage(`
        <style>
          .f { position: fixed; color: rgb(1, 2, 3) }
          .lbl::before { content: "Advertisement" }
          .tail::after { content: "sponsored" }
        </style>
        <div class="f" id="a">x</div>
        <div id="b" style="position: absolute">x</div>
        <div class="lbl" id="c">x</div>
        <div class="tail" id="d">x</div>
        <div id="e" style="z-index: 2147483647">x</div>`, [
        'div:matches-css(position: fixed)',
        'div:matches-css(color: /^rgb\\(1, 2, 3\\)$/)',
        'div:matches-css-before(content: /Advert/)',
        'div:matches-css(after, content: /sponsored/i)',
        'div:matches-css(z-index: 2147483647)',
    ]);
    assert.deepEqual(page.hiddenIds(), ['a', 'c', 'd', 'e']);
});

await test(':matches-attr', () => {
    const page = makePage(`
        <a id="a" href="https://ads.example.net/x">x</a>
        <a id="b" href="https://example.com/x">x</a>
        <button id="c" class="aZ8kQ2w">x</button>
        <button id="d" class="ok">x</button>
        <div id="e" data-ad-slot="1">x</div>
        <div id="f" data-x="1">x</div>`, [
        'a:matches-attr(href="/^https?:\\/\\/ads\\./")',
        'button:matches-attr("class"="/^[\\w]{7}$/")',
        'div:matches-attr(/^data-ad/)',
    ]);
    assert.deepEqual(page.hiddenIds(), ['a', 'c', 'e']);
});

await test(':matches-path gates the whole filter', () => {
    const yes = makePage('<div class="ad" id="a">x</div>',
        ['.ad:matches-path(/^\\/news\\//)', ':matches-path(item?id=7) .ad']);
    assert.deepEqual(yes.hiddenIds(), ['a']);
    const no = makePage('<div class="ad" id="a">x</div>', ['.ad:matches-path(/^\\/shop/)', '.ad:matches-path(cart)']);
    assert.deepEqual(no.hiddenIds(), []);
});

await test(':matches-prop sees the DOM\'s own properties', () => {
    const page = makePage(`
        <a id="a" href="https://ads.example.net/x">x</a><a id="b" href="https://example.com/">x</a>
        <div id="c" data-ad-slot="top">x</div><div id="d">x</div>`, [
        'a:matches-prop(hostname=/^ads\\./)',
        'div:matches-prop(dataset.adSlot)',
    ]);
    assert.deepEqual(page.hiddenIds(), ['a', 'c']);
});

await test(':xpath with and without a subject', () => {
    const page = makePage(`
        <div id="stream"><div class="x" id="a"><span>Sponsored</span></div><div class="x" id="b">x</div></div>
        <section id="s"><p id="p">x</p></section>`, [
        ':xpath(//div[@class="x"][span[contains(text(), "Sponsored")]])',
        'section:xpath(./p)',
    ]);
    assert.deepEqual(page.hiddenIds(), ['a', 'p']);
});

await test(':others keeps the subject, its ancestors and descendants', () => {
    const page = makePage(`
        <header id="h">x</header>
        <main id="m"><nav id="n">x</nav><article id="art"><p id="ap">x</p></article><aside id="as">x</aside></main>
        <footer id="f">x</footer>`, ['article:others()']);
    assert.deepEqual(page.hiddenIds(), ['h', 'n', 'as', 'f']);
});

await test(':shadow looks into open shadow roots', () => {
    const page = makePage('<div id="host"></div>', ['#host:shadow(.ad:has-text(Ad))'], {
        before: (window) => {
            const root = window.document.getElementById('host').attachShadow({ mode: 'open' });
            root.innerHTML = '<p class="ad" id="in">Ad</p><p class="ad" id="other">x</p>';
        },
    });
    const root = page.$('#host').shadowRoot;
    assert.equal(root.getElementById('in').style.display, 'none');
    assert.equal(root.getElementById('other').style.display, '');
    // Changes inside the shadow root are seen too.
    const late = page.document.createElement('p');
    late.className = 'ad';
    late.textContent = 'Ad';
    root.appendChild(late);
    page.flush();
    assert.equal(late.style.display, 'none');
});

await test(':matches-media follows the media query', () => {
    let wide = true;
    const listeners = [];
    const page = makePage('<div class="ad" id="a">x</div>', ['.ad:matches-media((min-width: 800px))'], {
        before: (window) => {
            window.matchMedia = (q) => ({
                media: q, get matches() { return wide; },
                addEventListener: (type, fn) => listeners.push(fn),
            });
        },
    });
    assert.deepEqual(page.hiddenIds(), ['a']);
    wide = false;
    listeners.forEach((fn) => fn());
    page.flush();
    assert.deepEqual(page.hiddenIds(), []);
    // Without matchMedia the filter is skipped, quietly.
    const none = makePage('<div class="ad" id="a">x</div>', ['.ad:matches-media((min-width: 800px))', '.ad']);
    assert.equal(none.hooks.invalid.length, 1);
    assert.deepEqual(none.hiddenIds(), ['a']);
});

await test(':remove', () => {
    const page = makePage('<div class="banner" id="a">x</div><div id="b">Ad<i>x</i></div><div id="c">y</div>',
        ['.banner:remove()', 'div:has-text(Ad):remove()']);
    assert.equal(page.$('#a'), null);
    assert.equal(page.$('#b'), null);
    assert.ok(page.$('#c'));
    assert.equal(page.hooks.pending(), false, 'own removals start another pass');
});

await test(':style', () => {
    const page = makePage('<div id="a" style="color: red">x</div>', [
        'html:style(overflow: auto !important)',
        '#a:style(position: static; margin: 0 auto)',
    ]);
    const html = page.document.documentElement, a = page.$('#a');
    assert.equal(html.style.getPropertyValue('overflow-y'), 'auto');
    assert.equal(html.style.getPropertyPriority('overflow-x'), 'important');
    assert.equal(a.style.position, 'static');
    assert.equal(a.style.marginLeft, 'auto');
    assert.equal(a.style.color, 'red');
    // The page takes it back: it is put back, once.
    html.style.overflow = 'hidden';
    page.flush();
    assert.equal(html.style.getPropertyValue('overflow-y'), 'auto');
    assert.equal(page.hooks.pending(), false);
});

await test(':remove-attr and :remove-class', () => {
    const page = makePage(`
        <div id="a" onclick="x()" data-ad-x="1" data-ad-y="2" data-keep="3" class="blur modal-open modal-x keep">x</div>`, [
        '#a:remove-attr(onclick)',
        '#a:remove-attr(/^data-ad-/)',
        '#a:remove-class(blur)',
        '#a:remove-class(/^modal-/)',
    ]);
    const a = page.$('#a');
    assert.deepEqual(Array.from(a.attributes, (x) => x.name).sort(), ['class', 'data-keep', 'id']);
    assert.equal(a.className, 'keep');
});

await test(':watch-attr re-checks on attribute changes', () => {
    const page = makePage('<div class="player" id="p">x</div><div class="w" id="w">x</div>', [
        '.player.mini:watch-attr(class):remove-class(mini)',
        '.w:watch-attr(data-state):matches-attr(data-state=ad)',
    ]);
    const p = page.$('#p'), w = page.$('#w');
    p.classList.add('mini');
    w.setAttribute('data-state', 'ad');
    page.flush();
    assert.equal(p.className, 'player');
    assert.ok(page.hidden('#w'));
    assert.equal(page.hooks.pending(), false, 'own attribute changes start another pass');
    // Without :watch-attr, attribute changes are not watched (uBlock Origin's default).
    const unwatched = makePage('<div class="w" id="w">x</div>', ['.w:matches-attr(data-state=ad)']);
    unwatched.$('#w').setAttribute('data-state', 'ad');
    unwatched.flush();
    assert.ok(!unwatched.hidden('#w'));
});

/******************************************************************************/
// Keeping up with the page.

await test('elements added later are hidden', () => {
    const page = makePage('<div class="feed" id="feed"></div>', [
        '.post:has-text(Sponsored)',
        'span.tag:has-text(Promoted):upward(.post)',
        '.feed > div:has(> a:matches-attr(href=/doubleclick/))',
    ]);
    const feed = page.$('#feed');
    feed.insertAdjacentHTML('beforeend', `
        <div class="post" id="p1">Sponsored</div><div class="post" id="p2">News</div>
        <div class="post" id="p3"><div><span class="tag">Promoted</span></div></div>
        <div id="p4"><a href="https://ad.doubleclick.net/x">x</a></div>`);
    page.flush();
    assert.deepEqual(page.hiddenIds(), ['p1', 'p3', 'p4']);
    // Text arriving later in an element already there.
    page.$('#p2').appendChild(page.document.createTextNode(' Sponsored'));
    page.flush();
    assert.deepEqual(page.hiddenIds(), ['p1', 'p2', 'p3', 'p4']);
});

await test('text changes in place (characterData)', () => {
    const page = makePage('<div class="post" id="p">News</div>', ['.post:has-text(Sponsored)']);
    page.$('#p').firstChild.data = 'Sponsored';
    page.flush();
    assert.ok(page.hidden('#p'));
});

await test('hidden elements are hidden again when the page resets them', () => {
    const page = makePage('<div class="ad" id="a">Ad</div>', ['.ad:has-text(Ad)']);
    const a = page.$('#a');
    a.style.display = 'block';
    page.flush();
    assert.ok(page.hidden('#a'));
    a.setAttribute('style', 'display: flex !important');
    page.flush();
    assert.ok(page.hidden('#a'));
    a.removeAttribute('style');
    page.flush();
    assert.ok(page.hidden('#a'));
    assert.equal(page.hooks.pending(), false);
});

await test('recycled elements are shown again when they stop matching', () => {
    const page = makePage(`
        <div class="post" id="p" style="display: grid">Sponsored</div>
        <div class="item" id="i"><span class="tag">Promoted</span></div>`, [
        '.post:has-text(Sponsored)',
        'span.tag:has-text(Promoted):upward(.item)',
    ]);
    assert.deepEqual(page.hiddenIds(), ['p', 'i']);
    page.$('#p').textContent = 'News';
    page.$('#i .tag').textContent = 'News';
    page.flush();
    // The post is checked again at once and gets its own display back.
    assert.equal(page.$('#p').style.display, 'grid');
    assert.equal(page.$('#p').style.getPropertyPriority('display'), '');
    // What :upward hid is taken back by the complete re-check that follows.
    assert.ok(page.hidden('#i'));
    page.hooks.recheck();
    assert.ok(!page.hidden('#i'));
    assert.equal(page.$('#i').getAttribute('style'), null);
});

await test('the complete re-check comes by itself', async () => {
    const page = makePage('<div class="item" id="i"><span class="tag">Promoted</span></div>',
        ['span.tag:has-text(Promoted):upward(.item)']);
    page.$('#i .tag').textContent = 'News';
    page.flush();
    assert.ok(page.hidden('#i'));
    await new Promise((resolve) => setTimeout(resolve, 1400));
    assert.ok(!page.hidden('#i'));
});

await test('a :has() filter lets go of what no longer matches', () => {
    const page = makePage('<div class="card" id="c"><p>Ad</p></div>', ['.card:has(> p:has-text(Ad))']);
    assert.ok(page.hidden('#c'));
    page.$('#c p').remove();
    page.flush();
    assert.ok(!page.hidden('#c'));
    page.$('#c').insertAdjacentHTML('beforeend', '<p>Ad</p>');
    page.flush();
    assert.ok(page.hidden('#c'));
});

await test('a big batch of changes is handled by one complete pass', () => {
    const page = makePage('<div id="list"></div>', ['.row:has-text(/^ad \\d+$/)']);
    const list = page.$('#list');
    let html = '';
    for (let i = 0; i < 3000; i++) html += `<div class="row" id="r${i}">${i % 3 ? 'row' : 'ad'} ${i}</div>`;
    list.innerHTML = html;
    page.flush();
    assert.equal(page.hiddenIds().length, 1000);
    for (let i = 0; i < 1500; i++) {
        const row = page.document.createElement('div');
        row.className = 'row';
        row.id = `n${i}`;
        row.textContent = `ad ${i}`;
        list.appendChild(row);
    }
    page.flush();
    assert.equal(page.hiddenIds().length, 2500);
});

await test('passes are coalesced and do not feed on their own changes', async () => {
    const page = makePage('<div id="root"></div>', ['.ad:has-text(Ad)', '.x:style(color: blue)']);
    const root = page.$('#root');
    const before = page.hooks.passes();
    for (let i = 0; i < 50; i++) root.insertAdjacentHTML('beforeend', `<div class="ad x">Ad ${i}</div>`);
    await new Promise((resolve) => setTimeout(resolve, 0)); // MutationObserver delivery
    assert.equal(page.hooks.pending(), true);
    await new Promise((resolve) => page.window.requestAnimationFrame(() => setTimeout(resolve, 0)));
    assert.equal(page.hooks.passes() - before, 1);
    assert.equal(root.querySelectorAll('.ad').length, 50);
    assert.equal(Array.from(root.children).every((e) => e.style.display === 'none' && e.style.color === 'blue'), true);
    await new Promise((resolve) => setTimeout(resolve, 50));
    assert.equal(page.hooks.passes() - before, 1, 'its own style changes started another pass');
});

await test('document start: works before and at DOMContentLoaded', () => {
    let state = 'loading';
    const page = makePage('', ['.ad:has-text(Ad)', 'main:others()'], {
        before: (window) => {
            Object.defineProperty(window.document, 'readyState', { get: () => state, configurable: true });
        },
    });
    const body = page.document.body;
    body.insertAdjacentHTML('beforeend', '<div class="ad" id="a">Ad</div><div id="x">x</div>');
    page.flush();
    // Hidden while the page is still loading; :others() waits for the DOM.
    assert.deepEqual(page.hiddenIds(), ['a']);
    body.insertAdjacentHTML('beforeend', '<main id="m">m</main>');
    state = 'interactive';
    page.document.dispatchEvent(new page.window.Event('DOMContentLoaded'));
    assert.deepEqual(page.hiddenIds(), ['a', 'x']);
});

await test('nothing is written to the console', () => {
    const page = makePage('<div class="ad">Ad</div>', ['.ad:has-text(Ad)', 'div:bad(', 'div:xpath(]])']);
    assert.equal(page.errors.length, 0);
});

console.log(failures === 0 ? 'all passed' : `${failures} failed`);
process.exit(failures === 0 ? 0 : 1);
