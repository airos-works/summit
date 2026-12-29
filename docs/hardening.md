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
  `/health` needs the token. The address bar shows a robot icon and diagonal
  stripes while a client is using the MCP tools (until 20 seconds after its
  last call) or WebDriver's automation socket is open.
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
On air/OS a compromised web process runs as an unprivileged account (below)
and, with `restrict_team()` (below), can no longer read the user's files
itself; on Linux this closes the way round bubblewrap.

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
(`clipboard-and-drag.md`). Camera, microphone and screen capture run in the
browser as well (#525, below).

## Renderer account on air/OS (#522)

Web processes run as an unprivileged account, `summitweb`, which the air/OS
package declares (`resources/Summit.WebUser`; airos-ci appends it to the
package's `.PackageInfo`, so package_daemon makes it with `useradd` at
install or first boot). The same package builds the browser with
`SUMMIT_WEB_USER` and installs the fonts web processes use, with their
Fontconfig file (`resources/fonts/fonts.conf`: the system's configuration,
the fonts and the emoji alias), in `/boot/system/data/Summit/Fonts`, which
every account can read. Builds for stock Haiku, other programs on the engine
and Summit built without `SUMMIT_WEB_USER` keep the browser's user.

- The browser (`src/main.cpp`) makes the profile folder private (0700) when
  it is new, empty, the default one or a Summit profile, and does not start
  with any other folder that other accounts may enter. It asks the web
  processes for the account with `SUMMIT_REQUIRE_WEB_USER` (the profile's
  path). It starts air/OS's keystore_server when the system key store is not
  yet 0700/0600 (air/OS from `61b3fb58f0` secures an older store when the
  server starts; the package requires a newer air/OS); if that cannot be
  checked it says so on stderr and starts anyway.
- A web process (`WebProcessMainHaiku.cpp`) first connects its BApplication
  (the app_server picks the desktop by the user that connects), then, before
  anything else, clears its groups and changes group and user, checks the
  real, effective and saved IDs, and checks that the file system refuses it
  the profile folder. If any of it fails, the process ends before WebKit
  starts and serves no page.
- What the account uses: libraries, add-ons, fonts and system data (readable
  by all); `/tmp` and `/var/shared_memory` (writable by all: media files and
  shared memory); its IPC sockets and areas; the app_server, registrar and
  media_server ports, and GPU and DRM device nodes, none of which check the
  user. It cannot write Fontconfig's caches, so the browser brings them up to
  date when it starts its first web process and lets every account read them
  (`ProcessLauncherHaiku.cpp`; the browser's own files are private); without
  that, each web process scanned the fonts again (181 ms instead of 54 ms in
  an air/OS VM). Mesa's shader cache in the home folder is the browser's
  and the GPU process's (they load it as root), so web processes get a
  cache folder of the account's own, `~/config/cache/summitweb`, which the
  browser makes (`SUMMIT_WEB_CACHE`); without a cache the first page came
  0.27 s later in the VM. A compromised web process can put compiled
  shaders there that later web processes load: they run as the same
  account, and the GPU process taking the web processes' GL (#475, #524)
  ends it.
- Everything in the profile is read and written by the browser or the
  network process: website data, caches, compiled scripts (below), cookies,
  downloads, the content blocker's rules (given as shared memory), spelling,
  extensions' files and printing.

What it does not do on its own: ports have no access control, so without
`restrict_team()` a compromised web process could message every server and
application. The account keeps a web process out of the profile and the key
store as far as file permissions go. air/OS's devfs now checks device nodes'
modes (airos-works/haiku#349): disks, memory, input, sound and other raw
devices are root's. The kernel restriction call (#523, below) limits files,
devices, servers and programs further, and brokered device access (#524)
closes the rest. Capture runs in the browser (#525, below), but sound output
keeps media_server reachable.

## Capture in the browser (#525)

Cameras, microphones, screens, windows and the computer's sound are recorded
by the browser (the UI process), not by the web process whose page asked for
them, as Cocoa's GPU process does for Safari.

- The browser lists the devices and checks a request's constraints itself
  (`UserMediaPermissionRequestManagerProxyGLib.cpp`); it no longer asks the
  web process, whose answer a compromised process could make up.
- When a page is granted a kind of capture (`WebPageProxy::willStartCapture`),
  the browser lets that page's web process have sources of that kind:
  microphones; cameras; screens, windows and the computer's sound
  (`UserMediaCaptureProxyHaiku`). Any other request is refused, and a
  malformed one (constraints that are not valid, a source that exists, a
  buffer that is not one) ends the web process. The grant is for the page
  and frame that asked and the origin of the document the frame showed
  (#691), where the GPU process on Cocoa grants the whole process for its
  life. Before it creates or starts a source the browser checks that the
  frame is still in that process and still shows that origin (a frame on
  about:blank or about:srcdoc counts with its parent's). When a frame
  commits a new document, what its earlier document was granted ends (with
  the main frame, what the whole page was granted), and the sources no
  grant covers any more stop, as the web process is told. When the process
  ends, its sources stop.
- The web process's sources (`RemoteCaptureHaiku`) start, stop, end and apply
  constraints through the browser and get its settings, mute and
  interruption changes. Samples come as messages (interleaved float, as the
  devices give them); pictures through three shared buffers per source,
  read-only in the web process, which copies a picture and hands its buffer
  back; a picture that finds no free buffer is dropped. Both arrive on a
  queue of their own, not the web process's main thread.
- Voice processing (echo cancellation, noise suppression, gain control) runs
  in the browser with the microphone. The web process still plays the
  page's sound, so it mixes what it plays into the echo reference (48 kHz
  mono) as before and sends it to the browser 10 ms at a time while the
  browser processes a microphone; the browser mixes the references of all
  web processes on its timeline (`HaikuVoiceProcessing`).
- In the web process the port's capture factories hand out only these
  sources and list no devices of their own (`setHaikuRemoteCapture`), so it
  never opens a camera, a microphone or the screen. Mock devices (WebDriver,
  tests) stay in the web process.
- Each device has one connection in the browser for every page that uses
  it, so tabs in different web processes can share a camera or microphone.
  The browser lets go of its devices as it exits.
- `SUMMIT_CAPTURE_IN_WEB_PROCESS=1` in the browser's environment records in
  the web process as before.

What it does not do: the media services do not check who asks, and a web
process keeps media_server and media_addon_server for sound output (#523,
below), so a compromised web process could still ask them for a microphone
or a camera itself. The browser knows what a frame shows from what the
web process tells it, so a grant ends with the navigation the process
reports; and a source request names only its page, so a compromised
process could use a grant of one frame for another frame of the same page
while that grant holds.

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
network process gets the cache directory too. On air/OS a web process runs
as an account that cannot enter the profile (#522); the rest of the web
process sandbox (#453) does not depend on the cache. With `restrict_team()`
(below) it can no longer reach the files itself.

## Team restrictions on air/OS (#523)

air/OS has a system call with which a team gives things up for the rest of
its life, in the spirit of OpenBSD's `pledge()` and `unveil()`:
`restrict_team()` (airos-works/haiku#348, the OS tree's
`docs/airos/TEAM-RESTRICTIONS.md`). Restrictions only narrow, only the team
itself sets them, and teams it creates inherit them. Summit's web and network
processes call it as they start (`TeamRestrictionsHaiku.cpp`, from
`WebProcessMainHaiku.cpp` once the process is initialized and from
`NetworkProcessMainCurl.cpp`), after their libraries are loaded and their
server connections made, before the browser gives them any page. Stock Haiku
and older air/OS have no such call (it is looked up with `dlsym()`): there
the processes run as before.

What each process keeps:

| | web process | network process |
| --- | --- | --- |
| files, read | libraries, add-ons and packaged data of every installation location (certificates, ICU, catalogs, Vulkan and EGL manifests, the MIME database), the engine folder, the user's MIME types and language settings, fonts with Fontconfig's configuration and cache files (and the profile's `Fonts` folder), the user's Mesa shader cache | the same program files, `settings/network` (DNS, hosts), the system's documentation |
| files, read and write | `/tmp`, shared memory (`/var/shared_memory`), the web account's own Mesa shader cache (#522), the GPU and video decoder devices (`/dev/graphics`, `/dev/dri`, `/dev/nvidia*`, the Cedar, Pi HEVC and VCHIQ decoders) | `/tmp`, shared memory, the profile folder, the downloads folder, the home folder's folders other than `config` and hidden ones, the other writable volumes |
| servers | app_server, media_server and media_addon_server | mdns_server (WebRTC's `.local` names) |
| sockets | only `socketpair()` | yes |

Both also keep the browser (their parent). Neither may start programs
(`load_image()`, `exec()`, `fork()`), debug or signal other teams, or clone
the areas of teams that are not listed. The registrar is not listed: it keeps
the clipboard and the MIME database and relays messages to every application
(`BRoster::Broadcast()`). Neither is the launch daemon (it starts and stops
services). So the web process connects to the media servers and loads
Fontconfig before it restricts itself (the Media Kit asks the registrar for
the servers on first use; Fontconfig writes the caches of new font folders),
and the network process finds mdns_server then and keeps that messenger.
Guessing a file's type by its extension is a registrar request: when it is
refused, WebCore reads the extensions of the MIME types from the database's
folders once (`MIMETypeRegistryHaiku.cpp`). A `file:` page's files are read by the
network process, as on other platforms; WebCore's check that a `file:` page
only shows files of its own volume needs to look at the page's file, so a web
process that cannot leaves it out, as WebKit does under bubblewrap
(`SecurityOrigin.cpp`). A local media file a web process may not open (a
`file:` page's video) is read through the network process, as blob: and
data: media are (`MediaPlayerPrivateHaiku.cpp`). A web process
that runs under the summitweb account (#522) keeps writing its own Mesa
shader cache, which only web processes load. The user's cache is only read:
a web process could otherwise leave code there for other programs' drivers
(llvmpipe keeps machine code in it), so without the account the shaders a
page compiles are not kept.

The network process learns its folders from `SUMMIT_NETWORK_PROCESS_FOLDERS`,
which the engine sets in the browser for the profile and the downloads folder
(only for the browser's own children: the first line is the browser's team).
Save Link As and Save Page As already download into the downloads folder, or
are written by the browser, and move the file where the user asked.
The profile folder itself is not listed: the browser keeps the files it hands
the network process (TLS roots, Certificate Transparency's log list, the
CRLSet, the HSTS preload list and stores) in the profile's `WebKit/Network`
folder, inside the data store's folder. Kept in the profile folder, as before
20 December 2026, they could not be read there, so every https site failed
with "Secure connection failed" (no trusted roots). The pages Summit writes
and loads as files (the start pages, feed previews) and the Reading List's
offline copies are in `WebKit/Pages` and `WebKit/ReadingList` for the same
reason (#709; `SharedProfile::PagesDirectory()`); in the profile folder, as
before 22 December 2026, the start page did not open. A test profile under the
home folder does not show this, since the home folder's folders are listed;
`~/config` is not.

`SUMMIT_TEAM_RESTRICTIONS=0` turns this off; `=log` prints each process's
lists and has the kernel log each refusal to the system log (`team_restrictions:
team N (WebProcess), thread N: refused read of PATH`); `=test` also checks, in
each process after it restricted itself, that it cannot open a profile file
(web; under the summitweb account, list the profile folder), list the user's
settings folder, write the registrar's port, `load_image()` or make a socket
(web), and prints the result. In `=test` only, `SUMMIT_TEST_WEB_NO_GPU=1`
also leaves graphics and decoder devices out of the web process's list and
checks that it cannot open them. See the [GPU process device test](gpu-process.md#steps-1-and-2-what-is-in)
for the required graphics settings.

Limits: ports have no owner-level access control on Haiku, so a listed server
is reachable on all its ports (a compromised web process can still ask
app_server for anything a client can, such as a screenshot, and media_server,
which sound output needs, for a microphone: Summit's own capture runs in the
browser (#525), but the media services do not check who asks); a server that
restarts gets a new team and is out of reach until the process is started
again (sound after a media_server restart, `.local` names after mdns_server's).
The network process reads only what its list names: a file to upload or a
`file:` page in the home folder itself, in `config`, or on a volume mounted
after it started cannot be read until Summit is started again. `ioctl()` on
devices the process opened, `/tmp` (other programs' temporary files) and the
network process's read access to the saved wireless network keys in
`settings/network` remain. Device nodes outside the lists stay closed to
both processes; under the summitweb account the kernel also checks device
nodes' modes (the OS tree's `docs/airos/DEVICE-PERMISSIONS.md`).

## Hardened mode (#456)

Preferences › Privacy › Hardened mode offers “Only sites I choose” (the
default), “Unfamiliar sites” and “Every site”. The shield controls individual
sites. Tor windows on air/OS and Linux and Tor tabs on Android always use
hardened mode: no setting and no choice for a site changes that. A hardened page
loads in a web process of its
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
(`SummitWebPagePreferences.cpp`, [WebGPU](webgpu.md)). WebGL stays on
outside hardened mode. The air/OS GPU process handles opt-in Dawn
commands and, on x86-64 by default, WebGL commands (#475). On ARM64
[WebGL](webgl.md) still uses the web process by default because of
the frame transfer cost. Compositing still needs graphics access
in the web process ([GPU process](gpu-process.md) has the design for
moving it out). The Linux GPU path requires GBM and buffer import.

Android passes the mode through its web service launcher (#519, `android.md`).

Windows has the same choices in Settings and the site's panel (#1297, `windows.md`).

Linux uses the same Preferences choices and profile fields, with a per-site
menu item (`linux.md` › Sandbox). The engine's WPE navigation policies
(`summitHardenedNavigationPolicies`, beside fingerprinting's) and the GLib
process launcher pass `--lockdown`.

### Unfamiliar sites (#517)

In this mode, a host becomes familiar when bookmarked or when History
contains visits on two distinct UTC dates. Visits may be to different pages.
Summit skips known embedded loads, redirects, downloads and reloads.
Explicit shield choices take priority and still cover subdomains. Automatic
exceptions are for the exact host, including any `www.`, across HTTP and
HTTPS and across ports. A familiar site can still be unsafe. Use “Every
site” to keep the restrictions regardless of browsing history.

The profile stores `hardenUnfamiliar` alongside `hardenedEverywhere` (the
latter takes priority). The browser derives the exceptions from current
records and gives the engine `/host` entries after checking explicit policies,
ahead of the `*` default. Deleting the last qualifying record removes the
exception. Private and off-the-record sessions use no history or bookmark
exceptions. They keep their existing rules for explicit choices.

Automatic changes take effect on the next navigation. To trust an unfamiliar
site, turn off hardened mode in that site's shield. This reloads the page.
A sign-in or payment popup that switches modes can lose its connection
to the opener. If the destination is one you trust, set its mode to match
the original page, close the popup and retry from the original page.

For a local check, serve `tests/privacy/hardened-sites.html` over loopback,
start with an empty profile in Unfamiliar sites mode and open the page
at 127.0.0.1. Bookmark it and reload. The first host should change from
hardened to ordinary. Follow the result link to localhost, which should
still be hardened. Go back and try the popup. On air/OS x86_64 in QEMU,
GNOME, KDE and the API 36 emulator it reported “No opener” across modes.
After trusting the second site and retrying, the message reached the
first page. Use `?other=second.test` for a second local hostname in a VM.

### Downloaded fonts (#518)

Hardened pages on air/OS, Linux and Android use WebCore's
`DownloadableBinaryFontTrustedTypes::Restricted`. The Skia ports lack Cocoa's
safe parser. Before parsing a downloaded font, WebCore checks its SHA-256
against `trustedFontHashesInLockdownMode()` in `TrustedFonts.cpp` (808 distinct
hashes in the December pin). The bytes can still be fetched. A different
version, subset or compression can change the hash. An unlisted face fails to
load, so text uses the next available font and some icons may appear as boxes
or ligature names. This leaves installed fonts and ordinary browsing alone.

To repeat the check, serve `tests/fixtures/hardened-fonts.html` over HTTP
beside the two fonts named in the fixture. Load it with and without hardened
mode. Check the title for PASS and the expected mode. It tests CSS and the
FontFace API from a URL, ArrayBuffer and typed array in a page and its worker.
On air/OS x86_64 in QEMU, GNOME, KDE and the Android API 36 emulator, the
listed Ahem file loaded in both modes and the unlisted Liberation Serif
file only in ordinary mode. Extra WOFF2 samples that loaded in hardened mode
were Font Awesome 4.7.0 and Free Solid 5.15.4 and 6.2.1. Free Solid 6.7.2 and
Google Fonts’ Material Icons v145, Roboto v51 and Inter v21 (Latin
subsets for the latter two) needed ordinary mode.

Rechecking the four December homepages on air/OS, hardened before and
after the change, Wikipedia requested no fonts. WebKit.org (SF Pro),
GitHub (Mona Sans) and YouTube (Roboto and YouTube Marquee) fell back.
All four loaded with the same counts of SVG elements in both runs
(6, 7, 96 and 29 respectively). No visible element in the first 1,600
elements sampled on each page used a font family containing “icon”,
“awesome”, “symbol” or “glyph”. This checks the landing pages only.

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
    ("Could not resolve symbol '__sprintf_chk'"), so stock builds have none.
    The [minimum air/OS revision](airos-abi.md) includes those functions.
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
  It prints a table and can write the records to `--json FILE`. With
  `--issues REPO`, the job updates the [version summary](https://github.com/airos-works/summit/issues/509)
  even when it is closed. Each library with outstanding findings gets
  its own issue under the `bundled-library` label.
- To review local pins, run `python3 tools/security/library-watch.py --offline
  --airos-ci ../airos-ci --cerbero ../cerbero`. This mode skips network
  checks and cannot publish results or close issues.
- `tools/security/library-reviews.json` holds reports that were looked at for
  the exact sources Summit builds (tag, pins, file digests). A changed pin or
  report comes back for review. The pin of Summit's own OpenSSL 4 is its
  tarball together with airos-ci's patches on it, so a fix taken from upstream
  ahead of a release counts from the airos-ci commit that has it (#506).
- `.github/workflows/library-watch.yml` runs it every night at 04:41 UTC and
  on demand (Actions › Library watch › Run workflow), on a GitHub-hosted
  runner, with only `issues: write`.
- Android recipes are watched only for the libraries in the script's
  `KNOWN` table (others are build tools or have no release tags); add a
  library's repository and tag pattern there to watch it.
- Not covered: the Linux packages' distribution libraries (the Debian/Fedora
  base image is updated by the Linux build) and an SBOM in the release notes.
