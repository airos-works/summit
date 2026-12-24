# Current upstream WebKit port

The engine target is upstream WebKit `main`, pinned on December 18, 2026:
`0a0eae469793b6a89dabcb68856965cd7c071fd7` (upstream timestamp
2026-12-19 06:32:39 UTC), 2,181 commits after the December 4 pin
(`d36e87a2`). The Haiku port builds on x86_64 and arm64 and runs on the X399;
the move, what changed in the port and what was measured are recorded in
[the December 19 upstream update](../docs/engine-upstream-2026-12-19.md)
(the one before: [December 5](../docs/engine-upstream-2026-12-05.md)).
Historical verification results below describe earlier engines unless a newer
revision is explicitly identified.
How often the pin moves and how security fixes are back-ported between moves:
[engine updates](../docs/engine-updates.md).

The Haiku release builds select their profile, and with it GCC or Clang, by SDK
in [pgo.json](pgo.json).
See [training and comparing the profiles](../docs/pgo.md) for the workloads,
coverage checks and package metadata.

The platform changes originate in Haiku's actively maintained Codeberg port:
`295ca3199ad0f8563ce664fb15597bc3a2b2e3fe` (August 30, 2026).
Its most recent merged upstream baseline is
`24545f4fcbd7c5ed088348ec64e7e039da43eb00` (August 29).
The GitHub Haiku mirror is archived; Codeberg is authoritative.

`sources.lock.json` records the commits and the SHA-256 of the complete
patch against the pinned modern upstream. The patch retains all upstream
copyright/license headers. It currently restores the Haiku platform and
legacy embedding API, adjusts preferences for the current generator schema,
and adapts the legacy Curl loader to the new cookie-storage interfaces. The
cookie adapter preserves the original database and passes native regression
checks plus the running browser's cookie/fetch fixture.

```sh
python3 tools/prepare-webkit.py
bash tools/build-webkit-in-vm.sh
# Individual build targets are also accepted:
bash tools/build-webkit-in-vm.sh jsc
bash tools/test-jsc-in-vm.sh
bash tools/test262-in-vm.sh
bash tools/test262-in-vm.sh atomics
bash tools/test262-in-vm.sh intl
# Full suite with upstream proposal/feature skips, ignoring failure expectations:
bash tools/test262-in-vm.sh full
# Focused native WebCore cookie and event-loop lifecycle checks:
bash tools/test-engine-cookies-in-vm.sh
bash tools/test-download-names-in-vm.sh
bash tools/test-engine-runloop-in-vm.sh
bash tools/test-engine-process-in-vm.sh
bash tools/test-engine-memory-in-vm.sh
bash tools/test-engine-socket-monitor-in-vm.sh
bash tools/test-engine-message-packets-in-vm.sh
bash tools/test-engine-storage-paths-in-vm.sh
bash tools/test-engine-modules-in-vm.sh
bash tools/test-engine-bitmaps-in-vm.sh
bash tools/test-engine-native-events-in-vm.sh
# Build Summit with private current-engine libraries and accompanying source:
bash tools/build-current-browser-in-vm.sh
# Repeat the host bundle copy without rebuilding, while inputs still match:
bash tools/copy-current-browser-bundle.sh
```

Do not run a second engine build while one is active. Inspect the live guest
`ninja` process and host SSH session, and resume that build after a terminal
failure has been diagnosed. The build tree is retained between iterations.

The separate modern process port uses private ICU 78.3. Its build entry point is
available while the remaining platform integration is developed:

```sh
bash tools/build-icu-in-vm.sh
SUMMIT_WEBKIT_JOBS=8 bash tools/build-webkit-in-vm.sh --modern
# Or select a modern target:
bash tools/build-webkit-in-vm.sh --modern WebProcess
```

Both modes check for an active engine build before synchronizing their shared
source directory. Synchronization preserves unchanged files and timestamps new
content on the guest, so generated headers cannot silently retain older content.
The modern configuration enables WebKit's process architecture
and currently disables the GPU process. The complete modern engine and helper
processes now link, and its native preview renders the live HTTP/DOM/storage
fixture with a verified frame on screen. The full browser passes 143 close-workflow checks and the modern API passes
12 context storage stages. All 33 navigation checks and 30 repeated history cycles pass.
The native fork allocator fix passes 900 concurrent-launch checks. The native
looper-lock fix passes 14 focused checks and three consecutive context teardown/
reopen runs, all exiting normally. Its ICU 78 JavaScriptCore passes 31 JIT/interpreter
smoke checks. Its full conformance run records 101,849 passes, 140 failures and
486 skipped files, fixing 94 ICU-related failures without any regressions in
the complete comparison. Of the remaining failures, 138 match pinned upstream
Linux expectations and two are deep-WeakMap staging timeouts.

The modern Haiku WebKit library provides corrected native `__rw_lock_read_lock`
and `__rw_lock_write_lock` acquisition routines. The system wait loop can spin
forever after SIGCHLD interrupts a blocked looper operation. The replacement
restores the thread wait state under the native queue mutex and recognizes a
concurrent handoff before retrying. Initialization and release still use libroot.
Keep this unit in libWebKit: placing it only in transitive JavaScriptCore lets
libroot resolve first for the browser. No WTF lock state is duplicated, and no
OS files are changed. Its private lock/TLS headers must match the target Haiku
SDK and runtime; the tested environment is beta6 x86_64 hrev59866+79. The unit
skips WebKit's precompiled header because its MutexLocker alias conflicts with
the native header. Verify a frozen bundle with:

```sh
python3 tools/test-engine-native-locks.py --bundle /boot/home/summit/build-modern-browser/bundle-ID
```

The test checks the actual symbol provider, native recursive locking, concurrent
protected reads/writes, and 800 real BLooper/BHandler lifecycles under SIGCHLD.
It links WebKit directly with JavaScriptCore transitive, matching the browser,
and runs without preload overrides or disabling ASLR.

Current status: Haiku CMake configuration succeeds with ICU 74.1. Current
JavaScriptCore and its shell build successfully after correcting the initial
ICU 66 selection. Runtime checks pass with JavaScript JIT enabled and disabled;
the normal engine also executes a WebAssembly module. WebCore and WebKitLegacy
compile and link. **Summit runs the current engine**, reporting 626.1.6 and the
exact upstream commit, with both private library paths verified in the native
loader. Its 37 native browser checks pass and WebKit.org renders over HTTPS.
Eleven of twelve advanced platform probes pass; BroadcastChannel is unavailable
because upstream disables it in the legacy embedding pending PageGroup isolation.
A selected 116-file Test262 corpus passes 232 runs without skips or failures.
The full run records 101,755 passes, 234 failures and 486 skipped files; 138
failures match pinned upstream Linux expectations by path, mode and exit code.
See the [verification record](../docs/STATUS.md) for the remaining differences.

Next port work includes the modern WebKit process architecture and extensions.
Upstream moved networking and cookie functions from
WebCore into WebKit during September; the Haiku legacy Curl backend needs
corresponding adaptation, now compiled and exercised in Summit. The adapter does not yet
address the inherited database's missing SameSite and partitioned-cookie
support. Its existing non-Curl backend is not an alternate
validated path. The unfinished Haiku multiprocess API in the patch is enabled
in the separate modern build and now runs the full browser. Basic modern
downloads are implemented and tested; a full download manager, resume/crash
recovery and extension execution remain unfinished. See
[modern download behavior and tests](../docs/modern-downloads.md).
Platform feature switches inherited from the Haiku
port (including disabled WebGL, WebAudio and media APIs) must be reviewed
against the full-browser objective.

[EXTENSIONS.md](EXTENSIONS.md) describes where the extension runtime lives in the
engine and how it is tested.

An optional private ICU 78.3 build addresses the older system ICU's Unicode
and locale data. `engine/icu.lock.json` pins its verified upstream archive;
`bash tools/build-icu-in-vm.sh` builds, installs under
`/boot/home/summit-deps/icu78`, and runs upstream tests. All four test groups and
the configuration self-check pass. Configure an engine with
`-DICU_ROOT=/boot/home/summit-deps/icu78` to select it. The existing current-browser
bundle continues to use ICU 74 until an updated engine is built and verified.

Primary source references:

- https://github.com/WebKit/WebKit
- https://codeberg.org/haiku/haikuwebkit
- https://github.com/haikuports/haikuports/blob/master/haiku-libs/haikuwebkit/haikuwebkit-1.10.0.recipe
- https://webkit.org/blog/
