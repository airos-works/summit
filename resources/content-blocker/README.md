# Filter lists of the built-in blocker

Summit's ad and tracker blocker (issue #318, `src/core/ContentBlocker.h`)
carries copies of these lists, built into the application as resources
(`resources/Summit.rdef`), so that it blocks from the first start without a
download. The updater replaces them with current copies in the profile's
`ContentBlocker/Lists` folder as each list asks (`! Expires:`).

| File | List | Source | Licence |
| --- | --- | --- | --- |
| `easylist.txt` | EasyList | https://easylist.to/easylist/easylist.txt | GPL-3.0-or-later or CC BY-SA 3.0 (https://easylist.to/pages/licence.html) |
| `easyprivacy.txt` | EasyPrivacy | https://easylist.to/easylist/easyprivacy.txt | GPL-3.0-or-later or CC BY-SA 3.0 (https://easylist.to/pages/licence.html) |
| `ublock-unbreak.txt` | uBlock filters – Unbreak | https://ublockorigin.github.io/uAssets/filters/unbreak.txt | GPL-3.0 (https://github.com/uBlockOrigin/uAssets) |

The lists are data that Summit reads; they are not compiled into its code.
The copies were taken on 2 December 2026 (EasyList 202612012149). To refresh
them, download the three addresses above over these files.
