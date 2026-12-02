#!/usr/bin/env node
// Regenerates resources/content-blocker/scriptlets.json and redirects.json
// from a uBlock Origin source checkout (https://github.com/gorhill/uBlock).
//
//   node tools/content-blocker/make-resources.mjs <uBlock checkout> [output dir]
//
// The scriptlets come from uBO's own registry (src/js/resources/scriptlets.js),
// so names, aliases, dependencies, worlds and trust are uBO's. The redirect
// stand-ins come from src/js/redirect-resources.js and the files in
// src/web_accessible_resources. Both files are written with sorted keys so
// that a regeneration from the same checkout gives the same bytes.

import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const usage = 'usage: make-resources.mjs <uBlock Origin checkout> [output dir]';
if ( process.argv.length < 3 ) {
    console.error(usage);
    process.exit(2);
}
const uboRoot = path.resolve(process.argv[2]);
const outDir = path.resolve(process.argv[3] ??
    path.join(import.meta.dirname, '..', '..', 'resources', 'content-blocker'));
const warDir = path.join(uboRoot, 'src', 'web_accessible_resources');

const importFromUbo = relPath =>
    import(pathToFileURL(path.join(uboRoot, relPath)).href);

const { builtinScriptlets } = await importFromUbo('src/js/resources/scriptlets.js');
const { default: redirectResources } = await importFromUbo('src/js/redirect-resources.js');
const { getTrustedTokens } = await importFromUbo('src/js/trusted-tokens.js');
const trustedTokens = getTrustedTokens();

// Version and commit of the checkout.
const git = (...args) =>
    execFileSync('git', [ '-C', uboRoot, ...args ], { encoding: 'utf8' }).trim();
const commit = git('rev-parse', 'HEAD');
let version;
try {
    version = git('describe', '--tags', '--exact-match', 'HEAD');
} catch {
    version = `${git('describe', '--tags', '--always', 'HEAD')} (untagged)`;
}
const licence = 'GPL-3.0-or-later (github.com/gorhill/uBlock)';
const sourceOf = what => `uBlock Origin ${version} (${commit}), ${what}`;

// Same as removeTopCommentBlock() in uBO's src/js/redirect-engine.js.
const removeTopCommentBlock = text => text.replace(/^\/\*[\S\s]+?\*\/\s*/g, '');

// Keys sorted at every level; arrays keep their order.
const sortKeys = value => {
    if ( Array.isArray(value) ) { return value.map(sortKeys); }
    if ( value === null || typeof value !== 'object' ) { return value; }
    return Object.fromEntries(Object.keys(value).sort().map(k => [ k, sortKeys(value[k]) ]));
};

const writeJSON = (name, value) => {
    const file = path.join(outDir, name);
    fs.writeFileSync(file, `${JSON.stringify(sortKeys(value), null, 1)}\n`);
    console.log(`${file}: ${fs.statSync(file).size} bytes`);
};

/******************************************************************************/
// scriptlets.json

// uBO runs every scriptlet function inside a wrapper that first declares
// `const scriptletGlobals` (src/js/scriptlet-begin.template.js). The scriptlets
// read bcSecret/logLevel (logger, absent unless uBO's logger is open) and
// warOrigin (absent in uBO 1.77 too), so an empty object is what they see.
const prelude = 'const scriptletGlobals = {};';

const scriptlets = {};
const declared = new Map();     // canonical name -> its direct dependencies
const aliases = {};

const addAlias = (alias, name) => {
    for ( const key of [ alias, alias.replace(/\.js$/, '') ] ) {
        if ( aliases[key] !== undefined && aliases[key] !== name ) {
            throw new Error(`alias ${key} names both ${aliases[key]} and ${name}`);
        }
        aliases[key] = name;
    }
};

for ( const entry of builtinScriptlets ) {
    if ( declared.has(entry.name) ) {
        throw new Error(`scriptlet ${entry.name} registered twice`);
    }
    declared.set(entry.name, entry.dependencies ?? []);
    scriptlets[entry.name] = {
        fn: entry.fn.name,
        source: entry.fn.toString(),
        world: entry.world ?? 'MAIN',
        trusted: entry.requiresTrust === true,
    };
    // Only proxy-apply-config.js has one (100): it must be called before
    // the scriptlets whose proxyApplyFn() it configures.
    if ( entry.priority ) { scriptlets[entry.name].priority = entry.priority; }
    // Helpers (".fn") are dependencies only: a filter cannot name them.
    if ( entry.name.endsWith('.js') === false ) { continue; }
    addAlias(entry.name, entry.name);
    for ( const alias of entry.aliases ?? [] ) { addAlias(alias, entry.name); }
}

// The text-type stand-in scripts can be injected too: `##+js(nobab2)`.
// uBO's makeScriptlets.importScriptlet() wraps them in a function named
// zeta_<random>; the name here is derived from the resource name instead.
for ( const [ name, details ] of redirectResources ) {
    if ( details.data !== 'text' || name.endsWith('.js') === false ) { continue; }
    if ( declared.has(name) ) {
        throw new Error(`${name} is both a scriptlet and a stand-in resource`);
    }
    const text = removeTopCommentBlock(fs.readFileSync(path.join(warDir, name), 'utf8'));
    const body = text.replace(/\/\*.+?\*\//gs, '').trim();
    const fn = `zeta_${name.replace(/[^\w$]/g, '_')}`;
    const source = /^function\s+[^(]+\(.*?\)\s*\{.*\}$/s.test(body)
        ? `function ${fn}(...args) { // ${name}\n(${body})(...args)\n}`
        : `function ${fn}() { // ${name}\n${body}\n}`;
    declared.set(name, []);
    scriptlets[name] = {
        fn,
        source,
        world: 'MAIN',
        // uBO checks trust on the filter's token (src/js/trusted-tokens.js).
        trusted: trustedTokens.has(name),
    };
    // uBO looks up `<token>.js` in all redirect aliases first
    // (normalizeRawFilter() in src/js/scriptlet-filtering-core.js).
    addAlias(name, name);
    for ( const alias of [ details.alias ?? [] ].flat() ) {
        if ( alias.endsWith('.js') ) { addAlias(alias, name); }
    }
}

// Dependencies, transitively closed, each after its own dependencies.
for ( const [ name, entry ] of Object.entries(scriptlets) ) {
    const deps = [];
    const visit = (dep, chain) => {
        if ( chain.includes(dep) ) {
            throw new Error(`dependency cycle: ${[ ...chain, dep ].join(' -> ')}`);
        }
        if ( deps.includes(dep) ) { return; }
        if ( declared.has(dep) === false ) {
            throw new Error(`${chain.at(-1)} needs ${dep}, which uBO does not register`);
        }
        for ( const next of declared.get(dep).toSorted() ) {
            visit(next, [ ...chain, dep ]);
        }
        deps.push(dep);
    };
    for ( const dep of declared.get(name).toSorted() ) { visit(dep, [ name ]); }
    entry.deps = deps;
}

// All functions of one injection share a scope.
const functionNames = new Set();
for ( const { fn } of Object.values(scriptlets) ) {
    if ( functionNames.has(fn) ) { throw new Error(`function name ${fn} used twice`); }
    functionNames.add(fn);
}

/******************************************************************************/
// redirects.json

// Media types by extension, as uBO's extToMimeMap (src/js/redirect-engine.js),
// except mp3: uBO serves blobs as data: URLs from FileReader, which carries
// the browser's type for the file, audio/mpeg.
const extensionMimes = {
    css: 'text/css',
    gif: 'image/gif',
    html: 'text/html',
    js: 'text/javascript',
    json: 'application/json',
    mp3: 'audio/mpeg',
    mp4: 'video/mp4',
    png: 'image/png',
    txt: 'text/plain',
    xml: 'text/xml',
};

// uBO serves an empty stand-in (`empty`, and noop.css once its comment is
// removed) as `data:<type>,` with the type picked from the request type
// (typeToMimeMap in src/js/redirect-engine.js).
const emptyMimeByType = {
    main_frame: 'text/html',
    other: 'text/plain',
    script: 'text/javascript',
    stylesheet: 'text/css',
    sub_frame: 'text/html',
    xmlhttprequest: 'text/plain',
};

const resources = {};
const redirectAliases = {};
const omitted = {};

for ( const [ name, details ] of redirectResources ) {
    const file = path.join(warDir, name);
    if ( details.params !== undefined ) {
        omitted[name] = `uBO page that needs the request (${details.params.join(', ')}) ` +
            'and uBO\'s own scripts; it cannot be served as a data: URL';
        continue;
    }
    if ( fs.existsSync(file) === false ) {
        omitted[name] = 'listed by uBO but missing from src/web_accessible_resources';
        continue;
    }
    // `data: 'text'` resources are read as text and lose their top comment
    // block; the others are served as the file is (blobs, or files uBO only
    // serves from its extension URL).
    let bytes = fs.readFileSync(file);
    if ( details.data === 'text' ) {
        bytes = Buffer.from(removeTopCommentBlock(bytes.toString('utf8')), 'utf8');
    }
    const extension = /\.([^.]+)$/.exec(name)?.[1] ?? '';
    let mime = extensionMimes[extension] ?? '';
    if ( mime.startsWith('text/') && bytes.some(b => b > 0x7F) ) {
        mime += ';charset=utf-8';
    }
    resources[name] = {
        mime,
        base64: bytes.toString('base64'),
        trusted: details.requiresTrust === true,
    };
    redirectAliases[name] = name;
    for ( const alias of [ details.alias ?? [] ].flat() ) {
        redirectAliases[alias] = name;
    }
}

/******************************************************************************/

fs.mkdirSync(outDir, { recursive: true });
writeJSON('scriptlets.json', {
    source: sourceOf('src/js/resources'),
    licence,
    prelude,
    aliases,
    scriptlets,
});
writeJSON('redirects.json', {
    source: sourceOf('src/js/redirect-resources.js, src/web_accessible_resources'),
    licence,
    aliases: redirectAliases,
    resources,
    emptyMimeByType,
    omitted,
});
