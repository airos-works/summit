# Summit

<img src="docs/summit-icon.png" alt="Summit mountain and flag icon" width="128">

Summit is a native WebKit browser for **air/OS and Haiku**: native controls
and Haiku's look, a compact toolbar, a multiprocess engine that renders on
the GPU, and Chrome and Firefox extensions. The same engine and browser also
run on **Linux** (GNOME and KDE) and **Windows** (x64).

Summit is free, open source software, created and maintained by
**Justin Gasper** ([@jmgasper](https://github.com/jmgasper)).

**Development preview.** Summit is used every day on air/OS desktops,
laptops and ARM boards, and its web-platform scores are close to Safari's
(see [Compatibility and performance](#compatibility-and-performance)), but
it is still young: expect rough edges, and report them through the crash
page's **Send Report…** or [GitHub issues](https://github.com/airos-works/summit/issues).
Feature notes below describe the current source. Download packages identify
the commit they were built from.

The [macOS, iPhone and iPad ports](docs/apple.md) are in development.
Mac builds use Summit’s patched WebKit. iPhone and iPad use system WebKit.

Choose the build for your system.

- **air/OS** (x86_64 and arm64): [the latest release](https://github.com/airos-works/summit/releases/tag/latest).
  It uses air/OS's GPU drivers, app_server and video decoders where the
  machine has them.
- **Haiku R1/beta6** (x86_64) and **Haiku arm64** (a stock arm64 nightly;
  Haiku has no arm64 release): [the latest Haiku release](https://github.com/airos-works/summit/releases/tag/latest-haiku),
  for a stock Haiku installation without air/OS's changes. The packages
  require Haiku R1/beta6 or later (`haiku >= r1~beta6`), so they also install
  on Haiku's nightlies and on other systems built on Haiku. It has the same
  browser, but some features are better on air/OS: rendering and WebGL on
  the GPU, high-density screens, hardware video decoding and Web Bluetooth.
  Haiku's arm64 nightly is a minimal system without the Media Kit, so the
  arm64 build plays no audio or video there.
  See [Summit for air/OS and for Haiku](docs/haiku-build.md).
- **Linux** (x86_64 and arm64; Debian 13, Ubuntu 24.04 and Fedora 42 or
  later): [the latest Linux release](https://github.com/airos-works/summit/releases/tag/latest-linux),
  `.deb` and `.rpm` packages of the engine and of an interface for GNOME
  (GTK 4) or KDE Plasma (Qt 6), with GPU rendering and hardware video
  decoding through Mesa, VA-API and V4L2. See [Summit for Linux](docs/linux.md).
- **Windows 10 and 11** (x64) • [Download the Windows installer](https://summitbrowser.works/download/#windows)
  or [view the release and checksums](https://github.com/airos-works/summit/releases/tag/latest-windows).
  The per-user installer includes WebKit. Summit checks for signed updates
  automatically. See [Summit for Windows](docs/windows.md) for current features,
  limitations and build instructions.

On air/OS and Haiku, choose the Summit and Summit WebKit packages for your
system from the build tables below, and install both together. Once installed, Summit updates
itself (File › Check for Updates…). `summit_webkitlegacy` is optional: it
runs WebPositive and other `BWebView` programs on Summit's engine
([BWebView on Summit's engine](docs/legacy-webview.md)).

![Summit on air/OS, showing tabs, the bookmarks bar and a Wikipedia page](docs/screenshots/summit.png)

<!-- airos-ci:latest-builds:start -->
## Latest builds

Built automatically by air/OS CI from commit `229b255` on 2027-01-01 ([all files](https://github.com/airos-works/summit/releases/tag/latest)).

| Architecture | Package |
|---|---|
| arm64 | [summit-0.1.0.git20270101.2021-1-arm64.hpkg](https://github.com/airos-works/summit/releases/download/latest/summit-0.1.0.git20270101.2021-1-arm64.hpkg) |
| arm64 | [summit_tor-0.4.9.18-5-arm64.hpkg](https://github.com/airos-works/summit/releases/download/latest/summit_tor-0.4.9.18-5-arm64.hpkg) |
| arm64 | [summit_webkit-1.10.1.git20270101.2021-1-arm64.hpkg](https://github.com/airos-works/summit/releases/download/latest/summit_webkit-1.10.1.git20270101.2021-1-arm64.hpkg) |
| arm64 | [summit_webkitlegacy-1.10.1.git20270101.2021-1-arm64.hpkg](https://github.com/airos-works/summit/releases/download/latest/summit_webkitlegacy-1.10.1.git20270101.2021-1-arm64.hpkg) |
| x86_64 | [summit-0.1.0.git20270101.2021-1-x86_64.hpkg](https://github.com/airos-works/summit/releases/download/latest/summit-0.1.0.git20270101.2021-1-x86_64.hpkg) |
| x86_64 | [summit_tor-0.4.9.18-5-x86_64.hpkg](https://github.com/airos-works/summit/releases/download/latest/summit_tor-0.4.9.18-5-x86_64.hpkg) |
| x86_64 | [summit_webkit-1.10.1.git20270101.2021-1-x86_64.hpkg](https://github.com/airos-works/summit/releases/download/latest/summit_webkit-1.10.1.git20270101.2021-1-x86_64.hpkg) |
| x86_64 | [summit_webkitlegacy-1.10.1.git20270101.2021-1-x86_64.hpkg](https://github.com/airos-works/summit/releases/download/latest/summit_webkitlegacy-1.10.1.git20270101.2021-1-x86_64.hpkg) |

Install with `pkgman install <file>`. Haiku SDK: x86_64 hrev60207-5158-gff71cedc8f, arm64 hrev60207-5158-gff71cedc8f. Needs air/OS hrev60207_4896 or newer: if yours is older, update it first with the System Updater app.
<!-- airos-ci:latest-builds:end -->

<!-- airos-ci:haiku-builds:start -->
## Latest Haiku builds

Built automatically by air/OS CI from commit `229b255` on 2027-01-01 ([all files](https://github.com/airos-works/summit/releases/tag/latest-haiku)).

| Architecture | Package |
|---|---|
| arm64 | [summit-0.1.0.git20270101.2021-1-arm64.hpkg](https://github.com/airos-works/summit/releases/download/latest-haiku/summit-0.1.0.git20270101.2021-1-arm64.hpkg) |
| arm64 | [summit_tor-0.4.9.18-5-arm64.hpkg](https://github.com/airos-works/summit/releases/download/latest-haiku/summit_tor-0.4.9.18-5-arm64.hpkg) |
| arm64 | [summit_webkit-1.10.1.git20270101.2021-1-arm64.hpkg](https://github.com/airos-works/summit/releases/download/latest-haiku/summit_webkit-1.10.1.git20270101.2021-1-arm64.hpkg) |
| x86_64 | [summit-0.1.0.git20270101.2021-1-x86_64.hpkg](https://github.com/airos-works/summit/releases/download/latest-haiku/summit-0.1.0.git20270101.2021-1-x86_64.hpkg) |
| x86_64 | [summit_tor-0.4.9.18-5-x86_64.hpkg](https://github.com/airos-works/summit/releases/download/latest-haiku/summit_tor-0.4.9.18-5-x86_64.hpkg) |
| x86_64 | [summit_webkit-1.10.1.git20270101.2021-1-x86_64.hpkg](https://github.com/airos-works/summit/releases/download/latest-haiku/summit_webkit-1.10.1.git20270101.2021-1-x86_64.hpkg) |

For a stock Haiku installation, not air/OS: Haiku R1/beta6 or any later Haiku, including nightlies and other systems built on Haiku (the packages require `haiku >= r1~beta6`, not the SDK's hrev). Install the packages together with `pkgman install ./<file>...`, which also installs what they need from HaikuPorts (on x86_64; the arm64 packages need nothing more). Haiku SDK: x86_64 Haiku R1/beta6 (r1~beta6_hrev59866_79); arm64 Haiku hrev60523 (r1~beta6_hrev60523), not air/OS.
<!-- airos-ci:haiku-builds:end -->

<!-- summit-linux:builds:start -->
## Latest Linux builds

Built automatically by CI from commit `f269c3b` on 2027-01-02 ([all files](https://github.com/airos-works/summit/releases/tag/latest-linux)).

| Architecture | Debian, Ubuntu | Fedora |
|---|---|---|
| x86_64 | [summit-browser_0.1.0.git20270101.2258-1_amd64.deb](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser_0.1.0.git20270101.2258-1_amd64.deb) | [summit-browser-0.1.0.git20270101.2258-1.x86_64.rpm](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-0.1.0.git20270101.2258-1.x86_64.rpm) |
| x86_64 | [summit-browser-gnome_0.1.0.git20270101.2258-1_amd64.deb](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-gnome_0.1.0.git20270101.2258-1_amd64.deb) | [summit-browser-gnome-0.1.0.git20270101.2258-1.x86_64.rpm](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-gnome-0.1.0.git20270101.2258-1.x86_64.rpm) |
| x86_64 | [summit-browser-kde_0.1.0.git20270101.2258-1_amd64.deb](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-kde_0.1.0.git20270101.2258-1_amd64.deb) | [summit-browser-kde-0.1.0.git20270101.2258-1.x86_64.rpm](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-kde-0.1.0.git20270101.2258-1.x86_64.rpm) |
| arm64 | [summit-browser_0.1.0.git20270101.2258-1_arm64.deb](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser_0.1.0.git20270101.2258-1_arm64.deb) | [summit-browser-0.1.0.git20270101.2258-1.aarch64.rpm](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-0.1.0.git20270101.2258-1.aarch64.rpm) |
| arm64 | [summit-browser-gnome_0.1.0.git20270101.2258-1_arm64.deb](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-gnome_0.1.0.git20270101.2258-1_arm64.deb) | [summit-browser-gnome-0.1.0.git20270101.2258-1.aarch64.rpm](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-gnome-0.1.0.git20270101.2258-1.aarch64.rpm) |
| arm64 | [summit-browser-kde_0.1.0.git20270101.2258-1_arm64.deb](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-kde_0.1.0.git20270101.2258-1_arm64.deb) | [summit-browser-kde-0.1.0.git20270101.2258-1.aarch64.rpm](https://github.com/airos-works/summit/releases/download/latest-linux/summit-browser-kde-0.1.0.git20270101.2258-1.aarch64.rpm) |

Other distributions (Arch, openSUSE and others with glibc 2.39 or later): AppImage [x86_64](https://github.com/airos-works/summit/releases/download/latest-linux/Summit-0.1.0.git20270101.2258-x86_64.AppImage) · [arm64](https://github.com/airos-works/summit/releases/download/latest-linux/Summit-0.1.0.git20270101.2258-aarch64.AppImage),
with both interfaces: `chmod +x Summit-*.AppImage` and start it.

Choose the [install command for your desktop](https://summitbrowser.works/download/#linux).
On Fedora Workstation, choose GNOME. With both interfaces installed, Summit
selects one at launch. See [Summit for Linux](docs/linux.md).
<!-- summit-linux:builds:end -->

<!-- summit-android:builds:start -->
## Latest Android build

Built automatically by CI from commit `9be3b76` on 2027-01-01 ([all files](https://github.com/airos-works/summit/releases/tag/latest-android)).

| APK | For |
|---|---|
| [summit-0.1.0.git20261231.2346-universal.apk](https://github.com/airos-works/summit/releases/download/latest-android/summit-0.1.0.git20261231.2346-universal.apk) | Every Android 13+ device (all ABIs) |
| [summit-0.1.0.git20261231.2346-arm64-v8a.apk](https://github.com/airos-works/summit/releases/download/latest-android/summit-0.1.0.git20261231.2346-arm64-v8a.apk) | ARM64 phones and tablets |
| [summit-0.1.0.git20261231.2346-x86_64.apk](https://github.com/airos-works/summit/releases/download/latest-android/summit-0.1.0.git20261231.2346-x86_64.apk) | x86_64 emulators and Chromebooks |

Open the APK on the device and allow installing from that app, or `adb install summit-*-universal.apk` ([Summit for Android](docs/android.md)).
<!-- summit-android:builds:end -->

## Compatibility and performance

| Measure | Summit | For comparison |
| --- | --- | --- |
| Interop 2026, [28 Dec](docs/interop-2023-2026-2026-12-28.md) | **99.92** | |
| Interop 2025, [28 Dec](docs/interop-2023-2026-2026-12-28.md) | **99.79** | |
| Interop 2024, [28 Dec](docs/interop-2023-2026-2026-12-28.md) | **99.01** | |
| Interop 2023, [28 Dec](docs/interop-2023-2026-2026-12-28.md) | **94.80** | |
| [HTML5test](docs/html5test-2026-11-18.md) (18 Nov) | **565 / 588**; 577 with [sensors](docs/sensors.md#html5test) (28 Nov) | Chrome 158: 572, Firefox 160: 547 |
| [BrowserAudit](docs/browseraudit-2026-12-06.md) security tests (6 Dec) | **389 passed, 0 critical** of 431 | Chrome 158: 396 passed, 0 critical |
| [Speedometer 3.1](docs/performance.md) with profile-guided optimization (7 Nov) | 10.2 on a Threadripper 1950X; 5.89 on a ROCK 5 | 8.6 and 4.8 without it |

The [Interop report](docs/interop-2023-2026-2026-12-28.md) covers
9,923 URLs on x86_64 air/OS. The annual scores use the better result
for each URL after one retry of failures on the patched build.
The report includes first-run scores and the published build's results.
Earlier runs are in
[#243](https://github.com/airos-works/summit/issues/243) and
[#279](https://github.com/airos-works/summit/issues/279). Summit is
tested on x86_64 (NVIDIA through NVK and Zink, AMD and Intel graphics,
desktops and laptops) and arm64 boards (ROCK 5, Raspberry Pi 4, Cubie A7S).

## Browser features

**Since Last Visit** (only in Summit; [details](docs/since-last-visit.md))

- Right-click a page and choose **Track Changes**. When you come back, Summit
  marks what is new or changed since then: a soft tint on the new paragraphs,
  ticks beside the scroll bar, and a counter ("4 changes · since your visit 2
  days ago") whose arrows step through them, with **Keep Tracking** (the
  changes count as seen) and **Stop Tracking**. Forum threads, changelogs,
  wikis, status pages, issues and live stories show what happened while you
  were away, on any site and with no account. Pages you don't track are not
  read. Only fingerprints of each paragraph are kept, on the device, never the
  text; it is off in private and Tor tabs, forgotten with history and with the
  site's cookies, and set in Preferences (tint or marks or only the counter,
  the tracked pages, when pages not visited stop being tracked) on air/OS,
  Haiku, Linux, Android and Windows.

**Tabs, windows and pages**

- Tabs start in a horizontal row. Choose **View → Vertical Tabs** on air/OS
  desktop, GNOME or KDE to put them in a sidebar on the left, laid out like
  Arc's. Its header holds the sidebar toggle, New Tab and a menu of every
  tab. Below it come your pinned tabs as icon tiles, the bookmarks bar's
  bookmarks (while the bar is shown; the bar itself then hides), a divider
  and the other tabs. Drag the sidebar's edge to make it wider or narrower.
  Drag it past its narrowest and it collapses to icons; drag a collapsed
  sidebar out again to expand it. Hover over an icon for its title.
  Command+Option+V switches layouts on air/OS and Command+Option+B collapses
  or expands the sidebar; **Sidebar on the Right** in the View menu moves it to
  the other side. On Linux use Ctrl+Alt+V and Ctrl+Alt+B. The
  layout, the collapsed state and the width are saved. On wide Android
  windows, turn on **Vertical tabs** in **Appearance**. Folding back to a
  narrow screen restores the phone controls without changing the
  preference.
- [Spaces](docs/spaces.md) on air/OS, GNOME and KDE: named sets of tabs in a window, each
  with a colour, an icon and a container for its new tabs, switched from
  the sidebar's foot or Command-Option-Left/Right. **View → Compact Mode**
  and **Focus Mode** hide the toolbar and tabs until the pointer reaches
  the window's edge, also on GNOME and KDE (see
  [browser UI](docs/browser-ui.md)).
- Tabs that can be dragged between windows, pinned, muted, grouped, and
  [unloaded](docs/tab-discarding.md) (by hand, or when memory runs low);
  windows with many tabs shrink, scroll and list them. A tab that plays
  sound shows a speaker, and its menu has Pause, Previous and Next.
- Saved sessions, back/forward history with history menus on the buttons,
  page find, configurable search, per-site zoom, and downloads that resume
  after a lost connection.
- [Browser profiles](docs/browser-profiles.md), each with its own windows,
  history, bookmarks, extensions and website data.
- [Summit Sync](docs/sync.md) keeps a profile up to date across devices
  using an encrypted vault on your Google Drive, Proton Drive, WebDAV
  server or Nextcloud. Use separate sync usernames and passwords for
  private vaults on one shared drive. Choose what travels, including
  bookmarks, preferences, history, form details, website passwords and
  eligible Summit passkeys.
- [Bookmarks in folders](docs/bookmarks.md), on the bookmarks bar (folders open
  as menus, drag to reorder or drop tabs) and in the Bookmarks menu, edited on
  the Bookmarks tab or from the star; import from WebPositive, Firefox
  (places.sqlite or HTML) and Chrome with their history, and export as
  bookmarks HTML. A [Reading List](docs/browser-ui.md#reading-list-156) keeps
  offline copies of pages to read later, and a [feed reader](docs/feeds.md)
  follows sites' RSS, Atom and JSON feeds (and YouTube channels).
- **Preview Link** on air/OS, Linux and Android opens a citation temporarily.
  Shift+click the link (air/OS and Linux), or right-click or long-press it
  and choose **Preview Link**. Close it to return to your place, choose
  **Open as Tab** to keep the page where you scrolled or **Split** to show
  it beside the tab. Escape and Android Back also dismiss a preview.
- [Pinned tabs hold their place and tabs clean up after themselves](docs/browser-ui.md#pinned-tabs-tab-clean-up-and-link-preview-632-633-645):
  closing a pinned tab unloads it back to its page, unread counts from
  titles show as badges, unused tabs can close by themselves into History ›
  Recently Cleaned, and the tab menu closes duplicates, sorts, unloads and
  copies addresses, with Undo.
- [Tab tiling](docs/tab-tiling.md): up to four tabs of a window side by side,
  stacked, in a grid or split by dropping a tab onto a page's edge, with
  draggable splitters, one toolbar for the focused tile and a follower mode
  that opens links from one tile in another.
- [Printing, Save as PDF, spell checking, Picture in Picture, websites
  installed as apps](docs/issue-fixes-2026-10-19b.md),
  [Save Page As](docs/browser-ui.md#save-page-as-152) (a web archive, the
  source or the text), a [Share menu](docs/browser-ui.md#web-share-153), an
  autoplay setting, and blocked pop-up notices.
- [AutoFill](docs/form-controls.md#autofill-contact-info-addresses-and-payment-cards-149)
  for contact details, addresses, payment cards and form history;
  [saved passwords](docs/saved-passwords.md), encrypted in the Haiku key store
  (with an optional primary password); [passkeys](docs/webauthn-passkeys.md) kept
  by Summit and USB security keys.
- [Page translation](docs/page-translation.md) that runs on the computer,
  [Reader mode](docs/reader-mode.md), a bundled [PDF viewer](docs/pdf-viewer.md),
  and Edit › Speech to read a selection aloud.
- A page for crashed or hung tabs, with a [crash report](docs/crash-reports.md)
  that can be sent as a GitHub issue.

**Privacy and security**

- A [built-in ad and tracker blocker](docs/content-blocker.md) (EasyList,
  EasyPrivacy) that works without an extension, from the first start and in
  every window: Standard or Aggressive in Preferences › Privacy, with sites
  it is off for.
- [Private windows and browsing-data controls](docs/browser-privacy.md), and
  [cross-site tracking prevention](docs/browser-privacy.md#cross-site-tracking-prevention-141-1-november-2026)
  with storage-access prompts and exceptions.
- [Warnings before fraudulent and malicious websites](docs/safe-browsing.md),
  [HTTPS-First](docs/web-apis.md#https-first-160),
  [certificate warnings and connection details](docs/certificate-warnings.md),
  and native [permission prompts](docs/site-permissions.md) for the camera,
  microphone, location, notifications and cross-site cookies.
- [User-agent presets](docs/user-agent.md) in Preferences › Compatibility:
  Chrome, Firefox, Safari and Edge identities for sites that reject Summit.

**Look and accessibility**

- Haiku's look throughout: unstyled [form controls](docs/form-controls.md)
  and scroll bars are drawn like Haiku's own, and the native
  [color, date and time pickers](docs/native-form-pickers.md) are Haiku
  controls.
- [Dark mode](docs/dark-mode.md): with air/OS's dark mode on (Screen
  preferences), websites get `prefers-color-scheme: dark`, switching live in
  open tabs.
- Pages at the screen's density on [high-density screens](docs/hidpi.md),
  including fractional scales, and [bundled emoji fonts](docs/emoji.md) with
  color, skin tones, flags and joined sequences.
- [Screen readers](docs/accessibility-aids.md#screen-readers-226) through
  air/OS's accessibility interface, caret browsing, a minimum font size,
  Reduce Motion, Increase Contrast and page color overrides.
- A [touch layout](docs/mobile.md) for air/OS Mobile and for 2-in-1s folded
  into tablets.

**Extensions**

- [Installation from the Chrome Web Store and Firefox Add-ons](docs/extension-stores.md)
  with their signatures checked, native permission review, toolbar actions and
  popups, side panels, developer-tools pages, containers and tab groups, and
  restoration of approved extensions across restarts. Local CRX, ZIP/XPI and
  folder packages, and the web extension inside a Safari extension's
  `.app`, are also supported.
- [Chrome Web Store tests in December 2026](docs/extensions.md#tested-store-extensions)
  covered published GNOME, KDE, Windows, air/OS and Haiku builds.
  Bitwarden filled saved logins before and after restart. uBlock
  Origin Lite blocked requests once ready, but missed some first pages on
  Windows and air/OS. Dark Reader darkened pages, though some new tabs
  stayed light on Linux under load.
- On air/OS, earlier versions of uBlock Origin and Dark Reader passed native
  runtime suites. 1Password signs in to an account, shows its icon in login
  fields and has
  [Web Authentication/passkey integration](docs/webauthn-passkeys.md)
  (filling a saved login from an unlocked vault is not verified yet);
  [chrome.debugger](docs/webextensions-debugger.md) is there for extensions
  such as Claude in Chrome. This is not a promise that every Chrome, Firefox,
  or Safari extension works. See the [verification record](docs/STATUS.md) and
  [1Password notes](docs/webextensions-1password.md) for tested versions and
  limitations.

**For developers**

- [Developer tools](docs/developer-tools.md), docked under or beside the page
  or in a window: Elements (the live DOM, styles, the box model, Inspect
  Element), Console, Sources (breakpoints, pretty printing, source maps),
  Network (with throttling), Performance (a flame chart, CPU and memory),
  Storage and Responsive Design Mode, plus View › View Page Source (Alt+U).
- [WebDriver](docs/webdriver.md) through `summitdriver`, for Selenium,
  WebdriverIO and the web-platform tests.
- A [built-in MCP server](docs/mcp.md) (Preferences › Developer, off by
  default) that lets debugging tools such as Claude Code inspect tabs, pages,
  processes, memory, rendering, media and extensions on the machine itself.
- [Updates from inside the browser](docs/updates.md): File › Check for
  Updates… and a daily check find newer builds of the release for your
  system, list what changed, and Install and Restart installs the summit and
  summit_webkit packages together and reopens your windows and tabs.

## Web features

| Area | Current implementation |
| --- | --- |
| Rendering | Modern WebKit HTML/CSS/JavaScript, drawn with Skia and composited on the GPU ([GPU compositing](docs/gpu-compositing.md)) when a suitable EGL/GLES driver is available; software rendering otherwise. JavaScriptCore with its JITs, built with profile-guided optimization. |
| Graphics | [WebGL and WebGL2](docs/webgl.md); [WebGPU](docs/webgpu.md) on Dawn's Vulkan backend where the machine has a Vulkan driver; GPU-backed 2D canvases on x86_64; [2D hit regions](docs/canvas-hit-regions.md), main-thread and worker OffscreenCanvas, ImageBitmap transfer, and display-p3 canvases. |
| Images | Standard web formats plus JPEG XL and HEIC decoding, and JPEG XR decoding/encoding. |
| Media | HTML audio/video, [MediaSource streaming](docs/streaming-media.md) for MP4, WebM, ADTS AAC, MPEG audio and MPEG-TS, [native HLS](docs/streaming-media.md#native-hls-115-30-october) (live, AES-128) and direct [MPEG-DASH](docs/dash-playback.md). Hardware decoding where air/OS has a decoder for the machine (NVIDIA NVDEC, AMD, Rockchip, Allwinner and Raspberry Pi video engines). Media Session and Picture in Picture. |
| Encrypted media | [Clear Key EME](docs/encrypted-media.md) with temporary sessions for MP4 (`cenc`, `cbc1`, `cens`, `cbcs`) and encrypted WebM. On Android also [Widevine](docs/android-widevine.md) (L3, from the system), on Windows also [Windows' PlayReady](docs/windows-playready.md), each asked per site. Elsewhere both are unsupported, as are FairPlay and persistent licenses everywhere; Summit says so when a page asks for them. |
| Calls and real time | [WebRTC](docs/webrtc.md) (camera, microphone, screen sharing with the computer's sound, data channels), Web Audio, MediaRecorder (MP4 and WebM), [WebCodecs](docs/webcodecs.md) (VP8, VP9, H.264), and [WebTransport](docs/webtransport.md) over HTTP/3. |
| Devices | [WebUSB](docs/web-platform-issues.md), [Web Bluetooth](docs/bluetooth-transport.md), [Gamepad and Pointer Lock](docs/web-apis.md), geolocation from air/OS's location service, and USB security keys (CTAP2 and U2F). |
| Apps and storage | Notifications and Web Push (Summit keeps running without windows to receive them), service workers, the origin private file system, the Cookie Store API, the Navigation API, the async Clipboard API, Web Share and speech synthesis ([Web APIs](docs/web-apis.md)). |
| Integration | Native fullscreen, approved external-app and website protocol handlers, and Web Authentication with [passkeys kept by Summit](docs/webauthn-passkeys.md) in the key store (password-manager extensions first). |

[Web-platform notes](docs/web-platform-issues.md) document the supported subsets.
Device access requires a secure context and user approval. Web Bluetooth
supports the top-level origin and same-origin children, session-only grants,
and the air/OS stack's existing LE connection facilities; new pairing and
advertisement observation APIs are not implemented.

## Build and run

Use matching application and engine packages from the same build table. Native
engine builds need the air/OS/Haiku toolchain and private dependencies described
in the [engine notes](engine/README.md). air/OS CI
([airos-works/airos-ci](https://github.com/airos-works/airos-ci)) makes both
builds: the air/OS one against the air/OS SDK, and the Haiku one against an SDK
made from the R1/beta6 release itself (`AIROS_TARGET=r1beta6`; for arm64, from
Haiku's arm64 nightly of hrev60523). CI builds the
engine with a profile-guided optimization profile (`engine/pgo.json`) that is
retrained from time to time.

The full multiprocess, extension-enabled development build is:

```sh
bash tools/build-webkit-in-vm.sh --modern-extensions all
bash tools/build-modern-browser-in-vm.sh --browser --bundle --modern-extensions
```

The scripts record the resulting bundle path. Copy the entire bundle and run
its `run-browser.sh`; it carries the matching engine, process helpers, private
libraries, source archive, and build manifest. See the [native test VM](docs/VM.md);
released builds are CI's packages (above).

For UI development the Makefile builds against an engine whose API headers
(`develop/headers/WebKit/WebKitView.h`) and library are under `WEBKIT_PREFIX`,
such as the staging directory of an engine build (the `summit_webkit` package
carries the library only):

```sh
pkgman install gcc make
make -j6 WEBKIT_PREFIX=/path/to/engine/staging
make check
./build-modern-haiku/Summit
```

For [Summit Sync](docs/sync.md#build-and-test) in a native development
build, put the Haiku helper next to `Summit` or supply it to the VM
bundle script with `SUMMIT_SYNC_HELPER`. Release packages include it.

Portable tests also run on Linux. Install a C++ compiler, CMake, and
OpenSSL 3.2 or later with Argon2id support and development headers.

```sh
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Debug
cmake --build build-host -j6
ctest --test-dir build-host --output-on-failure
```

[Browser regression tests](tests/browser/README.md) also run a local website
in Summit and check the pixels before and after a click or tap.

The Interop, Speedometer and BrowserAudit kit that produced the numbers above is in
[tools/interop2026](tools/interop2026/README.md).

## Using Summit

Haiku's default Command modifier is **Alt**: Alt+L focuses the address field,
Alt+T opens a tab, Alt+W closes it, Alt+Shift+T reopens the last closed tab,
Alt+D bookmarks the page, Alt+F finds text, and Alt+R reloads. Ctrl+Tab cycles
tabs. Choose the search provider in Preferences.

Profiles live in `~/config/settings/Summit/`; File › New Window in Profile
opens another one, and `--profile /path` runs Summit on a separate profile
folder. Downloads default to `~/Downloads/`.
[Privacy notes](docs/browser-privacy.md) describe storage and private windows.

The application icon is the native vector resource `resources/Summit.hvif`.
Editable toolbar artwork, generated image sizes, and regeneration commands
are documented in [resources/artwork](resources/artwork/README.md).

See [current verification](docs/STATUS.md),
[requirements and remaining work](docs/REQUIREMENTS.md),
[the Safari gap review](docs/safari-gap-review-2026-11-01.md), and
[performance measurements](docs/performance.md) for implementation evidence.

Summit's application code is MIT-licensed. WebKit and the Haiku port retain
their upstream per-file licenses; engine changes are in `engine/patches`.
Bundled dependencies retain their own licenses and notices.
Summit's [time zone table](src/core/ExitTimeZones.inc) includes selected and
rounded city coordinates from [GeoNames](https://www.geonames.org/), used
under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
