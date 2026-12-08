# userScripts (#105)

`chrome.userScripts` lets userscript managers (Tampermonkey, Violentmonkey)
run the scripts their users install. Before this, Tampermonkey's MV3 build
installed but ran nothing: it found no `chrome.userScripts`.

## What exists

| API | Behaviour |
| --- | --- |
| `userScripts.register(scripts)` | `id`, `matches` (required), `excludeMatches`, `includeGlobs`, `excludeGlobs`, `js` (`{file}` or `{code}` sources, in order), `runAt`, `allFrames`, `world` (`USER_SCRIPT`, the default, or `MAIN`), `worldId` |
| `userScripts.update(scripts)` | merges the given fields into existing scripts |
| `userScripts.unregister(filter?)` / `getScripts(filter?)` | by `ids`, or all user scripts; content scripts of `scripting` are unaffected |
| `userScripts.configureWorld()` / `resetWorldConfiguration()` / `getWorldConfigurations()` | kept by the browser process (`UserScriptWorlds.json` in the extension's storage) and applied: `messaging`, and `csp` for `eval` (#381) |
| `userScripts.execute(injection)` | `target`, `js`, `world`, `worldId`, `injectImmediately`; frame results as `scripting.executeScript()` |
| `runtime.onUserScriptMessage` / `onUserScriptConnect` | messages and ports from user scripts whose world has `messaging` |

The namespace needs the `userScripts` permission, which Summit now accepts at
install ("Run user scripts you add on permitted sites"). Chrome additionally
asks the user to switch user scripts on per extension; Summit does not.

## How

User scripts are registered scripts (the machinery of
`scripting.registerContentScripts()`) whose identifiers start with `_us:`.
`scripting` IDs may not start with `_`, so the two never collide; `scripting`
listings and an unfiltered `unregisterContentScripts()` skip `_us:` scripts,
and `userScripts` sees only them.

- `WebExtensionRegisteredScriptParameters` gains `userScriptSources`
  (`(file, code)` pairs), `includeGlobs` and `excludeGlobs`.
  `parseWebExtensionUserScripts()` / `webExtensionUserScriptJSON()`
  (`Shared/Extensions/WebExtensionRegisteredScriptParser.cpp`) convert
  RegisteredUserScript objects for the API and for the store.
- The registered script store keeps user scripts, inline code included, so
  they survive a restart (loaded with the `userScripts` permission).
- Inline code becomes `WebCore::UserScript` text with a
  `webkit-extension://…/__userscripts__/<id>/<n>.js` URL.
- **Globs.** WebCore applies `includeGlobs` and `excludeGlobs` itself (#365):
  they travel in the user script's allow and block lists as
  `summit-include-glob:` / `summit-exclude-glob:` entries, which
  `UserContentURLPattern::matchesPatterns()` matches over the whole URL (`*`
  any run of characters, `?` one). Tampermonkey's `@include` rules arrive as
  globs. Manifest `content_scripts` globs use the same path.
- **USER_SCRIPT worlds (#381).** Each `worldId` (none: the default world) is a
  content world of its own, named
  `WebExtensionUserScript-<extension>\n<m|->\n<e|->\n<worldId>`
  (`Shared/Extensions/WebExtensionUserScriptWorld.h`): the flags are the
  world's configuration (messaging, eval allowed). The web process gives such
  a world no extension APIs; with `messaging` it gets `chrome.runtime` /
  `browser.runtime` with only `id`, `sendMessage()` and `connect()`, bound to
  a content-script namespace the scripts cannot reach. Their messages carry
  `sender.userScriptWorldId` and reach `runtime.onUserScriptMessage` /
  `onUserScriptConnect` only. A `csp` whose `script-src` (or `default-src`)
  lacks `'unsafe-eval'` turns `eval` off in that world; other directives are
  not applied. A configuration change re-registers the user scripts, so new
  documents get the new world; open documents keep the old one.
- **Service worker startup.** Summit runs extension service workers on the
  main thread, and `importScripts()` cycles the main run loop while the
  worker's script is still running. That cycle used to run the worker's
  event loop, microtasks included, so a promise callback ran before the
  script reached its next line. Tampermonkey sets a "still starting" flag
  that its first microtask clears, and registers `tabs.onUpdated` after
  `importScripts()`: it failed with "listener can only be registered during
  startup". `WorkerEventLoop::scheduleToRun()` now posts the run again while
  JavaScript is on the stack.
- The extension bindings generator now renames static callbacks whose
  JavaScript names are C++ keywords (`register` → `registerCallback`).

- **`userScripts.execute()`** runs through the `scripting.executeScript()`
  path in the user script world. The web process checks that a content
  script world is still the extension's before it runs a script; a user
  script world is not that world, so it is neither checked against it nor
  recorded as it (`WebExtensionTabScriptExecution.cpp`).
- **Configurations** live in the UI process, in `UserScriptWorlds.json` in the
  extension's storage directory, so they survive worker and extension
  restarts.

**Checked (4 Dec 2026, X399, engine scripts10, fixture
`tests/fixtures/extensions/scripts/cr`):** the default world has no
`chrome` and allows `eval`; a `script-src 'self'` world blocks `eval`; a
`messaging` world has exactly `runtime.id`, `sendMessage` and `connect`, and
`onUserScriptMessage` / `onUserScriptConnect` answer, also on a page with a
strict CSP; configurations survive disabling and enabling the extension;
`execute()` returns results in the default, `messaging` and `MAIN` worlds.

## Test recipe

`tests/fixtures/extensions/userscripts/` (MV3, `userScripts`, host permission
for `https://example.com/*`). Install it (Extensions › Add extension…, or
`summitctl --team ID installext FOLDER`), then:

| Check | Expected |
| --- | --- |
| background console | `registered heading:USER_SCRIPT:1 glob-miss:USER_SCRIPT:1 glob-hit:USER_SCRIPT:1 main-world:MAIN:1` |
| `https://example.com/` first heading or paragraph | `Changed by a user script`; the worker logs `message {"ran":"heading",…}` |
| `document.documentElement.dataset` on `https://example.com/` | `heading: ran`, `globHit: ran`, no `globMiss` |
| on `https://example.com/?skip` | no `globHit` |
| `window.summitUserScriptMainWorld` (page console) | `page` |
| after quitting and restarting Summit | the same, without reinstalling |

Then install Tampermonkey (Chrome Web Store build), add a script with
`// @match https://example.com/*` that changes the heading and calls
`GM_setValue`/`GM_getValue`, and check it runs and keeps its value.

## Tampermonkey

Tampermonkey 5.5.1 (Chrome Web Store build) needed four more fixes:

- the service worker startup above, and
- **`regexFilter` with alternatives.** It installs scripts by redirecting
  `*.user.js` pages to its installer with declarativeNetRequest session rules
  such as `^[^?#]*\.(?:user|tamper)\.js…` and `…(?:$|\?|\#)`. WebCore's
  content-rule compiler has no `|` and no counted repetition (its site rules
  use `[0-9]{1,9}`), and one bad rule fails the whole call, so no rule was
  added (`dNr:` in its log) and `.user.js` links showed the source. Summit
  now rewrites a regexFilter into patterns WebCore accepts, matching the same
  URLs: alternatives become separate patterns of one rule (capturing groups
  kept, non-capturing ones inlined), and `x{m,n}` becomes m copies of `x` and
  n - m of `x?`. `regexSubstitution` still matches the expression as written
  (the redirect carries it as `regex-filter`). Alternatives inside a
  quantified group, such as `(a|b)+`, and counts above 32 are still rejected.

- **Host-access-only rules.** Tampermonkey asks for
  `declarativeNetRequestWithHostAccess`, not `declarativeNetRequest`. Its rules
  were accepted and compiled, but `WebExtensionContext::addDeclarativeNetRequestRules()`
  attached a rule list to pages only for `declarativeNetRequest`, so none of
  them applied. It now uses the same test as the API
  (`nativeDeclarativeNetRequestAllowed()`: either permission). Since 27 Oct
  rules of an extension without access to all URLs apply only to requests to
  the hosts it may access (`webextensions-dnr-downloads.md`).

- **`tabs.onUpdated`.** Summit never fired it: on Cocoa the browser reports
  tab changes, and Summit's browser did not. Tampermonkey opens its installer
  when a tab on its `script_installation.php` page reports `status:
  "complete"`. The engine now reports `Loading` and `URL` changes from
  main-frame loads (start, commit, finish, failure), `URL` from same-document
  navigations and `Title` from title changes
  (`WebExtensionContextAPIEvent.cpp`, `WebPageProxy::didReceiveTitleForFrame`).
  Changes within 25 ms arrive as one event, so a quick load can report only
  `status: "complete"`.

`excludedTabIds` (Tampermonkey uses it to let a tab show a script's source)
works since 27 Oct: each tab a session rule names gets its own rule list
(`webextensions-dnr-downloads.md`).

**Status (23 Oct, cext build 4c6edf0, X399):** Tampermonkey installed from
its Chrome Web Store CRX installs `.user.js` scripts: the link opens its
installer, Install adds the script, and it runs with `GM_getValue` /
`GM_setValue` values kept across loads and restarts. That needed the
`chrome-extension://` page addresses of `chrome-extension-urls-plan.md`:
Tampermonkey's Chrome build trusts only senders at
`chrome-extension://<runtime.id>/`. Installed from an unsigned zip it gets a
local ID and a `webkit-extension://` address, and its installer stays blank;
install it from the store (or its CRX).

## Firefox Manifest V2 registrations

After the user turns on **Allow user scripts**, a Firefox package that declares
`user_scripts` can call
`browser.userScripts.register(options)`. Each registration has its own globals
and requires a host grant covering its match patterns. The returned handle
has an `unregister()` method. Closing or navigating the document that
registered the script ends its registration. Turning off **Allow user scripts**
removes the extension’s legacy registrations, including those that would run
in subsequently opened tabs. [Firefox registration reference](https://developer.mozilla.org/en-US/docs/Mozilla/Add-ons/WebExtensions/API/userScripts_legacy/register)

The fixture in `tests/fixtures/extensions/legacy-user-scripts` matches
`/fixture*` on a loopback HTTP server. Open the extension’s `owner.html` page.
Once its title reads “Registered”, load a matching document. Its root
element’s `data-owner` value should be `1/undefined/undefined`. Close the
owning extension page and reload the matching document. The attribute should
be absent.

A package can declare an `api_script` under `user_scripts`. Summit loads it
once per matching document in the extension’s content-script world. Its
`browser.userScripts.onBeforeScript` listener runs before each registered
script and can define functions or values in that script’s isolated globals.
The listener receives the registration’s JSON-compatible metadata. Omitting
`scriptMetadata` gives the listener `null`.

To try the hook, install `tests/fixtures/extensions/legacy-user-script-hook`,
grant loopback site access and enable **Allow user scripts**. Call
`registerFixture()` in the extension background page, then open `/fixture`
on the loopback HTTP server. The root element’s `data-fixture-label` should
read `fixture-page/2/api/3/undefined/undefined`. The first four fields
exercise a string, an exported object and an asynchronous result. The last
two check which globals the user script can see.

The same fixture includes a zero-byte JavaScript file. In its background
page, `checkPackagedScripts()` returns `true` for the empty file with nested
JSON metadata and `false` for a missing file or a nested Date.

An API method can accept a user-script function as a direct argument. Pass
primitives or explicitly exported values when invoking that callback. It can
return a value or a promise. In the hook fixture, call
`registerCallbackFixture()` and open `/callback`. Its root element gets
`data-callback-result="8"` after the callback resolves.

On 8 December 2026, the GNOME and KDE shells both ran the hook before each
of two registrations in the same document. Each script saw its own globals
and metadata. On both shells, a callback receiving an exported object
returned `8`, and an asynchronous callback resolved to `4`.

The air/OS arm64 guest produced the same callback values. Closing the
registering page removed its MV2 registration. Withdrawing the user-script
grant also kept the script out of a newly loaded document. The modern
`userScripts` fixture verified registration and removal on the same guest.
