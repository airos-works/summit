# Filter lists of the built-in blocker

Summit's ad and tracker blocker (issue #318, `src/core/ContentBlocker.h`)
carries copies of these lists, built into the application as resources
(`resources/Summit.rdef`), so that it blocks from the first start without a
download. The updater replaces them with current copies in the profile's
`ContentBlocker/Lists` folder as each list asks (`! Expires:`).

| File | List | Source | Licence |
| --- | --- | --- | --- |
| `easylist.txt` | EasyList | https://easylist.to/easylist/easylist.txt | GPL-3.0-or-later or CC BY-SA 3.0 (https://easylist.to/pages/licence.html) |
| `easyprivacy.txt` | EasyPrivacy | https://easylist.to/easylist/easyprivacy.txt | GPL-3.0-or-later or CC BY-SA 3.0 |
| `easylist-cookies.txt` | EasyList – Cookie Notices (Hide cookie notices, #337) | https://secure.fanboy.co.nz/fanboy-cookiemonster_ubo.txt | GPL-3.0-or-later or CC BY-SA 3.0 |
| `ublock-filters.txt` | uBlock filters – Ads | https://ublockorigin.github.io/uAssets/filters/filters.min.txt | GPL-3.0 (https://github.com/uBlockOrigin/uAssets) |
| `ublock-privacy.txt` | uBlock filters – Privacy | https://ublockorigin.github.io/uAssets/filters/privacy.min.txt | GPL-3.0 |
| `ublock-badware.txt` | uBlock filters – Badware risks | https://ublockorigin.github.io/uAssets/filters/badware.min.txt | GPL-3.0 |
| `ublock-quick-fixes.txt` | uBlock filters – Quick fixes | https://ublockorigin.github.io/uAssets/filters/quick-fixes.min.txt | GPL-3.0 |
| `ublock-unbreak.txt` | uBlock filters – Unbreak | https://ublockorigin.github.io/uAssets/filters/unbreak.min.txt | GPL-3.0 |
| `brave-firstparty-cname.txt` | Brave – First-party CNAME trackers (#341) | https://raw.githubusercontent.com/brave/adblock-lists/master/brave-lists/brave-firstparty-cname.txt | MPL-2.0 (https://github.com/brave/adblock-lists) |

The lists are data that Summit reads; they are not compiled into its code.
The copies were taken on 1-2 December 2026 (EasyList 1 December 06:06 UTC,
uBlock filters 1 December 09:57 UTC). To refresh them, download the addresses
above over these files (the uBlock lists in their `.min.txt` form, which has
no comments; `!#include` lines must be resolved by hand, none of these has
any). The other lists of the catalogue (Preferences › Privacy › Filter Lists,
`core/ContentBlocker.cpp`, `Catalogue()`) are downloaded when turned on.

## Scriptlets and stand-ins

`scriptlets.json` and `redirects.json` carry what uBlock Origin injects for
`##+js(...)` filters and serves for `$redirect=` and `$redirect-rule=`
(issue #321). They were generated from uBlock Origin 1.77.4 (commit
107ff911f2c091fb38ef9b3d3c7e84e2d0eb18fa) by
`tools/content-blocker/make-resources.mjs`; to refresh them, run it on a
checkout of a newer release tag (`tools/content-blocker/README.md`).

| File | Content | Source | Licence |
| --- | --- | --- | --- |
| `scriptlets.json` | 175 functions: 99 scriptlets, 22 stand-in scripts that can also be injected (`##+js(nobab2)`), 54 helpers | https://github.com/gorhill/uBlock, `src/js/resources`, `src/web_accessible_resources` | GPL-3.0-or-later |
| `redirects.json` | 48 stand-ins (empty scripts, documents and media, fake ad and analytics libraries) | https://github.com/gorhill/uBlock, `src/js/redirect-resources.js`, `src/web_accessible_resources` | GPL-3.0-or-later |

In `scriptlets.json`, `aliases` maps every name a filter may use, with and
without `.js`, to an entry of `scriptlets`. An entry gives the function's
name (`fn`) and source, its dependencies (closed, each after the ones it
needs), the world it runs in (`MAIN`, the page, or `ISOLATED`, a separate
script world) and whether only trusted lists may use it (`trusted`). One
injection is one function per world: `prelude`, then each needed source
once, dependencies first, then `try { fn(args) } catch (e) {}` for each
filter, with the filter's arguments as strings. `proxy-apply-config.js` has
`priority` 100 and is called before the others. uBlock Origin trusts its own
lists (asset keys starting `ublock-`) and, if the user says so, the user's
filters; of the lists above that is the Unbreak list.

In `redirects.json`, `aliases` maps a stand-in's names to an entry of
`resources`, served as `data:<mime>;base64,<base64>`. A stand-in with no
content is served with the type of the request (`emptyMimeByType`), as uBlock
Origin does. `omitted` lists what is not carried: `click2load.html` is a page
of uBlock Origin's own that needs its scripts.

## Summit's own scripts

| File | What it does | Licence |
| --- | --- | --- |
| `generic.js` | Standard's generic element hiding: Brave's first-party rule (#321) | MIT, Summit's own |
| `picker.js` | Block Element… (#320) | MIT, Summit's own |
| `procedural.js` | Procedural cosmetic filters (`:has-text()`, `:upward()`, `:remove()`, `:style()`...), written from the documented syntax (#321) | MIT, Summit's own |

## Licence of the scriptlets and stand-ins

uBlock Origin's scriptlets and stand-ins are GPL-3.0-or-later (a few
stand-ins, such as `google-ima-dai.js`, come from AdGuard's Scriptlets, also
GPL-3.0). Brave's brave/adblock-resources (MPL-2.0) holds only Brave's own
additions, such as cookie-consent rejecters and site fixes; Brave takes the
scriptlets and stand-ins themselves from a uBlock Origin checkout
(brave-core-crx-packager, `lib/adBlockRustUtils.js`) and ships them unchanged,
under the GPL, in a separate resources component, so there is no
permissively licensed set to use instead. Summit carries uBlock Origin's
files the same way as the filter lists above: as separate GPL-3.0 data files
with their source and commit named, which Summit reads and injects into
pages, and which are not compiled into its MIT-licensed code.
