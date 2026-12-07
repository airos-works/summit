#!/usr/bin/env node
// Checks resources/content-blocker/generic.js, Standard's first-party
// element rule (#321), in a DOM.
//
//   NODE_PATH=<folder holding jsdom> node tools/content-blocker/test-generic.mjs [resources dir]

import assert from 'node:assert/strict';
import fs from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';

const { JSDOM } = createRequire(import.meta.url)('jsdom');
const dir = path.resolve(process.argv[2] ?? path.join(import.meta.dirname, '..', '..', 'resources', 'content-blocker'));
const source = fs.readFileSync(path.join(dir, 'generic.js'), 'utf8');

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

// The engine's lookup: generic selectors by leading class or id.
const SELECTORS = {
    '.ad-slot': [ '.ad-slot' ],
    '.sponsored': [ '.sponsored' ],
    '#top-ad': [ '#top-ad' ],
    '.promo': [ '.promo > .inner' ],
    '.late': [ '.late' ],
    '.bad': [ '.bad:::' ],
    // A cookie notice list's and another annoyance list's: hidden by style.
    '.cookie-banner': [ '!c.cookie-banner' ],
    '.chat-bubble': [ '!a.chat-bubble', '!a.chat-bubble > iframe' ],
};

function page(body, native = false) {
    const dom = new JSDOM(`<!DOCTYPE html><html><head></head><body>${body}</body></html>`, {
        url: 'https://www.example.com/article', runScripts: 'outside-only', pretendToBeVisual: true,
    });
    let candidates = [];
    if (native) {
        dom.window.summitTakeGenericCandidates = initial => {
            if (initial) return [...dom.window.document.querySelectorAll('.promo, .ad-slot, #top-ad')];
            return candidates.splice(0);
        };
    }
    const asked = [];
    const lookup = tokens => {
        asked.push(...tokens);
        const out = [];
        for (const token of tokens) {
            for (const key of [ '.' + token, '#' + token ]) out.push(...(SELECTORS[key] || []));
        }
        return out;
    };
    const hooks = {};
    const handed = [];
    const fn = dom.window.eval(source);
    fn(lookup, 'example.com', selectors => handed.push(selectors), hooks);
    return { dom, doc: dom.window.document, asked, hooks, handed, deliver(element) {
        candidates.push(element);
        dom.window.summitScheduleGenericPass();
    } };
}
const hidden = el => el.style.getPropertyValue('display') === 'none';
const tick = () => new Promise(resolve => setTimeout(resolve, 80));

await test('third-party content is hidden', () => {
    const { doc } = page('<div class="ad-slot" id="a"><iframe src="https://ads.tracker.net/x"></iframe></div>');
    assert.ok(hidden(doc.getElementById('a')));
});

await test('first-party content is kept', () => {
    const { doc } = page('<div class="ad-slot" id="a"><a href="/news/1">Story</a></div><div class="sponsored" id="b"><img src="https://cdn.example.com/x.png"></div>');
    assert.ok(!hidden(doc.getElementById('a')));
    assert.ok(!hidden(doc.getElementById('b')));
});

await test('third party wins over first party', () => {
    const { doc } = page('<div class="ad-slot" id="a"><a href="/x">x</a><script src="https://pagead2.googlesyndication.com/a.js"></script></div>');
    assert.ok(hidden(doc.getElementById('a')));
});

await test('text without addresses: long text kept, short hidden', () => {
    const { doc } = page('<div class="sponsored" id="a">This is a real paragraph of the article with many words.</div><div class="sponsored" id="b">Ad</div>');
    assert.ok(!hidden(doc.getElementById('a')));
    assert.ok(hidden(doc.getElementById('b')));
});

await test('ids, compound selectors, invalid selectors', () => {
    const { doc } = page('<div id="top-ad"></div><div class="promo"><div class="inner" id="i"></div></div><div class="bad" id="c"></div>');
    assert.ok(hidden(doc.getElementById('top-ad')));
    assert.ok(hidden(doc.getElementById('i')));
    assert.ok(!hidden(doc.getElementById('c')));
});

await test('unmatched elements are untouched, tokens asked once', async () => {
    const { doc, asked, hooks } = page('<div class="content" id="x"></div><div class="content"></div>');
    assert.ok(!hidden(doc.getElementById('x')));
    assert.equal(asked.filter(t => t === 'content').length, 1);
    hooks.pass();
    assert.equal(asked.filter(t => t === 'content').length, 1);
});

await test('added elements are looked at', async () => {
    const { doc } = page('<div id="root"></div>');
    const div = doc.createElement('div');
    div.className = 'late';
    div.innerHTML = '<iframe src="https://ads.other.org/"></iframe>';
    doc.getElementById('root').appendChild(div);
    await tick();
    assert.ok(hidden(div));
    const again = doc.createElement('div');
    again.className = 'late';
    again.innerHTML = '<img src="https://ads.other.org/p.gif">';
    doc.body.appendChild(again);
    await tick();
    assert.ok(hidden(again));
});

await test('an empty slot that fills with own content is shown again', async () => {
    const { doc } = page('<div class="ad-slot" id="a"></div>');
    const slot = doc.getElementById('a');
    assert.ok(hidden(slot));
    slot.innerHTML = '<a href="https://www.example.com/more">More stories</a>';
    await tick();
    assert.ok(!hidden(slot));
});

await test('hiding is put back when the page resets it', async () => {
    const { doc } = page('<div class="ad-slot" id="a"><img src="https://t.tracker.net/p"></div>');
    const slot = doc.getElementById('a');
    slot.style.display = 'block';
    await tick();
    assert.ok(hidden(slot));
});

await test('class changes are looked at', async () => {
    const { doc } = page('<div id="a"><iframe src="https://ads.tracker.net/"></iframe></div>');
    const el = doc.getElementById('a');
    assert.ok(!hidden(el));
    el.className = 'ad-slot';
    await tick();
    assert.ok(hidden(el));
});

await test('always-hidden selectors are handed over once, not decided', async () => {
    const { doc, handed } = page('<div class="cookie-banner" id="a"><a href="/privacy">Privacy</a></div><div class="chat-bubble" id="b"></div>');
    assert.equal(JSON.stringify(handed), JSON.stringify([ [ '!c.cookie-banner', '!a.chat-bubble', '!a.chat-bubble > iframe' ] ]));
    assert.ok(!hidden(doc.getElementById('a')) && !hidden(doc.getElementById('b')));
    doc.body.insertAdjacentHTML('beforeend', '<div class="cookie-banner"></div>');
    await tick();
    assert.equal(handed.length, 1);
});

await test('native candidates and later descendants without a document observer', async () => {
    const { doc, asked, deliver } = page('<div class="other"></div><div class="promo"></div>', true);
    const plain = doc.createElement('div');
    plain.className = 'unrelated';
    doc.body.append(plain);
    const inner = doc.createElement('iframe');
    inner.className = 'inner';
    doc.querySelector('.promo').append(inner);
    await tick();
    assert.ok(hidden(inner));
    assert.ok(!asked.includes('other') && !asked.includes('unrelated'));
    plain.id = 'top-ad';
    deliver(plain);
    await tick();
    assert.ok(hidden(plain));
});

if (failures) {
    console.log(`${failures} failure(s)`);
    process.exit(1);
}
console.log('generic.js: all passed');
