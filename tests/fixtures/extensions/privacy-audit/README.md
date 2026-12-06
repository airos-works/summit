# privacy-audit

Checks for the extension findings of the December 2026 privacy and security
audit (#441-#452). Serve this folder over http (e.g. `python3.12 -m
http.server 8914` on the X399) and load `page.html`.

- `ext/`: a Firefox-style MV2 extension (gecko id `privacy-audit@summit.test`).
  Its content script uses `cloneInto`, `createObjectIn` and `exportFunction`
  on `page.html` and stores its own objects on what they return (#452); the
  page then reports whether it can reach the extension's `Function` through
  them (`window.leaks`: all must be `"undefined"`; pages have `browser.runtime` but no `browser.downloads`). It also marks
  `document.documentElement.dataset.privacyAudit` on every http(s) page, which
  must not appear on the extension galleries (#451). `checks` in the
  background page: `downloadsOpen(id)` without a click (#445),
  `weaken()` (privacy.websites.resistFingerprinting off, which asks, #449),
  `executeOn(tabId)` (refused on a gallery tab, #451).
- `mv3/`: a Manifest V3 extension whose `extension_pages` policy names a
  remote script host and `'unsafe-eval'`; `page.html`'s `report()` shows that
  neither applies (#448).
- `war/` and `war.html` (#450): a keyed MV3 extension (Chrome ID
  `melddjfinppjdikinhbgehiennejpfhp`) with one plain web-accessible resource
  (`static.png`) and `use_dynamic_url` ones (`dyn.png`, `frame.html`). Its
  content script on `war.html` records `runtime.getURL()` (the dynamic
  address for `dyn.png`), loads that image and opens `frame.html` in a frame.
  `war.html`'s `window.results`: `static` "ok", `dynamicThroughStatic`,
  `notListed` and `notInstalled` "error" (the same failure),
  `dynamicFromPage` "ok", `frame` `{warFrame: "chrome-extension://melddj…/frame.html", api: "yes"}`.
  With site access "when you click" (#446), the content script runs only
  after its toolbar button is clicked on the page.
