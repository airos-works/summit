# Extension runtime in the engine

Summit runs Chrome, Firefox and Safari web extensions on WebKit's own
WebExtensions implementation (the one Safari uses), built for air/OS and, through
the WPE port, for Linux and Android. What extensions can use, per browser family
and per port, is in [docs/extensions.md](../docs/extensions.md); the gaps that
remain against Chrome and Firefox are listed with reasons in
`tools/extension-api-coverage/expected-missing.txt`, which CI keeps true.

## Where the code is

Engine paths are under `Source/WebKit/` of the patched tree.

- JavaScript API: IDL in `WebProcess/Extensions/Interfaces` (Summit's members
  carry `Platform=SUMMIT`; `Platform=COCOA` ones are Safari's and not built),
  their implementations in `WebProcess/Extensions/API`, bindings helpers in
  `WebProcess/Extensions/Bindings`.
- UI process: `UIProcess/Extensions` (manifest parsing in `WebExtension.cpp`,
  per-extension state in `WebExtensionContext*.cpp`, the API handlers in
  `API/` and `haiku/`), shared parsers in `Shared/Extensions`, IPC in the
  `*.messages.in` files.
- `SummitExtensions.cmake` lists the Summit sources, shared by the Haiku port and
  the WPE builds; the code is compiled where `USE(SUMMIT_EXTENSIONS)` is set.
- The engine asks the browser application for what only it knows (its tabs,
  windows, bookmarks, history, downloads, prompts) with browser commands,
  documented in `UIProcess/API/haiku/WebKitContext.h`: a `BMessage` on air/OS
  (answered in `src/`), JSON on WPE (`UIProcess/Extensions/wpe/`, answered in
  `linux/common/Extensions.cpp` and Android's `extensions/Extensions.kt`).
- Packages (CRX3 with signatures, XPI with Mozilla signatures, ZIP, folders,
  Safari extension bundles) are prepared and verified in
  `UIProcess/Extensions/haiku/WebExtension{Archive,CRX,PackageSnapshot}Haiku.cpp`;
  the application's catalog keeps them in the profile (`src/core/ExtensionCatalog.cpp`).

## Testing

- Focused fixtures: `tests/fixtures/extensions/*`, installed into a test copy with
  the MCP `install_extension` tool and driven with `evaluate` (see
  `docs/mcp.md`).
- Coverage: `tools/extension-api-coverage` (the static check CI runs, and
  `probe.py` with the `api-surface` fixture for what each context sees at run time).
- Published extensions: `compatibility/` and the `docs/webextensions-published-*.md`
  records.
