#!/usr/bin/env node
// Checks resources/content-blocker/scriptlets.json and redirects.json, and
// that scriptlets composed the way Summit's injector composes them run in a
// DOM: the prelude, each needed function once (dependencies first), then one
// `try { fn(...args) } catch (e) {}` per filter, all inside one function.
//
//   NODE_PATH=<folder holding jsdom> node tools/content-blocker/test-compose.mjs [resources dir]
//
// jsdom is only needed here; for example
//   npm install --prefix /tmp/node-tools jsdom
//   NODE_PATH=/tmp/node-tools/node_modules node tools/content-blocker/test-compose.mjs

import assert from 'node:assert/strict';
import fs from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';
import vm from 'node:vm';

const { JSDOM, VirtualConsole } = createRequire(import.meta.url)('jsdom');

const dir = path.resolve(process.argv[2] ??
    path.join(import.meta.dirname, '..', '..', 'resources', 'content-blocker'));
const db = JSON.parse(fs.readFileSync(path.join(dir, 'scriptlets.json'), 'utf8'));
const redirects = JSON.parse(fs.readFileSync(path.join(dir, 'redirects.json'), 'utf8'));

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

/******************************************************************************/
// The composition under test.

// calls: [ [ token, ...args ], ... ] as written in `##+js(token, ...args)`.
function compose(calls) {
    const needed = [];
    const lines = [];
    for ( const [ token, ...args ] of calls ) {
        const name = db.aliases[token];
        if ( name === undefined ) { throw new Error(`unknown scriptlet ${token}`); }
        const entry = db.scriptlets[name];
        for ( const dep of [ ...entry.deps, name ] ) {
            if ( needed.includes(dep) === false ) { needed.push(dep); }
        }
        const argList = args.map(a => JSON.stringify(String(a))).join(', ');
        lines.push(`try { ${entry.fn}(${argList}); } catch (e) {}`);
    }
    return [
        '(function() {',
        db.prelude,
        ...needed.map(name => db.scriptlets[name].source),
        ...lines,
        '})();',
    ].join('\n');
}

// A page at document start: the scriptlets go in before any page script.
function makePage(body = '') {
    const errors = [];
    const virtualConsole = new VirtualConsole();
    virtualConsole.on('jsdomError', e => { errors.push(e); });
    const dom = new JSDOM(`<!DOCTYPE html><html><head></head><body>${body}</body></html>`, {
        url: 'https://www.example.com/page',
        runScripts: 'dangerously',
        pretendToBeVisual: true,
        virtualConsole,
    });
    const window = dom.window;
    // safeSelf() reads these at start-up; jsdom has no fetch API.
    for ( const name of [ 'fetch', 'Request', 'Response', 'Headers', 'structuredClone' ] ) {
        window[name] ??= globalThis[name];
    }
    // jsdom builds its interfaces (EventTarget, Node...) and window functions
    // on Node's Function.prototype, so in the page `EventTarget instanceof
    // Object` is false, unlike in a browser; proxyApplyFn() relies on it.
    const pageFunctionPrototype = window.eval('Function.prototype');
    for ( const name of Object.getOwnPropertyNames(window) ) {
        const value = Object.getOwnPropertyDescriptor(window, name)?.value;
        if ( typeof value !== 'function' ) { continue; }
        if ( Object.getPrototypeOf(value) !== Function.prototype ) { continue; }
        Object.setPrototypeOf(value, pageFunctionPrototype);
    }
    const pageScript = text => {
        const script = window.document.createElement('script');
        script.textContent = text;
        window.document.body.append(script);
    };
    return { window, document: window.document, pageScript, errors };
}

const sleep = ms => new Promise(resolve => { setTimeout(resolve, ms); });

/******************************************************************************/
// Structure of scriptlets.json.

const entries = Object.entries(db.scriptlets);

await test('every entry has fn, source, deps, world and trusted', () => {
    for ( const [ name, entry ] of entries ) {
        assert.equal(typeof entry.fn, 'string', name);
        assert.match(entry.fn, /^[A-Za-z_$][\w$]*$/, name);
        assert.equal(typeof entry.source, 'string', name);
        assert.ok(Array.isArray(entry.deps), name);
        assert.ok([ 'MAIN', 'ISOLATED' ].includes(entry.world), name);
        assert.equal(typeof entry.trusted, 'boolean', name);
    }
});

await test('each source declares its fn, and no fn is declared twice', () => {
    const seen = new Set();
    for ( const [ name, { fn, source } ] of entries ) {
        const declaration = new RegExp(`^(?:async\\s+)?(?:function\\s*\\*?|class)\\s+${fn.replace(/\$/g, '\\$')}\\b`);
        assert.match(source, declaration, name);
        assert.ok(seen.has(fn) === false, `${fn} twice`);
        seen.add(fn);
    }
});

await test('deps exist, exclude the entry, are closed and ordered', () => {
    for ( const [ name, { deps } ] of entries ) {
        assert.ok(deps.includes(name) === false, name);
        assert.equal(new Set(deps).size, deps.length, name);
        deps.forEach((dep, i) => {
            assert.ok(db.scriptlets[dep] !== undefined, `${name}: ${dep}`);
            for ( const inner of db.scriptlets[dep].deps ) {
                const at = deps.indexOf(inner);
                assert.ok(at !== -1 && at < i, `${name}: ${inner} must come before ${dep}`);
            }
        });
    }
});

await test('no source calls another entry\'s function without depending on it', () => {
    const byFn = new Map(entries.map(([ name, e ]) => [ e.fn, name ]));
    for ( const [ name, { fn, source, deps } ] of entries ) {
        for ( const [ otherFn, other ] of byFn ) {
            if ( otherFn === fn || deps.includes(other) ) { continue; }
            // An optional use, as proxy-apply-config.js configuring
            // proxyApplyFn when some other scriptlet brought it in.
            if ( source.includes(`typeof ${otherFn} `) ) { continue; }
            // A local declaration of the same name (setConstantFn has an
            // inner function setConstant).
            const local = new RegExp(`(?:function|class|const|let|var)\\s+${otherFn.replace(/\$/g, '\\$')}\\b`);
            if ( local.test(source) ) { continue; }
            const use = new RegExp(`(?<![\\w$.'"\`])${otherFn.replace(/\$/g, '\\$')}(?![\\w$:'"\`])`);
            assert.ok(use.test(source) === false, `${name} uses ${otherFn} (${other})`);
        }
    }
});

await test('aliases name injectable entries, with and without .js', () => {
    for ( const [ alias, name ] of Object.entries(db.aliases) ) {
        assert.ok(db.scriptlets[name] !== undefined, alias);
        assert.ok(name.endsWith('.js'), alias);
        const other = alias.endsWith('.js') ? alias.slice(0, -3) : `${alias}.js`;
        assert.equal(db.aliases[other], name, `${alias} vs ${other}`);
    }
    for ( const name of Object.keys(db.scriptlets) ) {
        if ( name.endsWith('.js') ) { assert.equal(db.aliases[name], name); }
    }
});

await test('trusted entries match uBO\'s trusted- naming', () => {
    for ( const [ name, { trusted } ] of entries ) {
        // trusted-prevent-xhr.js is the one trusted- scriptlet uBO 1.77
        // does not mark requiresTrust.
        if ( name.startsWith('trusted-') && name !== 'trusted-prevent-xhr.js' ) {
            assert.ok(trusted, name);
        }
    }
});

await test('every source compiles inside the composed function', () => {
    for ( const [ name, { source } ] of entries ) {
        new vm.Script(`(function() {\n${db.prelude}\n${source}\n})`, { filename: name });
    }
});

await test('all injectable scriptlets of each world define together without throwing', () => {
    for ( const world of [ 'MAIN', 'ISOLATED' ] ) {
        const page = makePage();
        const names = entries.filter(([ name, e ]) => e.world === world && name.endsWith('.js'))
            .map(([ name ]) => name);
        // Definitions only: no calls.
        const needed = [];
        for ( const name of names ) {
            for ( const dep of [ ...db.scriptlets[name].deps, name ] ) {
                if ( needed.includes(dep) === false ) { needed.push(dep); }
            }
        }
        const code = [ '(function() {', db.prelude,
            ...needed.map(n => db.scriptlets[n].source), '})();' ].join('\n');
        page.window.eval(code);
        assert.equal(typeof page.window.safeSelf, 'undefined', 'helpers leak into the page');
        assert.equal(typeof page.window.scriptletGlobals, 'undefined', 'globals leak into the page');
    }
});

/******************************************************************************/
// Behaviour.

await test('set-constant (and its alias set) sets and holds properties', async () => {
    const page = makePage();
    page.window.eval(compose([
        [ 'set-constant', 'adsBlocked', 'false' ],
        [ 'set', 'pageConfig.showAds', '0' ],
        [ 'set', 'Object.prototype.hasAd', 'false' ],
        [ 'set-constant.js', 'adCount', 'noopFunc' ],
    ]));
    page.pageScript(`
        window.adsBlocked = true;
        const item = {};
        item.hasAd = true;
        window.hasAdResult = item.hasAd;
        window.pageConfig = { showAds: 5, other: 1 };
        window.result = [ adsBlocked, pageConfig.showAds, pageConfig.other, typeof adCount, adCount() ];
    `);
    assert.equal(page.window.hasAdResult, false);
    assert.deepEqual(Array.from(page.window.result), [ false, 0, 1, 'function', undefined ]);
});

await test('abort-on-property-read (aopr) throws on read', () => {
    const page = makePage();
    page.window.eval(compose([ [ 'aopr', 'adBlockDetector' ] ]));
    page.pageScript(`
        try { window.adBlockDetector; window.result = 'read'; }
        catch (e) { window.result = e.name; }
    `);
    assert.equal(page.window.result, 'ReferenceError');
});

await test('abort-current-script (acs) aborts only matching scripts', () => {
    const page = makePage();
    page.window.eval(compose([ [ 'acs', 'document.querySelector', 'adblock' ] ]));
    page.pageScript(`window.a = 1; document.querySelector('body'); window.a = 2; // adblock`);
    page.pageScript(`window.b = 1; document.querySelector('body'); window.b = 2;`);
    assert.equal(page.window.a, 1);
    assert.equal(page.window.b, 2);
});

await test('no-setTimeout-if (nostif) drops matching timers', async () => {
    const page = makePage();
    page.window.eval(compose([ [ 'no-setTimeout-if', 'adblock' ] ]));
    page.pageScript(`
        setTimeout(function() { window.t1 = 'adblock check ran'; }, 0);
        setTimeout(function() { window.t2 = 'ok'; }, 0);
    `);
    await sleep(50);
    assert.equal(page.window.t1, undefined);
    assert.equal(page.window.t2, 'ok');
});

await test('prevent-addEventListener (aeld) drops matching listeners', () => {
    const page = makePage();
    page.window.eval(compose([ [ 'prevent-addEventListener', 'click', 'popunder' ] ]));
    page.pageScript(`
        document.addEventListener('click', function() { window.c1 = 'popunder'; });
        document.addEventListener('click', function() { window.c2 = 'ok'; });
        document.body.click();
    `);
    assert.equal(page.window.c1, undefined);
    assert.equal(page.window.c2, 'ok');
});

await test('json-prune removes properties from JSON.parse', () => {
    const page = makePage();
    page.window.eval(compose([ [ 'json-prune', 'ads data.tracking' ] ]));
    const out = page.window.eval(`JSON.stringify(JSON.parse('{"ads":[1],"data":{"tracking":1,"x":2},"y":3}'))`);
    assert.equal(out, '{"data":{"x":2},"y":3}');
});

await test('remove-attr (ra) removes attributes, with stay also from later elements', async () => {
    const page = makePage('<a class="x" onclick="1">x</a><a class="y" onclick="1">y</a>');
    page.window.eval(compose([ [ 'ra', 'onclick', 'a.x', 'stay' ] ]));
    await sleep(100);
    const { document } = page;
    assert.equal(document.querySelector('.x').hasAttribute('onclick'), false);
    assert.equal(document.querySelector('.y').hasAttribute('onclick'), true);
    document.body.insertAdjacentHTML('beforeend', '<a class="x late" onclick="1">z</a>');
    await sleep(100);
    assert.equal(document.querySelector('.late').hasAttribute('onclick'), false);
});

await test('trusted-click-element clicks once the element exists (ISOLATED world)', async () => {
    assert.equal(db.scriptlets['trusted-click-element.js'].world, 'ISOLATED');
    assert.equal(db.scriptlets['trusted-click-element.js'].trusted, true);
    const page = makePage();
    page.window.eval(compose([ [ 'trusted-click-element', 'button.accept' ] ]));
    await sleep(50);
    page.document.body.insertAdjacentHTML('beforeend',
        '<button class="accept" onclick="window.clicked = true">OK</button>');
    for ( let i = 0; i < 40 && page.window.clicked !== true; i++ ) { await sleep(50); }
    assert.equal(page.window.clicked, true);
});

await test('several scriptlets in one function share dependencies', () => {
    const code = compose([
        [ 'set-constant', 'a', '1' ],
        [ 'json-prune', 'ads' ],
        [ 'aopr', 'b' ],
        [ 'nostif', 'x' ],
    ]);
    assert.equal(code.split('function safeSelf(').length - 1, 1);
    const page = makePage();
    page.window.eval(code);
    assert.equal(page.window.a, 1);
});

await test('stand-in scripts inject as scriptlets (noeval-silent, nobab2)', () => {
    const page = makePage();
    page.window.eval(compose([ [ 'silent-noeval' ], [ 'nobab2' ] ]));
    page.pageScript(`window.evalResult = eval('1 + 1');`);
    assert.equal(page.window.evalResult, undefined);
});

await test('bad arguments do not escape the try block', () => {
    const page = makePage();
    page.window.eval(compose([
        [ 'set-constant', 'a.b.c', 'not-a-valid-constant' ],
        [ 'json-prune', '/[/' ],
        [ 'remove-attr' ],
    ]));
    assert.equal(page.errors.length, 0, String(page.errors[0]));
});

/******************************************************************************/
// redirects.json.

await test('redirect aliases name resources; contents decode and match their type', () => {
    for ( const [ alias, name ] of Object.entries(redirects.aliases) ) {
        assert.ok(redirects.resources[name] !== undefined, alias);
    }
    for ( const [ name, { mime, base64 } ] of Object.entries(redirects.resources) ) {
        const bytes = Buffer.from(base64, 'base64');
        assert.equal(bytes.toString('base64'), base64, name);
        const type = mime.split(';')[0];
        if ( bytes.length === 0 ) { continue; }
        switch ( type ) {
        case 'image/gif': assert.equal(bytes.subarray(0, 4).toString('latin1'), 'GIF8', name); break;
        case 'image/png': assert.equal(bytes.subarray(1, 4).toString('latin1'), 'PNG', name); break;
        case 'video/mp4': assert.equal(bytes.subarray(4, 8).toString('latin1'), 'ftyp', name); break;
        case 'audio/mpeg': assert.ok(bytes.subarray(0, 3).toString('latin1') === 'ID3' || bytes[0] === 0xFF, name); break;
        case 'application/json': JSON.parse(bytes.toString('utf8')); break;
        case 'text/javascript': new vm.Script(bytes.toString('utf8'), { filename: name }); break;
        default: assert.ok(type.startsWith('text/'), `${name}: ${type}`);
        }
    }
    for ( const name of [ 'noop.js', 'noopjs', 'noop.txt', 'noop.html', 'noopframe', '1x1.gif',
        '2x2.png', '32x32.png', 'noop-0.1s.mp3', 'noop-1s.mp4', 'google-analytics_analytics.js',
        'googletagservices_gpt.js', 'googlesyndication_adsbygoogle.js', 'google-ima.js',
        'amazon_apstag.js', 'empty' ] ) {
        assert.ok(redirects.aliases[name] !== undefined, name);
    }
});

await test('stand-in scripts run in a page without throwing', () => {
    for ( const [ name, { mime, base64 } ] of Object.entries(redirects.resources) ) {
        if ( mime.startsWith('text/javascript') === false ) { continue; }
        const page = makePage();
        page.pageScript(Buffer.from(base64, 'base64').toString('utf8'));
        assert.equal(page.errors.length, 0, `${name}: ${page.errors[0]}`);
    }
});

console.log(failures === 0 ? 'all passed' : `${failures} failed`);
process.exit(failures === 0 ? 0 : 1);
