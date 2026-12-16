# Extension runtime in the engine

Summit runs Chrome, Firefox and Safari web extensions on WebKit's own
WebExtensions implementation (the one Safari uses). The Haiku port serves
air/OS, the WPE port serves Linux and Android, and the Win32 port supports
a [subset on Windows](../docs/extensions.md#windows). See
[docs/extensions.md](../docs/extensions.md) for each browser family. The gaps that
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
- `SummitExtensions.cmake` lists the common sources. Ports compile these
  files when they set `USE(SUMMIT_EXTENSIONS)`.
- The engine asks the browser application for what only it knows (its tabs,
  windows, bookmarks, history, downloads, prompts) with browser commands,
  documented in `UIProcess/API/haiku/WebKitContext.h`: a `BMessage` on air/OS
  (answered in `src/`), JSON on WPE (`UIProcess/Extensions/wpe/`, answered in
  `linux/common/Extensions.cpp` and Android's `extensions/Extensions.kt`).
- Packages (CRX3 with signatures, XPI with Mozilla signatures, ZIP, folders,
  Safari extension bundles) are prepared and verified in
  `UIProcess/Extensions/haiku/WebExtension{Archive,CRX,PackageSnapshot}Haiku.cpp`;
  the application's catalog keeps them in the profile (`src/core/ExtensionCatalog.cpp`).

## Windows

The [Windows overlay](windows/extensions.patch) builds the shared JSON
command bridge without WPE or GLib. The Win32 shell calls the
[private DLL interface](windows/platform/ExtensionsWin.h) on the UI thread.
It registers the regular data store and reports only regular tabs. WebKit
creates background views with a message-only parent. The shell owns the
visible popup and checks its opening tab and extension before creating it.

The shell stages archives in the profile. WebKit reads a bounded snapshot,
checks the CRX3 or XPI signature, extracts the package and returns a token
with the SHA-256 digest of the entire archive. The
[shared review code](../src/core/ExtensionArchiveInstall.cpp) checks the
publisher, identity, version, required permissions and requested origins.
The load command names that token and digest. A new browser process
prepares the installed copy again and checks the saved digest before
running it. No extracted folder is accepted as an install source.

## Testing

- The [Windows test](../docs/windows.md#testing-extensions) exercises file
  import and updates through the native permission dialog.
- Focused fixtures: `tests/fixtures/extensions/*`, installed into a test copy with
  the MCP `install_extension` tool and driven with `evaluate` (see
  `docs/mcp.md`).
- Coverage: `tools/extension-api-coverage` (the static check CI runs, and
  `probe.py` with the `api-surface` fixture for what each context sees at run time).
- Published extensions: `compatibility/` and the `docs/webextensions-published-*.md`
  records.
