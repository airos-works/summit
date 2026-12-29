#!/usr/bin/env node
// Tests resources/content-blocker/picker.js, the Block Element picker
// (issue #320), in jsdom: the summitPicker object, candidate selectors and
// their counts, previews, and that picking keeps events from the page.
// jsdom has no layout or hit testing: elementsFromPoint is a stand-in.
//
//   NODE_PATH=<folder holding jsdom> node tools/content-blocker/test-picker.mjs

import assert from 'node:assert/strict';
import fs from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';

const { JSDOM } = createRequire(import.meta.url)('jsdom');

const source = fs.readFileSync(path.join(import.meta.dirname, '..', '..', 'resources', 'content-blocker',
    'picker.js'), 'utf8');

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

// jsdom's events are all a script's, and the picker takes only the person's:
// it is told that they are, except where the test is about the page's own.
const believing = source.replace('if (!e.isTrusted) return;', '');
assert.notEqual(believing, source);

function makePage(body, script = believing) {
    const dom = new JSDOM(`<!doctype html><html><head></head><body>${body}</body></html>`,
        { url: 'https://example.com/article?id=3', runScripts: 'outside-only', pretendToBeVisual: true });
    const window = dom.window;
    const keys = new Set(Object.getOwnPropertyNames(window));
    // What the browser does: evaluate the file, then call snippets.
    window.eval(script);
    const leaked = Object.getOwnPropertyNames(window).filter((k) => !keys.has(k));
    const call = (snippet) => JSON.parse(JSON.stringify(window.eval(snippet)));
    return { window, document: window.document, picker: window.summitPicker, leaked, call,
        $: (sel) => window.document.querySelector(sel) };
}

const frame = (window) => new Promise((resolve) => window.requestAnimationFrame(() => resolve()));

// Every candidate matches the element, with the right count, fewest first.
function checkCandidates(page, el, candidates) {
    assert.ok(candidates.length > 0);
    let last = 0;
    for (const { selector, count } of candidates) {
        assert.ok(el.matches(selector), `${selector} does not match`);
        assert.equal(page.document.querySelectorAll(selector).length, count, selector);
        assert.ok(count >= last, 'not sorted by count');
        last = count;
    }
}

const selectors = (list) => list.map((c) => c.selector);

await test('one object, kept when evaluated again', () => {
    const page = makePage('<p>x</p>');
    assert.deepEqual(page.leaked, ['summitPicker']);
    const before = page.picker;
    page.window.eval(source);
    assert.equal(page.window.summitPicker, before);
    assert.deepEqual(page.call('summitPicker.state()'),
        { state: 'cancelled', narrower: false, wider: false, candidates: [], url: 'https://example.com/article?id=3' });
});

await test('candidates: stable id, classes, structural path', () => {
    const page = makePage(`
        <div id="sidebar">
          <div class="widget ad-box css-1q2w3e">a</div>
          <div class="widget ad-box sc-bdVaJa">b</div>
          <div class="widget other">c</div>
        </div>`);
    const el = page.document.querySelectorAll('.ad-box')[1];
    const list = page.picker.candidatesFor(el);
    checkCandidates(page, el, list);
    const all = selectors(list);
    assert.ok(all.includes('div.widget.ad-box'));
    assert.ok(all.includes('.widget.ad-box'));
    assert.ok(all.includes('div.ad-box'));
    assert.ok(all.includes('div.widget:nth-of-type(2)'));
    assert.ok(all.includes('#sidebar > div.widget:nth-of-type(2)'));
    assert.ok(!all.some((s) => s.includes('css-') || s.includes('sc-')), 'generated classes used');
    assert.equal(list[0].count, 1);

    const idPage = makePage('<section id="promo-banner"><p>x</p></section><section id="r1a2b3c4">y</section>');
    const promo = idPage.picker.candidatesFor(idPage.$('#promo-banner'));
    assert.equal(promo[0].selector, '#promo-banner');
    const random = idPage.picker.candidatesFor(idPage.$('section:nth-of-type(2)'));
    assert.ok(!selectors(random).some((s) => s.includes('r1a2b3c4')), 'generated id used');
    checkCandidates(idPage, idPage.$('section:nth-of-type(2)'), random);
});

await test('generated tokens are recognised', () => {
    const page = makePage(`
        <i id="t" class="Button_root__3xYz1 post-123456 a1b2c3d4 jss123 kQzEbMa ad-300x250 GoogleActiveViewElement
            BANNER sidebar-ad navBarItem :r5: w-1/2">x</i>`);
    const el = page.$('#t');
    const all = selectors(page.picker.candidatesFor(el)).join(' ');
    for (const bad of ['3xYz1', '123456', 'a1b2c3d4', 'jss123', 'kQzEbMa', 'r5', 'w-1']) {
        assert.ok(!all.includes(bad), `${bad} used: ${all}`);
    }
    assert.ok(all.includes('.ad-300x250'), all);
    assert.ok(all.includes('.GoogleActiveViewElement'), all);
});

await test('candidates: src and href', () => {
    const page = makePage(`
        <a id="x1" href="https://ads.example.net/click?id=1&amp;u=2"><img src="https://cdn.example.net/ads/b.png?v=3"></a>
        <a href="https://ads.example.net/other">y</a>
        <img src="data:image/gif;base64,R0lGOD">`);
    const img = page.$('#x1 img');
    const list = page.picker.candidatesFor(img);
    checkCandidates(page, img, list);
    const all = selectors(list);
    assert.ok(all.includes('img[src="https://cdn.example.net/ads/b.png?v=3"]'));
    assert.ok(all.includes('img[src^="https://cdn.example.net/ads/b.png"]'));
    assert.ok(all.includes('img[src^="https://cdn.example.net/"]'));
    const link = page.$('#x1');
    const links = page.picker.candidatesFor(link);
    checkCandidates(page, link, links);
    const ad = links.find((c) => c.selector === 'a[href^="https://ads.example.net/"]');
    assert.equal(ad?.count, 2);
    const data = page.picker.candidatesFor(page.document.querySelectorAll('img')[1]);
    assert.ok(!selectors(data).some((s) => s.includes('data:')));
    checkCandidates(page, page.document.querySelectorAll('img')[1], data);
});

await test('candidates: odd ids, classes and values are escaped', () => {
    const page = makePage('<div><span id="1st" class="a.b" title="x">x</span><a href=\'/q?x="y"\'>z</a></div>');
    const span = page.$('span');
    checkCandidates(page, span, page.picker.candidatesFor(span));
    const a = page.$('a');
    const list = page.picker.candidatesFor(a);
    checkCandidates(page, a, list);
    assert.ok(selectors(list).includes('a[href="/q?x=\\"y\\""]'));
});

await test('picking with the pointer; nothing reaches the page', async () => {
    const page = makePage('<div id="outer"><div class="inner" id="inner">target</div></div><p id="p">p</p>');
    const { window, document } = page;
    const seen = [];
    for (const type of ['click', 'mousedown', 'mousemove', 'keydown']) {
        document.addEventListener(type, () => seen.push(type), true);
        document.body.addEventListener(type, () => seen.push(type));
    }
    assert.equal(page.call('summitPicker.start()'), true);
    assert.equal(page.call('summitPicker.state()').state, 'picking');
    const host = document.documentElement.lastElementChild;
    assert.equal(host.localName, 'summit-picker');
    assert.match(host.getAttribute('style'), /z-index: 2147483647 !important/);
    assert.equal(host.shadowRoot, null, 'the shadow root is open');
    document.elementsFromPoint = (x) => [host, x < 100 ? page.$('#inner') : page.$('#p'), document.body];

    const mouse = (type, x) => host.dispatchEvent(new window.MouseEvent(type,
        { clientX: x, clientY: 5, bubbles: true, cancelable: true, composed: true }));
    mouse('mousemove', 50);
    await frame(window);
    // Up: the parent; down: back.
    document.body.dispatchEvent(new window.KeyboardEvent('keydown', { key: 'ArrowUp', bubbles: true, cancelable: true }));
    document.body.dispatchEvent(new window.KeyboardEvent('keydown', { key: 'ArrowUp', bubbles: true, cancelable: true }));
    document.body.dispatchEvent(new window.KeyboardEvent('keydown', { key: 'ArrowDown', bubbles: true, cancelable: true }));
    mouse('mousedown', 50);
    const click = new window.MouseEvent('click', { clientX: 50, clientY: 5, bubbles: true, cancelable: true });
    host.dispatchEvent(click);
    assert.ok(click.defaultPrevented);
    assert.deepEqual(seen, []);
    const state = page.call('summitPicker.state()');
    assert.equal(state.state, 'picked');
    assert.equal(state.candidates[0].selector, '#inner');
    checkCandidates(page, page.$('#inner'), state.candidates);
    // Picked: the page gets its events again.
    page.$('#p').dispatchEvent(new window.MouseEvent('click', { bubbles: true }));
    assert.deepEqual(seen, ['click', 'click']);
    page.call('summitPicker.finish()');
    assert.equal(document.querySelector('summit-picker'), null);
    assert.equal(page.call('summitPicker.state()').state, 'picked');
});

await test('events that the page makes choose nothing', async () => {
    const page = makePage('<div id="a">a</div><div id="b">b</div>', source);
    const { window, document } = page;
    page.document.elementsFromPoint = () => [document.documentElement.lastElementChild, page.$('#a')];
    assert.equal(page.call('summitPicker.start(5, 5)'), true);
    const host = document.documentElement.lastElementChild;
    host.dispatchEvent(new window.MouseEvent('click', { clientX: 5, clientY: 5, bubbles: true, cancelable: true }));
    const point = { clientX: 5, clientY: 5 };
    for (const type of ['touchstart', 'touchend'])
        host.dispatchEvent(Object.assign(new window.Event(type, { bubbles: true, cancelable: true }), { touches: type === 'touchstart' ? [point] : [] }));
    for (const key of ['Enter', 'Escape'])
        document.body.dispatchEvent(new window.KeyboardEvent('keydown', { key, bubbles: true, cancelable: true }));
    assert.equal(page.call('summitPicker.state()').state, 'picking');
});

await test('arrow keys move the pick to the parent', async () => {
    const page = makePage('<div id="outer"><div id="mid"><b id="inner">t</b></div></div>');
    const { window, document } = page;
    page.picker.start();
    const host = document.querySelector('summit-picker');
    document.elementsFromPoint = () => [host, page.$('#inner')];
    host.dispatchEvent(new window.MouseEvent('mousemove', { clientX: 1, clientY: 1, bubbles: true }));
    await frame(window);
    const key = (k) => document.body.dispatchEvent(new window.KeyboardEvent('keydown', { key: k, bubbles: true, cancelable: true }));
    key('ArrowUp');
    key('ArrowUp');
    key('ArrowUp'); // body is as far as it goes
    key('ArrowDown');
    key('Enter');
    assert.equal(page.picker.state().candidates[0].selector, '#mid');
    page.picker.finish();
});

await test('start at a point; Escape cancels', () => {
    const page = makePage('<div id="a">a</div>');
    const { window, document } = page;
    document.elementsFromPoint = () => [document.querySelector('summit-picker'), page.$('#a')];
    let pageKeys = 0;
    document.addEventListener('keydown', () => pageKeys++, true);
    document.addEventListener('keyup', () => pageKeys++, true);
    page.call('summitPicker.start(10, 10)');
    document.body.dispatchEvent(new window.KeyboardEvent('keydown', { key: 'Enter', bubbles: true }));
    assert.equal(page.picker.state().state, 'picked');
    page.picker.start();
    document.body.dispatchEvent(new window.KeyboardEvent('keydown', { key: 'x', bubbles: true }));
    assert.equal(pageKeys, 1, 'other keys reach the page');
    document.body.dispatchEvent(new window.KeyboardEvent('keydown', { key: 'Escape', bubbles: true, cancelable: true }));
    document.body.dispatchEvent(new window.KeyboardEvent('keyup', { key: 'Escape', bubbles: true, cancelable: true }));
    assert.equal(pageKeys, 1);
    assert.deepEqual(page.call('summitPicker.state()').state, 'cancelled');
    assert.equal(document.querySelector('summit-picker'), null);
});

await test('preview hides and shows again', () => {
    const page = makePage(`
        <div class="ad" id="a" style="display: flex">a</div><div class="ad" id="b">b</div>
        <div class="x" id="c" style="color: red">c</div>`);
    const { picker } = page;
    const display = (id) => page.$('#' + id).style.display;
    picker.start();
    picker.pick(page.$('#a'));
    assert.equal(page.call('summitPicker.preview(".ad")'), 2);
    assert.deepEqual(['a', 'b', 'c'].map(display), ['none', 'none', '']);
    assert.equal(page.$('#a').style.getPropertyPriority('display'), 'important');
    assert.equal(picker.preview('.x'), 1);
    assert.deepEqual(['a', 'b', 'c'].map(display), ['flex', '', 'none']);
    assert.equal(page.$('#b').getAttribute('style'), null);
    assert.equal(picker.preview('div:has-text(x)'), -1);
    assert.equal(picker.preview('[['), -1);
    assert.deepEqual(['a', 'b', 'c'].map(display), ['flex', '', '']);
    assert.equal(page.$('#c').style.color, 'red');
    assert.equal(picker.preview('#nothing'), 0);
    assert.equal(picker.preview('.ad'), 2);
    picker.finish();
    assert.deepEqual(['a', 'b', 'c'].map(display), ['flex', '', '']);
    assert.equal(picker.preview(''), 0);
});

await test('a drag or cancelled touch leaves the picker ready for another tap', () => {
    const page = makePage('<div id="sample">Sample</div>');
    page.document.elementsFromPoint = () => [page.$('#sample')];
    const { picker } = page;
    picker.start();
    const host = page.$('summit-picker');
    function touch(type, ...xs) {
        const event = new page.window.Event(type, { bubbles: true, cancelable: true });
        event.touches = xs.map(clientX => ({ clientX, clientY: 5 }));
        host.dispatchEvent(event);
    }
    touch('touchstart', 10);
    touch('touchmove', 60);
    touch('touchend');
    assert.equal(picker.state().state, 'picking');
    touch('touchstart', 10);
    touch('touchcancel');
    touch('touchend');
    assert.equal(picker.state().state, 'picking');
    touch('touchstart', 10);
    touch('touchstart', 10, 30);
    touch('touchend', 10);
    touch('touchend');
    assert.equal(picker.state().state, 'picking');
    touch('touchstart', 10);
    touch('touchend');
    assert.equal(picker.state().candidates[0].selector, '#sample');
    picker.preview('#sample');
    picker.start();
    assert.equal(page.$('#sample').style.display, '');
    assert.equal(picker.state().state, 'picking');
    picker.finish();
});

await test('touch controls resize selection and undo the previous preview', () => {
    const page = makePage('<div id="parent"><span id="child">Ad</span></div>');
    const { picker } = page;
    page.document.elementsFromPoint = () => [page.$('#child')];
    picker.start();
    const host = page.document.querySelector('summit-picker');
    for (const type of ['touchstart', 'touchend']) {
        const event = new page.window.Event(type, { bubbles: true, cancelable: true });
        event.touches = type === 'touchstart' ? [{ clientX: 5, clientY: 5 }] : [];
        host.dispatchEvent(event);
        if (type === 'touchend') assert.ok(event.defaultPrevented);
    }
    assert.equal(picker.state().narrower, false);
    assert.equal(picker.state().wider, true);
    picker.preview('#child');
    const parent = picker.resizeSelection(true);
    assert.equal(parent.candidates[0].selector, '#parent');
    assert.equal(page.$('#child').style.display, '');
    assert.equal(parent.wider, false);
    assert.equal(parent.narrower, true);
    assert.equal(picker.resizeSelection(false).candidates[0].selector, '#child');
    picker.finish();
});

await test('counts follow the page', () => {
    const page = makePage('<ul><li class="row">1</li><li class="row">2</li></ul>');
    page.picker.start();
    page.picker.pick(page.$('li'));
    const count = () => page.picker.state().candidates.find((c) => c.selector === 'li.row').count;
    assert.equal(count(), 2);
    page.$('ul').insertAdjacentHTML('beforeend', '<li class="row">3</li>');
    assert.equal(count(), 3);
    page.picker.finish();
});

console.log(failures === 0 ? 'all passed' : `${failures} failed`);
process.exit(failures === 0 ? 0 : 1);
