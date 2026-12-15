# Hardening (security audit of 5 December 2026)

What Summit does against a compromised web process, a local program or a
network neighbour, from the audit's issues #427, #488, #454, #476, #461, #456,
#457 and #458 (tracker #406). Privacy features are in `browser-privacy.md` and
`link-and-network-privacy.md`; the debugging server in `mcp.md`; WebDriver in
`webdriver.md`.

## Remote control (#427, #488)

- Summit's windows and application thread answer the MCP server's questions
  (`kMcpRequest`) only when the message comes from Summit itself
  (`McpRequestFromSummit`: `BMessage::IsSourceRemote()`); the server's
  input-synthesis flag (`mcp`) counts only in Summit's own messages; a
  scripted answer to a passkey or card list (`'ALTB'`) needs
  `SUMMIT_SCRIPTED_PROMPTS=1` from another program (#422). So `hey` or any
  other local program cannot drive Summit without the MCP token.
- The engine processes' diagnostics port (`ProcessDiagnosticsHaiku.cpp`)
  answers only when the reply port belongs to the UI process that started
  them (`getppid()`). Haiku ports have no access control (any team may
  write one, and `set_port_owner` takes any team), so this stops other
  programs and web processes asking each other, not a determined local
  program; on air/OS every program already runs as the user.
- The MCP server listens on 127.0.0.1 unless "Only from this computer" is
  unticked (profiles saved before keep it ticked again: the setting is now
  saved as `"network"`); it reaches private and Tor windows only with "Also in
  private and Tor windows"; it stays off when no random token can be made;
  `/health` needs the token. Every window shows an orange **Remote control**
  badge while the server listens or WebDriver's automation socket is open.
- WebDriver: `summitdriver` listens on 127.0.0.1 by default (`--host=all` for
  every interface; Host and Origin are checked upstream); Summit opens the
  automation socket only on 127.0.0.1 (`SUMMIT_REMOTE_AUTOMATION=1`, a
  testing switch, allows another address) and, for the everyday profile, only
  with Preferences › Developer › "Allow remote automation (WebDriver) of this
  profile". The socket listener refuses an address it cannot parse instead of
  taking every interface.

## Files and the network process (#454)

Blob file access enforcement (`BlobFileAccessEnforcementEnabled`) is on for
Summit (`USE(SUMMIT)` in `UnifiedWebPreferences.yaml`): the network process
backs a blob with a file only when the UI process allowed that web process the
path (file chooser, drag and drop, IndexedDB blobs, a `file://` page). It also
refuses a `file://` load for a web process that was not allowed the path
(`NetworkResourceLoader::startNetworkLoad`). A process that loads a `file://`
page is allowed every file, as Safari's universal read for such processes
(`maybeInitializeSandboxExtensionHandle` now tells the network process "/";
before, it passed a path where a URL was expected and nothing was allowed), and
a grant for a process that is still starting is kept until it connects.
On air/OS a compromised web process can still read files itself (there is no
sandbox yet); on Linux this closes the way round bubblewrap.

## Haiku IPC from web processes (#476)

- `DidCreateSharedTargetHaiku`: the area must belong to the sending web
  process (`get_area_info().team`), sizes are multiplied in 64 bits; anything
  else marks the message invalid (the web process is ended).
- `DirectFrame`: an unknown id only sends the release and FrameDone back to
  the same web process; no check needed.
- `AccessibilityChangedHaiku`: announcement cut to 4096 characters, a node
  list over 8 MB dropped (the screen reader reads the tree again).
- `CheckSpellingForLanguageHaiku` / `GetSpellingGuessesForLanguageHaiku`
  (synchronous): a language tag over 64 characters, text over 1 M characters
  or a word over 1024 is not checked.
- `DrawPagesForPrintingHaiku`'s reply: a page size that is not positive or
  over 32768 pixels a side fails the print (its bytes could wrap, and the
  print window read past the pages); the app checks the same.
- `AccessibilityTreeHaiku`'s reply: a tree over 32 M characters is dropped.
- Fuzzing: WebKit's IPC testing API is not built on Haiku (it needs an ASAN
  or debug build and the JS bindings), so a harness of Summit's own sends
  hostile versions of the Haiku port's messages from a web process
  (`IPCFuzzHaiku.cpp`, built only with `-DSUMMIT_IPC_FUZZ=ON`, run with
  `SUMMIT_IPC_FUZZ=CASE[:SEED]`; `tools/ipc-fuzz-haiku.sh` runs every case):
  accessibility, spelling, sensors, WebUSB/Bluetooth, protocol handlers,
  software fallback, stream filters, the compiled-script cache, bitmap and
  shared frames, direct frames and buffers, malformed transport packets
  (`MessagePacketHaiku`: truncated, lying sizes and counts, wrong descriptor
  types) and random bodies in real message envelopes. The browser must keep
  running; the cases that must end the web process check that it is ended.
  Not covered: the extension messages (gated by their validators, which a
  page's web process does not pass) and drags (`SUMMIT_IPC_FUZZ=drag` runs
  alone: the drag follows the mouse).
  Run of 7 December on the X399 (50 runs): the browser and the network
  process survived every case; bitmap, shared-target and stream-filter
  variants ended the web process, as did 12 of 13 malformed packets (the
  13th, an empty packet, is skipped) and all 20 random-body runs; no other
  site's cache file was given. It found one gap, fixed: a bitmap frame sent
  to the compositing drawing area (the one air/OS uses) was ignored instead
  of ending the sender (`DrawingAreaProxy::updateBitmapHaiku`).

## Clipboard (#453)

Web processes no longer open the system clipboard: the UI process reads and
writes it for them and gives a web process the clipboard's contents only
shortly after the user acted in one of its pages, to extension pages with
`clipboardRead`, or back to the process that wrote them
(`clipboard-and-drag.md`). Camera and microphone capture still run in the web
process; the plan for moving them is on #453.

## Compiled-script cache (#461)

The bytecode cache (`CachedScriptSourceProviderHaiku.cpp`) keeps each
top-level site's scripts in a folder of its own per session (container):
`<profile>/Cache/JavaScript/<build>/<site>-<session>/`. A site can no longer
time whether another site's script was compiled before, and the folder goes
with Forget This Site and with clearing a site's data; clearing by time
removes the files written or read since then. A script with no top-level
site (a file or data page) is not kept.

The network process owns the files (`SummitBytecodeCache.cpp`): a web
process asks it for a read-only descriptor of its site's file (a synchronous
message, once per script of 20 KB or more) and sends the bytecode it compiled
back in shared memory; the network process writes and replaces the file. It
serves only sites the web process has loaded pages of (the list WebKit keeps
for cookies) and names of the cache's own form, so a compromised web process
can no longer plant bytecode for another site through the browser. Android's
network process gets the cache directory too. On air/OS a web process still
runs unconfined and could write the files itself; that closes with the web
process sandbox (#453), which the cache no longer stands in the way of.

## Renderer account on air/OS (#522)

The Summit package declares the `summitweb` user and group in
`resources/Summit.WebUser`. The matching air/OS recipe in airos-ci sets
`SUMMIT_WEB_USER` and installs read-only fonts under
`/boot/system/data/Summit/Fonts`. Package installation assigns the IDs.
The browser requires a private profile directory. Before starting WebKit
it checks the system key store directory (0700) and database (0600), starting
the system server to upgrade older stores when necessary. Use an air/OS image
with the fixes through `61b3fb58f0` before enabling this package. Older live
images can show the right mode bits while allowing cross-user reads.

The web process first connects its native BApplication to the browser's
desktop. The app server selects a desktop by UID. Connecting after the
switch would request another desktop. Before WebKit initialization or page
IPC the process clears supplementary groups, drops group and user privileges,
checks the real, effective and saved IDs and verifies the OS denies traversal
of the profile. A missing account or failed check stops that process.
Stock Haiku builds skip the account switch.

This limits filesystem access. It leaves IPC and device access in place.
The air/OS guest tests `keystore_permissions_test` and
`write_overlay_permissions_test` cover the filesystem prerequisites.
Further isolation needs capture in the UI process (#525), GPU, media and
font access through trusted processes (#475, #524), and kernel restrictions
on filesystem, network, process creation, ports, areas and debugging (#523).
Before deploying, check the packaged browser on air/OS with WebGL, video,
a WebRTC call, extensions, downloads and printing. Check the renderer IDs,
profile access and system key store permissions on the installed image.

## Hardened mode (#456)

Lockdown Mode, as Safari's, for one site (shield panel › "Hardened mode"), for
every site (Preferences › Privacy › "Hardened mode for every site") and always
in Tor windows (Tor Browser's "Safer"). The page loads in a web process of its
own started with `--lockdown` (`ProcessLauncherHaiku.cpp`,
`AuxiliaryProcessMain.cpp`): no JIT (interpreter only), no WebAssembly, no
generational or concurrent GC, no double shapes (as the Cocoa ports set
JavaScriptCore up), and WebKit's Lockdown Mode settings (`disableInLockdownMode`
in `UnifiedWebPreferences.yaml`): WebGL, WebGPU, Web Audio, WebRTC, IndexedDB,
service workers and the Cache API, notifications and push, MathML, gamepads,
speech, XSLT and the PDF viewer, among others. Many sites lose features, which
is why it is per site; Tor windows have it with no exceptions (#462). WebUSB,
WebHID and Web Bluetooth (Summit's settings, #470) are off in hardened pages
too (`WebPage::adjustSettingsForLockdownMode`). The site policy is `"hardened"` (1 on, 0 off even
when on everywhere), given to the engine as `WebsitePolicies::lockdownMode`
for main-frame navigations. `JSC_*` environment variables are testing
switches: an installed Summit drops them unless started with `--testing`.
WebGPU outside hardened mode (owner's decision, 11 Dec 2026): **off by
default** on every platform. Linux engines are built without it
(`ENABLE_WEBGPU` OFF); air/OS engines are built with Dawn but leave
`WebGPUEnabled` off unless Summit starts with `SUMMIT_WEBGPU=1`
(`SummitWebPagePreferences.cpp`, `webgpu.md`): pages would drive the Vulkan
driver from the web process (no GPU process, #475), and upstream ships WebGPU
only on Apple platforms. WebGL stays on outside hardened mode.

The optional unfamiliar-sites mode (#517) uses the normal profile's
bookmarks and history. A bookmark or visits on two distinct UTC dates
make a host familiar. Reloads on the same day count once. The automatic
exception covers only that host. Explicit shield choices take precedence.
Private visits do not add to the history used for this decision.

Hardened pages on air/OS and WPE use WebKit's `Restricted` font policy
(#518). WebKit checks the SHA-256 of the downloaded bytes against the
pinned list in `TrustedFonts.cpp` before parsing them. Updated or unknown
fonts fall back to local faces. Icon fonts can leave missing icons. An
existing policy that disables downloadable fonts entirely stays in force.

On Linux (`linux.md` › Sandbox): the same Preferences switch and a per-site
menu item, the same profile fields; the engine's WPE navigation policies
(`summitHardenedNavigationPolicies`, beside fingerprinting's) and the GLib
process launcher pass `--lockdown`. There are no Tor windows on Linux.

## Allocator and compiler hardening (#457, #458)

- mimalloc (the engine's allocator) is built with `MI_SECURE=1`: guard pages
  around its metadata and pointers checked on free
  (`Source/bmalloc/mimalloc/CMakeLists.txt`, `SUMMIT_MIMALLOC_SECURE`).
  Speedometer 3.1 on the X399, ABBA in fresh profiles: 12.95 without, 13.15
  with (noise; no measurable cost). mimalloc's options are compile-time and it
  is one object library inside the engine, so it cannot be on for web
  processes only; levels 3 and 4 (encoded free lists, double-free checks) are
  not measured.
- The browser app is built with `-fstack-protector-strong` (here
  `tools/build-modern-browser.py`, in CI airos-ci
  `apps/build-app-packages.sh`); Haiku's libroot has the guard and
  `__stack_chk_fail` (checked with GCC 13.3 for x86_64). So is the engine
  (`CMAKE_C(XX)_FLAGS_RELEASE` in `engine/arm64/rpi4-gl/init-cache-rtc.cmake`,
  every architecture): Speedometer 3.1 on the X399, same app, same profile,
  ABBA with 4 runs each, gave 12.40 without and 12.48 with it, no measurable
  cost; libWebKit grew 2.6 % (about 100,000 checks). How libroot sets up the
  guard, and the loader items below, stay with Haiku (#458).
- air/OS's system part (haiku 4236e95d9f, 11 December 2026): the runtime
  loader makes `PT_GNU_RELRO` read-only after relocation, user land is linked
  with `-z relro -z now -z noexecstack`, and libroot has glibc's `__*_chk`
  checking functions (headers in `posix/fortify`). With that, Summit's own
  binaries are built as follows (airos-ci `summit/hardening.sh`; the engine's
  flags are in `engine/arm64/rpi4-gl/init-cache-rtc.cmake`):
  - the engine (libWebKit, JavaScriptCore, the processes, WebDriver), the
    libraries airos-ci `summit/build-deps.sh` builds (ICU, OpenSSL 4, curl,
    ngtcp2, nghttp3, libzip, libepoxy, highway, libjxl, Dawn, and on arm64
    the rest of the engine's libraries), the browser and libWebKitLegacy get
    the stack protector and are linked with `-z relro -z now -z noexecstack`
    on every target. Haiku's GCC marks no object with `.note.GNU-stack`, so
    without `-z noexecstack` every binary said its stack was executable
    (Haiku never ran stacks executable; the mark was wrong, not the stack).
    `-z now` changes nothing at start-up: Haiku's loader binds every symbol
    at load unless `LD_BIND_LAZY` is set.
  - `_FORTIFY_SOURCE=3` only where the SDK's libroot has the checking
    functions, which is air/OS from 4236e95d9f: CI's air/OS SDKs (x86_64,
    arm64) have them, the stock Haiku SDKs (R1/beta6, the arm64 nightly) do
    not. A binary that imports them does not load on a libroot without them
    ("Could not resolve symbol '__sprintf_chk'"), so stock builds have none;
    air/OS packages require the SDK's Haiku revision or later anyway.
  - CI checks the staged packages (airos-ci `summit/check-hardening.py`, a few
    seconds): every ELF file built with Summit's flags must have RELRO,
    BIND_NOW and a non-executable stack, Summit's own binaries (libWebKit,
    JavaScriptCore, the processes, WebDriver, the browser, libWebKitLegacy)
    the stack protector, libWebKit and the browser checked calls where
    FORTIFY is on, and no binary may import a `__*_chk` function the SDK's
    libroot lacks. The private Mesa and a release's compatibility libraries
    are not built here and are skipped.
  - Measured on the X399 (13 December 2026, engine with every flag against
    the same engine without the new ones, ABBA; the X399's libroot predates
    the checking functions, so both ran with them preloaded from a copy of
    libroot's): Speedometer 3.1 12.60 and
    12.60 (4 runs each); start-up to the first page's load event 1062 and
    962 ms (median of 10, warm; noise of about 150 ms), the runtime loader's
    relocation phase the same (72 ms for the browser, 68 ms per web
    process), so `-z now` costs nothing. On an image whose loader applies
    RELRO (hrev60207+3554 in QEMU) making the read-only part read-only adds
    0.4-0.6 ms per process (4.3 MB of libWebKit's data). libWebKit has 437
    checked calls, JavaScriptCore 69, the browser a few: GCC only checks
    calls whose buffer size it knows, and folds the rest away.
- Still not possible on air/OS: CET and PAC/BTI (kernel support), and the
  toolchain's own `.note.GNU-stack` (buildtools; `-z noexecstack` covers
  Summit's binaries meanwhile).
- Linux (`tools/linux/env.sh`, details in `linux.md` › Building): the engine,
  the interfaces and the libraries built from source have the stack protector,
  stack clash protection, `_FORTIFY_SOURCE=3`, full RELRO (BIND_NOW) and a
  non-executable stack, and the interfaces and libraries zeroed automatic
  variables (in the engine they cost 2 to 4 % of Speedometer); on arm64 the engine signs
  return addresses (pac-ret) and the rest too, with BTI landing pads compiled
  in. BTI is not enforced: no binary is marked for it, since the arm64
  sysroot's glibc start files (Ubuntu 24.04's `crt1.o`, `crti.o`, `crtn.o`) have
  no BTI note; the engine could not be marked anyway (JavaScriptCore's
  interpreter, LLInt, is assembly without landing pads), nor for CET. `tools/linux/package.sh` fails the build when a packaged binary
  loses them. Speedometer 3.1 on the Linux workstation: 3 % less in the
  slower of its two score bands, under 1 % in the faster.
- Android requests [asynchronous heap memory tagging](https://developer.android.com/ndk/guides/arm-mte)
  on devices with MTE. This covers Android's tagged heap allocations. It
  does not enable tagging in WebKit's own allocators. Release builds no
  longer opt into [shell profiling](https://developer.android.com/guide/topics/manifest/profileable-element).
  Debug builds can still be profiled.
  - The NDK supplies the stack protector, full RELRO, non-executable stack
    and FORTIFY for the engine and JNI libraries. Cerbero's C and C++ flags
    now include `_FORTIFY_SOURCE=2` too. The gettext patch lets Android's
    fortified `getcwd` declaration stand.
  - On arm64, the JNI libraries, Cerbero dependencies, Tor and libevent use
    [`-mbranch-protection=standard`](https://developer.android.com/ndk/guides/abis#armv9),
    which signs return addresses and adds BTI landing pads. Only libraries
    whose linked objects support BTI carry its ELF property. The engine uses
    `pac-ret` for the same reason as Linux. Lyrebird is a Go program and
    does not use these C/C++ flags.
  - Before signing, `tools/android/check-hardening.py` inspects each ABI's
    release APK. It checks the manifest, full RELRO and the stack marking
    in native libraries and plugins, and compiler protections in the
    browser, engine and selected dependencies.

## Bundled-library watch (#460)

Summit carries its own copies of many libraries (the engine's dependencies
from the airos-works forks, OpenSSL, curl, nghttp2/3, ngtcp2, ICU, libzip,
FFmpeg headers, image codecs, and the Android build's cerbero recipes). A copy
nobody watches keeps its holes after upstream fixed them.

- `tools/security/library-watch.py` lists each library and the version
  Summit builds (from airos-ci `forks/forks.json` + `forks.lock.json`,
  `deps/recipes/*/VERSION`, `engine/*.lock.json` and, with `--cerbero DIR`,
  the Android recipes), asks [OSV.dev](https://osv.dev) for known
  vulnerabilities of that upstream release (the "GIT" ecosystem, by
  repository and tag) and looks up the newest release tag (`git ls-remote`).
  It prints a table; `--json FILE` writes it; `--issues REPO` opens or updates
  one issue per vulnerable library (label `bundled-library`) and one summary
  issue, "Bundled libraries: versions, known vulnerabilities and newer
  releases", and closes the issue of a library that no longer has any.
- `.github/workflows/library-watch.yml` runs it every night at 04:41 UTC and
  on demand (Actions › Library watch › Run workflow), on a GitHub-hosted
  runner, with only `issues: write`.
- Android recipes are watched only for the libraries in the script's
  `KNOWN` table (others are build tools or have no release tags); add a
  library's repository and tag pattern there to watch it.
- Not covered: the Linux packages' distribution libraries (the Debian/Fedora
  base image is updated by the Linux build) and an SBOM in the release notes.
