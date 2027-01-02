#!/usr/bin/env node
// The size of page and view that the page script of Capture Page (#711)
// reports, at page zooms where the view is no whole number of CSS pixels.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';

const source = readFileSync(new URL('../src/core/PageCapture.cpp', import.meta.url), 'utf8');
function scriptFor(name) {
    const from = source.indexOf('R"js(', source.indexOf(name)) + 5;
    return source.slice(from, source.indexOf(')js"', from));
}
const script = scriptFor('kMetricsScript');

const measured = ({ client, inner, scroll, view }) => {
    const root = { clientWidth: client[0], clientHeight: client[1], scrollWidth: scroll[0], scrollHeight: scroll[1] };
    return JSON.parse(vm.runInNewContext(script, {
        document: { documentElement: root, body: { }, scrollingElement: root, elementsFromPoint: () => [] }, getComputedStyle: () => ({ }),
        innerWidth: inner[0], innerHeight: inner[1], scrollX: 0, scrollY: 300,
        ...(view && { visualViewport: { width: view[0], height: view[1], scale: view[2] ?? 1 } }),
    }));
};
const pixels = (size, zoom) => Math.ceil(size * zoom - .01);

// A view of 761 × 308 pixels at 120 %, as the engine reports it.
const zoomed = { client: [635, 257], inner: [634, 256], view: [634.1666, 256.6667] };
let page = measured({ ...zoomed, scroll: [634, 6000] });
assert.equal(pixels(page.width, 1.2), 761);
assert.equal(pixels(page.viewWidth, 1.2), 761);
assert.equal(pixels(page.viewHeight, 1.2), 308);
assert.equal(page.height, 6000);
page = measured({ ...zoomed, scroll: [635, 257] });
assert.deepEqual([pixels(page.width, 1.2), pixels(page.height, 1.2)], [761, 308], 'a page that fits the view');
assert.equal(measured({ ...zoomed, scroll: [900, 6000] }).width, 900, 'a page wider than the view');
// Magnified with two fingers: the page's own view counts.
page = measured({ client: [400, 700], inner: [400, 700], view: [200, 350, 2], scroll: [400, 5000] });
assert.deepEqual([page.viewWidth, page.viewHeight, page.width], [400, 700, 400]);
// Not to be trusted, or not there.
assert.equal(measured({ client: [400, 700], inner: [415, 700], view: [300, 350, 1], scroll: [400, 5000] }).viewWidth, 400);
assert.equal(measured({ client: [400, 700], inner: [415, 700], scroll: [400, 5000] }).viewWidth, 400);
// WebKit serializes CSSOM writes lazily. A removal before synchronization
// clears the properties but leaves an empty attribute when markup is read.
for (const original of [null, '', 'color: blue']) {
    const header = {
        value: original, pending: 'position: absolute !important',
        hasAttribute() {
            if (this.pending !== null) this.value = this.pending;
            this.pending = null;
            return this.value !== null;
        },
        removeAttribute() {
            if (this.pending !== null) this.pending = '';
            this.value = null;
        },
        setAttribute(name, value) {
            this.pending = null;
            this.value = value;
        },
    };
    const context = { summitCapture: { boxes: [[header, original]], lazy: [] }, scrollTo() {} };
    assert.equal(vm.runInNewContext(scriptFor('kRestoreScript'), context), true);
    assert.equal(header.hasAttribute('style'), original !== null);
    assert.equal(header.value, original);
}
console.log('page capture script: ok');
