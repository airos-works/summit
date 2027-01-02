# Summit for Android

Summit builds as a native Android app (`android/`) from the same sources as
Summit for air/OS. This page describes how the two builds share code, how to
build the APK, and what is still to do.

## What is shared, and how

| Layer | air/OS | Android | Shared |
| --- | --- | --- | --- |
| Engine | WebKit, upstream pin + `engine/patches/0001-haiku-port.patch`, `PORT=Haiku` | The same tree, `PORT=WPE` with `ANDROID` | Everything outside the platform directories: WebCore, JavaScriptCore, the WebKit process model, the WebExtensions implementation |
| Engine embedding | `Source/WebKit/UIProcess/API/haiku` (BWebKitView) | WPE's GLib API, through `android/wpeview` (Igalia's WPE Android view, vendored at 205f39ae1) | — |
| Browser logic | `src/core` | `src/core`, compiled into `libsummit.so` | All of it: profile.json (session, bookmarks, history, reading list, settings), address resolution and bookmark keywords, search engines, type-ahead, user agents |
| Interface | `src/ui` (BeAPI) | `android/app` (Kotlin, Jetpack Compose) | — |

The rule that keeps the two in step:

- **Engine changes go into the one engine tree** (`.cache/WebKit`, saved as the
  one patch by `tools/update-engine-patch.py`). A fix in shared engine code
  reaches both builds with no extra work. Android-only engine code lives under
  WPE/Android directories or `#if OS(ANDROID)`.
- **Guard Summit's engine work with `USE(SUMMIT)`, not `PLATFORM(HAIKU)`.**
  `USE(SUMMIT)` is on for both builds (`OptionsHaiku.cmake`, and
  `OptionsWPE.cmake` on Android): use it for web behaviour, layout, style,
  paint and loading changes, Interop fixes and performance work in shared
  files. Keep `PLATFORM(HAIKU)` for code that needs Haiku itself (BeAPI,
  `<OS.h>`, `system_time()`, `snooze()`, the Haiku network, media and
  speech backends) and for workarounds of Haiku-only build settings (for
  example `summitCodePathForSimplifiedMeasuring()`, which makes up for Haiku
  lacking `USE(FONT_VARIANT_VIA_FEATURES)`; WPE has it). Until November 2026
  every Summit guard was `PLATFORM(HAIKU)`, and Android missed the fixes
  behind them (Safari's page step, focus scrolling, grid and layout
  fixes). `tools/summit-guards.py` turns guards in given directories into
  `USE(SUMMIT)` in the patch, leaving blocks that use Haiku interfaces alone.
  Done for WebCore's behaviour directories and for the graphics,
  scrolling and web-page directories (`platform/graphics`, `page/scrolling`,
  `WebKit/WebProcess/WebPage`, `CoordinatedGraphics`) and JavaScriptCore's
  runtime and interpreter (exception traces, JSLock re-entry, vector
  growth, ProxyObject atoms): 864 guards, with
  `tools/summit-guards-exclude.txt` listing what stays Haiku-only and why.
- **The compositors differ.** air/OS composites with TextureMapper
  (`USE(TEXTURE_MAPPER)`); WPE on Android composites with Skia, as upstream
  WPE does. Summit's TextureMapper work (`platform/graphics/texmap`, the
  `egl/BitmapTexture` pool, the tile painting pool and paint-ahead in
  `SkiaPaintingEngine`, `LayerTreeHost`, `ThreadedCompositor`,
  `AcceleratedSurface` with direct present) does not reach Android by
  guards; bringing any of it over means porting it to the Skia compositor.
- **Browser logic goes into `src/core`**. The Android build compiles every
  file in `src/core` (a glob, like air/OS's Makefile), so new core code is
  built for Android automatically. Only its JNI surface
  (`android/app/src/main/cpp/SummitCoreJni.cpp`) needs a function when the
  Android interface should call something new.
- Interface code is per platform. Keep decisions (what an address means, what
  to suggest, what the profile holds) in `src/core`, not in either interface.

Examples already shared: the touch layouts' user agent (`summit::MobileUserAgent`,
used by air/OS Mobile and by Android), search engines and bookmark keywords
in the address field, history type-ahead, the words of the error page for a
failed load (`core/LoadError`), saved site permissions, and profile.json,
which has the same format on both systems.

The Clang build for Android also catches engine code that GCC (air/OS)
accepts, so a change that breaks it is a bug in the shared tree: attributes
before declaration specifiers (`NODELETE static ...`), unnamed parameters in a
constrained template's declaration that lambdas capture, and POSIX calls
bionic lacks (`shm_open`).

## Building

Protected video has [its own page](android-widevine.md).

Everything large lives under `SUMMIT_ANDROID_ROOT` (default
`/data3/airos/summit-android`): cerbero, its toolchain and dependency
prefixes, and the engine build directories. The Android SDK and NDK are set
up as described in `~/android/README.md` (`. ~/android/env.sh`).

```sh
tools/android/build-deps.sh x86_64        # once (~1-2 h): GLib, libsoup, GStreamer, ICU, ... via cerbero
tools/android/build-engine.sh x86_64      # the engine (incremental); installs into the cerbero prefix
tools/android/stage-engine.py x86_64      # copies what the engine loads into android/wpeview
tools/android/build-tor.sh x86_64         # tor and lyrebird for Tor tabs (docs/tor-windows.md); needs Go
tools/android/build-sync.sh x86_64        # the private rclone helper and notices, with Go 1.26+
cd android && ./gradlew :app:assembleDebug   # app/build/outputs/apk/debug/app-x86_64-debug.apk
```

Use `arm64` for phones and tablets and `x86_64` for the emulator. The Gradle
build produces one APK per staged ABI.

- `build-deps.sh` uses [wpe-android-cerbero](https://github.com/Igalia/wpe-android-cerbero)
  at a pinned revision. `tools/android/cerbero-recipes` adds recipes cerbero lacks
  (WOFF2, AVIF, LCMS) and overrides some of its own: ICU is air/OS's version
  (`engine/icu.lock.json`, 78.3, not cerbero's 70.1), so Unicode data, IDNA,
  `Intl` and text breaking match. An existing prefix that had ICU 70 must have
  the old `libicu*` moved out of `build-tools/lib/x86_64-linux-gnu` and
  `dist/android_<arch>/lib` first (ICU's own build links against them), then
  `cerbero buildone` ICU, harfbuzz and libpsl, and rebuild the engine. The dependencies are built with cerbero's NDK (r29)
  for API 31. The engine and the app target API 33 (minSdk).
  Summit disables GStreamer's OpenJPEG plugin and omits its native
  JPEG 2000 dependency from the build. Earlier APKs also omitted both
  from staging (#505). This is separate from PDF.js's bundled decoder.
- `build-engine.sh` builds `SUMMIT_ENGINE_SOURCE` (default `.cache/WebKit`)
  out of tree, with ccache. Options follow cerbero's `wpewebkit` recipe, with
  OpenSSL as the crypto backend (as on air/OS) and WebXR off. arm64 builds
  with ThinLTO (the link generates the code: ~6 minutes and ~30 GB for
  libWPEWebKit from scratch, less with `thinlto-cache`) except for
  instrumented PGO builds, and with a profile splits hot functions' cold
  blocks out; x86_64 without. `SUMMIT_ENGINE_CMAKE_EXTRA`
  adds CMake options; cerbero re-splits arguments at spaces, so a value
  must not hold one. Its ninja run takes the build servers' engine lock
  (`/data2/airos/locks/webkit-build.lock`, as airos-ci's engine builds do;
  `SUMMIT_BUILD_LOCK=` to skip): an Android build's ThinLTO link (~30 GB)
  beside an air/OS engine build ran the server out of memory twice on
  3 Dec 2026.
- `stage-engine.py` copies only the libraries the engine needs (the NEEDED
  closure of the engine, the injected bundle, the GIO TLS module and the
  GStreamer plugins Summit uses), not everything cerbero built. It renames
  versioned sonames (`libfoo.so.1` → `libfoo_1.so`), as Android installs only
  `lib*.so` files. It also stages Cerbero's zlib as `libZ.so` and updates
  the engine and plugin references to it. Otherwise Android can satisfy
  those references with an already loaded system `libz.so` (#508).
  The app's build (`checkNativeLibraries`) and `check-hardening.py` refuse
  a library that asks for the system's copy (#1141).
  Direct HLS and DASH use the `hls` and `dash` plugins with playbin (#699).
  WebKit disables adaptivedemux2 because it handles network requests itself.
  The Android MediaCodec plugin accepts raw AAC and codec data. The
  aacparse patch prefers that format even when decodebin has yet to
  choose a decoder (#703). Without it, the video can start without audio.
  Passing ADTS packets straight from MPEG-TS to the API 36 AAC decoder
  produced no audio frames and stopped video playback as well. Rebuild
  dependencies and restage both ABIs after changing the Cerbero recipe.
  See the [direct streaming test](streaming-media.md#direct-streaming-test).
  Web Audio uses the GStreamer `gio` plugin for `giostreamsrc` (#598).
  Summit's build requires it in both ABIs. A prebuilt SDK missing it
  produces a warning and `decodeAudioData()` can remain pending.
  Re-run staging for **each** ABI when upgrading an older checkout. It now
  generates `GStreamerPlugins.inc` alongside the imported libraries (#477).
  APKs and Play splits install the GIO TLS module, GStreamer plugins and
  injected bundle under Android's `nativeLibraryDir`. Each process opens
  the TLS module directly. Web processes load only the staged plugin names
  and ignore the disk registry, including the one written by earlier builds.
  The inspector's `inspector.gresource` remains a data asset. The first
  start after an upgrade removes the old writable plugin copies and registry.
  This change leaves the web service UID and access to app data unchanged.
  `--sysroot` stages from a WPE Android prebuilt package
  instead, which helps when working on the app without an engine build.

Changes to `tools/android/cerbero-hardening.config` trigger a one-time
rebuild of each ABI's dependencies. The engine build also checks its
cached branch protection flags before reusing a build directory. See
[compiler hardening](hardening.md#allocator-and-compiler-hardening-457-458)
for the arm64 interpreter exception and release APK checks.

A changed recipe or patch in `tools/android/cerbero-recipes` is rebuilt by
itself: cerbero compares a checksum of both. The engine needs the last patch
of `gst-plugins-bad-1.0` (#811), so `build-deps.sh` and `check-hardening.py`
stop a build whose MediaCodec plugin lacks it. They look for a text that only
this patch has; when a later patch becomes necessary, change it in both.

### Android page and media checks

Run `ANDROID_SERIAL=emulator-5554 tools/android/test-page-input.py` on a
disposable emulator with Summit installed, the screen unlocked and pull to
reload enabled. It uses adb reverse and opens local pages. Use `--test back`
to submit GET and POST forms across sites and press Back. The cached page
must return at its original width, scale and scroll position (#1379).
Use `--test pull` for the thirteen gesture and form cases or `--test call`
for the loopback calls. The call test sends a canvas, checks the negotiated
codec and frame counts with `getStats()`, and samples the decoded colour
at six sizes per call (#811, #1028). No camera permission or signalling
service is needed.

A tap's `click` carries the finger's pointer (`pointerType` "touch" and the
same `pointerId` as its `pointerdown`), and `navigator.maxTouchPoints` is 5,
as in Chrome. Before, the click was the mouse's, without a press of its own:
what a script makes. `--test tap` checks it in a frame of another site, where
"Verify you are human" boxes are.

For manual camera checks, serve `tests/fixtures/android-file-input.html`.
Check direct photo and video capture, mixed media choices, a PDF field,
permission refusal, cancellation, reuse and cleanup on closing the tab.
The page reports each change or cancellation and the received file size.

### Buttons of Summit's own pages

`ANDROID_SERIAL=emulator-5554 tools/android/test-own-pages.py APK` presses
every button and link on the pages that Summit makes itself (off-the-record
question, error pages, HTTPS-Only, blocked page, Reader view, extension
stores' offer, onion and Tor pages, start page) and checks that something
behind each happened. It works with release packages too. It installs the APK
anew, which deletes the app's data, so it accepts only emulators; see its head
for what it needs. Run it before a package is published: a rule for links that
comes before Summit's own addresses stops such buttons without any error
(#815).

### Android networking tests

After building the x86_64 dependencies, start an x86_64 emulator and run
`ANDROID_SERIAL=emulator-5554 tools/android/test-network.sh` with its serial.
The script needs adb, OpenSSL, Node.js and pkg-config. It uses the NDK from
Cerbero and maps local servers to emulator ports 18922–18929. It checks the following
behaviour in the same shared libraries the APK packages.

- Giving up one of three requests awaiting a shared server sign-in leaves
  the other two able to use one answer (#1269).
- Host-only cookies on a public suffix such as httpbin.org survive a cookie
  database reopen and stay confined to that host (#574).
- Replacing a cookie records a new write time. Reopening the database
  preserves those times, and removing a cookie leaves the same name on a
  different path alone (#541).
- An asynchronous HTTP/2 connection on its owning context shares one GLib
  source between socket reads and the idle deadline (#573). The test uses a
  two-second timeout for the reuse and expiry checks. Summit keeps 115 seconds.
- A local CA exercises OCSP stapling, must-staple, delivery of TLS SCTs and
  explicit TLS 1.2 and 1.3 session copies with the global cache disabled (#557).

To check `navigator.onLine` and the offline and online events (#1338), install
the x86_64 APK on a disposable emulator with Wi-Fi and mobile data enabled
and airplane mode off. Run `ANDROID_SERIAL=emulator-5554 tools/android/test-online.py`
with its serial. The test restarts Summit, switches the radios off and on,
and checks a loopback page both across a disconnect and on an offline start.

### One command, and CI

`tools/android/ci-build-apk.sh [OUT_DIR] [ABI...]` does all of the above from a
checkout: the engine tree (`tools/prepare-webkit.py`, unless
`SUMMIT_ENGINE_SOURCE` names one), the dependencies, the engine per ABI (PGO
with `SUMMIT_ANDROID_PGO_PROFILE`), staging, and the debug and unsigned release
APKs into OUT_DIR with `build-info.txt`. `.github/workflows/android.yml` runs it
by hand (workflow_dispatch) on the self-hosted runner labelled `airos-android`
(`airos-summit-summit`, on the build server airos-summit.local, as the
`ghrunner` user; until 1 Dec 2026 `airos-build-summit` on the main server,
which ran short of memory): the SDK from `SUMMIT_ANDROID_SDK_DIR`
(`/data2/android`, group `airos`) and a build root of its own
(`/data3/airos/summit-android-ci`) so CI never shares cerbero prefixes with a
developer's tree. When the pinned WebKit revision differs from the last run's,
as between a merge branch and main, the script clears both engine builds too.
First green run: 30 Nov 2026 (46291963341; dependencies
12 min, then both engines and the four APKs). It runs nightly at 18:30 UTC
and by hand. Developers' engine builds also run on .97
(`/data3/airos/summit-android/kit/remote-engine.sh ARCH`: the same paths
there, the installed engine copied back for staging), and so do the
emulators for WPT runs.

**Signing** (#482). Two keys, in jobs of their own (`sign` and `sideload` in
`.github/workflows/android.yml`) that get only the finished files the build
job uploaded; nothing the build runs (cerbero, Gradle plugins, the engine's
build) runs in them. `tools/android/ci-sign.sh` uses the build tools version
it is told (36.0.0), never "the newest" of a shared SDK.

- **The app bundle** (`summit-release.aab`, what the Play store takes) is
  signed with Summit's **upload key** (`ci-sign.sh bundle`, jarsigner) on a
  fresh GitHub-hosted runner, the only job that sees the repository's secrets
  `SUMMIT_UPLOAD_KEYSTORE` (PKCS12, base64), `SUMMIT_UPLOAD_KEYSTORE_PASSWORD`,
  `SUMMIT_UPLOAD_KEY_ALIAS` and `SUMMIT_UPLOAD_KEY_PASSWORD`. Enroll the app in
  Play App Signing: Google keeps the app signing key, and this key only proves
  an upload is ours (a lost upload key can be reset). It was made on 30 Nov
  2026 (CN=Summit Browser, O=air/OS, RSA 4096, valid to 2054, certificate
  SHA-256 `f363ff5b…79a009`). A copy of the keystore is in
  `/data3/airos/summit-android/signing/` on the developers' machine
  (192.168.1.200, mode 700), not on the build server.
- **The APKs published on `latest-android`** (side-loading) are signed with
  the **side-load key** (`ci-sign.sh sideload`: zipalign `-P 16`, which Play
  requires of apps for Android 15 and later, then apksigner, APK Signature
  Scheme v3 only, as minSdk is 33) in the `sideload` job on the build server,
  airos-summit (192.168.1.93), which keeps it in the key store
  **`/data2/signing/`** (owned by `ghrunner`, the runner's user, mode 0700;
  its `README` lists every key there): `summit-sideload.p12` (PKCS12, alias
  `sideload`, RSA 4096, CN=Summit Browser, O=air/OS, valid to 2054,
  certificate SHA-256 `a8829573…f8e458`), `summit-sideload.pass` (its
  password) and `summit-sideload.lineage`. The lineage is a v3 key rotation,
  made once on 12 Dec 2026 and signed by the upload key: the APKs published
  before carry the upload key, and the lineage lets those installs take
  updates signed by the side-load key (checked on the API 33 emulator:
  an install from the published APK updated to one signed this way; one
  signed by the side-load key without the lineage was refused, and so was
  the old upload-key APK over the updated install). Signing needs only the
  side-load key and the lineage, not the upload key. `ci-sign.sh` checks
  each APK's certificate and lineage before it is published. The job also
  publishes the release, with `SHA256SUMS` signed by Summit's release key
  (`SHA256SUMS.minisig`, docs/updates.md › Signed releases).
- The owner chose (11 Dec 2026) to keep these keys on the CI server rather
  than offline. A stolen GitHub token cannot sign an APK; anything that runs
  as the runner's user on airos-summit, or root there, can read the key.
  **Backup:** copy `/data2/signing` offline once (encrypted): losing
  `summit-sideload.p12` means side-loaded installs can never update again.
  **Changing the side-load key:** extend the lineage, signed by the current
  key (`apksigner rotate --in summit-sideload.lineage --out NEW.lineage
  --old-signer --ks summit-sideload.p12 … --new-signer --ks NEW.p12`), and
  update the certificate `ci-sign.sh` expects.

**Local builds and a side-loaded install.** Android updates an app only
with an APK whose signer it accepts. A phone that has a CI APK signed with
the side-load key (any published build from #482 on) takes no APK signed
only with the upload key: a local build signed that way (the developers' kit,
e.g. `poco-sign-install.sh`) fails with `INSTALL_FAILED_UPDATE_INCOMPATIBLE`,
and installing it needs an uninstall, which wipes the profile. (An install
from an upload-key APK still takes side-load-signed ones: that is the
lineage.) To put a local build over a side-loaded install, sign it with the
side-load key:

- **Recommended:** `tools/android/sideload-sign.sh app-arm64-v8a-sideload-unsigned.apk`
  from any machine with ssh and sudo on airos-summit. The APK goes to the
  server, `ci-sign.sh sideload` signs it there as `ghrunner` (the key and
  lineage never leave `/data2/signing`; the same checks as CI), and
  `…-sideload.apk` comes back for `adb install -r`.
- On airos-summit itself: `sudo -u ghrunner apksigner sign --ks /data2/signing/summit-sideload.p12 --ks-key-alias sideload --ks-pass file:/data2/signing/summit-sideload.pass --lineage /data2/signing/summit-sideload.lineage --rotation-min-sdk-version 33 --v1-signing-enabled false --v2-signing-enabled false --out signed.apk aligned.apk`
  (after `zipalign -P 16 -f 4`; build tools 36.0.0 and the JDK in
  `/data2/android`).

Local builds have version code 1, below CI's, and Android refuses a release
build with a lower version code: build with `SUMMIT_ANDROID_VERSION_CODE` set
above the installed one (CI's is the commit's Unix time in minutes; see
Published builds).

Play installs and side-loaded installs cannot update each other: Play
re-signs with Google's app signing key. The build job has read-only
repository access. Actions are pinned by commit. The workflow passes inputs
to the scripts through `env:` and reads architecture names into Bash arrays.

When updating `airos-works/airos-ci`, review the change from the previous
pin and replace its full commit ID in `.github/workflows/{airos,android,linux,windows,library-watch}.yml`
together. The reusable air/OS workflow fetches the scripts at its own
commit. The website jobs and library inventory use the same revision.
`python3 tests/test_build_inputs.py`, also one of the unit tests, checks the
pins, the mailbox format of the Cerbero patches and that each recipe lists
every patch in its folder: Cerbero applies only the listed ones. Generate those patches with `git format-patch`
so both Cerbero's `git am` and the Linux build can apply them.

**Gradle dependencies are verified** (#482): `android/gradle/verification-metadata.xml`
holds the SHA-256 of every plugin and library the build resolves (about 400
components), and Gradle refuses one that does not match. No JDK is downloaded
(`org.gradle.java.installations.auto-download=false`; the foojay toolchain
resolver is gone and Kotlin targets Java 17 bytecode with the JDK that runs
Gradle). After changing a dependency or plugin version, regenerate the file
where the Android build runs (the SDK on .97) and review the diff:

    cd android && ./gradlew --write-verification-metadata sha256 \
        :app:assembleSideload :app:bundleRelease :app:assembleDebug

(A full build: tasks that do not run do not resolve their dependencies.)

**Published builds.** A build of `main` is published by
`tools/android/ci-publish.sh` to the rolling GitHub release `latest-android`
(recreated each time, tag on the built commit): the universal APK (every ABI,
`-Psummit.universalApk=true`, made only by CI), the per-ABI APKs and the app
bundle, named after the version (`summit-0.1.0.git20261205.0100-universal.apk`),
with their SHA-256 in the notes, and a "Latest Android build" section in the
README. CI numbers each build from its commit as the Haiku packages are:
`versionName` 0.1.0.git<commit date, UTC> and `versionCode` the commit's Unix
time in minutes (`SUMMIT_ANDROID_VERSION_NAME`/`_CODE`; local builds stay 1 and
0.1.0), so every published APK installs over the one before. The workflow then
brings summitbrowser.works' download page up to it (airos-ci
`summit/update-website.sh` with `WEBSITE_RELEASE=latest-android`, the deploy
key `SUMMIT_WEBSITE_DEPLOY_KEY`). A scheduled run of a commit already
published builds nothing. The published APKs carry the side-load key (above),
not Play's app signing key, so one installed from them and one from the Play
store cannot update each other.

### Release builds

`./gradlew :app:assembleSideload` makes `app-<abi>-sideload-unsigned.apk`
with release optimization and Android's install permission. CI signs and
publishes these APKs under the existing release names. The Play bundle
comes from `:app:bundleRelease`. The `release` and `debug` variants omit
the install permission and the installer callback.

For tests, sign the APK with the debug key so that it replaces a
debug install: `zipalign -p 4` then `apksigner sign --ks ~/.android/debug.keystore
--ks-pass pass:android`. Measure CPU, battery and speed with release builds: a
debug APK runs the Compose UI largely in ART's interpreter (a browsing session
took about 10 % more CPU). Debug builds are needed for WebDriver
(`AutomationActivity`) and `files/summit.env`.

### Profile-guided optimization (arm64)

Like air/OS's engine (GCC PGO), the phone engine is built from a profile of
Speedometer 3.1 and everyday pages:

```sh
SUMMIT_ANDROID_PGO=generate SUMMIT_ENGINE_BUILD_DIR=$SUMMIT_ANDROID_ROOT/build/engine-arm64-pgogen \
    tools/android/build-engine.sh arm64 install          # instrumented engine
tools/android/stage-engine.py arm64 && (cd android && ./gradlew :app:assembleDebug)
# Install the debug APK on the training phone. Use a separate app ID or test device.
ANDROID_SERIAL=DEVICE tools/android/record-profile.py training --package works.airos.summit \
    --speedometer .cache/speedometer-3.1 \
    --llvm-profdata "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-profdata"
SUMMIT_ANDROID_PGO=use:training/summit.profdata tools/android/build-engine.sh arm64 install
```

Use a new output folder and keep the phone unlocked. The recorder stops
the selected app, runs two full Speedometer passes and scrolls the six
sites in `tools/pgo/workload.json`. It uses the shared benchmark server
over adb reverse. It refuses to overwrite an existing `files/summit.env`.
Only complete counter files are merged. `tools/pgo/check-capture.py`
checks for web, network and UI activity before the profile is accepted.
Keep the unmerged counters and benchmark results for diagnosis.

To measure drift, run `tools/pgo/check-fit.py` on the optimized arm64
build directory with `--llvm-profdata` and `--llvm-nm` from the same NDK.
It recompiles a sample of translation units. See [profile checks](pgo.md).
Compare optimized builds on the same engine revision in alternating
runs on one phone. Scores from the instrumented build include the cost of
collecting counts.

Android ends app processes without running exit handlers, so each process of
the instrumented engine writes its counters itself every 10 seconds
(`files/pgo/<pid>.profraw` by default, `files/pgo-PORT/<pid>.profraw`
with the recorder, in `WTF::initialize`). The targets of indirect calls
are profiled, so the optimized engine calls the hot targets of indirect and
virtual calls directly (after a check) and can inline them; memcpy/memset
sizes are not (`-pgo-instr-memop=false`). With every value profiled and
JSC's eight GC markers, the helpers and the main thread once looped in the
profiling runtime; with sizes off and one marker, Speedometer completes (at
about 6). The 3 Dec 2026 profile (`summit-android-arm64-20261203.profdata`
on the build server, CI's `SUMMIT_ANDROID_PGO_PROFILE`; two Speedometer
runs and six scrolled sites, `kit/vp-train.sh`) scored 11.98 against 11.49
for the 29 Nov one without indirect-call data, five alternating rounds,
every run ahead (#308). The 13 Dec 2026 profile
(`summit-android-arm64-20261213.profdata`) was trained after the
content blocker's host and word tables changed the interpreter
(`DFABytecodeInterpreter::interpret`) and the blocker's paths, which the 3
Dec one no longer matched. It was trained on the POCO C95 Pro with a release
APK signed with its own key and made debuggable for that build only
(`isDebuggable = true`), so `run-as` could collect the counters without
losing the phone's data, and with two blocker-heavy news sites added to the
six. Speedometer 3.1 on the POCO: 3.77 and 3.81 against 3.12, 3.18 and 3.20
with the 3 Dec profile, runs alternated, same engine source.

CI now uses `summit-android-arm64-20261227.profdata` (#973). On the POCO
C95 Pro the recorder captured two Speedometer 3.1 runs and six sites.
The 13 complete snapshots included the web, network and UI processes.
In three alternating pairs on the same phone with a local copy of the
benchmark, the new profile scored 3.72, 3.73 and 3.73 against
3.44, 3.35 and 3.31 with the 13 December profile. The mean rose from
3.37 to 3.73 (10.6 %). Both engines were clean Release builds from the
same source with ThinLTO. Only WebKit and its matching injected bundle
differed between the debug APKs.

Ninja does not track the profile's contents. A new
profile needs a new file name, so the flags change and everything is
recompiled. A change of `SUMMIT_ANDROID_PGO` (including leaving it out)
reconfigures the build directory. Use the NDK's `llvm-profdata` (cerbero's `android-ndk-29`), whose
profile format matches the compiler's.

## The app

- **Package** `works.airos.summit`, minSdk 33 (Android 13), targetSdk 36
  (Google Play's requirement since 31 August 2026), compileSdk 37.1. Native
  code is built for 16 KB pages, which Google Play requires. Checked on the
  release APK of 30 Nov 2026: `aapt2 dump badging` gives targetSdkVersion 36,
  and all 77 native libraries have 16 KB-aligned LOAD segments (`llvm-readelf -lW`).
- The **process manager** in wpeview starts private services for
  web content (`:WPEWebProcessN`), networking (`:WPENetworkProcessN`) and
  the optional GPU process (`:WPEGPUProcessN`). The GPU service loads
  the media plugins only for [isolated renderers](#isolated-renderers). Three
  slots allow a new GPU process to start while Android finishes stopping
  the previous one. The release checks verify the private services and
  native entry points on each ABI. By default the services share the
  app's UID (#477).
- **Window sizes**: phones get the address field at the top and Back,
  Forward, Share, Bookmarks, Tabs and the ⋮ menu at the bottom (as on air/OS
  Mobile). **Share** opens Android's share sheet directly with the page's
  address (#529, by the rule of all copied addresses, #822). The **⋮ menu** is laid out like Firefox's. It starts
  with tiles for Bookmarks, History, Downloads and saved
  Sign-ins. Cards follow for this page (bookmark, Find on Page, Translate, a
  Desktop Site switch, and **More** for Add to Reading List, Copy Address,
  Block Element…, off-the-record visits and a new Tor connection), for new
  tabs (private, container, Tor), for Extensions (the extensions' toolbar
  actions, then Manage Extensions) and Settings, and for Close Tab and Quit.
  Phones get it as a sheet from the bottom; wide windows get a panel under
  the toolbar's ⋮, next to its Share button.
  Long pressing a link opens a draggable Material sheet with its text,
  address and grouped actions. Panels follow the back gesture and keep
  their state if it is cancelled. The header arrow goes back. At 840 dp
  and above Settings keeps its list beside the detail pane, with separate
  controls to close Settings and go back from the detail (#1050).
  Android 16 emulator screenshots show the link menu on a phone
  ([light](screenshots/android-link-light.png), [dark at 200%](screenshots/android-link-dark.png)),
  Settings on a tablet ([light](screenshots/android-settings-light.png),
  [dark at 200%](screenshots/android-settings-dark.png)), and
  [TalkBack focus](screenshots/android-settings-talkback.png) in Settings.
  **Find on Page** has a bar at the bottom, for the page it was opened on:
  another tab or the next page closes it and takes the highlights away.
  Escape closes it too, and Ctrl+F selects its text again (#1328).
  Windows 600 dp and wider (tablets, unfolded foldables, desktop mode) get one
  toolbar with a row of tabs under it by default. **Settings › Tabs and appearance ›
  Vertical tabs** puts the tabs beside the page at these widths, laid out as
  on air/OS and Linux: a header with the sidebar toggle, New tab and All tabs
  (a menu of every tab), then pinned tabs as icon tiles, the Bookmarks Bar
  folder's bookmarks (**Settings › Tabs and appearance › Bookmarks bar**; a folder
  opens as a menu, a long press opens a bookmark in a new tab), a divider and
  the other tabs. A long press on a tab opens its menu. Drag the
  handle on the sidebar's edge to resize it (150-480 dp, at most half the
  window); dragging it under 120 dp collapses it to icons and dragging a
  collapsed one past that expands it. The width and the collapsed state are the
  profile's (`verticalTabsWidth`, `verticalTabsCollapsed`), shared with the
  other front ends. The activity handles size, density
  and posture changes itself, so folding, rotating and resizing keep the
  pages.
- **Tabs**: each tab owns an engine page (`WebPage`); the window's one
  `WebView` shows the selected one. A grid switcher with Tabs | Private
  segments, swipe or ✕ to close, Close All, and pictures of the pages.
  When a picture is unavailable the card shows the site and page title.
  A long press and drag moves a tab in the grid, the tablet's row of tabs and
  the vertical tabs (`TabReorder.kt`, used by all three): it takes a
  neighbour's place once past half of it, scrolls the tabs when held over
  their edge, and stays among the pinned tabs or among the others. Lifting the
  finger without a drag opens the tab's menu instead. TalkBack has the menu
  and a move each way as actions.
  Reduce motion in Tabs and appearance turns off panel transitions, tab
  rearrangement animations and the spring back after a short swipe.
  Links with `target=_blank` and `window.open` open a tab next to the page;
  Back on its first page closes it and returns to the opener. Private tabs
  use an ephemeral engine context that is destroyed with the last private
  tab.
- **Tab names and icons** (#712). **Rename tab…** and **Change tab icon…**
  are in each tab's menu (⋮ on a card, a long press on the tablet's tabs).
  The rules are the shared ones ([tabs and links](tabs-and-links.md)).
  Typing the name in the address field finds the tab. Undo and Ctrl+Shift+T
  bring the name back; private tabs' names are never saved.
- **The camera for a page's file field** (#1005, `CameraFiles.kt`). A field that takes JPEG pictures or MP4 videos asks:
  Take Photo, Record Video or Choose File. Android's question about the camera comes when it is chosen, and after a
  refusal the files are still there. The camera app writes into a file that belongs to the tab: it is not in the
  gallery, and goes when the tab closes. A field with `capture` for one of the two opens the camera at once.
- **Print or Save as PDF…** (#940, `Printing.kt`) in the page menu under More, Ctrl+P, `window.print()` and
  `tabs.print()` of extensions open Android's print dialog, which has Save as PDF as one of its printers. The engine lays
  the page or frame out for the paper chosen there (`webkit_summit_web_view_print_to_pdf`, as on Linux), with margins of
  half an inch or more where the printer needs it, and without the page's backgrounds. Text stays text. Summit keeps the
  document in memory only; Android's print service has a copy until the job is done, and calls a private tab's
  "Private page". A page that goes on asking after the dialog is closed gets it again only after two quiet seconds.
- **Keys that a page gets first** (#1224): with a hardware keyboard, a page in focus gets Ctrl+F, Ctrl+G, Ctrl+P, Ctrl+R
  and the zoom keys, and keeps those it uses. Summit's command runs when the page leaves the key alone, does not answer within a
  second or has no process any more (`browser/PageKeys.kt`). The menu has Find, Reload and zoom on every page. New,
  private and closed tabs, the address and the keys that switch tabs are Summit's on every page. With an engine that
  does not tell whether a page used a key, Summit's commands come first.
- **Back and Forward** held (or a mouse's other button, or the keyboard's menu
  key, Shift+F10 or Alt+Down on them, or Alt+Shift+Left and Right anywhere)
  list the pages there, the nearest first
  (#829). Icons are the ones the tab has shown since Summit started.
- **Home screen** (#951, `HomeScreen.kt`). A long press on Summit's icon
  offers New Tab, New Private Tab and Search; there are a search field for the
  Home screen and a Quick Settings tile, too. **Add to Home Screen…**, in the
  page menu under More, keeps the page there under the name the person gives
  it, with the site's icon; not from private and Tor tabs. It opens as a tab.
  A site whose web app manifest asks for a window of its own can have one
  (`WebApps.kt`, `WebAppActivity`): its icon then opens the app with a short
  toolbar, as an entry of its own among the recent apps, with the sign-ins of
  the tab it was added from. Its tab is in no list of tabs and not in the saved
  session, and closes with the window. There is one view for pages, which the
  window in front takes over (`Browser.attach`); of two windows side by side
  only the one used last shows its page.
- **View Page Source** (#951), in the same place, shows the document as the
  server sent it (`WebPage.getSource`), without loading it again. It is kept
  nowhere.
- **Selected text** (#951) can be translated, on the device and with the
  language files of pages (`PageTranslation.translateSelected`, not in Tor
  tabs), and read aloud (`Speech.kt`). The voice speaks the language that the
  page gives the text (`lang`), else the one that is detected (#1125);
  Android's own choice of voice stays where it speaks that language. A
  language without a voice is asked about once, with the way to Android's
  voice settings. Private and Tor tabs use only a voice that needs no
  connection.
- **Bookmarks and folders** (#941, `BookmarkEdit.kt`, `BookmarkViews.kt`).
  The star, or Ctrl+D, keeps a page in Other Bookmarks; on a page that is
  kept it opens the bookmark: name, address, folder, Delete. The Library
  shows the folders as they are in the profile (`core/Bookmarks.h`), so also
  those that come by Sync: Other Bookmarks at the top, the Bookmarks Bar as
  its first row. ⋮ on a row edits, moves it one place up or down, or deletes
  it; Undo puts it back where it was, a folder with all in it. A search looks
  through every folder.
- **Zoom** (#950), in the page's menu and with Ctrl and +, - or 0: the shared
  steps, kept for the site in `profile.json` (`siteZoom`) as on the desktops
  ([private windows, zoom](browser-privacy.md#zoom)). It zooms the whole page
  and lays it out again, unlike the pinch, and goes on top of Android's font
  size. A private or Tor tab's zoom is its own and is not saved.
- **Smallest text size** (#950), in Settings › Tabs and appearance: text
  smaller than that is drawn at it (`minimumFontSize`). Tor tabs keep the
  page's sizes, which are part of what a site could tell visitors apart by.
- **Compatibility mode for this site** (#628, #950) is in the shield's panel;
  what it turns off is the same as elsewhere
  ([content blocker](content-blocker.md#compatibility-mode-628)).
- **Keys** (#950): Ctrl+D adds a bookmark, Ctrl+H shows the history, Ctrl+J
  the downloads. Meta+/ lists all of them.
- **Ctrl+Enter and Alt+Enter** in the address field (#824): see
  [the browser's interface](browser-ui.md).
- **Swipe the toolbar** (#1374). A sideways swipe over the toolbar at the top
  shows the next or the previous tab of the list; its name comes in from the
  side. It stays in the space, among private tabs when one is shown, and does
  nothing while private tabs are locked. Screen readers have *Next tab* and
  *Previous tab* as actions of the tabs button.
- **An arrow on a suggestion** (#1374) puts its address or search into the
  field to go on typing. Commands and open tabs have none.
- **Search with Summit** (#1374) in the menu of text selected in another app
  opens a tab with the search, or with the address if the text is one.
- **A link from a pinned tab to another site** (#1358) opens in a preview over
  it, so the pinned page stays. Links within the site, forms, scripts and
  redirects stay in the tab
  ([the rule](browser-ui.md#pinned-tabs-tab-clean-up-and-link-preview-632-633-645)).
- **Saving fails** (#837), for example as the storage is full: the shared
  `ProfileWriter` tries again by itself, and a short message says so once, and
  once more when the changes are saved.
- **Recently closed** (#818), at the top of History and in the tab list's menu:
  the last 25 closes, with their pin, group and container. Tabs closed in one
  go are one entry, which comes back whole or one tab at a time. A group with
  the same name and color that is open takes its tab back. Private and Tor
  tabs are never in it, and extensions do not see the tabs of containers there.
- **Archived tabs** (#741). *Archive tabs not used for* in Settings › Tabs
  and appearance (off, 8 hours to 30 days) closes tabs by the shared rules
  ([tab discarding](tab-discarding.md)); pinned, playing and private tabs and
  tabs of a container with its own history stay. One of another container opens
  in it again. A space can have a time of its own (#1361): **Archive
  unused tabs** in its **Space options**. It goes with the space to the
  other devices. The message offers Undo, and the last
  2000 are in **Archived tabs**, there and at the top of History (#1355): by
  day, with a search of titles, addresses and spaces. One opens again in its
  space when that is still there. Summit looks when it
  starts, when it comes back and at the time the next one is due.
- **Go to a page that is already open** (#731, off), in the same place. It
  acts on links followed in pages (`WPEResourceRequest.isLinkClick`), those
  that would open a tab of their own too, and on addresses from other apps.
  *Open in new tab* still opens a copy.
- **Suggestions** (#1365). Press and hold a page in the address field's list, or
  select it and press Shift+Delete on a keyboard: **Remove from history**, and
  **Never suggest** its site. Its pages stay in the history and bookmarks, and
  Settings › Search engine › **Sites never suggested** has the list. Private
  and Tor tabs do not offer it: it would write a site down.
- **Defaults for every site** (#730), at the top of Settings › Site
  permissions: *Block requests to send notifications* (sites already allowed
  keep their answer), autoplay (a site's own answer, which sync can bring,
  goes before it), and the muted sites. **Mute site** in a tab's
  menu silences every tab of the site, after a restart too; muted from a
  private tab it lasts until the private tabs close and is never saved.
- **Start page** (#741). A new tab shows favorites (the Bookmarks Bar
  folder), often visited sites, the reading list, archived tabs and the
  privacy report. **Edit start page** changes the order and hides parts
  (Android's own setting `startPage`). The interface draws it (`StartPage.kt`):
  no page loads for it. Often visited sites are the profile's own history of
  30 days, recent visits counting more (`core/FrequentSites.h`); nothing is
  asked of the network, and a tile's icon comes from an open tab of the site
  or is its first letter. Private and Tor tabs do not have it.
- **Tab groups** (#741). **Add to group…** in a tab's menu makes a group with
  a name, suggested from its tabs, and a color. The tab switcher shows a group
  as one card with its tabs in small; a tap opens it, and its menu edits it,
  adds a tab, unloads its tabs, ungroups or closes it. Tablets mark a group's
  tabs with its color and name in the row of tabs. Groups are saved with the
  session (`TabGroups.kt`).
- **Tidy tabs** (#723), in the tab switcher's menu, a tab's menu and the
  address field's commands: loose tabs of one site become a group
  ([rules](tabs-and-links.md#tidy-tabs)), with Undo.
- **Commands in the address field** (#631): a word such as "history", "capture"
  or "privacy settings" lists the command (`AddressCommands.kt` has those this
  app knows).
- **Site search and engines of your own** (#721): type a site's address or an
  engine's keyword and choose **Search …** under the field (Tab on a keyboard);
  the engines are in Settings › Search engine and home page, and **Add Search
  Engine** as a command takes the page's own.
  ([more](browser-ui.md#site-search-and-engines-of-your-own-721))
- **Stop and Reload before the first page** (#821). A new tab that is stopped
  before its first page came keeps the address, and Reload asks for it again.
- **The address field remembers** where a typed site leads and offers an e-mail
  address's site (#722). *Go to an open tab first* in Settings makes Enter show
  the tab that has the page. Private and Tor tabs leave nothing behind.
- **Link rules** (#715), in Settings › Links: where links from other apps
  open, by site, pattern, text or the app's package name (the one Android
  names, not the sender's own claim), and what happens with all others.
  A rule can also cover links in pages to another site. A phone has a new
  tab, a private tab and the containers; a rule for a window, a space or
  another profile made on a computer is kept and does nothing here. Rewrites
  open a site under another host. **Test a link** says what an address
  would do. The rules are the shared ones, `LinkRules.kt` only asks them.
- **Capture page** (#711), in the menu under More: what is seen, or the whole
  page, to share, copy or save in Pictures. The engine paints the whole
  document as one picture, so it ends at 40 million pixels or 32,000 rows;
  Summit then asks whether to take the first part. The picture goes to
  other apps from memory (`browser/SharedFiles.kt`), so a private tab's is not
  written to storage unless saved.
- **Pages**: permission prompts (location, notifications) remembered per
  site in the profile, Android runtime permissions asked for when a site is
  allowed, web notifications as Android notifications, downloads into the
  shared Downloads collection, fullscreen with the system bars hidden (the
  page is back at its scroll place, with the toolbars, afterwards; #668), error
  pages, and a page for a web process that ended.
- **Downloads**. Tap **View** when a page starts downloading a file, or
  **⋮ › Downloads**. The badge counts transfers in the current browsing
  mode. The pane shows bytes received and, when the server supplies a
  length, the total and percentage. Cancel stops a running transfer.
  Saving copies the file to shared storage in the background. Completed,
  cancelled and failed rows stay, the last 100 also after a restart, until
  **Clear list** or the clearing of browsing data (#950, `downloads.json` as
  on the desktops); the files stay. A file that is gone says so. One that ran
  when Summit ended is listed as stopped: the engine cannot continue it.
  Private rows are visible only in unlocked private tabs, disappear when the
  last private tab closes and are never written. Files already saved remain in **Open Android Downloads**.
  Extension-initiated downloads appear once the extension publishes the file.
  A download goes on when the person leaves Summit: Android would take the
  network from it within seconds, so a foreground service (`Transfers.kt`)
  runs with a notification, with the progress and Cancel, until the last one
  is done or Summit is in front again. It holds the device awake meanwhile.
  For private and Tor tabs the notification names no file and is not on the
  lock screen. Android allows such a service six hours a day; then, or when
  the connection breaks, the download is listed as failed and **Try Again**
  gets it from the start. The first download that takes longer than two
  seconds asks for permission for notifications, once; without it the
  download goes on, and Android lists Summit among the active apps.
- **The place of downloads** (#954). Settings › Downloads has the folder, chosen
  in Android's picker and kept on this device only, and **Ask where to save each
  file**, which opens the picker before a download begins; Cancel there cancels
  it. A folder that is gone or refuses the file is said, and the file goes to
  the shared Downloads.
- **What a page plays** (#828, `SystemMedia.kt`) shows in Android's media
  controls: the notification, the lock screen and a headset's keys, for the tab
  that began to play last. The sound goes on after Summit was left, with a
  foreground service (`PlaybackService`, type `mediaPlayback`); paused, the
  notification can be swiped away. Sounds under five seconds, a frame of another
  site and Web Audio have no controls. Private and Tor tabs say "Summit is
  playing" and nothing of the page. The engine exposes the page's Media Session
  title, artist and picture to Summit. Next and Previous appear when the page
  handles them. Android receives the image loaded by WebKit and makes no
  request of its own for the artwork.
- **A form is not sent again without a question** (#912, `FormResends.kt`; the
  rule is in [Tabs, links and questions](tabs-and-links.md)). The engine's
  decision is kept while "Send the form again?" is open
  (`WebPageClient.onFormResend`), so a yes sends what was sent before.
- **After a crash** of Summit itself (#956, `CrashReports.kt`) the next start
  shows a report and asks whether to open GitHub's form with it. For native
  code it is read from what Android keeps of an app's last exits: the signal
  and each code address as a library's name and distance. An exception in
  Kotlin or Java leaves a note with its class and places, not its message. It
  is asked about once, not over a private tab; Settings › Security switches it
  off. A page's process that ends has its own page in the tab, and no report.
- **Settings**. Search by category or by a control such as “secure DNS”.
  Back returns to the filtered list. Done applies the settings and returns
  to browsing.
- **Bangs** (#624, #694). `!w einstein` in the address field opens the site's
  own search from the list Summit carries (`resources/bangs/bangs.tsv` in the
  assets); typing `!g` suggests bangs, and choosing one leaves it in the field
  for the query. Settings › Search engine and home page turns bangs, or only
  those of AI services, off, and sets another engine for private tabs. A
  bookmark keyword comes first. See [Bangs](bangs.md).
- **Links to share** (#644, #694). A selection's bar has *Copy link with
  highlight*, a link that opens the page at the passage. The page menu's
  *More* has *Copy as Markdown* beside *Copy Address*. See
  [Copy Address, Copy as Markdown, Copy Link with Highlight](link-and-network-privacy.md).
- **Reader view** (#639, #694). The article button in the address field shows
  an article alone; the button or Back returns to the page. *Always use
  Reader on this site* is in the shield. **Reader
  Appearance…** in the menu, and in Settings › Tabs and appearance, has colors,
  font, text size and width (#1366); open articles change at once. See [Reader
  mode](reader-mode.md).
- **A site's own settings** (#639, #694). The shield's *Advanced* section has
  web fonts, the user agent and Reader view beside the blocking level, in
  normal tabs. Settings › Trackers and ads has web fonts for every site.
  The page menu's *Desktop Site* comes before the site's user agent.
- **History kept with the tabs** (#627, #694). Each normal tab's back and
  forward lists and scroll places come back after a restart, with *Undo* and
  after a page was unloaded. See
  [Back/forward lists across restarts](browser-windows.md).
- **Energy Saver** (#626, #694). With Android's Battery Saver, always or
  never (Settings › Tabs and appearance): animations at 30 frames a second,
  unused tabs unloaded, updates checked less often. See
  [Energy Saver](energy-saver.md).
- **Resource use**: see *Tabs and memory* below.

### Spaces and pins

Open the tab screen and choose a space above the cards. **+** creates one.
Use **Space options** to rename or delete it, create a folder or import an
Arc sidebar. Deleting a space keeps its tabs in the first remaining space.
Private and Tor tabs stay separate.

Choose **Pin tab** or **Add to favorites** in a tab's menu. Favourites appear
in every space. Open a folder to see its contents, or use the menu beside a
pin to rename it or move it to a space or folder. Closing its tab keeps the
pin. A pin that requires a container unavailable on the phone stays closed.

A pinned tab that shows another page than its pin's has a dot on its icon
(#1357). Tap that icon to go back. A favourite, and a tile of the vertical
tabs, shows the dot; **Back to pinned page** is in its menu. **Space options**
has **Return all pinned tabs to their pages** for the pins on view; one that
plays or records stays where it is.

**Close unpinned tabs** in **Space options** closes the other tabs of the space
(#1356). The one on show stays, and so does one that plays sound, uses the
camera or microphone, sends a file or still waits for its site. Undo brings them
back. Until then they are in **Archived tabs**, except those of a container
with its own history, which are in **Recently closed** only. All three are commands of the address
field too.

**Lock this space…** in **Space options** (#1377) hides its tabs and pins until the
device's fingerprint, face or screen lock was given, as for private tabs. It is
locked at every start, when the screen turns off and after a time without input
(there, and in Settings › Security). Its pages are not loaded while it is
locked, and the recent apps show no picture of a space with a lock. Without a
screen lock on the device it can't be turned on. It hides and encrypts nothing:
see [Spaces](spaces.md).

**Copy links** (#1363) puts a nested Markdown list on the clipboard: in **Space
options** the space's pins and open tabs, in a folder's menu its pins, in a
group's menu its tabs. **Open all** in a folder's menu opens its pins, and asks
first from 11 on. **Export spaces** writes an HTML bookmarks file with a folder
for each space, which other browsers read.

**Preferences and site settings** in Sync includes the spaces, web pins,
folders and favourites. Open tabs and their browsing sessions stay on the
phone unless you separately share open tabs. **Import from Arc** takes
`StorableSidebar.json` or the exported `Arc Data Export.md` from the system
file picker (#1364), previews it and lists what was skipped. The Markdown file
doesn't tell favorites, pins and open tabs apart: its pages come as pins, or as
open tabs if you choose that. Spaces have no container of their own on Android,
so all profiles of the file share the ordinary sign-ins. Of a gradient, a space
shows the nearest single color. Undo keeps tabs you have already used.

For a UI and session check, open the tab screen on a disposable Android
emulator with a debug build. Run `tools/android/test-spaces.py` with
`ANDROID_SERIAL` set to that emulator. The check uses the active profile.

### Privacy and security (December 2026 audit)

- **Links from other apps** (#478): `VIEW`, `SEND` and `WEB_SEARCH` intents
  open a new tab only with an http or https address
  (`core::ResolveExternalAddress`). `file:`, extension and `summit:`
  addresses, local paths and other schemes are searched for as text, so no
  app can make Summit open a local file or an extension's internal page.
- **A certificate that could not be verified** (#938, `Certificates.kt`; the
  rule and the words are `src/core/CertificateWarning.h`). The page in place of
  the site says what is wrong, and *Continue to HOST…* asks once more, for a
  router or a network drive at home. That counts for the host and exactly this
  certificate: in ordinary tabs for a week, listed in Settings › Security ›
  *Accepted certificates*, in private and Tor tabs until the last of them
  closes, in memory only. The address field shows *Not secure*. There is no way
  on where the site allows none (HSTS), and frames and what a page embeds never
  ask. One removed from the list is refused again once Summit restarts: the
  engine keeps it until then.
- **Certificates** (#408, #480, #415, #1305). On Android 14 and later a
  public root must appear in both Summit's Mozilla bundle and Android's
  enabled system authorities. On Android 13 the system image can lack newer
  authorities, so Summit accepts the Mozilla bundle except for authorities
  disabled in Android.
  When the network process starts it compares the DER certificates in the
  APK with the updatable Conscrypt module's roots
  (`/apex/com.android.conscrypt/cacerts`, where available). Where the bytes
  differ, the same subject name and the same public key together are the
  same authority: some are issued again, and Android 13 has the older
  certificates of Google's roots. An authority the person turned off is
  skipped in every copy. It writes Mozilla's copies of the selected roots and
  the Mozilla issuance cutoffs to `cache/tls-anchors.pem` (wpeview's
  `TrustAnchors`), and its native start makes that the TLS backend's default
  database (`g_tls_backend_set_default_database`, `EntryPoint.cpp`). Before,
  the engine's OpenSSL read the frozen `/system/etc/security/cacerts`;
  `SSL_CERT_DIR` cannot change that, as OpenSSL ignores the variable in app
  processes (they run with `AT_SECURE`). Certificate authorities the person
  installed are not trusted for pages (as in Firefox and Chrome) unless
  Settings › Security › *Trust certificate authorities you installed* is on
  (the marker `files/tls/trust-user-cas`); the network process reads it when
  it starts, so the change applies when Summit starts again. The address field's lock comes from
  the page's TLS state (`WebPage.getTLSInfo`, `webkit_web_view_get_tls_info`),
  not from the address: an http page or a certificate problem shows a warning,
  and tapping the lock or warning shows the connection and its certificates.
- **Settings**. *Secure connections first* switches WebKit's HTTPS-First
  per page (`HTTPSByDefault` feature).
- **[Summit Sync](sync.md)** connects to a vault on your own drive.
  Select website passwords or form details to use Summit's own save and
  fill prompts in normal tabs. **Saved sign-ins** lets you review and
  remove Summit logins and passkeys. Locally saved sign-ins use Android
  Keystore. A list whose key is gone (Android lost it, or the profile comes
  from a copy) is kept beside the new one as `sign-ins-old-1.bin`, and Sync
  puts back what the vault has (#961). The sync password unlocks the encrypted connection after a
  restart. Android Autofill remains a separate service. Its credentials
  are outside the vault.
- **Saved passwords: Android's Autofill framework** (#487), as Chrome (131 and
  later, "Autofill using another service") and GeckoView do: 1Password,
  Bitwarden, Google Password Manager or any other autofill service the person
  chose fills and saves logins, with its own biometric or PIN unlock. wpeview's
  `PageAutofill` gives the framework the login form that has the focus as
  virtual views of the `WebView` (`onProvideAutofillVirtualStructure`: field
  ids, `autofillHints` from `autocomplete` or the field type, input type, the
  HTML attributes, and `webDomain` = scheme and host of the origin of the
  frame that holds the form, which the service matches its credentials with),
  reports `notifyViewEntered`/`Exited`/`ValueChanged`, and `commit()` when the
  form is sent (a submit event, or a navigation or the password field going
  away after a click or Enter), so the service offers to save. The page's side is a
  helper (`resources/autofill/summit-autofill.js`, shared with Linux) in a script world of
  its own (`summit-autofill`) in every frame: page scripts cannot see it, call
  its message handler or read what it fills. Each frame's message about its
  focused form stays unanswered until the person picks a fill in the service's
  list (`autofill(SparseArray)`), and that answer is the fill: it reaches only
  the frame, and the origin, the structure described. A cross-origin frame is
  described with its own origin, a frame without a login form never, and
  opaque origins (sandboxed frames, `data:`) and non-web pages get nothing.
  Windows a page opens share its content manager, so its helper and handler:
  their messages go to the page of that group that a view shows. Private and
  Tor tabs are filled, but what is typed there is never reported and a sent
  form cancels the framework's session, so nothing is offered for saving (the
  design rule of the saved-passwords fix: answers only after a choice in
  native interface, nothing saved from private windows). The service's list
  takes the window's focus as it shows (Android 16); the `WebView` keeps the
  page focused meanwhile, so the keyboard stays and typing goes on. Tested on
  the api36 emulator with `tests/android-autofill` (a test autofill service
  that logs the structures and fills fixed values, and test pages with a
  cross-origin frame, a frame without a form, a window opened by script and a
  script-only sign-in).
- **Passkeys** (#487). The native prompt identifies the requesting site.
  Choose Summit to keep a passkey in this profile. Enable passkey sync
  before registration to make a Summit passkey eligible for backup.
  On Android 14 and later, choose **Android password manager** and then
  **Continue** to use a provider through Credential Manager. The provider
  manages those passkeys, including verification and backup. Summit never
  imports them. Private and Tor tabs have no passkey prompt.
  A site may use another site's passkey when that one lists it (#888,
  [related origins](webauthn-passkeys.md)); Summit reads the list with the
  proxy and DNS of the ordinary tabs.

  WebKit checks the site and supplies the actual web origin and the hash
  of its client data for both registration and sign-in. Only explicit
  requests in secure web pages and same-origin frames go to Android.
  Requests for Summit's PRF and large-blob support stay in Summit.
  Providers [decide which browsers they trust](https://developer.android.com/identity/sign-in/privileged-apps)
  by package and signing certificate. For `works.airos.summit`, a provider
  needs to recognize each distribution's app signing certificate. A
  provider may decline a debug, sideloaded or Play build independently.
  Summit leaves the choice with the user and never retries with the app
  in place of the website. See the [emulator test](../tests/android-passkeys/README.md).
- **Sign-in by HTTP** (#800, `browser/HttpSignIns.kt`,
  `ui/HttpSignInDialog.kt`). A server or proxy that asks for a name and
  password (Basic, Digest) gets a question over the tab that loads from it,
  with the rules and words of `src/core/HttpSignIn.h`: it names the server
  that asks, and says when the connection is not encrypted. A picture or
  frame of another site gets no question. A tab behind asks when it is shown;
  a proxy's question shows over any tab of the same kind, because the engine
  asks once for all of them. The engine has six connections to a server, and
  a tab that asks keeps its own: when enough of them wait behind it, a tab
  of the same server and session shows one of their questions after two
  seconds without its own (#1236). **Cancel** or Back shows the server's own page,
  and the tab does not ask for that server again until it loads a page after
  another touch or key. A name and password in an address only fill in the
  question of that very server. Nothing is saved: the engine keeps an answer
  until Summit ends, private and Tor tabs for themselves.
- **Links for other apps** (#815, `browser/ExternalLinks.kt`,
  `ui/ExternalLinkDialog.kt`). `mailto:`, `tel:`, a meeting's link and
  Android's `intent:` links open another app after a question that names the
  site and the app, with the rules and words of `src/core/ExternalLinks.h`.
  **Always allow** holds for that site and kind of link, only after a tap; it
  is in **Settings › Site permissions**, and private and Tor tabs do not offer
  it. A page that tries by itself gets one question. Only apps that say they
  open links from web pages are found (`BROWSABLE`). Of an `intent:` link
  (`src/core/AndroidIntent.h`) Summit takes the address, the app's package and
  the web page to load when no app opens it, nothing else: not which part of
  an app, not an action, extras or another intent.
- **Share buttons of websites** (#816, `browser/PageShare.kt`, `ShareJni.cpp`).
  `navigator.share()` opens Android's share sheet with the page's title, text,
  address and files, only after a tap in the page that is on screen. The page
  hears that it was shared when an app was chosen, and an error when the sheet
  was closed. Files stay in memory for the app that gets them
  (`browser/SharedFiles.kt`), also from private tabs.
- **Import and Export bookmarks** (#823, `browser/BookmarkFiles.kt`): the menu
  at the top of the Bookmarks list. Export writes `bookmarks.html` for every
  browser where the person says; Import reads such a page or Chrome's
  `Bookmarks` file into "Imported from …" in Other Bookmarks, as on the other
  platforms (docs/bookmarks.md).
- **Containers and profiles** (#548). In the page menu choose **New
  Container Tab…**, or hold a link and choose **Open in container…**.
  Personal, Work, Banking and Shopping each have their own cookies, storage,
  cache and HSTS. The address field and tab cards show the name and colour.
  Popups and links opened in a new tab inherit the container. Choose
  **Outside containers** for a link to open with the profile's regular
  cookies. Private tabs, including Tor and off-the-record visits, never use
  a container's persistent store. Bookmarks, permissions, Android autofill
  and network settings stay shared.
  - In **Settings › History and data › Own history**, switch on a container
    to give it an empty history. Its address suggestions, typed redirects and
    often visited sites use that history. Sync skips its history and open
    tabs. Extensions see only the shared history. The list of recently closed
    tabs stays shared.
  - **History** shows all visits by default. Filter it to clear just one
    history. Clear Browsing Data, Forget This Site and clear on quit include
    unopened containers. Turning the switch off offers Merge, Delete or Cancel.
    The shared core saves each history under the profile’s
    `Containers/<number>/own.json`. Earlier versions only use shared history.
  - In **Settings › Profile › Manage**, create another profile or choose
    one to switch to. **Switch and quit** saves the old profile, applies
    its clear-on-quit choices and closes private tabs. Reopen Summit to
    start with the chosen profile. The active profile stays fixed for the
    lifetime of the process so pending writes always go to the same place.
    The default profile retains its existing paths. Other profiles use
    `files/profile/Profiles/<id>`, with a separate Android data directory,
    cache, extensions and preferences. Each profile also has its own Sync
    connection, form history and Android Keystore key for Summit sign-ins.
    The same key keeps the profile's Sync vault unlocked after Android
    ends Summit, until Lock or Disconnect ([Sync](sync.md#manage-the-vault)).
    Container tabs share their profile's sync choices and sign-ins.
    The cross beside a profile deletes it (#826), but not the default one or the
    one in use: its folders, its preferences and its key in Android Keystore.
    What it kept on a sync storage stays. `profiles.json` notes it under
    `deleting` until nothing is left, so the next start finishes a deletion
    that was cut short.
    The shared `BrowserProfiles` registry
    supplies the identifiers. Android downloads published to the system's
    Downloads folder and device permissions remain shared.
  - The Android instrumentation test for #1318 uses a temporary profile.
    With the x86_64 debug and test APKs installed on an emulator, run
    `adb shell am instrument -w -e class works.airos.summit.browser.ContainerHistoryTest works.airos.summit.test/androidx.test.runner.AndroidJUnitRunner`.
  - For a manual test, write different persistent cookies and local storage
    values on the same site outside containers and in Work and Banking.
    Check a popup, discard and reopen a tab, restart Summit and verify all
    three. Switch to a new profile and repeat in Work. Switch back, clear
    all website data before selecting Work and check all three stores.
    The second profile should still have its own values.
- **Private tabs** (#479): while a private tab or the private tab list is
  shown the window is `FLAG_SECURE` (no screenshots or screen recording, a
  blank picture in Recents) unless Settings › Security allows screenshots.
  The keyboard is asked not to learn (`IME_FLAG_NO_PERSONALIZED_LEARNING`) in
  pages and in the browser's own fields. With *Lock private tabs when you
  leave Summit* on, private tabs need the device's unlock (`BiometricPrompt`,
  biometrics or screen lock) after Summit went to the background, except for
  Summit's own file pickers and permission questions; Settings › Security ›
  *Lock* can wait 1, 5, 15 or 30 minutes away first (#345's idle lock,
  `PrivateTabLock` in `browser/OffTheRecord.kt`). A private tab's
  notifications show nothing on the lock screen; files copied for uploads
  are removed when their tab closes (and all of them when Summit starts).
  `data_extraction_rules.xml` keeps everything out of cloud backups and
  device-to-device transfer (`allowBackup="false"` alone does not stop the
  transfer).
- **Stricter protections in private tabs** (#463, as air/OS's private
  windows): private and Tor tabs always prevent cross-site tracking, protect
  against fingerprinting and block trackers at least at the Standard level,
  whatever Settings says. A site's saved choices apply there only when they
  raise protection (Aggressive blocking, cookie notices hidden); shields
  down, the blocker or fingerprinting protection off for a site, and shown
  cookie notices stay in normal tabs (the engine's
  `SummitContentBlockerWPE::navigationPolicies` for ephemeral sessions;
  fingerprinting choices are given to the normal context only). The shield
  sheet of a private tab shows what was stopped and offers no site choices,
  so it saves nothing about the site; its fingerprinting switch lasts the
  private session. Of the saved site permissions only refusals
  apply, and answers given in a private tab are not saved.
- **Blend in** (#549). Settings › Fingerprinting and language › Blend in reports US
  English to sites throughout a protected session, even on sites where
  the shield has an exception. It keeps the reduced mobile user agent
  and the user's desktop-site choice. Protected pages already limit
  reported WebGL capabilities and hide the renderer extension.
  Tor tabs always report UTC and US English.
  - **Translate pages automatically** (#521) is a separate opt-in.
    [Page translation](page-translation.md#automatic-translation-with-blend-in-521)
    uses the app language, the shared CLD2 detector and local Bergamot models.
    The page menu can translate manually, restore the original or exclude
    a site. Review the size before downloading language files from Mozilla.
    They persist on the device even if downloaded from a private tab.
    A website can observe changes to its text.
  - **Match VPN time zone** is a separate opt-in. When a VPN such as
    Proton VPN is active for Summit, the app asks
    [Proton's location service](https://github.com/ProtonVPN/android-app/blob/master/app/src/main/java/com/protonvpn/android/api/ProtonVPNRetrofit.kt)
    through that VPN. Proton sees the VPN's public address. Only the
    estimated zone stays in memory. The app never asks for the device's
    location for this. It skips sessions using a proxy and keeps the
    device zone when no VPN or no result is available. A site excepted
    from fingerprinting protection gets the device zone on reload unless
    it shares a web process with a protected page.
  - The country and nearest reference city give an estimate. Near a zone
    boundary this may differ from the server's clock. Use *Check VPN exit
    again* after switching servers if Android kept the same VPN connection.
    Both settings start off. See [the test notes](fingerprinting.md#android-350).
- **Global Privacy Control** (#325): Settings › *Tell websites not to sell or
  share my data*, on by default (the profile's `network.gpc`, shared with
  air/OS), sends `Sec-GPC: 1` and sets `navigator.globalPrivacyControl` for
  the pages loaded from then on; always on in private and Tor tabs, as the
  core's `NetworkSettings` gives private sessions. wpeview gives it with each
  main-frame navigation's website policies, beside the autoplay policy
  (`WebSettings.setGlobalPrivacyControl`).
- **Hardened mode** (#519, #456; as air/OS and Linux): WebKit's Lockdown
  Mode for a site's pages, in web processes of their own started without the
  JavaScript JIT and WebAssembly (and without WebGL, WebGPU, Web Audio and
  the other features Lockdown Mode turns off). Downloaded fonts must match
  WebCore's hash list (#518, `hardening.md`). Settings › Fingerprinting and language › Hardened
  mode offers only chosen sites (default), unfamiliar sites or every site.
  A bookmark or visits on two days make that host familiar (#517). Private
  tabs follow explicit saved choices without the history and bookmark
  exceptions. Tor tabs are always hardened: neither Settings nor a site's choice
  reaches their context (`Hardened.torContextCreated`, `applyTorPageSettings`),
  and the shield says so.
  The profile's `hardenedEverywhere`, `hardenUnfamiliar` and
  each site's `hardened` / `hardenedOff` are shared
  with air/OS and Linux; `Hardened.kt` gives them to each context
  (`webkit_summit_hardened_set_site_policy`, through `FingerprintingJni.cpp`),
  and the engine applies them to main-frame http(s) navigations
  (`summitHardenedNavigationPolicies`). Android's service processes are not
  started with arguments, so the flag travels from the launch options
  (`wpe_process_launch_options_set_lockdown`, `ProcessLauncherGLib.cpp`)
  through wpeview's process type (bit `0x100`, `WPEProcessManagerAndroid.cpp`,
  `WPERuntime`, the service's bind extras) to `--lockdown` in the web
  process's `argv` (`Service/EntryPoint.cpp`). On the POCO C95 Pro a hardened
  example.com has no `WebAssembly`, and a 30-million-step loop takes 2607 ms
  against 142 ms with the JIT.
- **Clearing and forgetting** (#529, as air/OS and Linux; `PrivacyJni.cpp`,
  `Privacy.kt`, `PrivacySettings.kt`). Settings › History and Data ›
  *Clear Browsing Data…* (also History's *Clear*) clears the last hour, 24
  hours, 7 days, 4 weeks or all of history and form values, cookies and site
  data, the cache and the downloads list. Form values (#1321), which Summit for
  Android keeps while *Addresses and form history* is synced, go by when they
  were last used, also once sync is off, and from the other devices while it is
  on: the dialogs and the quit choice say so. The profile's backup copies are scrubbed after it
  is saved (`Profile::ScrubBackups`) and get the tabs open now. The engine's
  icon database keeps each page's address beside its icon and no time, so it is
  emptied whole with any range, *Forget This Site…* and a page removed from the
  history, as on Linux; the icons come back with their pages. The cache goes
  whole too. Cookies and website data of a time range go by site (#1007,
  `core/SiteForgetting.h`): a site first used within it loses all of them with
  its sign-ins and permissions, one used before keeps all, as does one kept
  signed in; *Also for sites you already used before* clears those too. When a
  site was first used comes from the history and from the dates of its cookies.
  Reading a cookie leaves its date alone (#541). Older profiles have undated
  cookies, whose sites count as used before. Rebuild the dependencies
  for libsoup patch 0006 before rebuilding the engine. It stores the last
  write in the previously unused `moz_cookies.lastAccessed` column in Unix
  microseconds. The shield's *Forget This Site…*
  removes the registrable domain's cookies, sign-ins, data and cache, history,
  form values last used there, downloads, saved choices of each of its hosts, permissions and http
  allowance. The site's pages end first (`SiteStopping.kt`, as Linux's
  `SiteStopping.cpp`): the processes of its normal tabs, its frames in other
  sites' pages, the pages kept for Back and its service workers. A page that
  shares its process with another site's page gets an empty one instead. Then
  the tab on the screen and the frames load again; the other tabs load when
  they are shown. That load is no visit: until the person goes somewhere in the
  tab, it leaves nothing in the history, the typed addresses or the icons.
  The open tab is saved with it (`byForgetting` in the session), so it holds
  after the app was ended, and for tabs that slept when the site was forgotten.
  Any other tab that is restored counts as a visit, as always, and so does a
  closed one that is opened again.
  Clearing the history (a range too, by an extension, or as Summit quits)
  empties Back and Forward of the open and the sleeping normal tabs (#915);
  Forget This Site does it in tabs whose list leads to the site. The page that
  shows stays (`Browser.clearTabLists`).
- **Clearing when Summit quits**: Settings › *When Summit quits, clear*
  history, form values (a choice of its own, off at first), cookies and site
  data, the cache and/or the downloads list; sites
  set to *Stay signed in* in the shield keep their cookies and data. Android
  has no quit, so it follows Firefox for Android (*Delete browsing data on
  quit*, which adds *Quit* to the menu) and Brave for Android (*Clear data on
  exit*, which counts swiping the app away): while something is chosen the
  page menu has **Quit**, and removing Summit from the recent apps counts
  too. Closing the last tab does not (a home tab opens, as before), nor does
  Android ending a background Summit whose window it brings back. Quit hides
  the task at once and ends the process once the engine finished (at most
  10 s). For the recent apps a service that runs only while something is
  chosen (`QuitWatch`, `stopWithTask="false"`) gets `onTaskRemoved`; Android
  has already ended the engine's processes then, so history and downloads go
  at once, Summit ends its process too, and the rest goes as it next starts. While something is chosen,
  `profile/clear-on-quit.json` says so from the start on (`core/QuitClearing.h`,
  #819): after a crash, a forced stop, an update, a Quit cut short or a removal
  that Summit was not told of (Android stops services a few minutes after an
  app went to the background), all of it is cleared at the next start, before
  the tabs load: ordinary tabs wait for the cookies and site data to go
  (`Browser.loadWaiting`), say so after ten seconds, and never load before. How
  the last process ended is Android's own record (`ApplicationExitInfo`). Debug
  builds: `setprop debug.summit.clearing` with `delay8000`, `never` or
  `delay8000,nohold` to try it.
- **Bounce tracking** (#326): Settings › *Forget sites that pages only
  bounce through* (on), as Linux's: a site a main-frame navigation went
  through to another site without a tap (server redirect, a page that moved
  on by itself) waits an hour (`forgetting::Bounces`, `profile/bounce-sites.json`),
  then is forgotten as Forget This Site does, unless it was tapped, typed or
  opened from outside meanwhile (or in the last 45 days), is kept signed in,
  allowed cross-site cookies, or open in a tab. Swept every ten minutes
  (`SUMMIT_TEST_BOUNCE_SWEEP` in `files/summit.env`: seconds, for tests).
  Private and Tor tabs record nothing.
- **Link tracking protection** (#324, as air/OS and Linux; core
  `LinkPrivacy`): Settings › *Remove tracking parameters from links* and
  *Skip tracking redirects* (with AMP pages), on by default; always on in
  private and Tor tabs. Brave's lists (`query-filter`, `debounce`,
  `clean-urls`, built in from `resources/link-privacy`, fetched again weekly
  into `files/link-privacy`, all three or none) apply to main-frame `GET`
  navigations that leave a site and to addresses Summit loads itself
  (typed, other apps, new tabs), decided in `shouldOverrideUrlLoading`
  (wpeview's decide-policy) and loaded again at the clean address. The
  lists load on a thread of their own as Summit starts (about 25 ms on the
  emulator); a navigation decided before they are in goes through as it is.
  The clean itself splits the address once for the few hundred patterns: on
  the x86_64 emulator (busy host, optimized native code) 20 cross-site
  navigations took 100 / 143 / 493 µs (min / median / max) for the clean and
  157 / 216 / 573 µs for the whole decision; the same work natively takes
  about 4 µs. The
  shield's *Remove tracking parameters from links* keeps a site's
  parameters (not in private tabs, #463). *Copy Address* and
  *Copy as Markdown* in the page menu, the link menu and *Share* follow one rule
  (#822): without any listed parameter (`clean-urls` too) while Settings ›
  *Remove tracking parameters* is on, always from private tabs. *Copy Original
  Address* is there where they differ, and *Copy Clean Link* while the setting is
  off.
- **HTTPS-Only** (#343): Settings › *Always use HTTPS*, and the shield's
  *Only HTTPS* per site (on where Settings is off, or off where it is on).
  A main-frame http navigation goes to its https address instead, except
  for the local network (single-label, `.local` and similar names,
  addresses) and onion sites; when that fails (not a bad certificate: its
  own page), *This site doesn't offer a secure connection* offers
  *Continue to the http Page*, which allows http on that host
  until Summit's process ends. In private tabs Settings' HTTPS-Only applies
  even where a site turned it off; a site's *Only HTTPS* applies there too.
  A form is not sent over http, and a site whose https address keeps
  redirecting to http is not followed: the page asks. The rule is shared
  (core/HttpsOnly.h). In Tor tabs HTTPS-Only is always on, as on air/OS, and
  only onion sites are left alone; *Continue* there counts in Tor tabs alone,
  until the last one closes ([tor-windows.md](tor-windows.md)). Files asked for
  with *Download link* and the like go over https first too (SecureFile, there):
  where HTTPS-Only counts, a question names the host before anything goes over
  http, also when the server sends the file on to an http address; elsewhere
  http follows after three seconds without an answer.
- **Block scripts** (#319): the shield's *Block scripts* turns JavaScript
  off for a site's pages (`WebSettings.setJavaScriptEnabled`, wpeview's
  `enable-javascript`, set as each navigation is decided and on back,
  forward and reload), as Linux. It raises protection, so private tabs keep
  it. Extension pages keep their scripts. Error pages use links, not
  scripts, so they work on such sites. Summit's own pages in a tab have an
  address of their own under the site's (`browser/OwnPages.kt`); their buttons
  count only on the page that is shown.
- **The shield's site switches** (normal tabs): Fingerprinting protection,
  Remove tracking parameters from links, Block scripts, Only HTTPS, Stay
  signed in, and Forget This Site…; each applies as the page loads again.
  Private tabs show only the session's fingerprinting switch.
- **Extensions from elsewhere** (#443): outside Settings › Developer ›
  *Extension developer mode* (the profile's `extensions.developerMode`, as
  air/OS and Linux) a package needs the Chrome Web Store's or Mozilla's
  signature (`ExtensionPackageFacts::storeSignatureRequired`).
- **Click to load** (#469): YouTube, Vimeo, X, Facebook, Instagram and TikTok
  embeds get air/OS's placeholders (see `docs/content-blocker.md`).
- **Interrupted downloads** (#679). A response that ends before its
  `Content-Length` fails the download, also when the connection was not kept
  alive, which libsoup takes for the normal end
  (`NetworkDataTaskSoup::didFinishDownload`; Linux too). Spaces in a
  `Content-Disposition` name stay spaces (`ResourceResponse::platformSuggestedFilename`).
  A response over HTTP/2 that breaks off fails the download as well; it used
  to stay "in progress" for ever (#777, libsoup patch 0008). A download runs
  in the app's cache. What is left there when Android stops Summit goes at
  the next start, for private tabs too (#788).
- **Downloads** (#436): a page's second download without a tap in between
  waits behind "SITE wants to download multiple files" (Allow lets the site
  until Summit quits); file names lose bidi controls, leading dots and
  trailing dots or spaces; files in the shared Downloads record their address
  and page (`DOWNLOAD_URI`, `REFERER_URI`; never for private tabs; Settings ›
  Downloads › *Record where downloads came from*); `downloads.open()` of a program,
  package, script or HTML file asks first, naming its site
  (`core::RiskyToOpen`). The Open button in the pane uses the same check.
- **Proxy** (#484; one that refuses https: [as on Linux](linux.md), #853): Settings ›
  Network › Proxy: the network's proxy (Android's Wi-Fi
  proxy, `ConnectivityManager.getDefaultProxy`, followed when it changes; a
  PAC address is not), none, or manual HTTP/HTTPS/SOCKS 5 with exceptions
  (the profile's `network.proxy`, as Linux's Preferences). An extension's
  `proxy.settings` takes precedence; where it names no proxy that can be followed,
  the tabs keep the one of Settings. Tor tabs keep Tor.
  Every session uses the network settings and always knows its proxy: it is set
  right after the session is made. After a start, pages wait for an extension
  that had set one (`extensions/proxies` notes that) until it has started or
  failed to; after 20 seconds the page says so and offers to load without it. A
  proxy script in the profile is not run: pages do not load, and their page has a
  button to these settings.
- **Entries that are not taken** (#839): `EntryField` (`ui/PanelComponents.kt`)
  says why in a sentence under the field and speaks it, again at each try, and
  the field keeps the focus: proxy, secure DNS, filter lists, an extension's
  sites, sites without fingerprinting protection, a new profile's name. The
  sites to keep awake are checked when the field is left.
- **Secure DNS** (#484): Settings › Network › Secure DNS: Off, Automatic (DNS over
  HTTPS when the network's name server is a provider Summit knows, its
  servers from `ConnectivityManager`, followed when the network changes),
  a provider or a custom DoH address, as air/OS's and Linux's (the profile's
  `network.dns`; the engine's resolver is `SummitSecureDNSSoup`, see
  link-and-network-privacy.md). A chosen provider that does not answer shows
  *Secure DNS is unavailable*. Tor tabs never use it.
- **Site permissions** (#344, #485, as air/OS's and Linux's): the question
  has a *Remember* menu: This visit, For 24 hours, For a week, Always.
  Camera, microphone, location and local connections start on *This visit* (nothing is kept
  unless chosen), the rest on *Always*; dismissing the question answers that
  request only. *This visit* stays in the app (`browser/Permissions.kt`) and
  ends once no tab of the kind (normal, private, Tor) shows the site (its
  registrable domain) and the answer is more than 10 seconds old (checked
  every 5 s while there are such answers). Timed answers are the profile's
  (`sitePermissions` with `until`, `PermissionsJni.cpp`) and are dropped when
  due. Private and Tor tabs offer *This visit* and *Until private (Tor) tabs
  close*, never save, and take a saved Block but not a saved Allow (#463).
  Notifications are not offered in private and Tor tabs: WebKit answers
  `Notification.requestPermission()` "denied" in their ephemeral session
  without asking the app (checked: the promise resolves, no question), as
  Brave's and Firefox's private windows do.
  Settings › Site Permissions lists the answers per permission with the end
  of timed ones, and has Allow/Block, Remove and Remove All. Screen sharing
  and clipboard answers are never saved (the profile takes only
  `SitePermissionNames()`).
- **Camera and microphone** (#832): the app's own process opens them
  (`RendererCapture.java`: Camera2, and `AudioRecord` with the voice
  communication source, which takes the sound of the speaker out) and writes
  the pictures and the sound to a socket for the web process of the page
  (`IWPEServiceHost.openCapture`). There `CaptureDevices.cpp` has them as
  GStreamer elements and devices, so the engine's capture code is Linux's.
  The page is asked about first: site permission, then Android's own.
  - To check a phone, serve `tests/fixtures/android-video-call.html?devices`
    on localhost or HTTPS. Allow camera and microphone and make a sound.
    Two local WebRTC peers check the received audio and decoded frames
    with each camera. No recording is saved.
  - Cameras are listed front ones first, with their side in the name and in
    `facingMode` (`"user"`, `"environment"`), at the sizes that the camera has
    up to 1920 x 1088. Pictures turn with the device. The picture's turn
    goes beside it as a number; nothing is copied to turn it.
  - Android gives a camera to one client. The page that asked last has it; the
    one before continues when that one ends.
  - Leaving Summit pauses the camera. It resumes when Summit returns.
    Picture in Picture counts as foreground.
  - With notifications enabled, an active microphone continues when the
    screen turns off or another app opens (#986). A microphone foreground
    service shows **Microphone in use** and **Stop Microphone**. It names
    the site only for a single ordinary tab. Private, Tor and off-the-record
    calls stay anonymous. Stop ends microphone use across all tabs and
    blocks another request until the next interaction with Summit.
    Without notification permission, or if the service cannot start,
    leaving Summit silences the microphone. Capture started in the
    background is silent until Summit returns.
  - A mark in the address field and in the tab lists says that a page uses
    them; pressing it in the address field stops both at once.
  - Web processes in Android's isolated mode get neither: the app can't
    tell yet whether the page that asks has the permission.
- **Preloading** (#416): `<a ping>` is off for every page (the engine's
  `SummitWebPagePreferences`, shared with air/OS). Settings › *Preload pages
  and connect to sites ahead of time* (the profile's `preloadPages`) turns
  rel=prefetch, speculation rules, rel=preconnect (and Early Hints') and
  rel=dns-prefetch on or off per page (`browser/Preload.kt`); they are always
  off in private and Tor tabs and with aggressive blocking. Checked on the
  emulator with a TCP logger: a `<link rel=preconnect>` connected and a
  `rel=prefetch` was fetched with the switch on, neither with it off; an
  `<a ping>` click sent no ping.
- **WebRTC addresses** (#339, #543). Settings › *WebRTC may use* selects
  every interface, the main connection (default), public addresses only or
  relay servers only. On the main connection, host candidates have random
  `.local` names until the page gets camera or microphone access. The last
  two choices exclude host candidates. A manual proxy requires relays.
  Each new call takes the current policy, including in already open tabs.
  Extensions can override it with `privacy.network.webRTCIPHandlingPolicy`.
  Private tabs have their own overrides. Tor tabs keep WebRTC off.
- **Site warnings** (#435) check pages, redirects, frames and downloads
  against the same [local lists](safe-browsing.md) as the desktops. Settings
  › Security › *Warn about fraudulent and malicious websites* is on by
  default. *Update lists now* refreshes all three feeds. A warning offers
  *Go Back* and, for a GET only, *Visit Anyway* for one request in that tab.
  A listed download is still cancelled. No visited address is sent to a
  service for checking.
  A page that a filter list blocks whole (uBlock's Badware risks, the malware
  list; #636, #694) is stopped the same way, naming the list; *Visit This
  Site Anyway* is kept for the site, and the shield counts such a frame. See
  [Content blocker](content-blocker.md).
- **Privacy statistics** (#342, core `PrivacyStats`, as air/OS's and
  Linux's): the blocker's events on normal tabs' pages (blocked, stand-ins,
  uncloaked trackers; not cookie notices or annoyances), refused cross-site
  cookies, dangerous sites and downloads stopped, HTTPS upgrades and
  removed tracking parameters, per day for 30
  days in `profile/privacy-stats.json` (written at most every 30 s,
  `PrivacyReportJni.cpp`). A new normal tab shows the card (trackers and ads
  blocked, data saved) with *Privacy Report* and *Hide* (the profile's
  `showPrivacyStats`, also Settings › *Show privacy statistics on new
  tabs*); the report lists the totals, most-seen trackers and the sites with
  the most trackers. Clear Browsing Data with history forgets the days the
  range touches. Forget This Site removes its rows. The shield's *Read by
  scripts* section lists the features each script site read on this page
  (#471, #545). The report counts a possible fingerprinting attempt once
  when a script site reaches three different features on a normal page.
  Read events leave the shield's blocked request count unchanged.
- **Off the record** (#345): a normal tab's navigation (link, typed, from
  another app) to a site on Brave's Request-OTR list (`resources/request-otr`
  as assets, plus `profile/request-otr.json`) shows *Visit Off the Record?*
  before its request, under `about:blank#off-the-record` so that nothing
  records the site. A main-frame HTTPS response with `Request-OTR: 1`
  asks before commit. Summit discards that response and its cookies.
  *Visit Normally* opens the URL and stops asking for that host until
  the process ends. *Visit Off the Record* and the page menu's *Reload
  Off the Record* open a fresh private session for this visit. The address
  field says *Off the record*. The session ends when its last tab closes
  or leaves the site, including through *End Off-the-Record Visit*.
  See [Off-the-record visits](off-the-record.md) for the network limits,
  test fixture and cost (#546).
- **Local network access** (#544). A public site needs separate permission
  for HTTP requests to devices on the local network and to servers on this
  device. Site Permissions lists both. Android's app-wide network permission
  still applies. See [Local network access](link-and-network-privacy.md).
- **Summit's own connections** (#625, #694). The Settings page lists what
  Summit contacts by itself, with a master switch and a switch for each. A
  connection a new version adds stays off until it is allowed: Summit asks
  when it starts, and the page has the same question. Senders in `src/core`
  check the switches; the update check, extension updates, link privacy
  lists and translation files check them in the JNI or Kotlin code that
  makes the request. See [Browser privacy](browser-privacy.md).
- **Updates** (#481). Side-loaded release builds check `latest-android`
  once a day while Summit is in use. The first check waits a random 2 to
  60 minutes. The deadline survives short visits and restarts. Settings ›
  Security has *Check for updates* and *Check now*.
  Play installs and local builds (version code 1) skip the check.
  Summit verifies the release signature on `SHA256SUMS`, selects the APK
  for the running ABI and compares its UTC commit minute to the installed
  version code. If there is a newer build, choose **Update Summit** in
  the page menu. The same menu lets you cancel. Summit checks the file's
  SHA-256, package name, version and side-load signing certificate before
  handing a private copy to Android's package installer. Android asks for
  confirmation on every update. On first use, Android may also ask you to
  allow Summit to install apps. If you leave Summit while it downloads the
  update, return to the menu and choose **Install Summit**.
  Only the `sideload` variant declares `REQUEST_INSTALL_PACKAGES`.

### Watched pages (#1376)

**Notify Me When This Page Changes…** in the menu, under More, chooses how often
and for what ([Since Last Visit](since-last-visit.md#hearing-of-a-change-without-a-visit-1376)).
The list with Stop is in Settings › Since Last Visit.

- **With Summit closed** a job of Android's JobScheduler checks the pages
  (`PageWatchJob`, number 1376). It is planned only while a page is watched, for
  the time the next one is due, and needs an unmetered network. Android starts it
  when it likes: it gathers jobs for up to half an hour, and waits longer in Doze
  and for apps that are seldom used. Makers' own battery managers may hold it
  back altogether. So the chosen time is the earliest, not a promise.
- **With Summit open** due pages are also checked ten seconds after it comes to
  the front. Both use the same run (`PageWatch.kt`), one page at a time.
- **The page** is loaded in a `WebPage` that no list has and no window shows,
  silent, with the session or container, blocker and site settings of an ordinary
  tab. It is read four seconds after it has loaded and ended after a minute at
  most. If Android stops the job or Summit quits, the page is ended, and the
  check counts neither as a change nor as a failure. A process that Android
  started for the job alone ends ten seconds later, with the page's processes.
- **Notifications** are the channel **Watched pages**. Summit asks for the
  permission when a watch is turned on. Without it no page is loaded and no job
  is planned, and the list says so. A notification of a locked space's page names
  neither page nor address, and pressing it asks to unlock the space first.
- `RECEIVE_BOOT_COMPLETED` is there so that Android keeps the job over a restart.

### Media controls

Open **⋮ › Media controls** to see playing and paused audio and video
in the current browsing mode. Private tabs remain separate. Each card has
Play or Pause, ten-second skips, a timeline, volume and **Show tab**.
The menu uses the same main-document player selection as air/OS
(`src/core/MediaControls.h`). Embedded frames and Web Audio may have
no accessible player. Streams without a finite seekable timeline keep
playback and volume controls. Closing the menu stops the updates.

### Tabs and memory

Summit keeps at most a few pages loaded: 2 on low-memory devices and under
3 GB, then 3, 4, 6, and 8 at 11 GB and more. Showing another tab discards the
page that was shown least recently. The tab keeps its address, title, picture
and back/forward list, and loads again when it is shown. A page playing
sound is not discarded. Only the shown page has a surface;
the engine treats the others as hidden, so they stop painting and their
timers and animation frames are throttled. Android's memory pressure
(`onTrimMemory`) discards every page but the shown one. That Summit's window
is hidden (`TRIM_MEMORY_UI_HIDDEN`) is no pressure and discards nothing;
about a minute later Android says that Summit is in the background, and they
go (#1135). After five minutes
in the background, Summit discards that one too, so an idle Summit holds no
page processes.

**Many tabs at once** (#1301). A new page stays for 30 seconds, whatever the
limit. Each page needs one of the 40 services that run web processes
(`MAX_AUX_PROCESSES`), and extensions' workers need some too. So
`TabMemory.kt` sets a ceiling of eight pages over the limit:

- Tabs that an extension opens in the background above it wait
  (`Browser.loadsLater`). They load one after the other as pages go, which
  happens ten seconds after their start once they have loaded. Meanwhile
  extensions see them as unloaded tabs. An unloaded tab has another
  identifier for extensions, as before.
- When the person opens many tabs, the longest unused pages above the ceiling
  go before their 30 seconds are over. They are asked for a changed form first.
- With six services left or fewer, one more page goes for each tab that is
  opened in front, without being asked.

The engine takes 256 requests from extensions at a time. More `tabs.create()`
calls in the same moment fail with "Too many browser requests are pending".

When the web process of the shown page ends unexpectedly, the tab says "This
page stopped". WebKit then reports the progress 0, which is not a load: the
button offers Reload, not Stop. The notice goes with Reload and as soon as
another address is entered (#1284).

**Freeze tabs left in the background for 5 minutes** (#1105, Settings ›
Tabs and appearance) pauses work in hidden pages while Summit is in front.
Their scripts resume when shown, with their state intact. See
[tab freezing](tab-discarding.md) for the exceptions and measurements.

**Memory Saver** (#735, Settings › Tabs and appearance) unloads tabs sooner,
by the shared rules ([tab discarding](tab-discarding.md)) with a phone's
numbers (`PhoneBudgetFor`): the pages kept and the minutes unused depend on
the mode and on the device's RAM. Once a minute, while Summit is in front and
has more than one page, `MemorySaver.kt` adds up its processes' memory off
the main thread. Summit's own use and Android's shortage (`availMem` against
twice the threshold) both count, and the heaviest pages go first. A page with
a form the person typed in, or that plays sound or records, stays; so it does
when Android says that memory is low while Summit is in front
(`Browser.onTrimMemory`), and when more pages are open than the device keeps
(`maxLivePages`, `enforcePageBudget`): then another page goes.

### Pull to reload (#969)

Pulling a page down at its top loads it again: a sign comes out from under the
toolbar, and from the mark on (120 dp of the finger's way) the page loads when
the finger leaves. The engine reports the drag
(`webkit_summit_web_view_set_overscroll_handler`), and only one that the page
leaves alone: not when the page cancels its touches, when `touch-action` or
`overscroll-behavior` rules it out, when a scroller under the finger can still
scroll up, or when a second finger comes. Summit adds: not in full screen and
not while text is selected (`src/core/PullToReload.h`). A completed pull checks for
unsent form changes in an isolated world and asks before discarding them.
It then uses the same command
as Reload, so a page that came from a form asks first (#912). **Settings ›
Tabs and appearance › Pull down to reload** turns it off; with an engine that does not report
drags neither the gesture nor the switch is there.

### Automatic Picture in Picture (#719)

**Settings › Autoplay and video › Automatic Picture in Picture** (off by
default) keeps a playing video with sound, or a video call, in view when its
tab is left. Which videos count is core's (`src/core/AutoPictureInPicture.h`,
[Picture in Picture](picture-in-picture.md)). Over another tab it is a small
picture that can be dragged; a tap goes back to the tab. When Summit itself is
left, Android's Picture in Picture window takes over, with Play or Pause.
**⋮ › More** turns it off for one site. `browser/PictureInPicture.kt` holds the
state; the engine sends the video's pictures, also of a hidden page
(`WebPage.enterPictureInPicture`). While Android's window shows, the browser
keeps the size it had, so the page does not lay out again. A tab in the
picture is not unloaded. With **Lock private tabs when you leave Summit** on, a
private tab's video does not go to Android's window, and private tabs lock when
another video does.

### Touch scrolling, zoom and video in a canvas (24 December 2026)

- **`scrollend` (#861).** A page gets one `scrollend` for each touch, after the
  glide, or when the finger lifts without one. Each movement of the finger used
  to end a short animation of its own, and each end was reported. The view
  tells the engine when a touch begins and ends (`WPEWebViewPlatform.cpp`), and
  the scrolling thread holds the event back until then
  (`ScrollingEffectsController`).
- **Zoom (#989).** `WebPage::fitPageToViewSummit()` fits a page to the view.
  When only the view's size changes (keyboard, turning the phone, toolbars), a
  page that the reader zoomed keeps that zoom and its place. A page at its first
  scale is fitted again.
- **`initial-scale` (#990).** A page opens at the scale its viewport tag names,
  also when the tag gives a width, but never smaller than the whole width.
- **Ended video in a canvas (#987).** GStreamer wraps texture uploads in a timer
  query for its debug log. On a Mali-G52 that query fails, and Summit took its
  GL error for one of its own and threw the picture away. The contexts of
  Summit's picture pools make no timer queries now
  (`GStreamerVideoFrameConverter.cpp`).
- **Media Source and seeks (#987).** An ended Media Source video gave a canvas
  nothing, nor did any video while it jumped to another place. At its end the
  engine takes a Media Source video's whole player down, and a jump flushes it;
  either way MediaCodec's texture goes. The copy that an ended file gets is now
  made before both (`replaceDecoderTextureWithCopy()`), never within a flush:
  while one runs, MediaCodec's decoder can wait for ever for the end of a stream
  that nobody reads.

Measured on a POCO C95 Pro, an arm64 build of main at 7c4ebc01 with these changes:

| | Before | Now | Chrome 159 |
|---|---|---|---|
| `scrollend` for one slow drag | 49 to 51 | 1 | 1 |
| Scale after zooming, then keyboard and turning | 1.56, then 1.00 | 1.53, stays 1.53 | 1.81, stays 1.81 |
| Opening scale of `width=600,initial-scale=2` | 0.6 | 2 | 2 |
| Ended VP8 file, reads with a picture | none | all | all |
| Playing VP8 file, GPU canvas, reads with a picture | 235 of 248 | 288 of 288 | 360 of 360 |

On a page with scroll snapping Summit still goes back to the section it came
from where Chrome goes on to the next one (#793).

### Dark Pages (#739)

**Settings › Tabs and appearance › Dark pages** (off by default) shows sites
without a dark version dark while Android's dark theme is on, by the shared
rules ([Page Tweaks](page-tweaks.md)). `browser/DarkPages.kt` gives each page a
user style for the patterns of the sites known to be light, so a site seen
before is dark from its first paint, and a script that learns new ones.
**⋮ › More** has the site's switch. What private tabs learn is forgotten with
the last of them; Tor tabs are left alone.

With Android's Battery Saver on, web processes start with lazier JavaScript
optimization (JavaScriptCore's DFG and FTL thresholds 3 and 2 times the
defaults; `WebProcessService`). On the Find N2 (30 Nov 2026, two rounds each)
that took the JIT thread from 12.0 to 8.2 CPU s and the six-site browsing
session from 122.9 to 113.0 CPU s, for 3 % on a Speedometer subset (score
10.55 to 10.25); since it costs speed, it is not the default.

## WebExtensions on Android

Summit's WebExtensions implementation (Firefox, Chrome and Safari web
extensions; see `docs/webextensions-*.md`) is engine code that air/OS and
Android share. It is compiled where `USE(SUMMIT_EXTENSIONS)` is set: on Haiku
whenever WebExtensions are on, on WPE for Android with
`-DENABLE_WK_WEB_EXTENSIONS=ON`.

- `Source/WebKit/SummitExtensions.cmake` lists its sources and IDL bindings;
  `PlatformHaiku.cmake` and `PlatformWPE.cmake` include it.
- Its guards are `USE(SUMMIT_EXTENSIONS)`, and IDL members only Summit
  implements are `Platform=SUMMIT` (the bindings generator turns that into the
  same condition). `PLATFORM(HAIKU)` is left for code that needs Haiku itself.
- Browser commands (the engine asking the browser to open, close, move or
  navigate tabs and windows; the protocol is documented in
  `UIProcess/API/haiku/WebKitContext.h`) are `NativeBrowserCommand`: a
  `BMessage` on Haiku, and on WPE a class with the same `Add*` methods that
  reaches the app as JSON. The command codes are generated for WPE from
  WebKitContext.h, so there is one list.

How it fits together on WPE:

- The shared registries (`BrowserTabRegistryHaiku`, `BrowserCommandBrokerHaiku`,
  `ExtensionPackageRegistryHaiku` and the rest) compile unchanged on WPE through
  `Platform/summit/SummitHaikuTypes.h`, which stands in for the few Haiku types
  they use (`BMessenger` is an embedder target ID, `BMessage` a JSON-able
  `NativeBrowserCommand`). Their file names keep the Haiku suffix.
- `UIProcess/Extensions/wpe/` has the WPE parts: background pages on a headless
  WPE view (`ExtensionWebViewWPE`), action popups as tabs
  (`ExtensionActionPopupWPE`), and the embedder API (`SummitExtensionsWPE`):
  - `webkit_summit_extensions_initialize(session, storageDir, sink, data)`
    starts extensions for a network session (before its first page).
  - `webkit_summit_extensions_request(json)` takes requests named after
    `BWebKitContext`'s methods: `prepare`, `load`, `unload`, `actions`,
    `activateAction`, `commands`, `performCommand`, `setWindowTabs`,
    `respond` (to a browser command), plus `pageFor` (below).
  - Answers and events come back through the sink as JSON, as the BMessages a
    Haiku host gets: `{"target", "what", "fields"}`.
  - `webkit_summit_extensions_page_identifier(view)` is the page's
    `WebPageProxyIdentifier`, which tab lists and browser commands use (not
    `webkit_web_view_get_page_id()`, the web process's page).
- An extension's own pages (its popup or options page in a tab) need a page
  made for that extension, as `BWebKitContext::CreateExtensionView` makes one:
  the app sends `pageFor` with the URL just before it makes the page, and the
  engine gives that page the extension's configuration. Such a page shows only
  that extension's pages; going to a web site from it, the engine asks the app
  (`EXTERNAL_NAVIGATION_REQUESTED`) to show the site in a normal page.
- The app (`works.airos.summit.extensions`) keeps the installed extensions in
  the same catalog as air/OS (`core/ExtensionCatalog`, through JNI), with the
  same identities (`core/ExtensionIdentity`) and installation records, and
  loads them at startup as air/OS's `ExtensionController` does: the saved state
  brings back granted sites; a changed package needs new approval.
- Debug builds read `files/summit.env` (`KEY=VALUE` lines) into the
  environment before the engine starts, for the engine's `SUMMIT_*` switches
  (for example `SUMMIT_TRACE_EXTENSION_CONSOLE=1`, extension pages' console
  in logcat).

- Action popups: the engine asks the app to show one (an event to the action
  listener); the app makes a page for it (`pageFor` with purpose `popup`),
  hands it back (`attachPopup`, which makes it the action's popup for the tab
  as `addPopupPage` does on Haiku) and shows it in a bottom sheet. It is no
  tab, so the extension's active tab stays the page. Either side closes it
  (`popupClosed` from the app).
- Extension pages report the mobile browsers' user agents on Android
  (Firefox for Android, Chrome for Android), so packages take their mobile
  layouts.

- The stores: on an extension's page in the Chrome Web Store or on Firefox
  Add-ons the app shows air/OS's card (`core/StoreOffer`); Install downloads
  the package with `core/ExtensionStoreDownload` (libcurl, staged for the
  app; Android's trusted roots from the Conscrypt APEX) and checks it as
  air/OS's installer does (the item's identity; a CRX3 signature for the
  Chrome Web Store) before the approval dialog.
- History, bookmarks, search and `i18n.detectLanguage` for extensions are
  `core/ExtensionBrowserData`, which air/OS's window uses too
  (`tests/ExtensionBrowserDataTests.cpp`).
- Browser commands the app answers: tabs (open, close, activate, navigate,
  reload, back, forward, move), `windows.create` (as tabs: the app has one
  window), history, bookmarks, search, language, favicons. Engine events reach
  the app after the sender finishes, as BMessenger delivery does.
- The rest of the command set (#399), as air/OS's window answers it:
  - `tabs.setZoom`: the page's zoom (`webkit_summit_web_view_set_page_zoom`,
    which `tabs.getZoom` reads), not the view's zoom level, which stays the
    text zoom wpeview sets from Android's font size. A discarded tab's
    placeholder keeps it for the page it becomes. Summit for Android has no
    zoom of its own.
  - `tabs.toggleReaderMode` switches Reader view (#639) for the shown tab.
  - `tabs.update({pinned})` keeps pinned tabs first (`setTabPinned`; not kept
    across restarts). `tabs.discard` unloads a tab into its placeholder; the
    shown tab and one playing sound are refused.
  - `browsingData.remove` and `settings`: the normal tabs' website data
    (`WebContext.clearWebsiteData`, by site for `hosts`). With `since` alone,
    cookies use their own write times and other storage uses sites visited
    since then. Also covers history (with `history.onVisitRemoved`) and
    the finished downloads. `excludeOrigins` is refused: WebKit on Android
    cannot list the sites that have data. Passwords are refused, as on
    air/OS.
  - `sessions`: the tabs closed while Summit runs (25, as on air/OS), with
    `onChanged`; `restore` opens a new tab.
  - `management`: the catalog (`core/ExtensionManagement`), turning
    extensions on and off (kept in the catalog; the Extensions screen has
    Turn Off and Turn On), `uninstall` with the person's answer in a dialog,
    `setUninstallURL`, permission warnings, `requestUpdateCheck` (below).
  - Updates (#481), as air/OS's `ExtensionUpdater`: extensions from the
    Chrome Web Store and Firefox Add-ons (`source`, recorded at install, and
    for older installs at their first start) look for a newer version after a
    random 2 to 60 minutes if due, then daily. Summit sends the ID and compares
    versions locally (`core/ExtensionUpdateCheck`). The Extensions screen's
    *Check for Updates* does it now. An extension can call
    `runtime.requestUpdateCheck` once a minute. The download
    is checked as a store installation is (identity, the store's signature),
    must be newer, and is loaded in place of the running version (`unload`,
    then `load` with purpose `extensionUpdate`, which keeps its storage and
    grants); the catalog takes the new package (`replaceInstalled`). A version
    that asks for more access (`core::ExtensionAccessBeyond`) waits for
    *Update* on the Extensions screen. After verification and any approval,
    the running version gets `runtime.onUpdateAvailable({version})` and
    three seconds to save state. Turning it off or removing it cancels
    the pending switch.
  - Site access (#446), as on air/OS and Linux: tapping an extension on the
    Extensions screen shows when it may read and change the sites it asks for
    (when you tap it, on the sites listed, always or for one day, or on all of
    them), the sites it has (each removable), and a switch for `userScripts`
    (off at install), through the engine's `setHostAccess` request and
    `core`'s rules (`ExtensionsNative.siteAccessMode`, `siteGrantPatterns`).
  - `windows.create({type: "popup"})` opens a tab that extensions see as a
    window of its own, which `windows.remove` closes. That is how an
    interactive `identity.launchWebAuthFlow` ends on Android: the engine
    opens its sign-in page as such a popup, sees the page go to the
    extension's redirect address (`summitExtensionsRefuseNavigation`), answers
    the extension and closes the popup's window, which closes the tab.
    Closing the tab first cancels the sign-in.
  - Refused with errors extensions can catch: window state (the one window is
    placed by Android), sidebars (`isOpen` is false, `close` does nothing),
    tab groups and developer tools pages.
  - `runtime.getPlatformInfo().os` is `"android"` (the engine's
    `OS(ANDROID)`), so extensions take their mobile layouts.
  - `contextualIdentities` stays disabled. Android container tabs stay out
    of the extension tab list and recently closed sessions. This avoids
    reporting them under the default cookie store. Browsing data removal
    still reaches all persistent stores belonging to the profile.
  - `browser_specific_settings.gecko_android`: the approval dialog says
    whether a Firefox package was made for Firefox for Android too (it has
    `gecko_android`) or only for Firefox on computers (only `gecko`). Its
    version ranges are not checked, as `gecko`'s are not: Summit is not Gecko.
- Extensions see the regular tab list as a normal window. With private-tab
  access enabled, they also see the private tab list as a separate normal
  window. `windows.create({incognito: true})` opens a private tab, and
  `tabs.create({windowId})` uses the selected window’s session. A private
  popup has its own window ID. Tor tabs stay outside the extension API.
- A tab without a live page (discarded, or
  restored and not shown) keeps an empty placeholder page that never loads and
  costs no web process, reported with its address and title as air/OS's
  `SetBrowserTabDiscarded` does. The page budget leaves a page made in the
  last 30 s alone.
  Placeholders are made once the first extension of a run is loaded, right
  before it (`Extensions.tabsWanted`, #1283). Without extensions there are
  none: each is a page of the engine, 1.3 ms of the main thread on a POCO C95
  Pro, and every start made one for each tab. With 301 tabs the main thread
  worked 914 ms in the first 8 s of a cold start, and 520 ms now.

Installed extensions load four at a time at startup (the engine holds at
most eight packages being prepared; loading all at once left the ninth and
later unloaded). Packages are staged under `extensions/ExtensionStaging`
and unpacked archives kept in `extensions/ExtensionPackageCache`, as in
air/OS's profile.

Working on the emulator with uBlock Origin 1.77.4: installing from its XPI
(approval dialog), loading at startup, blocking (webRequest, surrogates,
cosmetic filtering), the badge count, the popup in a sheet with its mobile
layout, and its dashboard in a tab.

On the OPPO Find N2 (1 Dec 2026), from the stores' pages through the app's
card: uBlock Origin from Firefox Add-ons' Android page (ad requests blocked,
its popup with the page's counts), Dark Reader from the Chrome Web Store
(its styles on Wikipedia), and a Safari web extension from an `.ipa` added
from a file (its content script ran), all three at once and again after
the app was stopped and started. Removing an extension removes what it
kept, as on air/OS's `ExtensionController`: the engine deletes its storage,
its website data and its unpacked package (`removeData`, air/OS's
`RemoveExtensionData`), then the app deletes its package from the catalog.
Before, removing only forgot the catalog entry and left the files (77 MB
for those three). Still to do:

1. Native messaging has no Android counterpart (as Safari extensions' native
   parts have none). `chrome.downloads` works: extensions' downloads go to
   `extensions/downloads` beside their storage (the engine's download registry,
   as on air/OS; pages' own downloads are the app's, reported below), and the finished file
   is also put in the shared Downloads; `open` opens it in the app for its
   type, `show` opens the system's Downloads.
   Pages' own downloads (not private tabs') are in `chrome.downloads` too
   (`pageDownload`): started, progress at most twice a second, finished,
   their file the shared Downloads' copy; `downloads.cancel` stops one
   (`wxdc`). `downloads.getFileIcon` draws the icon of the app that opens the
   file's type, and `setUiOptions({enabled: false})` stops the download
   toasts while the extension is loaded.
   `proxy.settings` applies the controlling extension's value
   (`ProxyFromExtension`) to the normal tabs' session, and the private value
   to the private tabs' session (`webkit_network_session_set_proxy_settings`;
   PAC scripts and automatic detection are not followed).
   `notifications` show the extension's `iconUrl` (a file of its package or a
   `data:` address) as the large icon, and swiping one away is
   `notifications.onClosed` with `byUser` true.
   `cookies.onChanged` works on libsoup (`USE(SUMMIT_COOKIE_CHANGES)`: the
   jar's changes with their causes, as on air/OS's curl), and the cookies
   API finds soup's cookies (their unpartitioned key is null, not empty).
   `idle` reports what the app sees: its own touches and keys (an idle
   state while another app is used) and the screen lock. Android gives apps
   no input of the whole system (only an accessibility service could see
   it), so this stays: the screen going off is `locked`. `tabs.captureVisibleTab` (the
   page's snapshot) and `chrome.debugger`'s `Input.dispatchMouseEvent` and
   `Input.dispatchKeyEvent` (WPE events, as WebDriver's) work: a test
   extension's click focused an input, its keys typed into it and its
   wheel scrolled 300 px.
2. Native messaging (`runtime.sendNativeMessage`) for Safari extensions,
   whose native part is macOS or iOS code, has no Android counterpart, as
   on air/OS. Safari web extensions themselves install from an `.ipa` or a
   zipped `.app` (`docs/extension-crx.md`).

## Uploading a folder (#887)

A `webkitdirectory` field opens Android's folder picker. Summit counts
the documents on a worker and asks before copying files into the tab's
upload cache. The question names the host of the requesting frame when
available. Hidden entries and directory cycles are skipped. The limit
is 50,000 files. Closing the tab removes the copies.

For a single directory dropped onto a page, Summit checks that the
target takes drops or is a folder field. The system picker opens at
the dropped document so the person can grant access to its children.
This requires a drag source that advertises Android's directory MIME
type. The drop targets the top document. The page gets a directory
entry or a list of files with paths relative to the chosen folder.

## Isolated renderers

In a debug build, put `SUMMIT_ISOLATE_WEB_PROCESSES=1` in
`files/summit.env` and restart. Each web process gets a separate Android
UID through `bindIsolatedService`. A bind or filter failure stops the
launch. The browser never retries it under the app UID. The network
process keeps the website data. The browser, network and GPU processes
use the app UID.

- The service reads its fonts configuration from an APK asset through a
  memory file descriptor. It loads native modules from Android's library
  directory. It has no writable profile or cache directory.
- Before starting WebKit it adds a seccomp filter to all threads,
  including existing binder threads. Android's app sandbox still applies.
  The filter restricts sockets to local IPC, permits new threads and
  denies new programs, tracing and several kernel interfaces. The Linux
  host test `summit_renderer_sandbox` exercises existing and new threads.
- WebGL runs in the GPU process. The renderer paints in software. The
  app copies shared frames into Android hardware buffers. The display
  reads that copy, so its release fence stays with the copy when the
  renderer gets the shared buffer back. The app polls the fence at
  the next draw into that slot. A busy or failed fence retires the
  copy without stalling input.
- WPE sends the rectangles that changed since the previous frame.
  Each reused display buffer needs all changes since **its own** last
  copy. The view keeps the bounds of the last eight updates and copies
  the rectangle enclosing the ones that buffer missed. The app copies
  the full frame for new buffers and those older than the history,
  after a dropped frame or resize, or if damage is missing or invalid.
  If a driver rejects a partial lock, the app retries the whole buffer.
  `SUMMIT_SOFTWARE_FRAME_DAMAGE=0` forces full copies.
  `SUMMIT_TRACE_FRAMES=1` logs the copied width and height after
  `area` alongside the lock, copy and unlock times. Check the screen
  too, since a WebGL readback only sees the contents of the canvas.
- The GPU process plays media files and sends the latest decoded frame
  through a read-only bitmap. Only one frame can be in flight. Live
  streams and Media Source Extensions keep their GStreamer graphs in the
  renderer. For AAC and audio output the app provides bounded channels
  to Android MediaCodec and AudioTrack. These offer no capture or device
  selection. A renderer can open at most six channels and the app allows
  24 in total. The app closes a channel when its renderer disconnects.

Check with several tabs open. In `adb shell ps -A` each web process
should have a distinct isolated UID, including after a cross-site
navigation. Check for `Applied isolated renderer filter to all threads`
in logcat. Run the [WebGL checks](webgl.md#checking-it) and both
`testStreamFrameCallbacks()` and `testRemoteStreamFrameCallbacks()` on
`tests/fixtures/media-stream-frames.html`. Exercise Web Audio across
suspend, resume and close. Play and seek an MP4 file, WebM and a
fragmented H.264/AAC MP4 through Media Source Extensions. Check that
playback threads exit when the media is closed. Repeat in ordinary mode
after removing the switch.

For a repeatable audio and seeking check, serve
[`android-playback.html`](../tests/fixtures/android-playback.html) on
localhost with this generated file beside it. Tap **Check playback**
and expect eleven checks and no errors. The Web Audio test plays a quiet tone.

```sh
ffmpeg -f lavfi -i testsrc2=s=320x180:r=24 -f lavfi -i anullsrc=r=48000:cl=stereo \
  -t 8 -c:v libx264 -profile:v high -level:v 3.1 -g 24 -c:a aac \
  -movflags frag_keyframe+empty_moov+default_base_moof av.mp4
```

On the POCO C95 Pro (Android 16, ARM64 debug build, 16 December 2026)
we traced the [cube probe](webgl.md#android-poco-c95-pro) followed by
`tools/bench/pages/scroll.html?frames=300&idleFrames=60`. Checking the
fence at completion had discarded almost every copy. We saw 542 new
allocations in 544 frames. Checking at reuse needed four allocations
in each of two runs, with 432 and 438 reuses. In the same 720 × 1486
view the median allocation and lock time fell from 2.56 ms to 0.12 ms.
The pixel copy still took about 1.5 ms. Scrolling went from 46.77 fps
to 49.12 and 49.51 fps, with 58.2 fps in the ordinary renderer.

The phone passed the 18 stream checks and all 11 playback checks
above. The WebGL 2 context recovered after each of two GPU service exits.

### Measured against the ordinary renderer (#477)

On 18 December 2026 the same POCO C95 Pro ran release builds in both
modes, sideload-signed: first main 4ee5b403 with the CI engine of
c6afa8a, then the same with the engine changes below. A
measurement-only change, not committed, let those builds read
`summit.env` from their external files folder and show over the lock
screen. Thermal status stayed 0. Isolated counts as "meaningfully
slower" when it loses more than 5 % on Speedometer 3.1 or on scrolling,
or more than 10 % of frames on WebGL or video. By that measure it is
still slower everywhere that paints a lot, except scrolling:

| Check | Ordinary | Isolated, CI engine | Isolated, with the fixes below |
| --- | --- | --- | --- |
| `scroll.html?frames=300&idleFrames=60`, 2 runs each | 59.95–60.07 fps | 50.59–50.86 fps | 60.02, 60.07 fps |
| Speedometer 3.1 | 3.674, 3.71, 3.675 | 2.92, 2.885 (wrong, see below) | 2.422 |
| WebGL Aquarium, 500 fish | 59.5–60 fps | 15 fps | 17 fps |
| 1080p30 H.264 file, 30 s | 896 frames, 0 dropped, CPU 59 % | 660 frames, CPU 217 % | not changed |
| Same through Media Source Extensions | 897 frames, CPU 61 % | 746 frames, CPU 196 % | not changed |
| 640 × 480 canvas sent through a loopback call (VP8), 30 s | 20.1, 22.1 frames/s | 18.4, 17.5 frames/s | not changed |
| 10 minutes of browsing (16 sites, scrolling) | CPU 465 s, 23.6 mAh, PSS median 1.80 GB | CPU 597 s, 26.5 mAh, PSS median 1.16 GB | not measured |

The mAh figures are Android's own estimate for the app (batterystats
with the charger reported unplugged), not a meter. Isolated used less
memory because renderers hold no GPU memory and their processes end
sooner.

Downloads, file uploads (picked in Android's document picker), a
WebExtension (content script, background messages, storage) and Tor
tabs worked in isolated renderers. Printing is not available on
Android in either mode. Isolated renderers have no camera and no
microphone (#832).

Engine changes for isolated renderers, all Android only:

- Page scale. Without compositing the page scale is the root view's
  own transform, and repaints landed at the unscaled place: on a page
  shown zoomed out (no viewport tag, or pinch zoom) changed parts
  stayed as they were. `RenderObject::issueRepaint()` now maps a repaint
  that falls back to the view through the view's transform, and a full
  layout of a transformed view no longer uses the paint offset cache,
  which leaves the transform out. A canvas and a `div` animated on pages
  without a viewport tag, and `tools/bench/pages/rtc-selftest.html`,
  now update. Speedometer runs at page scale 0.42 on the phone
  (`width=850`), so the CI engine's isolated scores above skipped most
  repaints; 2.422 is the honest figure.
- Scrolling. The GLib `DrawingArea::scroll()` asked for a full repaint
  on every scroll; the software frame renderer now moves the last
  frame's pixels and paints only the uncovered strip and what WebCore
  marked. `SUMMIT_SCROLL_BLIT=0` turns this off (in processes that read
  `summit.env`; isolated ones do not). Screenshots after scripted
  scrolling of the page, an overflow scroller and an iframe, with fixed
  and sticky boxes, were identical with and without it.
- WebGL. The GPU process reads the frame straight into the shared
  bitmap and turns it upright and into BGRA in one pass, instead of a
  read, a flip and a draw into a new bitmap; the renderer draws that
  image directly instead of copying it into a canvas-sized buffer
  first. Per Aquarium frame the renderer's main thread went from 39 to
  32 ms and the GPU process's GL thread from 23 to 22 ms.
- WebCodecs. `VideoDecoder` asked for the display, which an isolated
  renderer lacks, and the engine's assertion ended the process. Without
  a display it now decodes in software, into memory: VP8, VP9 and H.264
  in the bundled decoders. AV1 and HEVC have only MediaCodec's, which
  isolated processes cannot use, and are reported as not supported.
- IPC, for ordinary renderers too. A malformed message header closes the
  connection and ends the web process it came from (`ConnectionGLib.cpp`).
  The log says "refused a message with a bad header".

What still keeps isolation opt-in:

- WebGL: 17 fps against 60. Most of a frame is now the driver's
  read-back of the 1024 × 1024 canvas into memory and the renderer's
  bilinear scaling of it into the page, one after the other. Those
  numbers are from before [direct frames](#webgl-frames-shown-without-the-renderer-708),
  which have not been measured on this phone yet.
- Video (a 1080p30 file: CPU 217 % against 59 %). Files are already decoded in the
  GPU process, with Android's codecs; showing them directly is still to
  come. Until then each picture is copied three times on the CPU: into a
  bitmap in the GPU process, into the page in the renderer, and into a
  hardware buffer in the app. Media Source Extensions are still decoded in
  software in the renderer, since isolated UIDs cannot use Android's codec
  service. That decoder is to move to the GPU process; parsing the site's
  containers stays in the renderer.
- 2D canvas: Charts-chartjs spends 57 % of the renderer's main thread
  in Skia's software path filling and stroking; ordinary renderers
  draw it on the GPU. Only drawing canvases in the GPU process (WebKit's
  remote canvas, not built for WPE) would close that gap.

For matched device runs after staging the engine, run
`./gradlew :app:assembleRelease :app:assembleIsolated` in `android/`.
The `isolated` variant inherits release optimization and enables isolated
renderers before starting WPE. It is for device testing only. The Play
and sideload builds still use ordinary renderers. Use a test device and
sign both APKs with the same test key. They share an application ID, so
install one at a time and use the same profile conditions.

Immediately after loading a page, run
`tools/android/check-renderers.py isolated` or
`tools/android/check-renderers.py release` from the repository root
with `ANDROID_SERIAL` set. The isolated check needs readable thread
status files and the startup logs for each renderer.

On December 29, on the Android 16 x86_64 emulator, the optimized
candidate had three distinct isolated renderer UIDs. All 81 threads
sampled had no-new-privileges and seccomp filtering. Each renderer
logged filter installation. Network and GPU services kept the app UID.
The ordinary build used the app UID for its renderers. Both builds
returned green from a WebGL pixel read on a loopback page. This check
measures neither frame rate nor power use.

[Issue #708](https://github.com/airos-works/summit/issues/708) tracks enabling
it by default in release builds and the performance targets above.

### WebGL frames shown without the renderer (#708)

An isolated UID cannot receive an `AHardwareBuffer`: the graphics
allocator's own descriptor is closed to it (see "WebGL buffer transport"
below). So the renderer never holds a WebGL frame. It holds the frame's
name, and says where the frame goes.

**Who does what.**

- *GPU process.* For a canvas whose renderer asked for it, it copies each
  finished frame into a hardware buffer of a small pool, sends the buffer
  (once) and the frame (context, version, draw fence) to the UI process,
  and then answers the renderer with the version, opacity and a duplicate
  draw fence. The renderer uses the fence for [WebGL pacing](linux.md#webgl-in-the-gpu-process-475)
  without receiving the hardware buffer (#783). A buffer is drawn
  into again only after the UI process gave it back, behind the display's
  release fence. With no free buffer, a context the copy cannot serve
  (straight alpha) or `SUMMIT_DIRECT_CANVAS=0`, it answers with the
  shared bitmap as before.
- *Renderer.* When it paints the page it copies what lies under the canvas
  (the backdrop), makes the canvas's place transparent and paints on. The
  hole is cut through the page's own clip, so rounded corners, scrollers
  and content above the canvas need no geometry of their own. With each
  frame it sends the list of canvases in stacking order: context, version,
  rectangle and backdrop. The backdrop is one color where it can be, a
  bitmap otherwise, and is not needed for opaque canvases. A new WebGL
  frame of a canvas already on screen repaints nothing: only the list is
  sent. A scroll moves the holes with the page's pixels.
- *UI process.* It shows, from back to front and all as children of the
  view's layer: backdrop and frame of each canvas, then the page with its
  holes. Page, geometry and frames change in one transaction.

**What the UI process checks.** The renderer is not trusted. Frames are
looked up under the process the message came from, as the UI process knows
it, never under anything the message says, so a renderer can only name
frames of its own contexts. The size, opacity and buffer of a frame come
from the GPU process. The UI process takes no more than 8 canvases of a
page, no rectangle with a side over 16384 pixels or an origin more than
32768 pixels away, and backdrop bitmaps of 16 million pixels for a page
together. The GPU process sends frames for at most 32 contexts of one
renderer. The view's layer, and with it every canvas, is cropped to the
page and to the view, whatever size the renderer gives its page. The page
lies below the browser's own interface.

**When a canvas is painted from the bitmap instead:** anything but
source-over at full opacity into the page itself (opacity, filters, masks,
blend modes, also of content above the canvas), rotated or mirrored
canvases, `image-rendering: pixelated`, a canvas painted twice in a frame,
OffscreenCanvas in a worker, printing and snapshots of the page. The
renderer decides at each paint. The first frame of a canvas always comes
as a bitmap.

**Order and loss.** The two connections are not ordered against each
other. If the renderer's frame names a version the UI process has not got
yet, the page waits up to 50 ms for it. If the GPU process exits, the last
frame stays on screen (the UI process holds the buffer) until the page
paints again, and WebGL reports a lost context as before.

**What it helps, and what it does not.** Direct frames help a page with up
to 8 visible WebGL canvases that qualify by the rules above. Every other
canvas, the ninth one included, is painted from its bitmap, and then the
page is repainted for each of its frames as before, which can slow the
whole page to the bitmap's rate. A page of 14 visible canvases, some of them half transparent or rotated, ran at 13.1
frames a second with direct frames and 13.3 without.

**Measured on the Android 16 x86_64 emulator, 23 December 2026.** Software
GL, canvases that together fill 70 % of the screen's height, one build with
the modes switched in `summit.env`; one run of 8 seconds each, in frames a
second:

| Canvases | Ordinary | Isolated, `SUMMIT_DIRECT_CANVAS=0` | Isolated |
|---|---|---|---|
| 1, opaque | 60.0 | 15.7 | 51.2 |
| 1, with alpha | 59.8 | 17.5 | 42.6 |
| 4, opaque | 59.3 | 16.3 | 39.0 |
| 8, opaque | 38.9 | 14.2 | 25.5 |

[`webgl-direct.html`](../tests/fixtures/webgl-direct.html) looked the same
with and without direct frames in eight cases (still, animated, resized,
scrolled so that a canvas is cut or out of view), except for canvas edges,
which lie on whole pixels, and the smoothing of a canvas scaled up from a
low resolution. WebGL came back after each of two GPU process exits.
Rotation, other tabs, the home screen, swiping and the tab previews worked.

Not checked yet: a phone's GPU and display (Aquarium with 500 fish is to
reach 90 % of the ordinary renderer's rate there) and canvases in
cross-site frames. A test build whose renderer sends false names,
rectangles and counts passed on the emulator: it was ended or ignored, and
the GPU process, the app and another site's tab went on. That has to pass
again on a release candidate before isolation can become the default.

### Android 16 emulator checks, 21 December 2026

**Display copies.** Serve
[`android-frame-damage.html`](../tests/fixtures/android-frame-damage.html)
on localhost. Tap the page to animate one of six rectangles per frame
for 120 frames. Compare the page at “Done” with and without
`SUMMIT_SOFTWARE_FRAME_DAMAGE=0`, restarting between runs. In both
runs enable isolation and frame tracing. The host test
`summit_software_frame_damage` checks the history across buffer reuse,
including when a buffer stays off screen longer than eight frames.

In a 720 × 1426 view, the x86-64 debug APK copied an average of
298,175 pixels per frame instead of 1,026,720 (71% fewer). Median
time in the pixel conversion loop fell from 1.01 ms to 0.45 ms.
These measurements exclude locking and unlocking the buffer. The
emulator spent more time in the lock than in the copy.

**WebGL buffer transport.** Plan on sending hardware buffers directly
from the GPU process to the UI process. The renderer can refer to them
by identifier. In a standalone test on the x86-64 emulator with
SwiftShader and SELinux enforcing, the app sent a 1024 × 1024 RGBA8
hardware buffer with the WebGL framebuffer and sampled-image usage
flags over a Unix `SOCK_SEQPACKET` pair. With Summit's renderer filter
installed, an ordinary service received it and sent it back with the
same buffer ID. In two isolated services,
`AHardwareBuffer_recvHandleFromUnixSocket` returned −38 (“no fd header”).
SELinux denied the isolated UID use of the graphics allocator's
`/dev/goldfish_address_space` descriptor. This rules out relying on
the renderer to forward the handle on every device.

### POCO C95 Pro checks, 21 December 2026 (#477)

An ARM64 debug build of 29528d32 ran alongside the installed browser
on Android 16. The test APK used a separate application ID, kept the
screen on during the run and included the buffer transport test.
Fingerprinting protection was off for localhost in the test profile
for the exact readback checks.

With `SUMMIT_ISOLATE_WEB_PROCESSES=1`, three web processes had
distinct isolated UIDs. All 103 threads sampled across those processes
reported `NoNewPrivs: 1` and `Seccomp: 2` in
`/proc/<pid>/task/<tid>/status`. Each process logged a successful
filter installation. The network and GPU processes kept the app UID.
With isolation off, the web processes also used the app UID.

On the same 120-frame animation as the emulator, the 720 × 1486
view copied an average of 252,528 pixels per frame with damage tracking
and 1,069,920 with full copies (76% fewer). Median copy time fell from
1.89 ms to 0.76 ms. Including lock and unlock, the median fell from
2.08 ms to 0.94 ms. The visible page matched pixel for pixel at the
end of each of five comparisons. These covered the animation, scrolling
at mobile and desktop page scales with fixed and sticky elements, an
overflow scroller and an iframe, and both WebGL fixtures. In each mode
`webgl-process.html` passed 53 checks and `webgl-packing.html` passed 45.

The phone reproduced the emulator's buffer transport result. The
ordinary service returned the same buffer ID. Both isolated services
reported −38 and SELinux logged a denial for the allocator's
`anon_inode:gralloc_extra` descriptor. The opt-in path uses a
shared bitmap for WebGL, so it does not depend on that transfer.

For comparison we ran the same debug APK with ordinary and isolated
renderers, frame tracing off and partial copies enabled. Android
reported thermal status 0 throughout the samples. These are diagnostic
runs. Use matched release builds for the rollout decision in #708.

| Workload | Ordinary | Isolated |
| --- | --- | --- |
| Scrolling, 300 frames, two runs | 59.83, 60.05 fps | 59.07, 59.81 fps |
| Aquarium, 500 fish, median of eight samples | 60 fps | 16 fps |
| 1080p30 H.264 file, 30 s | 898 frames, CPU 87% | 738 frames, CPU 228% |
| Same through Media Source Extensions | 897 frames, CPU 89% | 891 frames, CPU 258% |

The video fixture sampled playback quality after a 30 s timer. The
isolated MSE sample ran for 30.39 s, the others for 30.00–30.02 s.
CPU is the approximate combined process time during playback, with
100% equal to one core. The first isolated navigation from Aquarium
stayed on that page. We discarded that attempt, restarted on localhost
and checked the video URL and playback time for both isolated runs.

## Automated tests (WebDriver)

Debug builds have WebDriver, as air/OS's Summit does for Interop and WPT:
`works.airos.summit.automation.AutomationActivity` (in `android/app/src/debug`
only) starts the engine's WebDriver process beside an automation context, and
shows the windows WebDriver opens. Their pages are Summit's, with the web
features `Platform/summit/SummitWebPagePreferences.cpp` turns on, so results
compare with air/OS's.

`tools/android/summit-webdriver --port=4444` is the WebDriver binary for test
runners on the host: it starts the activity on the device or emulator, waits
for WebDriver (port 8888 there) and forwards the host port to it with adb.

For WPT (Interop) runs, use the same WPT revision and fixtures as the air/OS
run. From the Summit checkout, prepare a clean WPT checkout with both patches
in order:

```sh
git -C "$WPT_DIR" apply "$PWD/tools/interop2026/wpt-summit.patch"
git -C "$WPT_DIR" apply "$PWD/tools/android/wpt-summit-android.patch"
```

The shared patch includes the scrollbar-independent geometry for
`anchor-scroll-position-try-014.html`. Omitting that hunk changes which
fallback fits in the scrollport and makes the Android comparison invalid.

`tools/android/run-wpt.sh WPT_DIR OUT [tests or --include-file=LIST]`
sets the display to 800x600 at 1x (the viewport tests expect; the automation
window hides the system bars), and runs `tools/android/wpt-proxy.py`, through
which the device reaches the host's wpt server: web-platform.test and its
subdomains go to the host (the device has no hosts entries), passed to Summit
as WebDriver's proxy capability. WebTransport (HTTP/3 over UDP) does not go
through the proxy (runs start wpt's HTTP/3 server, `--enable-webtransport-h3`,
which the hosts-file emulators below reach). WebDriver screenshots are painted
in the web process on Android (the view has no snapshot there).

WebTransport tests need the device to reach the wpt server directly: HTTP/3
runs over UDP, which neither the proxy nor adb reverse carries (HTTP/2 goes
through the proxy since libsoup's patch 0002). `tools/android/wpt-emulators.sh`
boots emulators for that, as air/OS's VM fleet: each with wpt's names in
`/system/etc/hosts` (`./wpt make-hosts-file`, at 10.0.2.2, the host) and the
debug app. With `SUMMIT_ANDROID_SERIALS` the run spreads over them, one
wptrunner process each (`summit-webdriver` takes a free one):

```
tools/android/wpt-emulators.sh start 4          # api36_wpt1..4 on ports 5556..5562
SUMMIT_ANDROID_SERIALS="$(tools/android/wpt-emulators.sh serials)" SUMMIT_ANDROID_PROXY=none \
  tools/android/run-wpt.sh WPT_DIR OUT --include-file=LIST
tools/android/wpt-emulators.sh stop
```

Four emulators (3 GB and 4 cores each) run the 2025 and 2026 lists (4,622
URLs) at once.

Pages paint on the CPU in these runs (`SUMMIT_TEST_ENV` default), as in
air/OS's reference runs on VMs without a GPU: the emulator's GPU antialiases an
edge one level differently in a partial repaint, which reftests count.

WebDriver sessions run on a persistent test profile of their own, fresh each
time (`files/automation-profile`), as air/OS's runs do: WPE makes them
ephemeral, which keeps no Blobs in IndexedDB. Its pages autoplay (the profile's
autoplay "allow", as air/OS's test profile) and capture from WebKit's mock
camera and microphone without a prompt (`markPageAutomatedHaiku` on air/OS).

### Android and air/OS Interop comparison, 7 December 2026 (#306)

Four x86_64 Android emulators ran the same 4,609 URLs as the December 4
baseline on WPT `d65ea113e`. Of these, 4,602 also had an air/OS result.
Android's first-pass score rose from 99.43% to 99.70% on that set. The
air/OS reference scored 99.49%. All 13 URLs in the original issue passed,
including all 87 subtests. The nine follow-up cases also passed in the full
run and on each of three targeted repetitions (27 results and 93 subtests).

The fixes cover WPE popup sizing and wheel input after scrolling, Skia
text blending and antialiasing at rounded backdrop-filter edges, and
GStreamer audio layout and capture timestamps sent to WebRTC. The shared
WPT fixtures also release capture tracks and dedicated workers between
encoded-transform subtests.

Twelve URLs scored below air/OS or the December 4 Android run on the first
pass. With three repetitions per URL, ten still scored below air/OS.
Repeating all twelve with the same APK and the comparison WebKit library
without the #306 engine changes gave the same score as the median of the
three repetitions for every URL. The first-pass percentages above include
all twelve original results.

### Checking paused video (#1285)

MediaCodec uses one external texture for successive pictures. Its sync
metadata tells the decoder to update that texture. Treating the metadata
as a GL fence left the previous picture on screen after a seek. The sink
now asks for the preroll picture on GStreamer's GL thread before handing
it to the compositor. Only preroll waits, for up to 100 ms on the streaming
thread. Playback keeps its usual path.

To check, make two 25 fps clips in a temporary folder with a copy of
`tests/fixtures/android-paused-video.html`. Each picture has its own color.

```sh
python3 - <<'PY' | ffmpeg -f rawvideo -pix_fmt rgb24 -s 480x320 -r 25 -i - -c:v libx264 -preset ultrafast -pix_fmt yuv420p -level 3.0 -g 25 -crf 12 -movflags +faststart jump.mp4
import sys
for i in range(400):
    color = bytes((30 + 46 * (i % 5), 30 + 46 * (i // 5 % 5), 30 + 13 * (i // 25)))
    sys.stdout.buffer.write(color * (480 * 320))
PY
ffmpeg -i jump.mp4 -c copy -movflags +frag_keyframe+empty_moov+default_base_moof mse.mp4
```

Serve the folder on localhost. Open the page, then open it with `?mse`.
Compare the screen with the reference strip and check that the time label
changes at each of the 16 seeks. A canvas read can itself update the video
texture and hide a failure.

### Checking streaming and offscreen video

Serve `tests/fixtures/android-mse-switch.html` beside these clips (#1190).

```sh
for size in 320x180 640x360
do
    ffmpeg -f lavfi -i "color=blue:size=$size:rate=25" -f lavfi -i anullsrc=r=48000:cl=mono \
        -t 2 -c:v libx264 -preset ultrafast -level 3.0 -g 10 -pix_fmt yuv420p -c:a aac \
        -movflags +frag_keyframe+empty_moov+default_base_moof "$size.mp4"
done
```

Each of 200 starts seeks across a resolution change as soon as metadata
arrives. Check the progress from outside the page. A blocked main thread
cannot report its own timeout. With `?report=run1`, each step also POSTs
its result prefixed with `run1` to `/report`.

For #1251, serve `tests/fixtures/android-video-suspend.html` alongside
`seek.mp4` from the ten-player test below. It scrolls four muted players
out of view for 13 seconds, then checks that all four resume. Use
`?report` for one progress report per second. Check Android's media log
for the decoders used. A pass with software decoding only exercises the
fallback path.

For the repeated page loads in #1251, open the same page with
`?reload&report` in Summit and Chrome. Keep it in the foreground without
scrolling. Each of ten loads requests four muted videos with only the
first in view. The visible video must keep playing across the ten-second
offscreen timeout. A hidden player can decode its first frame without
advancing its playback time. Sample `adb shell dumpsys media.resource_manager`
once a second for the number of active hardware decoders. Save
`adb shell dumpsys media.metrics` before the log rolls over and check
the codec records for errors, especially during a flush. Navigate away
and check that the decoders are released before stopping the app.
If a browser uses software for the small clip, repeat with
`size=1920x1080` in the command that makes `seek.mp4`. Use a fresh URL
for the new clip to avoid a cached copy.

To test the race with a slow decoder, run
`python3 tests/fixtures/android-video-late.py /path/to/seek.mp4` and
`adb reverse tcp:18415 tcp:18415`. Open `http://127.0.0.1:18415/` in a
fresh process. The server delays the clip 8.9 seconds so the ten-second
offscreen release can overlap codec creation. Verify a GET for the MP4
and a slow codec allocation in logcat. After 20 seconds the page shows
the longest interval between 250 ms heartbeats. A gap over one second
indicates a blocked page. Without a slow codec this is a control run.

## Status and plan

Done:

- [x] The engine's dependencies cross-built for Android with cerbero (x86_64, arm64).
- [x] Summit's engine tree builds as WPE for Android (x86_64) and runs the
      app on the API 36 emulator.
- [x] The app: tabs, private tabs, the address field with shared resolution
      and type-ahead, bookmarks, reading list, history, settings, sharing,
      links from other apps, phone, tablet and foldable layouts, new windows,
      site permissions, notifications, downloads, find in page, file
      choosers, fullscreen, error and crash pages, and the tab memory policy.
- [x] WebExtensions with air/OS's implementation (`USE(SUMMIT_EXTENSIONS)`):
      Firefox and Chrome packages, the stores' "Add to Summit" card, action
      popups in a sheet, extension pages in tabs, history, bookmarks, search
      and browser commands answered by shared core code. uBlock Origin and
      Dark Reader work.
- [x] Web page preferences shared with air/OS
      (`Platform/summit/SummitWebPagePreferences.cpp`).
- [x] Hardware video decoding through GStreamer's `androidmedia`
      (MediaCodec, to a surface): H.264 plays on `c2.goldfish.h264.decoder`
      on the emulator.
- [x] Release builds (R8) and WebDriver/WPT runs in debug builds; a first
      Interop sample against air/OS (#306): 98.5 against air/OS's 99.7.
- [x] Long-press menus for links, images and videos (a secondary click
      where the finger is, so pages get their contextmenu event; wpeview's
      `WebPageChromeClient.onContextMenu`; the touch then ends cancelled, not
      as a click), with extensions' items (menus / contextMenus: submenus,
      checkboxes, menus.onShown/onHidden/refresh), from the code air/OS's
      menu uses (`Extensions/haiku/WebExtensionContextMenusHaiku.cpp`).
- [x] Summit's engine work shared through `USE(SUMMIT)` (above), including
      the disk cache of compiled scripts
      (`CachedScriptSourceProviderHaiku.cpp`, in the app's cache directory
      under `JavaScript`, cleared with `WebsiteDataType.Cache`): a 310 KB
      script ran in 54-65 ms instead of 175-186 ms on its second visit
      (x86_64 emulator).
- [x] Sensors: the Generic Sensor API and device motion and orientation
      from Android's sensors (`docs/sensors.md`).
- [x] The arm64 APK builds (not yet run on a device).
- [x] WebRTC with libwebrtc, as on air/OS (`USE_LIBWEBRTC`; the libwebrtc
      CMake builds Android as air/OS's POSIX branch). Host candidates are
      mDNS names, which the network process answers for itself
      (`NetworkProcess/webrtc/MDNSResponderSummit.cpp`, as air/OS's
      mdns_server; Wi-Fi multicast is held only while it has names) and
      resolves for peers. Data channels, VP8 and H.264 calls play; the 37
      Interop 2025/2026 WebRTC tests score as air/OS. Video goes through
      WebKit's GStreamer encoders and decoders: the device's hardware
      MediaCodec encoders (androidmedia's `amcvidenc-*`, found at run time,
      ahead of openh264 and libvpx) and decoders. androidmedia is patched
      (`tools/android/cerbero-recipes/gst-plugins-bad-1.0`): it looked an
      encoder's level up by its profile and gave no output caps.
      Calls carry their colour space through the encoder and the received
      RTP frame into the decoder caps (#1028). For explicit limited BT.709,
      patch 0013 sets the standard on MediaCodec before Surface conversion.
      The emulator's Goldfish Surface still uses the SD matrix. When that
      decoder offers YUV buffers, GStreamer converts them instead.
      Its decoders get an even size: MediaCodec refuses others, and a VP9
      call that changed to 322 x 181 went blank for good (#836).
      A decoder without a GL display from WebKit, as in `decodeAudioData()`,
      no longer ends the process's EGL display (#1003).
      Android's codec service can stop answering, for every app, until the
      device restarts. A codec that isn't there within 4 seconds is given up,
      and the bundled software decoder takes the file over. For 5 minutes no
      other codec is asked for, unless the late one still comes; meanwhile
      HEVC and AV1, which only MediaCodec decodes, end with an error (#1251).
      `SUMMIT_ANDROID_SOFTWARE_ENCODERS=1` also takes MediaCodec's software
      encoders, to try the path on an emulator. Two GStreamer bugs fixed on the way: the
      encoder stopped at the first frame-rate change of a call, and a muted
      remote `<video>` never played (suspended before it knew it plays a
      MediaStream). VP8 and VP9 in calls are sent with libwebrtc's own
      (software) encoders, which follow a sent picture that changes its
      size (`GStreamerVideoEncoderFactory.cpp`, #811). H.264 calls and
      WebCodecs' `VideoEncoder` (#850) use the MediaCodec encoders, or
      openh264 and libvpx where a device has none; HEVC and AV1 are encoded
      by MediaCodec only. The encoder element is patched too: it copies a
      picture by the row length and plane height the codec asks for, tells
      key frames, and starts the codec again after the end of a stream. If
      Android's codec service dies, an encoder reports an error, and a call
      goes on with a new one. A video and its sound go on with new decoders,
      the picture at the next key frame (recipe patch 0007, #863).
      A late picture of a closed decoder doesn't end the next one either, for
      example when a site changes the quality. The
      codec gives frames out later than it takes them, so
      `VideoEncoderGStreamer.cpp` finds each one's timestamp again by a
      time of its own. Key frames come when they are asked for and else
      once an hour at most. Tried with the software encoders on the
      emulator, and with a phone's hardware encoders for H.264 and HEVC.
      `MediaRecorder` (#807) needs GStreamer's `uritranscodebin`
      (`GST_PLUGINS` in `stage-engine.py`); without it the page is told that
      nothing can be recorded.
      A file starts at 0 and leaves pauses out (#1009): the recorder moves
      the tracks' times where they enter it. AV1 is refused, its files stay
      empty. After a cold start the first recording begins about two seconds
      after `start()` on the emulator; the `start` event tells when.
      A decoder can be set up while a jump in a stream still flushes the
      pipeline. Then it waits for the next frame, because negotiating GL
      memory fails in a flush, and its first picture stopped the page for good
      (recipe patch 0011, #1190). GStreamer's core checks for a flush after a
      pad probe as well (`gstreamer-1.0/0001`). The codec is used by one
      thread at a time: the output loop ends before a flush or a stop. All apps
      share the few codecs that a device has (#1251), so the decoder gives its
      codec back at once after a final error. That is seen on the emulator
      when a codec cannot start because no more are free; an error in the
      middle of a video has not been provoked yet.
      When a seek flushes the decoder, the input thread also checks the
      source pad after each wait for a buffer (recipe patch 0014, #1281).
      If MediaCodec has neither input space nor output, the output thread
      may never send a buffer downstream and learn of the flush.
      To exercise both tracks, serve `tests/fixtures/android-video-seeks.html`
      over localhost beside a file made with
      `ffmpeg -f lavfi -i testsrc2=size=480x320:rate=25 -f lavfi -i anullsrc=r=48000:cl=mono -t 16 -c:v libx264 -preset ultrafast -g 25 -c:a aac -movflags +faststart seek.mp4`.
      The page waits for all ten players to start, then seeks 50 times.
      Repeat from a cold start. A page stuck on a seek cannot even report
      its timeout, so check the progress from outside the page too.
      decodebin threw an error away that a demuxer raised while it was still
      being connected: a page with a damaged MP4 file waited without end, now
      and then (`gst-plugins-base-1.0/0001`, #1271).
      WebCodecs' `VideoDecoder` tells MediaCodec's decoders a frame rate of
      0/1 (unknown): they take no stream without one, and VP8, VP9, AV1 and
      HEVC gave only "Decode error" (`VideoDecoderGStreamer.cpp`, #856).
      A decoder that refuses the stream itself, as the emulator's VP8 and
      VP9 decoders do for odd widths, gives way to the software decoder at
      the first key frame.
      A canvas, WebGL, `createImageBitmap()` and `VideoFrame` read a video
      that MediaCodec decodes through a converter of its own
      (`GStreamerVideoFrameConverter.cpp`, #763). Each of the last eight
      videos keeps its running pipeline until it is unused for a while.
      When a video ends, its decoder closes and takes its last picture with
      it, so the page and the canvas get a copy in a texture of the player's
      own first (`keepLastPicture()`, #876).
- [x] WebTransport over HTTP/3, air/OS's implementation
      (`NetworkProcess/webtransport/haiku`, `USE(SUMMIT_WEBTRANSPORT)`):
      ngtcp2 on OpenSSL 3.5's QUIC TLS interface and nghttp3, built by
      cerbero (`tools/android/cerbero-recipes`). Certificates are judged by
      the session's TLS policy, as page loads on soup are. The 50 Interop
      WebTransport tests score as air/OS.
- [x] Screen readers (TalkBack, Switch Access, Voice Access; #315): pages
      are read as on air/OS, from the same web-process code
      (`WebPageAccessibilityHaiku.cpp`: the accessibility tree as JSON, node
      updates, live regions, actions), which WPE's AT-SPI notifications feed
      too. wpeview's `PageAccessibility` gives the tree to Android as virtual
      views of the page's surface: roles as widget classes, names, values,
      states, bounds (fetched again when scrolling stops), touch
      exploration, click, focus, increment/decrement, expand/collapse and
      live-region announcements. Nothing runs until a screen reader asks,
      and the page drops its tree when accessibility is turned off.
      `adb shell setprop log.tag.WPEAccessibility DEBUG` logs the nodes it
      gives and the actions it gets.
- [x] Fingerprinting protection as on air/OS (#350; `docs/fingerprinting.md`,
      *Android*): per-site noise and reduced values for main-frame `http(s)`
      pages, the known-scripts list, Android's standard fonts only, and
      Settings › Privacy › Fingerprinting with a per-site switch in the shield
      sheet, as on Linux (private tabs too, for their session).
- [x] Autoplay follows Summit's setting as on air/OS (allow, block audio,
      block: WebKit's autoplay policy, applied per page by wpeview).
- [x] Fetch upload streams (a `ReadableStream` request body) on libsoup, as
      air/OS's curl sends them: HTTP/2 data frames or HTTP/1.1 chunks, no
      resending on 401 or 421 (`tools/android/cerbero-recipes/libsoup`
      patches libsoup's 421 retry). On the Interop sample (333 tests) Android
      now scores as air/OS does: the two h2 upload tests, its last
      differences, pass on the hosts-file emulator above. Popups get Summit's web features too (they were
      missing from pages made by `window.open()`).

Measured on 30 November 2026:

- Interop against air/OS's runs (same WPT revision, x86_64 emulator):
  2024: 99.66 % against 99.83 % (2,625 tests); 2025+2026: 99.59 % against
  99.61 % (3,365 tests), before the fixes below. Every 2024 difference with an
  Android cause is fixed (ICU 78.3, nested fullscreen, label names on AT-SPI,
  `requestVideoFrameCallback` on hidden videos); `font-size-adjust-014` is
  flaky (a web-font race, 1 pass in 5). Of the ten 2025+2026 differences:
  three pass with the current build; the two backdrop-filter reftests differ
  only on the emulator's GL renderer (unantialiased rounded clip) and pass on
  the phone (Adreno); `largest-contentful-paint/video-play-after-poster` and
  `navigate-initial-about-blank` time out only on the emulator and pass on
  the phone; the two view-transition reftests pass on the phone in one run
  of two; `anchor-scroll-position-try-014` expects classic scroll bars
  (Android's are overlay, as mobile Chrome's).
- Interop on the phone (OPPO Find N2, arm64 debug build, full runs through
  adb reverse): 2025+2026 98.54 % against air/OS's 99.45 % (4,602 tests);
  without the 51 tests the phone cannot reach, 99.64 % against 99.35 %
  (4,540 tests, 23 better on Android). The 47 WebTransport tests need UDP
  to this host's HTTP/3 server, which adb reverse does not carry (they pass
  on the emulators, which have hosts entries); the four `request-upload.h2`
  tests failed because libsoup spoke only HTTP/1.1 through a proxy, fixed
  since (libsoup patch 0002: they pass through the proxy, and the 490
  fetch, WebSocket, storage-access and navigation tests show no change). 2024: 99.54 %
  against 99.85 % (2,897 tests). The four accessibility-name/role tests
  (`accname/name/comp_name_from_content`, `html-aam/names`,
  `html-aam/roles`, `wai-aria/role/roles`) ran out of time half-way: one
  WebDriver command per subtest over wireless adb, ~180 ms each, against
  their 10 s (they pass on the emulator, with TalkBack on too); phone runs
  now get 3x the time (`run-wpt.sh`). Differences seen only on the phone
  and still to explain (re-run on 30 Nov with screenshots: they fail every
  run, by 1 px text positions; the phone's system Roboto has other advances
  than the emulator's, 161.125 against 161.703 px for the same string, so
  sub-pixel text layout lands differently, as in air/OS's #260): eight
  reftests fail
  (`flexbox-order-only-flexitems`, `multi-line-wrap-with-column-reverse`,
  `highlight-text-decorations`, `custom-highlight-painting-003` and
  `-below-target-text`, `textarea-scrollbar-width-none`,
  `bdi-auto-dir-default`, and the known-flaky `font-size-adjust-014`); and
  the hardware H.264 encoder fails `webrtc/simulcast/h264` and
  `script-transform-generateKeyFrame`, which pass with the emulator's
  software encoder. The run kept only hashes of the failing screenshots;
  re-running those tests with `--reftest-screenshot=fail --log-raw=FILE`
  keeps the images.
- Emulator fleet run, 1 December 2026 evening (main at 7a1ad32c: today's
  engine changes, on the build server at .97, four emulators with hosts
  entries, no proxy): 2025+2026 99.69 % against air/OS's 99.45 % (4,602
  tests; WebTransport 58/58; 12 worse, 23 better). Against the 29 November
  Android run 4 tests differ, each failing the same way with that morning's
  build too (flaky or environment). A single emulator through the proxy
  (`SUMMIT_ANDROID_PROXY` default) loses WebTransport and the
  network-error tests (98.46 %): use the fleet for parity runs. 2024, same
  build and fleet: 99.80 % against air/OS's 99.85 % (2,897 tests, 2 worse:
  `IndexedDB/database-names-by-origin` flaky in the harness,
  `font-size-adjust-014` passing in some earlier Android runs and failing in
  others, a web font with a `unicode-range` for the space; 1 better). In
  `font-size-adjust-014` the spans' `from-font` resolves to 0.5, but their
  serif fallback is drawn unscaled (158.6 px wide against the reference's
  147.9 px), the same after a re-layout and a reload: the fallback font is
  made while the description's value is still unresolved, so
  `FontPlatformData::updateSizeWithFontSizeAdjust` leaves it as it is.
  `from-font` is resolved into a cascade's font description when its
  primary font is asked for, but copies of a cascade share its fonts and
  not its description: a copy that found the primary font cached never
  resolved it, and the fallback fonts it made stayed unscaled. It is now
  resolved on the cached path too, before glyph and fallback lookups,
  and again when the fonts are rebuilt (shared with air/OS). Every
  font-size-adjust test passes on the emulators (19 of 19, twice), and
  the Interop lists' font tests go from 34 to 35 of 35. It showed only at
  1x (the WPT window); at the phone's density the measurement order hid it.
  Full 2024 run on the fleet after the fix (f621b2aa): 99.87 % against
  air/OS's 99.85 % (2,897 tests, none worse, 1 better;
  `IndexedDB/database-names-by-origin` passed 3 of 3 on its own).
- Phone re-run on 1 December 2026 (debug build with #307, #310, #316, the
  fling and refresh-rate changes and libsoup patch 0002; 3x timeouts):
  2025+2026 98.67 % against air/OS's 99.45 % (4,602 tests); without the
  WebTransport tests (UDP, above) 99.69 % against 99.44 % (4,544 tests, 11
  worse and 23 better on Android, the better ones mostly fixed on air/OS
  since its 21 November run). 2024: 99.68 % against 99.85 % (2,897 tests,
  6 worse, none better). The 3x timeouts fixed three of the four
  accessibility-name/role tests; `wai-aria/role/roles` still times out.
  Still worse on the phone: the reftests above (`flexbox-order-only-flexitems`,
  `multi-line-wrap-with-column-reverse`, the two highlight paintings and
  `highlight-text-decorations`, `textarea-scrollbar-width-none`,
  `bdi-auto-dir-default`), the view-transition reftests `rotated-cat-off-top-edge`
  and `table-caption`, `webrtc/simulcast/h264` (hardware encoder),
  `RTCPeerConnection-remote-track-currentTime` and
  `event-timing/interaction-count-tap` (both fixed since, below),
  `color-computed-relative-color` (one subtest) and
  `anchor-scroll-position-try-014` (overlay scroll bars). Results in
  `/data3/airos/summit-android/interop/phone-{2526,2024}-ov*`.
  What those reftests are (1 Dec 2026, screenshots of each against its
  reference): the two flexbox and three highlight tests pass on the
  emulator and fail only on the phone, where the same text lands a
  fraction of a pixel apart in test and reference with ColorOS's system
  font (`SysFont-Regular.ttf`, the phone's sans-serif; the emulator's
  Roboto passes). The two view-transition tests fail on the emulator too, by
  rounding: in `table-caption` 252 pixels differ by one level (the
  snapshot, drawn on a transparent layer, is blended over the pink
  background; 5 are allowed), and in `rotated-cat-off-top-edge` the
  snapshot's resampling differs slightly over the whole image (19 pixels
  more than 70 levels apart, none allowed). The five phone-only failures
  reproduce on the emulator with the phone's font (`SUMMIT_ANDROID_FONTS_XML`
  with OPPO Sans): the tests split a sentence into inline elements
  ("First," " " "Second," " " "Third") and compare it with the sentence in
  one text node. OPPO Sans narrows a space after a comma by context (0.8 px
  at 32 px; not its kerning: `font-kerning: none` changes nothing), and
  WebKit shapes each inline element's text on its own, so the split sentence
  is 1.6 px wider; Roboto has no such context and passes. Chrome shapes a
  paragraph's text across inline elements. An engine-wide difference
  (Safari's too), not one of Summit on Android.
- The portrait "stall" (#310) was a frozen screen, not a stopped page: in an
  iframe of a page shown below scale 1 (fixed layout), `devicePixelRatio`
  was divided by the page scale (6.2 for 2.8 at 0.45), so Chart.js drew
  12-megapixel canvases, and the GPU faulted on their 4x MSAA targets
  (`IOCTL_KGSL_GPU_COMMAND ... errno 35`); the web process's GL contexts
  were dead from then on while the page ran to its end. Fixed (only the
  main frame's scale is divided out), and pages with `width=N` viewports get
  fixed layout again: Speedometer 3.1 in portrait in the browser completes
  (6.00, 6.13). MSAA stays on: without it Speedometer drops from 8.1 to 5.9
  (Perf-Dashboard 238 to 879 ms). The debug app's
  `--es summit.evaluateJavascript SCRIPT` intent runs a script in the shown
  page and logs the result (tag `SummitEval`), without WebDriver or the
  inspector, which change how a page runs.
- Canvas raster thread (#307, on by default on Android and air/OS since
  30 Nov 2026; `SUMMIT_CANVAS_RASTER_THREAD=0` turns it off): the
  web process's main thread only records what a script draws on an
  accelerated 2D canvas; a CanvasRaster thread with a Skia GL context of
  its own replays it into the canvas's GPU surface and submits it, as
  Chrome's GPU process does (`SkiaCanvasRasterQueue`). The compositor gets
  a promise image that waits for the frame and its fence; pixel reads and
  canvas-to-canvas draws wait for the raster thread and borrow its texture.
  Find N2, Speedometer's chart suites: 4.11/4.18 off, 4.59/4.90 on (6.04
  with the default build), Chart.js 250-260 -> 150-200 ms, the whole
  benchmark ~4 %. Canvas WPT on the emulators (750 + 1,937 tests): no test
  worse. On air/OS (TextureMapper) the compositor gets a layer buffer that
  waits for the frame when it first paints it: X399 chart suites 8.47 ->
  10.85 (Chart.js -24 %, Perf-Dashboard -38 %), canvases drawn and read back
  correctly on NVK through zink.
  A canvas that takes longer than 2 s for a frame (#866; Linux and Android):
  with software drawing (GL_RENDERER names llvmpipe, softpipe, swrast or
  SwiftShader) it keeps the picture it had, the rest of the page is drawn, and
  the frame is shown when it is there. On a GPU the compositor still waits up
  to 2 s and then drops that composition. The other way needs a fence that
  tells when a frame is finished, and NVIDIA's driver (580.196.07) reports an
  EGL fence as signaled after 5.5 to 11 s although the GPU is still drawing;
  its GL fence is right. `SUMMIT_CANVAS_LATE_FRAMES=1` or `=0` chooses the way,
  for tests.
  Patterns of GPU images keep their sampling (`imageSmoothingEnabled =
  false` stays pixelated) on the raster thread and in `SkiaReplayCanvas`
  (`SkiaShaderSamplingSummit.h` reads it from Skia's image shader). A lost
  raster-thread GL context (a GPU reset) gets a new one, and each canvas a
  new surface in it at its next use; raster tasks skip a surface of another
  context. `SUMMIT_CANVAS_RASTER_LOSE_AFTER=N` marks the context lost at
  the Nth raster task: on the emulator the canvas went on drawing and
  reading back (1,980 frames, none blank, on a page drawing on timers).
- A lost GL context in the compositor (#402): the loss is of the whole
  share group, as a GPU reset's is, so the compositor's context goes with
  a canvas's. Its frames then drew nothing and the page stayed as it was on
  screen. Now each frame starts by checking its context (the share group's
  flag, and the driver's reset status); a lost one gives up its layers'
  targets, the swap chain's buffers (the UI process drops its views of
  them) and Skia's context (abandoned, no GL calls), and makes a new one in
  a new share group. On the main thread `LayerTreeHost::recoverFromContextLossSkia()`
  gives the new Skia context's proxy to the painting engine, the layers
  (video frames, scroll bars) and their canvases, uploads contents images
  again, and repaints and commits every layer before the next frame
  (`USE(SUMMIT) && !USE(TEXTURE_MAPPER)`: WPE on Android and Linux; air/OS's
  TextureMapper compositor has its own). `SUMMIT_TEST_CONTEXT_LOSS_AFTER_FRAMES=N`
  marks the compositor's share group lost at its Nth frame.
  `SUMMIT_TEST_CONTEXT_LOSS_MODE=refuse-once` beside it lets the first try for
  a new context fail, as while a driver still resets: the next try, 200 ms
  later, starts from the layers' whole state, without the updates the page
  committed meanwhile. A new context
  was ready 9-31 ms after the loss was found on the emulator, 5-12 ms on
  the Find N2 (Adreno); a
  canvas animated on timers, rAF, a CSS animation, a composited and a
  painted image, and Wikipedia while scrolling all went on being shown.
- The optional WebGL GPU process (#475) uses WebKit's shared command
  stream. Android's shared memory must let both ends read and write
  the stream offsets. The GPU process runs ANGLE and keeps the drawing
  buffer private. It can copy a completed frame to an Android hardware
  buffer and pass a native fence to the Skia compositor. It reuses a
  buffer only after Skia releases the previous frame. There are at most
  three per context. Workers, opaque canvases, straight alpha and systems
  without buffer import use a read-only shared bitmap. Capture reads a
  snapshot of the presented frame without advancing the canvas.
  Compositing and Skia still use the graphics driver in the web process.
  Hardened pages disable WebGL on both paths.

  In a debug build put `SUMMIT_GPU_PROCESS_WEBGL=1` in
  `files/summit.env` and restart to test the service. Use `0` for the
  command thread. Compare the same build and canvas sizes with the
  [WebGL fixtures](webgl.md#checking-it), the cube probe and Aquarium.
  Check for a separate `:WPEGPUProcessN` when creating the first context,
  a new GPU process and the same web process after a GPU process exit,
  and no GPU service on a fresh hardened launch. The command thread
  remains the default. On the [POCO C95 Pro](webgl.md#android-poco-c95-pro)
  the two modes kept pace in the cube probe, but moving WebGL to the
  GPU process took Aquarium from 21 to 18 fps at 5,000 fish.
- WebGL on its own thread (#405): a page's WebGL calls are recorded on the
  main thread and run on one shared "WebGL" thread, as Chrome runs them in
  its GPU process. `GraphicsContextGLThreadedSummit` wraps the ANGLE context
  (made, used and destroyed on that thread, which shares the compositor's
  context as the main thread did): calls that return nothing go into a
  queue of 1 MB blocks with a copy of their data, and calls that return
  something wait for the thread. `Tools/Scripts/generate-webgl-thread-summit`
  makes the 261 wrappers from the GPU process's list
  (`RemoteGraphicsContextGLProxy.h`). A frame is presented from the WebGL
  thread too: `prepareForDisplay` waits only for the frame before, so the
  page records frame N+1 while the thread draws frame N, and a frame that
  ends after the layer flush asks the layer to show it
  (`Client::displayBufferReadySummit`). This thread serves main-thread
  WebGL only. A worker's OffscreenCanvas needs the WebGL GPU process
  on WPE. `SUMMIT_WEBGL_THREAD=0` in
  `files/summit.env` turns it off. On the Find N2, same build, thread off
  against on, the same minutes: Aquarium 5,000 fish 35-36 → 91-114 fps,
  10,000 fish 17-21 → 50-62 (Chrome 90 and 75); three.js keyframes
  52.5 → 62.
  Waiting for each frame to be presented instead (the first version) made
  keyframes slower (42), as three.js sends its whole frame at its end.
- High refresh rates: the page's layer asks SurfaceFlinger for the
  display's highest rate at its size (`Display.getSupportedModes()`), not
  its current one, which kept a display that was at 60 or 90 Hz there. On
  the Find N2 (60/90/120 Hz on both screens) the layer votes 120 Hz;
  SurfaceFlinger lowers the display again when nothing changes, and folding
  recomputes the vote for the other screen. The system has the last word:
  in ColorOS's automatic refresh mode (the default) the Find N2 holds
  Summit's window at a 60 Hz base on the outer screen, vote or not, while
  Chrome and Firefox get 90 (1 Dec 2026: `mAppRequestBaseModeRefreshRate`
  in `dumpsys display`). WebKit also runs rendering updates near 60 fps on
  faster displays (`PreferPageRenderingUpdatesNear60FPSEnabled`, as Safari
  on ProMotion); branch `android-display-rate-rendering` turns that off,
  still to check on the inner 120 Hz screen.
- Touch scrolling glides on after a flick as in Chrome and Firefox on
  Android (30 Nov 2026): kinetic scrolling follows Android's fling physics
  (OverScroller's spline: distance and duration from the velocity) and
  Android's VelocityTracker rules (the last 100 ms of movement; no glide
  after 40 ms at rest), and a touch drag's scroll events carry the touch
  events' times. A fast flick on the Find N2 glides to 2,954 px (Chrome
  2,856), two to 5,896 (Chrome 5,766). Before, the speed came from the
  times the events were processed, and WebKit's own glide went about a
  quarter as far.
- Slow drags (20 Dec 2026). `WPEGestureControllerAndroid` starts a drag
  at the edge of the tap radius, keeping only movement beyond it. The
  controller and WebKit's scrolling thread keep fractional positions during
  the gesture. Rounding in either place loses small movements. Android
  handles long presses once the finger has been still for 200 ms and the
  system timeout has passed. WPE's second timer used to cancel a slow drag
  after 500 ms. On the API 36 emulator at 420 dpi, moving 23 physical
  pixels crossed the 21-pixel tap radius and scrolled the page 2 pixels.
  Each of the next twelve one-pixel moves advanced the page by one pixel,
  as in Chrome. Track a green line in screenshots of
  `tests/fixtures/android-touch.html` because Summit reports `scrollY` in
  whole CSS pixels. Run `WebViewTouchTest` to check the distance from a
  slow drag and the tap and cancellation cases.
- A long press waits for the page's answer to `touchstart` (#960). A page
  that prevents it gets no menu, no selected text and no `touchcancel`, as
  in Chrome. A slow handler delays the menu until it is done, since only
  then is it known whether the page prevented the touch.
- With the toolbars hidden, tap the top 24 dp of the page below the status
  bar to show the address bar and tab controls. `MainActivity` cancels that
  tap on the page before showing the bars. Drags, long presses, multi-touch
  gestures and taps in fullscreen still go to the page.
- The toolbars slide over the page instead of resizing it (12 Dec 2026).
  Hiding them at the start of a fling used to resize the page's view, which
  gave the page new buffers and laid it out again (style, layout and a
  compositor frame at the new size: ~250 ms of disturbed frames on
  smh.com.au) in the middle of the fling. Now the view keeps its full height
  (`SlidingBars`), and the height the still toolbars cover goes to the engine
  250 ms after scrolling stops (`Browser.setToolbarCover`,
  `WebPage.setObscuredBottom`,
  `webkit_summit_web_view_set_obscured_bottom`: WebKit's bottom obscured
  content inset). The page then lays out above them: fixed elements sit on
  the bottom toolbar, `innerHeight` is what can be seen, and the end of the
  page can be scrolled into sight. `100vh` is the height with the toolbars
  hidden, as in Chrome, and `100dvh` the height they leave free (#785).
  Each change of the inset lays the page's fixed boxes out again (#782). A tap
  between the end of the slide and that change reaches what the page shows
  there, below its `innerHeight` (#794). Pulling the page down at its top brings the toolbars
  back, for a page that fits once they are hidden. smh.com.au, five flings
  down and five up on the POCO C95 Pro: 15-28 slow frames at 52-57 fps
  before, 5-12 at 61 fps after (Chrome 3-4; 4-5 with the toolbars never
  hiding). An engine without the call keeps the old resizing. A page
  painted without layers (isolated web processes) also paints what the
  toolbars cover (`paintedContentRectSummit()`), since WebKit otherwise
  stops at the inset and a white strip showed when they slid away: in 38 of
  144 screenshots on the emulator before, in 3 of 252 after. The two of
  those that were kept show the end of the page scrolled past for a moment,
  as the ordinary renderer can show it too. Touches below
  the bottom toolbar's top are the toolbar's although the page's view goes
  on under it (`Browser.pageTouchableHeight`, set as `SlidingBars` places
  the toolbars; `MainActivity.pageUnder` sends a touch to the page directly
  only above it).
- Page buffers the display can show by itself (12 Dec 2026). The page's
  render targets were allocated without
  `AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY`, so MediaTek's hardware composer
  refused the page's layer and SurfaceFlinger composed the whole screen with
  the GPU on every frame (`dumpsys SurfaceFlinger`: the WPE layer's
  composition `CLIENT`, `clientCompositionFrames` equal to all frames). The
  engine now asks for the flag on rendering buffers
  (`AcceleratedSurface.cpp`, retrying without it if a driver refuses), and
  the layer goes to the display directly: on smh.com.au, client-composed
  frames went from ~1080 to 0-2 a run. Slow frames in ten flings stay at
  9-21 a run (Chrome 1-12 over the day, 1-4 beside the last runs): the GPU
  composition was not what made them.
- Muted videos scrolled out of sight (12 Dec 2026). GStreamer's player
  suspended a muted video that left the viewport by taking its pipeline to
  `GST_STATE_NULL` on the main thread, which stopped and released the
  MediaCodec decoder there (the main thread slept in a rendering update until
  the codec's threads answered), and built it again when the video came back.
  smh.com.au's looping image videos did that at nearly every fling: ~420 ms
  of such waits in ten flings. Now the pipeline is paused at once and
  released only after ten seconds away (`managePlayerSuspend`,
  `deepSuspendTimerFired`). Slow frames on smh.com.au: 9-21 a run before,
  7-12 after (Chrome 0-18 in the same session).
- A page's first paint (12 Dec 2026), from the tap to the first frame with
  content (`kit/vnav.py`, median of five on the POCO C95 Pro): Wikipedia's
  Sydney article 1394 -> 966 ms (Chrome ~550), abc.net.au/news 2784 -> 1748,
  smh.com.au and github.com unchanged within the noise (~2.1 s and ~1.9 s;
  Chrome ~560 on smh). Three things held it back. A new page's layers are
  frozen until the page is visually non-empty, and on Android nothing ran a
  rendering update while they were, so the page could not become non-empty
  until a timer happened to ask; the update before the page is shown (air/OS's,
  `updatesBeforeShownHaiku`) now runs on every Summit port, without the layer
  flush, and is asked for again when only the page-transition freeze is left
  (`WebPage::unfreezeLayerTree`). An update requested while one ran was
  dropped on Android (the next one came ~460 ms later on smh.com.au); it now
  runs after. And the HTML parser kept parsing for its whole time slice with
  the body's first content ready: once the body exists and the style sheets
  are in, it yields (every 512 tokens, at most six times, 100 ms in all) until
  the page has painted (`HTMLParserScheduler::shouldYieldForFirstPaint`).
  What is left on smh.com.au is main-thread work: of 380 ms sampled in the
  load, the content blocker's per-load checks took 146 ms (the DFA 100 ms,
  `dns-prefetch` and `preconnect` links 60 ms) and building its display:none
  rule set for each document 77 ms.
- Filtered layers while scrolling (12 Dec 2026). Reddit's feed puts each
  picture over a copy of itself blurred by 24 px (a composited `<img>` with
  `filter: blur()`), and the compositor filtered every such layer again in
  every frame: ~60 % of its time in `SkiaCompositingLayer::paintWithFilter`
  and the Mali driver's framebuffer switches, so flings ran at 30 fps (frame
  gaps of 33 ms). A leaf layer's filtered image is now kept and drawn again
  while its content, filter, scale, sub-pixel offset, opacity, color filter
  and blend mode stay the same (any commit that changes more than the
  layer's geometry, or new tiles, count as a content change:
  `summitContentChanged`), and let go three frames after it was last drawn.
  Five flings on reddit.com (POCO C95 Pro, SurfaceFlinger timestats of the
  page's layer): frames over 20 ms apart 36 -> 15, janky frames 34 -> 17,
  95th percentile frame interval 33 -> 17 ms; blurred pictures still update
  when their image changes.
- The content blocker's cost per page load (12 Dec 2026). On smh.com.au the
  web process's main thread spent ~1.5 s of a load in the blocker's
  per-request checks, most of it the element hiding lists' DFAs, whose tens
  of thousands of site rules were tested for every request. Those lists
  (`-hiding`, `-aggressive`) now run for document loads only: their site
  rules, scriptlets and generic lookup are document-only, their rules for
  every site are the shared style sheet, and what else matched other loads
  (generic rules with sites excepted, page exceptions) the document's load
  had applied already. 1563 -> 775 ms in the same load, with the same 67
  elements hidden. Each list's display:none sheet (one rule of all its
  selectors) was also built into a rule set again for every style resolver
  (113-150 ms a load); sheets of `display: none !important` rules alone now
  share one rule set per process (`summitSharedUserRuleSet`, matched at the
  user level beside the resolver's own). The generic hiding index of a new
  web process (18 ms) is built on a thread of its own while the main
  resource loads (`SummitLibrary::waitForGenericIndex`). Building user rule
  sets 156-204 -> 34 ms a load; tap to first paint (median of five, with the first
  paint work above): Wikipedia 966 -> 796 ms, smh.com.au 2148 -> 1187 ms,
  abc.net.au 1748 -> 1511 ms.
- The UI thread's GLib loop (12 Dec 2026). Every source attached to a GLib
  context is visited by each loop iteration, and WTF's RunLoop timers kept
  theirs attached from construction to destruction. Each WebPageProxy has
  about 13 timers that mostly never run, and every tab has a page (a
  placeholder for extensions while it has no live one), so with 121 tabs the
  UI process's main context held 1617 sources and the pump spent ~110 ms a
  second of the UI thread in `g_main_context_prepare`/`check` while a page
  scrolled. A timer's source is now made when it starts and destroyed when it
  stops on its own thread (RunLoopGLib.cpp, USE(SUMMIT)): 12 sources, and the
  UI thread's time over eight Reddit flings 1487 -> 374 ms. The web and
  network processes' loops gain the same way. `SUMMIT_TRACE_FRAMES=1
  SUMMIT_COUNT_SOURCES=1` in summit.env logs the attached sources by name.
- Connections after a return from the background (13 Dec 2026). Android
  takes a cached app's network away seconds after it leaves the screen and
  the network process's sockets die with it, so every navigation after a
  return (from Chrome, the home screen, a call) paid for a new TCP and TLS
  handshake: ~230 ms of a ~750 ms Wikipedia load on the POCO C95 Pro, while
  the same load with Summit kept in front took ~530 ms. Two engine changes
  (USE(SUMMIT)): a page shown again after 5 s or more hidden opens a
  connection to its own site (Page.cpp; it reaches no one the page was not
  already talking to, so it is not behind the preload switch), and a press
  on a link opens one to the link's site while the finger is still down, as
  Chrome does (HTMLAnchorElement.cpp; behind Settings › Preload pages and
  connect ahead, so not in private and Tor tabs or with aggressive
  blocking; once per site in 10 s). A same-site navigation after a return
  now gets its response in 126-140 ms from the request (a warm
  connection's time) instead of ~360 ms; on a cross-site link the press
  saves ~165 ms of a 108 ms press. `SUMMIT_NET_TRACE=1` in summit.env logs
  a main-frame load's steps (cache, socket events, preconnects, headers)
  to logcat tag SummitNet.
- Phone scroll bars (13 Dec 2026). A tap reaches the page as simulated
  mouse events, and WebKit's overlay scroll bars took those for a mouse
  arriving: they faded in over a second and out over three after a 2 s
  delay, each step repainting the bars (Adwaita painter, a Skia save
  layer) and making a rendering update and a scrolling-tree commit. So
  every tap cost ~4 s of 60 fps updates, on the page being left too while
  the next one loaded (25 updates and 24 composites in the 4 s after a
  tap on a static page; now 3 and 1). On Android the bars now behave as
  Chrome's (ScrollbarsControllerGeneric.cpp, USE(SUMMIT)): shown only
  for scrolling, at once, fading out 0.5 s after it in 250 ms; not for
  mouse movement or a page being shown. First paint is unchanged; the
  saving is CPU and battery after each tap. Tried and backed out: keeping
  a busy timer's GLib source across stops (to save the timerfd syscalls
  of each restart) made Wikipedia's first paint ~45 ms slower in an A/B
  (12 rounds each), cause not found.
- Foldables and tablets (1 Dec 2026, API 36 Pixel 9 Pro Fold and
  2560x1600 tablet emulators, daaaf5a6): unfolding switches to the tab
  strip and back, and the pages stay. The page keeps the paragraph being
  read when the width changes: `WebPage::setSize` notes the element under
  the top of the view and how far into it the view starts, and scrolls
  back to it after the relayout (before, folding a long article jumped
  pages). `screen.width`/`height` and `devicePixelRatio` follow the
  display the window is on now (the WPE screen's properties are watched,
  and the view refreshes them on configuration changes). A tablet rotated
  to portrait and back returns to the same line. On the Find N2 (2 Dec),
  Summit started in multi-window mode (`am start --windowingMode 6`) and
  resized to split-screen sizes (`am task resize`, 1080x1060 and
  700x1500) lays out again at each size: toolbars on the window's edges,
  the page reflowed to the width. ColorOS ignores freeform
  (`--windowingMode 5`) from adb, which opens it full screen.
- Taps fire `pointerdown`/`pointerup` on pages with no touch listeners
  (180fc801): a touch the scrolling thread was not tracking was dropped
  before WebCore, so Event Timing saw no interaction
  (`event-timing/interaction-count-tap` timed out). Input Interop on the
  emulator (102 tests): none worse than air/OS.
- Media streams (WebRTC remote tracks, `getUserMedia` previews) in a media
  element reach `HAVE_ENOUGH_DATA` when the pipeline plays, and the
  element's clock starts with the first media instead of at `play()`, so
  `currentTime` no longer runs ahead of the stream
  (`RTCPeerConnection-remote-track-currentTime` passes; WebRTC,
  mediacapture and encoded-transform Interop, 100 tests: none newly worse).
  air/OS plays streams with its own player and is unchanged.
- Video, 1 Dec 2026 (#309), a 1080p H.264 clip looping on the Find N2,
  decoded by `c2.qti.avc.decoder` in both browsers: Summit 111-118 % of a
  core and ~55 frames a second presented, Chrome 96-97 % and 61 (the codec
  processes 23 % in both). Summit fetched the whole file again on every
  loop (upstream WebKit turns GStreamer's download buffering off for
  looping media, citing a deadlock, gstreamer#3129); Chrome fetched it
  once. Summit keeps the download for looping media now
  (`SUMMIT_MEDIA_LOOP_DOWNLOAD=0` restores upstream's choice): one request
  for the whole session, 21 loops of a 20 MB clip and 28 of a clip with
  audio without a stall. It saves the network (2 MB/s for that clip), not
  CPU. Where Summit's CPU goes while playing: the compositor 24 %, the UI
  thread 18 % (presenting frames), MediaCodec's callback and binder
  threads ~33 %, GStreamer's queue and streaming threads ~32 %.
  Frames went missing in the web process: after SurfaceFlinger took a
  frame, the compositor needed 4-9 ms to paint the next, most of it Skia's
  flush (4.4 ms with the video, 0.65 with a CSS animation), which waited on
  the CPU for GStreamer's GL fence on the decoded frame
  (`gst_gl_sync_meta_wait_cpu`). The compositor's context shares
  GStreamer's, so on Android it waits on the GPU now (`glWaitSync` on the
  frame's sync object): flush 2.3 ms, Summit 103 % of a core (was 112-113)
  and 56-57 frames a second presented (was 53-54); Chrome 96-97 % and 61.
  Two frames in flight with desired present times
  (`ASurfaceTransaction_setDesiredPresentTime`) was tried and made it worse
  (47 latched a second). `SUMMIT_COMPOSITOR_TRACE=1` logs each composition
  (why, how long after the last frame was shown, paint and flush times),
  `SUMMIT_TRACE_FRAMES=1` when SurfaceFlinger latched each frame.
  To measure a compositor animation (#1331), serve
  `tests/fixtures/android-animation.html` and compare with `#animate` added.
  Wait for startup jobs to finish. Animation frames with no pending page
  work skip the two page callbacks unless the inspector or FPS counter is
  active. The web process also skips performance reports below 1/16 of a
  frame budget. The compositor still submits the paint and flushes the
  native fence for the consumer. Frame completion and buffer release still
  cross processes to pace the animation and protect buffers in use.
  After a second of compositor animation confined to the same rectangle
  covering at most 1/64 of the view, Summit schedules at most 30 frames
  per second. The animation clock keeps running. A scroll or page update
  wakes the compositor immediately. Check with `#large` and `#moving` on
  the same fixture. Both should keep the normal refresh rate.
  On a POCO C95 Pro at 60 Hz the small pulse went from 569 to 345 ms of
  CPU time per second and from 1,384 to 710 voluntary context switches
  per second across Summit's processes (medians of five six-second
  intervals, omitting the first interval after each install).
  A frame's "shown" message now goes to the web process from
  SurfaceFlinger's callback thread (the sender each frame's buffer carries,
  `summit-frame-done`), not after a hop to the UI main loop: 1 ms after the
  commit instead of 2-4, so the next frame of any animation or scroll
  starts sooner. The UI main loop hears that a frame is shown together with
  the release of the frame before it, once that is off the screen, so it wakes
  up once for these two and not twice (#1331; only a view's first frame is
  reported on its own). On a page with nothing but a small endless animation,
  the UI thread went from 91 to 74 ms a second and all of Summit from 516 to
  492 (POCO C95 Pro, Wikipedia with its pulsing dot, medians of 3). The rest of a video's missed refreshes are frames decoded
  late in a refresh whose painting then ends after SurfaceFlinger's
  deadline (about 8-10 ms after the previous latch); asking for the fast
  cores (UserInteractive) changed nothing.
  Profile of 2 Dec (simpleperf on a debuggable build works with `-f 1000`;
  the default rate fails setting `debug.perf_event_max_sample_rate`):
  releasing a drawn frame cost the compositor two synchronous round trips
  to GStreamer's GL thread (unmapping the GL memory, then freeing the
  buffer, which hands the MediaCodec buffer back), 6 % of the thread. One
  round trip now does both there (`SUMMIT_VIDEO_ONE_TRIP_RELEASE=0` for
  the old way): 58.1 frames a second presented against 57.2, and
  104-106 % of a core against 106-108 % (3 pairs; 45 page teardowns
  without a crash). Posting it to that thread without waiting gave 59 a
  second but crashed the Adreno driver drawing while the GL thread freed a
  frame: the wait also keeps the two contexts' GL calls apart. The UI
  thread's GLib pump wakes about 220 times a second during 60 fps video;
  re-arming its timer only when GLib's deadline moves cut timer calls from
  225 to 30 a second with no CPU change, so it was not kept.
- Video on its own layer, the plan (#309). The rest of the gap to Chrome
  (61 frames a second, 97 % of a core) is the compositor re-drawing the
  page for every video frame: the frame is sampled as a GL texture,
  composited into the page's buffer, which goes to the UI process and on
  to SurfaceFlinger. Chrome hands SurfaceFlinger the decoder's buffers on
  a layer of their own. What Summit has for that: the UI process composes
  with `ASurfaceControl` children of the window's root (`WPEToplevelRoot`,
  page frames on `WPEWebLayer`, `WPEViewAndroid.cpp`), and WebKit's IPC
  already carries `AHardwareBuffer` handles (`ConnectionUnix.cpp`,
  `WPEBufferAndroid.cpp`). What it lacks: GStreamer's `amcvideodec`
  decodes into a `SurfaceTexture` (`gst_amc_codec_new_surface_texture`),
  which only GL can read. Steps, each measurable on its own:
  1. `amcvideodec` with an `AImageReader` output surface (usage
     `GPU_SAMPLED_IMAGE | COMPOSER_OVERLAY`), buffers out as
     `AHardwareBuffer`-backed GstMemory; the GL path imports them
     (`EGLImage`) so nothing else changes, and the copy-free overlay
     becomes possible. Done on branch `android-imagereader-decoder`
     (recipe patch 0002; `GST_AMC_SURFACE=jni` for the old way): on the
     Find N2 it plays the same as the SurfaceTexture (106 % against 106 %,
     same frames, 20 teardowns), and on an API 36 emulator's software
     decoder the picture matches the SurfaceTexture's; untested with
     10-bit/HDR and protected content.
  2. A video layer in the coordinated graph that, when the video is a
     plain rectangle (no transform but translation and scale, no filter,
     opacity 1), sends its current buffer, rectangle and clip with the
     frame, and draws a transparent hole instead of the picture.
  3. The UI process puts those buffers on a `WPEVideoLayer` child below
     `WPEWebLayer` in the same `ASurfaceTransaction` as the page frame
     (geometry moves with scrolling in step), and new video frames alone
     in transactions of their own, with the decoder's fence.
  4. Fallback to today's path for anything else (transforms, filters,
     canvas or WebGL drawing the video, fullscreen with page content over
     it is fine: holes compose).
  The page's buffer needs alpha where the hole is (it is opaque today).
- Debug builds: `SUMMIT_ANDROID_FONTS_XML=/dir/fonts.xml` puts the
  families of another device's `fonts.xml` (font files beside it) before
  the system's, to see pages with that device's fonts.
- Speed and CPU on the Find N2, 1 Dec 2026 (#308, #311). Speedometer 3.1
  in the browser: Summit 6.0-6.1, Chrome 14.3, Firefox 10.7. The web
  process's main thread is as busy as Chrome's renderer (75 against 76.5 %),
  so Summit does about twice the work per step: script 2.1x Chrome's,
  rendering 2.5x, every suite slower (1.3x to 5.7x). Its main-thread time is
  WebCore C++ 45 %, JIT code 23 %, JSC runtime 21 %, with no hotspot.
  Painting tiles now goes through air/OS's tile-job runners and libpas skips
  its core-dump `madvise` calls on Android (9516bbda): fewer main-thread
  waits, the same score. Inline atomics (`-mno-outline-atomics`) gained
  nothing. Browsing CPU like for like, five saved pages (Wikipedia, BBC
  News, GitHub, MDN, The Guardian) served from this host to all three
  browsers, each loaded and scrolled, release builds, two alternating
  rounds: Summit 82.7 / 78.4 CPU s, Firefox 98.9 / 83.7, Chrome 76.4 / 74.1;
  Summit uses 12 % less than Firefox and 7 % more than Chrome. Summit's UI
  thread spends ~12 % of its time handing each frame to SurfaceFlinger
  (`ASurfaceTransaction` apply, ~0.4 ms a frame), which Chrome does in its
  GPU process. By thread, the difference is the UI process: its main
  thread used 14.0 s against Chrome's browser main thread's 2.9 s, while
  the web process's main thread and compositor (16.5 + 19.3 s) used less
  than Chrome's renderer, compositor and GPU threads (24.6 + 11.1 + 18.8 s).
  A third of the UI thread while scrolling went to Compose's pointer input
  passing each touch to the page's view; touches that start on the page,
  with nothing of the browser's over it, now go to the view directly
  (`MainActivity.dispatchTouchEvent`): 40 swipes on a saved Wikipedia
  page, UI thread 1,019 -> 912 ticks, UI process -5 % (two rounds).
  The same five-site session again with that build (two rounds): Summit
  79.9 / 77.5 CPU s, Firefox 94.8 / 89.8, Chrome 73.2 / 71.0. What is
  left in the UI process: its IPC threads (4.7 s) are nearly all system
  calls, about four per message (`sendmsg`, `recvmsg`, the `write` that
  wakes the connection's queue and the `ppoll` that wakes it), because
  WebKit sends every message from the connection's queue, not the thread
  that sends it; the messages themselves are few (per frame `FrameDone`
  and `ReleaseBuffer`, per refresh one `DisplayDidRefresh`).
- Where Speedometer's gap is, 2 Dec 2026 (#308), kernels served from this
  host, median ms, Summit / Chrome / Firefox on the Find N2. Pure
  JavaScript is not it: numeric loop 33 / 39 / 60, class instances 73 /
  108 / 60, JSON 75 / 134 / 84, sort 235 / 245 / 95; Chrome is faster at
  closures (10 / 5 / 78), string building (183 / 102 / 86) and regex (47 /
  33 / 53). DOM building is even (createElement 18 / 18 / 22, innerHTML
  12 / 16 / 31); `querySelectorAll` 15 / 6.5 / 37, click events 152 / 94
  / 86, and a class toggled on one of 1,000 flex rows then a forced layout
  100 / 35 / 24. That one is WebKit's block layout walking all 1,000 rows
  (`layoutBlockChild`, `collapseMargins`, the padding and border
  accessors) plus a style pass over the tree, with no hotspot: upstream
  WebKit's own algorithm, the same on air/OS. All processes are in the
  `top-app` cpuset and scheduling group. Each main-frame layout sends
  `SetRenderTreeSize` to the UI process (2.4 % of the main thread in that
  loop); sending it only when it changed gave no Speedometer change (8.62
  / 8.63 against 8.51 / 8.66 over WebDriver), so it was not kept. Pages
  `jsbench.html`, `dombench.html`, `layoutloop.html` and the result
  logger `kit/logserver.py` are in `/data3/airos/summit-android`.
  The same kernels on 4 Dec, after the code-generation work (ThinLTO,
  devirtualization, indirect-call PGO): create 14 / 18, innerHTML 9 / 17,
  click events 72 / 92 (now faster than Chrome), the flex-row layout loop
  59 / 38 (1.5x, was 2.9x), query 15 / 6.6. Within query
  (`www/qsbench.html`): `querySelectorAll('.i3')`, `('span')` and
  `getElementsByClassName` take ~0 ms (WebKit caches them), but a
  descendant `'.i3 span'` takes 6.0 against 1.6 and `'.i9:last-child'` 11.0
  against 2.8: about 14 ns for each element checked against Chrome's 3.5.
  That is not the CSS selector JIT falling back to the interpreter: a
  profile of the `:last-child` loop (`www/qsloop.html`) is 45 % compiled
  selector code and 51 % `SelectorDataList::execute`, the traversal that
  calls it for each element. Speedometer's heaviest selector user,
  TodoMVC-jQuery, is 1.06x Chrome, so it is not where the gap is.
  Style invalidation in the Complex-DOM suites is precise: a build that
  counted the elements each style recalc resolved (TodoMVC-Preact-Complex-DOM,
  ~3,670 elements) resolved 515 when 100 todos were added, 182 when they
  were completed and almost none when they were deleted; only page loads
  resolved them all. So those suites' rendering gap is the cost per element
  (style, layout), not work Chrome skips.
  Where the main thread runs: under sustained load both browsers' page
  threads stay on the prime core (CPU 7) and Chrome still does 1.57x the
  layout iterations a second. During Speedometer, which is bursty,
  Chrome's `CrRendererMain` ran on the prime core in 71 % of its running
  samples and Summit's main thread in 21 % (70 % on the mid cores). The
  Find N2's ColorOS has no ADPF ("Hint Session Support: false" in
  `dumpsys performance_hint`), so Summit's hint session is never made, and
  the kernel refuses the uclamp floor WTF asks for user-interactive
  threads (effective `uclamp.min` 0). Chrome runs its renderer's main,
  compositor and IPC threads at nice -4; user-interactive threads at -4
  (WTF's mapping) left the placement unchanged (21 %) and Speedometer
  within noise (8.79 against 8.72 over three pairs), so it was not kept.
- The prime core, 2 Dec 2026 (#308). The 29 Nov test that pinned the web
  process's main thread to the X2 ("+2 %") never pinned anything:
  `run-as ... taskset` is refused ("Permission denied"), and the script
  hid the error. A process may set its own threads' affinity, so the shell
  now does it from inside (`android/wpeview` `Service/MainThreadPlacement.cpp`).
  In-browser Speedometer 3.1 on the Find N2, alternating with two-minute
  cool-downs: main thread free 6.61 / 6.60 / 6.57 / 6.61; on the X2
  (CPU 7) 8.57 / 8.81 / 8.79 / 8.32 (+31 %); on the X2 and the three A710s
  (Firefox's rule for one prime core, bug 1850573) 6.90 / 6.90, because
  given the choice the scheduler keeps it on an A710. Script time over all
  suites 2,304 -> 1,782 ms, rendering 1,061 -> 846 ms (Chrome 1,192 and
  436); the small bursty suites gain most (Preact, Svelte, Lit 50-60 %),
  more than the X2's speed over an A710 (1.2-1.8x in the DOM kernels), so
  short bursts had also been landing on the A510s. The phone's WALT
  core control parks the X2 when idle (`min_cpus` 0) and narrows every
  thread's affinity to the cores active at that moment, system-wide.
  The main thread of a web process that shows a page (the engine's
  `webkit_summit_web_process_has_visible_page`; every web process is bound
  important, so all are `top-app` while Summit is in front) is kept on the
  cores with the highest `cpuinfo_max_freq` while the process is in the
  `top-app` cpuset; a helper thread checks twice a second (Android resets
  affinity when it moves a process between cpusets) and gives threads that
  inherited the mask every core again. Under light load core control
  parks the X2, the kernel breaks the pin and refuses a mask of parked
  cores only, and the thread ran on the A510s: a Speedometer-style step
  that toggles one class (rAF, then `setTimeout(0)`; `www/asyncgap2.html`)
  took 2.7 ms of "async" against 1.5 ms when it may use the A710s, so
  while the X2 is parked the thread may use the next class of cores too
  (Speedometer 8.78 / 8.81 with that against 8.97 / 8.88 X2-only).
  JavaScriptCore's compiler threads (`JITWorker`) ran on the A510s 80 % of
  the time in Speedometer; while the page is on screen they now take the
  middle class of cores (the A710s here, none on SoCs with two classes):
  Speedometer 8.79 / 8.80 / 8.75 / 8.89 against 8.49 / 8.81 / 8.55 / 8.65
  (+2 %, script time -3.5 %). The canvas raster thread (#307) takes them
  too: it ran on the X2 47 % of the time in Charts-chartjs, taking turns
  with the main thread; the three canvas suites scored 9.55 against 9.09
  (four alternating rounds, rendering -7 %). So do the collector's marking
  helpers (`HeapHelper`, on the A510s 64 % of the time; the main thread
  waits for them in each collection): Speedometer 9.16 / 9.29 / 9.26 / 9.18
  against 8.76 / 8.76 / 8.93 / 8.92 (+4 %). And so do the compositor and
  the tile painters (`SkiaCPUWorker`), on the A510s 64 % of the time:
  Speedometer 10.60 / 10.58 against 9.13 / 9.15 (+16 %; script and
  rendering time -11 % each; the compositor alone 10.32 / 10.32, the
  painters alone nothing), and Summit's estimated CPU energy for a run 4.58
  against 4.80 mAh. Hidden tabs and Summit in the
  background are left to Android. The scheduler keeps the main thread on an
  A710 for as long as the fallback mask allows, also after the X2 is back.
  While the page is busy (the thread used over 10 % of a core in the last
  half second) and on the fallback, the helper now tries to pin it every
  50 ms, not every half second (3 Dec 2026): Speedometer 11.49 against
  11.39, five alternating rounds, every run ahead; the X2 alone, without the
  fallback, 9.22. In a full run the thread then stays on the X2 while the
  page works (a log of each check: pinned throughout a TodoMVC suite, the X2
  parked only when it went idle). A new process, though, ran its first two
  seconds unpinned: the helper found the page not yet on screen and slept
  2 s, and every cross-site navigation starts one. Short traces
  (`kit/pfcpu.py`, ten-iteration suites) were mostly that window: X2 about
  half the time, the A510s too. Until the page is first on screen the helper
  now checks every 100 ms (for up to 10 s): Speedometer's Nuxt news page
  loaded in 326 against 382 ms in a fresh process (first contentful paint
  314 against 375), six alternating loads, all faster
  (`kit/loadtime-ab.sh`); Speedometer 12.18 against 12.09. Debug builds: `SUMMIT_WEB_MAIN_CPUS`
  (`off`, `prime`, `big` or a CPU list), `SUMMIT_WEB_JIT_CPUS` (`off` or a
  CPU list for the middle-core threads), `SUMMIT_WEB_MID_THREADS`
  (thread name prefixes), `SUMMIT_WEB_FAST_REPIN=0` (only the half-second
  check) and `SUMMIT_WEB_FAST_START=0` (the two-second check from the start)
  in `files/summit.env`.
- WebKit's trace points are Android trace sections
  (`wtf/android/SystemTracingAndroid.cpp`): with app tracing on, perfetto
  shows the web process's rendering updates, style, layout, painting,
  timers and sync messages beside the scheduler's view of the threads.
  `kit/atrace-cap.sh PAGE LABEL [SECS]` records one (scheduling, wakeups,
  CPU frequency and `atrace_apps: "*"`) while Summit shows a page served
  from this host; `kit/pfslices.py TRACE` (Python venv
  `/data3/airos/summit-android/pfv`) sums the sections of the web main
  thread and its states inside rendering updates. A trivial step's
  rendering update on the A510s: 2.16 ms, of which style 0.60, `rAF` 0.28,
  the layer flush and painting ~1.1; 93 % running, so it is work, not
  waiting.
  Estimated CPU energy for a whole Speedometer run (batterystats with
  the phone treated as unplugged): 4.30 / 4.32 mAh free, 4.85 / 4.89 mAh
  on the X2 (+13 %), for a run 30 % faster.
  `window.screenX`, `screenY`, `outerWidth` and `outerHeight` no longer
  ask the UI process synchronously: WPE's answer is the drawing area's
  size, which the page has. A `screenX` + `screenY` pair took 910 us
  (each a round trip to the UI process), now 6 us; `outerWidth` 154 us,
  now under 1 us. Perf-Dashboard reads them 46 times an iteration
  (`www/syncapis.html` in `/data3/airos/summit-android` times these).
- Page faults, 2 Dec 2026 (#308). libpas, WebKit's allocator, returns
  pages that stayed empty for 300 ms to the kernel, and on Linux that is
  `MADV_DONTNEED`: the next use of such a page is a fault and a zero fill.
  The web main thread took ~190,000 faults per 30 s of Speedometer (5 % of
  its time in the kernel, the process 10 %). On Android empty pages now
  stay for 10 s (`pas_scavenger.c`): 36,000 faults, kernel time 3 %,
  Speedometer 10.65 against 10.50 (five alternating rounds, +1.4 %), the
  web process's resident memory after a run within ~60 MB of before.
  Memory pressure still returns every empty page at once. `MADV_FREE`, which
  is what Darwin does, scored the same within noise (10.70) but leaves
  ~200 MB of freed pages counted as resident, and WebKit's memory monitor
  (`statm`) would take that for use; reading `smaps_rollup` to correct it
  costs ~45 ms. `kit/faults.sh` counts faults and kernel time; the
  fault sites are `simpleperf record -e page-faults`.
  The engine is now linked with `-z keep-text-section-prefix`: with the
  profile, Clang marks functions hot or never run, and lld keeps the hot
  ones together (13 MB of libWPEWebKit's ~100 MB of code) instead of in link
  order. Speedometer 10.67 against 10.50, five alternating rounds (script
  -1 %, rendering -2 %); only the link changes.
  The engine is also built with ThinLTO (`LTO_MODE=thin`): Clang writes
  bitcode and lld inlines and optimizes across WebKit's translation units
  before it generates the code. Speedometer 11.12 against 10.54 (+5.5 %),
  five alternating rounds, every ThinLTO run ahead of every run without;
  only `libWPEWebKit` differs between the two APKs. libWPEWebKit's link
  takes ~6 minutes with 16 jobs and ~30 GB from scratch; `thinlto-cache`
  in the build directory (pruned at 20 GB) keeps the code of unchanged
  modules, so after a one-file change it relinks in 1.7 minutes. A ThinLTO
  trial on 29 Nov had shown nothing, but over WebDriver, two pairs, before
  the thread placement and page-fault work. Instrumented builds
  (`SUMMIT_ANDROID_PGO=generate`) and x86_64 (not measured) stay without.
  With the profile, the ThinLTO code generation also splits the never-run
  blocks of hot functions out to `.text.split` (`-split-machine-functions`):
  libWPEWebKit's hot code shrinks from 20 to 12 MB, Speedometer 11.39
  against 11.05 (+3.1 %), five alternating rounds, every run ahead.
  Whole-program devirtualization (`-fwhole-program-vtables` with ThinLTO,
  `OptionsWPE.cmake`): a virtual call whose class has one implementation
  in the library becomes a direct call that can be inlined; the profile
  has no indirect-call data (value profiling is off), so PGO does not
  promote them. libWPEWebKit exports no vtables, so every class qualifies
  without `--lto-whole-program-visibility` (which changed nothing; lld's
  vtable validation turns it off over woff2's vtables, built without
  RTTI). Speedometer 11.42 against 11.28, six alternating rounds, five
  ahead (12.13 against 11.99 in five more with the builds in different
  directories, every run ahead); ten sites browse without a crash. C
  needs `-fsplit-lto-unit` too, and CMake's compiler check fails on
  `-fwhole-program-vtables` without `-flto`, so it is a compile option
  added after `project()`. The link peaks at 30.5 GB, as before.
  Identical code folding (`--icf=safe`, 5.6 MB less code) stalled
  Speedometer at step 8 of 580 (TodoMVC-WebComponents, an empty list, no
  crash) and is not used. No gain, three alternating rounds each: ext-TSP
  block placement (11.43 against 11.47), twice ThinLTO's import limit
  (`-import-instr-limit=200`, 0.4 MB more hot code: 12.05 against 12.09)
  and context-sensitive PGO (a relink
  instrumented after inlining, trained on two Speedometer runs and six
  sites: 11.35 against 11.32). The ThinLTO cache does not key on
  `--lto-cs-profile-file`: with the cache, that relink gave a library
  byte-identical to the one without the profile. The instrumented relink
  also needs `-z keep-text-section-prefix` and function splitting off
  (`thunk creation not converged`). JavaScriptCore's own options
  (`JSC_*` in `files/summit.env`, which it reads on Android too) gained
  nothing either: two FTL compiler threads or four GC markers instead of
  seven and eight (11.56 and 11.55 against 11.50), tier-up thresholds
  halved or doubled (`jitPolicyScale` 0.5: 11.35, 2: 11.47, against 11.48).
  One JavaScriptCore option did gain: the heap growth factor. A page's heap
  may grow to twice what the last collection kept before JSC collects again
  (heaps under a quarter of the RAM); three times scored 13.00 against 12.82
  in six alternating rounds, all ahead (concurrent marking off: 12.88, no
  change), and the web process was 0-40 MB larger after a run. On devices
  with 8 GB or more the web process now sets `JSC_smallHeapGrowthFactor=3`
  before the engine starts (`wpeview` `Service/EntryPoint.cpp`; a value from
  `files/summit.env` wins): built that way, 12.98 against 12.74, three more
  rounds, all ahead (4 Dec 2026). With that build, factors 2 / 3 / 4 scored
  12.72 / 12.97 / 13.03: 4 adds little for up to 50 MB more after a run.
  The DFG's inlining budget (`maximumFunctionForCallInlineCandidateBytecodeCostForDFG`,
  80) is right as it is: 120 scored 13.00 and 50 12.94 against 13.07.
  A larger minimum heap (`largeHeapSize`, 32 MB): 64 MB no change (13.08
  against 13.09), 128 MB 13.19 (three rounds), not adopted: a floor every
  web process keeps, so it costs memory per open tab.
  Not proven, so not used: `-mtune=cortex-x2` (scheduling for the X2, the
  same instructions) 12.15 against 12.06 in eight alternating rounds, six
  ahead; with the main thread on the A510s 2.38 against 2.37.
  Also measured: Chrome's renderer main thread runs at a higher clock on the
  same pages (2.57 against 2.46 GHz on the X2, time-weighted), and an app
  cannot ask for more here: this phone has no ADPF hint sessions and a
  thread's `uclamp.min` is refused (`EPERM`).
- Frames that change nothing are not presented (Android's Skia
  compositor). SurfaceFlinger's frame counts (`dumpsys SurfaceFlinger
  --timestats`) over the same session: Summit presented 4,791 frames,
  Chrome 3,695 at a higher refresh rate. A still page could cost 60
  frames a second: GitHub's loading shimmer, an accelerated animation far
  below the fold, kept the compositor painting and the UI process and
  SurfaceFlinger presenting frames with no damage (Chrome presents none).
  A composition that only an animation asked for and whose damage is
  empty now gives its target back to the swap chain, marked current,
  sends nothing to the UI process, and the next one comes a refresh
  later. Idle on that page: 605 -> 0 frames in 10 s, 56 -> 16 % of a core
  (the rest is the compositor ticking the hidden animation). The shimmer
  scrolled into view is presented again; visible animations keep 60 fps.
  The browsing session: Summit 70.9 / 67.7 CPU s, Chrome 72.1 / 70.9 (was
  79.9 / 77.5 against 73.2 / 71.0). Interop's view-transition and
  scroll-animation tests (488) on the emulator: none worse than before
  (`scroll-timelines/custom-property` passes 3-4 times in 6 with or
  without it). air/OS composites with the TextureMapper and is unchanged.
- WebExtension API surface (`tools/android/extension-surface/run.sh`, a
  probe that lists what `browser` and `chrome` hold at run time, against the
  IDL air/OS builds): Manifest V2, 38 of 41 namespaces and all 402 of their
  members (the other three exist only in devtools pages, test mode or MV3);
  Manifest V3, all members but the four MV3 removes. Pages and the MV3
  service worker report the store browser's mobile user agent.

Next, in order:

1. Speed and power on the phone, release builds: Speedometer 3.1 against
   Chrome (#308: Summit 12.25 against Chrome's 14.54, alternating, on 4 Dec,
   Chrome 1.19x (1.43x on 2 Dec); from ~5.3 with the page's threads placed
   by core class and pinned from the first page load, libpas keeping empty
   pages 10 s, hot code linked together, ThinLTO, cold blocks split out,
   devirtualization, indirect-call profiles and a larger JavaScript heap
   growth factor; the rest is broad
   engine throughput, WebCore's DOM,
   layout and event paths 1.6-2.9x Chrome's on the same core; a PGO
   profile retrained on 1 Dec and rendering updates at the display's rate
   gained nothing measurable),
   the UI process's IPC hops (every message is sent from the connection's
   queue), the video overlay (#309). Browsing CPU is at Chrome's (#311).
2. Interop on the phone: `wai-aria/role/roles` timing out, the reftests and
   the hardware-encoder WebRTC tests above, and the view-transition
   reftests' variance; WebTransport needs a UDP path to the host (a phone
   on the same network with a DNS answer for wpt's names).
3. Extensions: menu item icons are not kept across restarts (the items
   are).
4. For the owner, when the app goes to Google Play: the console asks for a
   declaration of the foreground service of the type `dataSync` (Policy ›
   App content), with a short video. Text for it: "Summit is a web browser.
   When the person starts a download or uploads a file on a web page and then
   opens another app or turns the screen off, this service lets the transfer
   finish. It starts only while such a transfer runs, shows a notification
   with its progress and a button to cancel, and ends with the transfer."
   The video: start a large download, go to the home screen, open the
   notification, cancel.
   The type `mediaPlayback` needs one too: "A web page's sound goes on after
   the person leaves Summit, with Android's media controls. The service starts
   only while a page plays and ends when it is paused or stops." The video:
   play a song on a page, go to the home screen, pause in the notification.
5. CI: the Android workflow builds and signs the APKs and the AAB with the
   upload key (secrets in place, signed run 29 Nov 2026) on demand and
   nightly; watch the first scheduled runs.
