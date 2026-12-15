# Content blocker tools

`make-resources.mjs` writes `resources/content-blocker/scriptlets.json` and
`redirects.json` from a uBlock Origin source checkout (issue #321). It imports
uBlock Origin's own modules (`src/js/resources/scriptlets.js`,
`src/js/redirect-resources.js`, `src/js/trusted-tokens.js`), so the names,
aliases, dependencies, worlds and trust in the files are uBlock Origin's, and
it reads the stand-ins from `src/web_accessible_resources`. Importing the
modules runs their code: use a checkout of a release tag, in a folder of its
own. The output has sorted keys, so the same checkout gives the same bytes.

    git clone --depth 1 --branch 1.77.4 https://github.com/gorhill/uBlock /path/to/ubo-src
    node tools/content-blocker/make-resources.mjs /path/to/ubo-src

It needs Node 22 and nothing else. An optional second argument writes the
files to another folder.

`test-compose.mjs` checks the two files (every entry declares its function,
dependencies are complete and in order, aliases resolve, stand-ins decode and
parse) and composes scriptlets the way Summit injects them, then runs them in
jsdom: set-constant, abort-on-property-read, abort-current-script,
no-setTimeout-if, prevent-addEventListener, json-prune, remove-attr,
trusted-click-element and two stand-in scripts. It needs jsdom, found through
`NODE_PATH`:

    npm install --prefix /tmp/node-tools jsdom
    NODE_PATH=/tmp/node-tools/node_modules node tools/content-blocker/test-compose.mjs

`test-picker.mjs` checks Block Element's selectors, preview, touch and
keyboard controls. Use a jsdom version with support for selectors whose
IDs start with escaped digits. This works in 31.3.0. Version 26.1.0
misses the selector for `id="1st"`.

    NODE_PATH=/tmp/node-tools/node_modules node tools/content-blocker/test-picker.mjs
